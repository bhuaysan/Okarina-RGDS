// romtool — NCSD/NCCH/ExeFS/RomFS reader for OoT3D-Native (M0).
//
// Clean-room: written from the byte layout we verified in docs/rom-layout.md.
// No third-party recompilation/decompilation source was consulted.
//
//   romtool verif   <rom.cci>            structural + hash verification, exit 1 on failure
//   romtool list    <rom.cci> [--json]   inventory (partitions, ExeFS, RomFS names)
//   romtool extract <rom.cci> --out DIR  ExeFS files + manifest.json (sha256, size)
//   romtool elf     <rom.cci> --out DIR  ELF32 wrapper around .code, for analysis
//   romtool payload <rom.cci> [--scan]   is .code actually ARM code? exit 1 if not
//
// Everything ROM-derived is written under --out and must stay inside build/.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;

// ---------------------------------------------------------------- sha256 ----
// Straight implementation of FIPS 180-4, no external dependency.
namespace {

constexpr uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

inline uint32_t ror(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

class Sha256 {
 public:
  Sha256() {
    h_ = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f,
          0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  }
  void update(const uint8_t* p, size_t n) {
    total_ += n;
    while (n > 0) {
      size_t take = std::min<size_t>(n, 64 - fill_);
      std::memcpy(block_.data() + fill_, p, take);
      fill_ += take;
      p += take;
      n -= take;
      if (fill_ == 64) {
        compress(block_.data());
        fill_ = 0;
      }
    }
  }
  std::array<uint8_t, 32> digest() {
    uint64_t bits = total_ * 8;
    uint8_t pad = 0x80;
    update(&pad, 1);
    uint8_t zero = 0;
    while (fill_ != 56) update(&zero, 1);
    uint8_t len[8];
    for (int i = 0; i < 8; ++i) len[i] = uint8_t(bits >> (56 - 8 * i));
    update(len, 8);
    std::array<uint8_t, 32> out{};
    for (int i = 0; i < 8; ++i)
      for (int j = 0; j < 4; ++j) out[i * 4 + j] = uint8_t(h_[i] >> (24 - 8 * j));
    return out;
  }

 private:
  void compress(const uint8_t* p) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
      w[i] = (uint32_t(p[i * 4]) << 24) | (uint32_t(p[i * 4 + 1]) << 16) |
             (uint32_t(p[i * 4 + 2]) << 8) | uint32_t(p[i * 4 + 3]);
    for (int i = 16; i < 64; ++i) {
      uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
      uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3];
    uint32_t e = h_[4], f = h_[5], g = h_[6], hh = h_[7];
    for (int i = 0; i < 64; ++i) {
      uint32_t S1 = ror(e, 6) ^ ror(e, 11) ^ ror(e, 25);
      uint32_t ch = (e & f) ^ (~e & g);
      uint32_t t1 = hh + S1 + ch + K[i] + w[i];
      uint32_t S0 = ror(a, 2) ^ ror(a, 13) ^ ror(a, 22);
      uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
      uint32_t t2 = S0 + mj;
      hh = g; g = f; f = e; e = d + t1;
      d = c; c = b; b = a; a = t1 + t2;
    }
    h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d;
    h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += hh;
  }

  std::array<uint32_t, 8> h_{};
  std::array<uint8_t, 64> block_{};
  size_t fill_ = 0;
  uint64_t total_ = 0;
};

std::string hex(const uint8_t* p, size_t n) {
  static const char* d = "0123456789abcdef";
  std::string s;
  s.reserve(n * 2);
  for (size_t i = 0; i < n; ++i) {
    s += d[p[i] >> 4];
    s += d[p[i] & 15];
  }
  return s;
}

std::string sha256_hex(const uint8_t* p, size_t n) {
  Sha256 h;
  h.update(p, n);
  auto d = h.digest();
  return hex(d.data(), d.size());
}

// --------------------------------------------------------------- helpers ---

uint32_t u32le(const uint8_t* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) |
         (uint32_t(p[3]) << 24);
}
uint64_t u64le(const uint8_t* p) {
  return uint64_t(u32le(p)) | (uint64_t(u32le(p + 4)) << 32);
}

bool read_at(std::FILE* f, uint64_t off, void* buf, size_t n) {
  if (std::fseek(f, std::streamoff(off), SEEK_SET) != 0) return false;
  return std::fread(buf, 1, n, f) == n;
}

struct Report {
  int fails = 0;
  void ok(const std::string& what, const std::string& detail = "") {
    std::printf("  ok    %-34s %s\n", what.c_str(), detail.c_str());
  }
  void bad(const std::string& what, const std::string& detail) {
    std::printf("  FAIL  %-34s %s\n", what.c_str(), detail.c_str());
    ++fails;
  }
  void warn(const std::string& what, const std::string& detail) {
    std::printf("  warn  %-34s %s\n", what.c_str(), detail.c_str());
  }
};

// ------------------------------------------------------------ structures ---

struct NcsdHeader {
  uint32_t media_size = 0;      // in media units (0x200)
  uint64_t media_id = 0;
  struct Part { uint32_t units = 0, size = 0; } parts[8];
};

struct NcchHeader {
  uint64_t offset = 0;          // absolute file offset
  uint32_t content_size = 0;    // media units
  uint64_t partition_id = 0;
  uint16_t maker = 0, version = 0;
  uint64_t program_id = 0;
  std::string product_code;
  std::array<uint8_t, 32> exheader_hash{};
  uint32_t exheader_size = 0;
  uint32_t exefs_off = 0, exefs_size = 0, exefs_hash = 0;
  uint32_t romfs_off = 0, romfs_size = 0, romfs_hash = 0;
  // Superblock hashes cover the first 0x200 bytes of each region (confirmed on
  // the real dump, docs/rom-layout.md). They authenticate the entry table, so a
  // .code read through it is Nintendo's file and not an offset of our making.
  std::array<uint8_t, 32> exefs_superblock_hash{}, romfs_superblock_hash{};
};

struct ExefsEntry {
  std::string name;
  uint32_t offset = 0, size = 0;
  // Per-file sha256 from the ExeFS header. GBATEK's ExeFS page: "File hashes
  // are stored in reverse order, i.e. the hash at offset 0x1E0 corresponds to
  // the first ExeFS section" — so entry i owns 0x200 - 32*(i+1). This is what
  // makes "the extracted .code is Nintendo's file" checkable instead of assumed.
  std::array<uint8_t, 32> hash{};
};

struct RomfsHeader {
  bool valid = false;
  std::vector<uint32_t> words;  // raw u32 view of the 0x5C-byte header
};

constexpr uint64_t kMediaUnit = 0x200;

bool parse_ncsd(std::FILE* f, NcsdHeader& out) {
  uint8_t h[0x200]{};
  if (!read_at(f, 0, h, sizeof h)) return false;
  if (std::memcmp(h + 0x100, "NCSD", 4) != 0) return false;
  out.media_size = u32le(h + 0x104);
  out.media_id = u64le(h + 0x108);
  for (int i = 0; i < 8; ++i) {
    out.parts[i].units = u32le(h + 0x120 + i * 8);
    out.parts[i].size = u32le(h + 0x124 + i * 8);
  }
  return true;
}

bool parse_ncch(std::FILE* f, uint64_t off, NcchHeader& out) {
  uint8_t h[0x200]{};
  if (!read_at(f, off, h, sizeof h)) return false;
  if (std::memcmp(h + 0x100, "NCCH", 4) != 0) return false;
  out.offset = off;
  out.content_size = u32le(h + 0x104);
  out.partition_id = u64le(h + 0x108);
  out.maker = uint16_t(u32le(h + 0x110) & 0xFFFF);
  out.version = uint16_t(u32le(h + 0x110) >> 16);
  out.program_id = u64le(h + 0x118);   // 0x114 is reserved
  out.product_code.assign(reinterpret_cast<const char*>(h + 0x150), 16);
  while (!out.product_code.empty() && out.product_code.back() == '\0')
    out.product_code.pop_back();
  std::memcpy(out.exheader_hash.data(), h + 0x160, 32);
  out.exheader_size = u32le(h + 0x180);
  out.exefs_off = u32le(h + 0x1A0);
  out.exefs_size = u32le(h + 0x1A4);
  out.exefs_hash = u32le(h + 0x1A8);
  out.romfs_off = u32le(h + 0x1B0);
  out.romfs_size = u32le(h + 0x1B4);
  out.romfs_hash = u32le(h + 0x1B8);
  std::memcpy(out.exefs_superblock_hash.data(), h + 0x1C0, 32);
  std::memcpy(out.romfs_superblock_hash.data(), h + 0x1E0, 32);
  return true;
}

std::vector<ExefsEntry> parse_exefs(std::FILE* f, const NcchHeader& n) {
  std::vector<ExefsEntry> v;
  const uint64_t base = n.offset + uint64_t(n.exefs_off) * kMediaUnit;
  uint8_t h[0x200]{};
  if (!read_at(f, base, h, sizeof h)) return v;
  // Verified against the dump: entries are { char name[8], u32 offset, u32 size }.
  for (int i = 0; i < 10; ++i) {
    uint32_t off = u32le(h + i * 16 + 8), size = u32le(h + i * 16 + 0xC);
    if (size == 0) continue;
    std::string name(reinterpret_cast<const char*>(h + i * 16), 8);
    while (!name.empty() && name.back() == '\0') name.pop_back();
    for (char c : name) {
      if (c < 0x20 || c > 0x7e) return {};  // garbage header: refuse
    }
    ExefsEntry e{name, off, size};
    std::memcpy(e.hash.data(), h + 0x200 - 32 * (i + 1), 32);
    v.push_back(e);
  }
  return v;
}

bool parse_romfs(std::FILE* f, const NcchHeader& n, RomfsHeader& out) {
  const uint64_t base = n.offset + uint64_t(n.romfs_off) * kMediaUnit;
  uint8_t h[0x60]{};
  if (!read_at(f, base, h, sizeof h)) return false;
  if (std::memcmp(h, "IVFC", 4) != 0) return false;
  out.words.resize(0x60 / 4);
  for (int i = 0; i < 0x60 / 4; ++i) out.words[i] = u32le(h + i * 4);
  out.valid = true;
  return true;
}

// RomFS directory names are UTF-16LE with a u32 byte-length prefix. Until the
// FST directory-entry layout is decoded (docs/rom-layout.md, open item), this
// scans for that pattern to produce a *name inventory* only: names are real,
// offsets/counts are not trusted yet.
std::vector<std::string> romfs_name_scan(std::FILE* f, const NcchHeader& n,
                                        size_t window) {
  const uint64_t base = n.offset + uint64_t(n.romfs_off) * kMediaUnit;
  const uint64_t romfs_bytes = uint64_t(n.romfs_size) * kMediaUnit;
  if (romfs_bytes <= 0x1000) return {};
  window = std::min<uint64_t>(window, romfs_bytes - 0x1000);
  std::vector<uint8_t> buf(window);
  if (!read_at(f, base + 0x1000, buf.data(), buf.size())) return {};
  std::set<std::string> names;
  for (size_t i = 0; i + 8 < buf.size();) {
    uint32_t len = u32le(&buf[i]);
    bool plausible = (len >= 2 && len <= 64 && (len % 2) == 0);
    if (plausible) {
      std::string s;
      bool ascii = true;
      for (uint32_t c = 0; c < len; c += 2) {
        uint16_t ch = uint16_t(buf[i + 4 + c] | (buf[i + 5 + c] << 8));
        if (ch < 0x20 || ch > 0x7e) { ascii = false; break; }
        s.push_back(char(ch));
      }
      if (ascii && !s.empty()) {
        names.insert(s);
        i += 4 + len;
        continue;
      }
    }
    i += 2;
  }
  return {names.begin(), names.end()};
}

// ------------------------------------------------------- payload sanity ----
// Is the ExeFS .code a program image? The gate exists because the answer was
// "no" on the real dump (PLAN.md §2.1, risk R10) and prose alone does not
// notice when that changes. Threshold: >= 60 % of words with cond==0xE (real
// ARM is 60-95 %, uniform random 6.25 %) and >= 1000 STMDB sp!,{...,lr}
// prologues per MiB ("thousands" for a 2.66 MiB payload).

struct CodeSetInfo {
  bool valid = false;
  uint32_t seg_addr[3]{};   // text, rodata, data
  uint32_t seg_size[3]{};
  uint32_t bss_size = 0;
};

// The three segment triples are {address, page count, size}. Confirmed by
// page-chaining on the real dump: page_align(addr[i] + size[i]) == addr[i+1],
// which only holds for the real field boundaries (docs/rom-layout.md).
bool parse_codeset(std::FILE* f, const NcchHeader& n, CodeSetInfo& out) {
  std::vector<uint8_t> exh(n.exheader_size ? n.exheader_size : 0x400);
  if (exh.size() < 0x40 || !read_at(f, n.offset + 0x200, exh.data(), exh.size()))
    return false;
  static const int base[3] = {0x010, 0x020, 0x030};
  for (int i = 0; i < 3; ++i) {
    out.seg_addr[i] = u32le(&exh[base[i]]);
    out.seg_size[i] = u32le(&exh[base[i] + 8]);
  }
  out.bss_size = u32le(&exh[0x03C]);
  out.valid = out.seg_size[0] != 0;
  return out.valid;
}

struct PayloadMetrics {
  size_t bytes = 0;
  double al_fraction = 0.0;     // words whose top nibble is 0xE (AL condition)
  size_t prologues = 0;         // STMDB sp!, {..., lr}
  size_t epilogues = 0;         // BX lr
  size_t thumb_push = 0;        // B5xx push {..., lr}
  size_t thumb_pop = 0;         // BDxx pop {..., pc}
  size_t printable_runs = 0;    // runs of >= 8 printable ASCII bytes
  size_t defined_bytes = 0;     // 256-bin histogram width
  double entropy = 0.0;         // bits per byte, whole payload
};

PayloadMetrics analyse_payload(const std::vector<uint8_t>& b) {
  PayloadMetrics m;
  m.bytes = b.size();
  const size_t words = b.size() / 4;
  size_t al = 0;
  for (size_t i = 0; i < words; ++i) {
    const uint32_t w = u32le(&b[i * 4]);
    if ((w >> 28) == 0xE) ++al;
    if ((w & 0xFFFF4000u) == 0xE92D4000u) ++m.prologues;
    if (w == 0xE12FFF1Eu) ++m.epilogues;
  }
  m.al_fraction = words ? double(al) / double(words) : 0.0;
  const size_t halfwords = b.size() / 2;
  for (size_t i = 0; i < halfwords; ++i) {
    const uint16_t h = uint16_t(b[i * 2] | (b[i * 2 + 1] << 8));
    if ((h & 0xFF00) == 0xB500) ++m.thumb_push;
    if ((h & 0xFF00) == 0xBD00) ++m.thumb_pop;
  }
  size_t run = 0;
  for (uint8_t c : b) {
    const bool printable = c >= 0x20 && c <= 0x7e;
    if (printable) {
      ++run;
    } else {
      if (run >= 8) ++m.printable_runs;
      run = 0;
    }
  }
  if (run >= 8) ++m.printable_runs;

  std::array<size_t, 256> hist{};
  for (uint8_t c : b) ++hist[c];
  double h = 0.0;
  for (size_t c : hist) {
    if (!c) continue;
    ++m.defined_bytes;
    const double p = double(c) / double(b.size());
    h -= p * std::log2(p);
  }
  m.entropy = h;
  return m;
}

struct SweepResult {
  size_t windows = 0, al_strong = 0, code_like = 0;
  double max_al = 0.0;
  uint64_t max_off = 0, al_only_off = 0;
};

// Walk the whole media in 2 KiB windows, tiling it completely: if any real ARM
// code hides anywhere in the container (a mis-derived offset, another
// partition), this finds it. An empty result is a finding, so it is reported as
// a number, never as silence.
//
// Both criteria are required, because AL alone is not enough: 16-bit sample data
// puts 0xE_ in every fourth byte (0xE600 ~ -6656) and reaches 100 % AL with zero
// prologues on this dump. That is a measured false positive, not a hypothetical.
SweepResult sweep_media(std::FILE* f, uint64_t media_bytes) {
  constexpr uint64_t kWindow = 2048;
  constexpr size_t kMinProloguesPerWindow = 4;  // ~2000 per MiB
  SweepResult s;
  std::vector<uint8_t> buf(kWindow);
  for (uint64_t off = 0; off + kWindow <= media_bytes; off += kWindow) {
    if (!read_at(f, off, buf.data(), buf.size())) break;
    const size_t words = kWindow / 4;
    size_t al = 0, prologues = 0;
    for (size_t i = 0; i < words; ++i) {
      const uint32_t w = u32le(&buf[i * 4]);
      if ((w >> 28) == 0xE) ++al;
      if ((w & 0xFFFF4000u) == 0xE92D4000u) ++prologues;
    }
    const double frac = double(al) / double(words);
    ++s.windows;
    if (frac > s.max_al) { s.max_al = frac; s.max_off = off; }
    if (frac >= 0.60) {
      ++s.al_strong;
      if (!s.al_only_off) s.al_only_off = off;
      if (prologues >= kMinProloguesPerWindow) ++s.code_like;
    }
  }
  return s;
}

// --------------------------------------------------------------- commands ---
struct Loaded {
  NcsdHeader ncsd;
  NcchHeader ncch;
  std::vector<ExefsEntry> exefs;
  RomfsHeader romfs;
};

bool load(const char* path, std::FILE*& f, Loaded& l, Report& r) {
  f = std::fopen(path, "rb");
  if (!f) {
    r.bad("open", std::strerror(errno));
    return false;
  }
  if (!parse_ncsd(f, l.ncsd)) {
    r.bad("NCSD header", "magic mismatch or unreadable");
    return false;
  }
  int first = -1;
  for (int i = 0; i < 8; ++i)
    if (l.ncsd.parts[i].size) { first = i; break; }
  if (first < 0) {
    r.bad("partition table", "no populated partition");
    return false;
  }
  const uint64_t ncch_off = uint64_t(l.ncsd.parts[first].units) * kMediaUnit;
  if (!parse_ncch(f, ncch_off, l.ncch)) {
    r.bad("NCCH header", "magic mismatch at 0x" + [&] {
      char b[32];
      std::snprintf(b, sizeof b, "%08llx", (unsigned long long)ncch_off);
      return std::string(b);
    }());
    return false;
  }
  l.exefs = parse_exefs(f, l.ncch);
  l.romfs.valid = parse_romfs(f, l.ncch, l.romfs);
  return true;
}

int cmd_verif(const char* path) {
  std::FILE* f = nullptr;
  Loaded l;
  Report r;
  std::printf("romtool verif %s\n", path);
  if (!load(path, f, l, r)) { std::printf("RESULT: FAIL\n"); return 1; }

  std::printf("  ncsd media size 0x%06x units (%.1f MiB), media id %016llx\n",
              l.ncsd.media_size, double(l.ncsd.media_size) * 512.0 / 1048576.0,
              (unsigned long long)l.ncsd.media_id);

  // 1. exheader hash: proves the NCCH is decrypted and intact.
  std::vector<uint8_t> exh(l.ncch.exheader_size ? l.ncch.exheader_size : 0x400);
  if (!read_at(f, l.ncch.offset + 0x200, exh.data(), exh.size())) {
    r.bad("exheader readable", "short read");
  } else {
    auto got = Sha256();
    got.update(exh.data(), exh.size());
    auto d = got.digest();
    if (std::memcmp(d.data(), l.ncch.exheader_hash.data(), 32) == 0)
      r.ok("exheader sha256", "decrypted + intact");
    else
      r.bad("exheader sha256",
            "expected " + hex(l.ncch.exheader_hash.data(), 32) + " got " +
                hex(d.data(), 32));
  }

  // 2. ExeFS sanity.
  const uint64_t exefs_base = l.ncch.offset + uint64_t(l.ncch.exefs_off) * kMediaUnit;
  const uint64_t exefs_data = exefs_base + 0x200;
  if (l.exefs.empty()) {
    r.bad("ExeFS entries", "unreadable or implausible");
  } else {
    uint64_t total = 0;
    bool sane = true;
    for (const auto& e : l.exefs) {
      total += e.size;
      if (e.offset + e.size > uint64_t(l.ncch.exefs_size) * kMediaUnit + 0x200)
        sane = false;
    }
    if (sane)
      r.ok("ExeFS entries",
           std::to_string(l.exefs.size()) + " files, " +
               std::to_string(total / 1024) + " KiB");
    else
      r.bad("ExeFS entries", "entry outside ExeFS region");

    // The header's own per-file hashes: these say the bytes we read are the
    // bytes Nintendo shipped, so a surprising payload cannot be blamed on our
    // extraction. Without this the R10 finding would rest on an assumption.
    size_t matched = 0;
    std::string first_bad;
    for (const auto& e : l.exefs) {
      std::vector<uint8_t> buf(e.size);
      if (!read_at(f, exefs_data + e.offset, buf.data(), buf.size())) continue;
      Sha256 s;
      s.update(buf.data(), buf.size());
      auto d = s.digest();
      if (std::memcmp(d.data(), e.hash.data(), 32) == 0)
        ++matched;
      else if (first_bad.empty())
        first_bad = e.name;
    }
    if (matched == l.exefs.size())
      r.ok("ExeFS per-file sha256",
           std::to_string(matched) + "/" + std::to_string(l.exefs.size()) +
               " match");
    else
      r.bad("ExeFS per-file sha256",
            std::to_string(matched) + "/" + std::to_string(l.exefs.size()) +
                " match, first mismatch: " + first_bad);
  }

  // 3. RomFS container.
  if (l.romfs.valid)
    r.ok("RomFS header", "IVFC, " +
                             std::to_string(uint64_t(l.ncch.romfs_size) * kMediaUnit /
                                            1048576) +
                             " MiB");
  else
    r.bad("RomFS header", "IVFC magic missing");

  // 4. Superblock hashes: they authenticate the region headers, i.e. the very
  //    entry table .code is read through. Without them "the payload is not
  //    code" could always be our offset rather than Nintendo's file.
  auto check_superblock = [&](const char* what, uint64_t off,
                              const std::array<uint8_t, 32>& want) {
    uint8_t h[0x200]{};
    if (!read_at(f, off, h, sizeof h)) {
      r.bad(what, "short read");
      return;
    }
    Sha256 s;
    s.update(h, sizeof h);
    auto d = s.digest();
    if (std::memcmp(d.data(), want.data(), 32) == 0)
      r.ok(what, "sha256 of first 0x200 bytes matches");
    else
      r.bad(what, "expected " + hex(want.data(), 32) + " got " + hex(d.data(), 32));
  };
  check_superblock("ExeFS superblock sha256",
                   l.ncch.offset + uint64_t(l.ncch.exefs_off) * kMediaUnit,
                   l.ncch.exefs_superblock_hash);
  check_superblock("RomFS superblock sha256",
                   l.ncch.offset + uint64_t(l.ncch.romfs_off) * kMediaUnit,
                   l.ncch.romfs_superblock_hash);

  std::printf("  --- info (not verified) ---\n");
  std::printf("  product code   %s\n", l.ncch.product_code.c_str());
  std::printf("  program id     %016llx\n", (unsigned long long)l.ncch.program_id);
  std::printf("  ExeFS @0x%08llx  RomFS @0x%08llx\n",
              (unsigned long long)(l.ncch.offset + uint64_t(l.ncch.exefs_off) * kMediaUnit),
              (unsigned long long)(l.ncch.offset + uint64_t(l.ncch.romfs_off) * kMediaUnit));
  std::printf("  RomFS merkle   NOT verified (per-level hashes not decoded, see docs)\n");

  std::fclose(f);
  std::printf("RESULT: %s\n", r.fails == 0 ? "PASS" : "FAIL");
  return r.fails == 0 ? 0 : 1;
}

int cmd_list(const char* path, bool json) {
  std::FILE* f = nullptr;
  Loaded l;
  Report r;
  if (!load(path, f, l, r)) { std::printf("RESULT: FAIL\n"); return 1; }
  auto names = romfs_name_scan(f, l.ncch, 0x20000);
  std::fclose(f);

  if (json) {
    std::printf("{\n  \"product_code\": \"%s\",\n", l.ncch.product_code.c_str());
    std::printf("  \"program_id\": \"%016llx\",\n", (unsigned long long)l.ncch.program_id);
    std::printf("  \"exefs\": [\n");
    for (size_t i = 0; i < l.exefs.size(); ++i)
      std::printf("    {\"name\": \"%s\", \"size\": %u}%s\n", l.exefs[i].name.c_str(),
                  l.exefs[i].size, i + 1 == l.exefs.size() ? "" : ",");
    std::printf("  ],\n  \"romfs_name_inventory\": %zu\n}\n", names.size());
    return 0;
  }

  std::printf("partitions:\n");
  for (int i = 0; i < 8; ++i)
    if (l.ncsd.parts[i].size)
      std::printf("  [%d] 0x%08x units  %.1f MiB\n", i, l.ncsd.parts[i].units,
                  double(l.ncsd.parts[i].size) * 512.0 / 1048576.0);
  std::printf("exefs (offset, size, name):\n");
  for (const auto& e : l.exefs)
    std::printf("  0x%08x  %8u  %s%s\n", e.offset, e.size, e.name.c_str(),
                e.name == ".code" ? "   <- recompiler input" : "");
  std::printf(
      "romfs: name inventory %zu entries (heuristic; FST layout not decoded yet)\n",
      names.size());
  return 0;
}

// Wrap a raw 3DS .code blob in an ELF32 ARM ET_EXEC so stock tooling (Ghidra,
// REA, readelf, objdump) will open it. The standard 3DS code base is 0x00100000
// (confirmed present in this title's exheader SCI at +0x010); the internal
// text/rodata/data split is NOT decoded yet, so this emits one RWX segment and
// says so. Analysis-only artifact: never linked, never executed.
bool write_elf32_arm(const fs::path& dst, const std::vector<uint8_t>& code,
                     uint32_t base, std::string& err) {
  struct __attribute__((packed)) Elf32Ehdr {
    uint8_t ident[16];
    uint16_t type, machine;
    uint32_t version, entry, phoff, shoff, flags;
    uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
  };
  struct __attribute__((packed)) Elf32Phdr {
    uint32_t type, offset, vaddr, paddr, filesz, memsz, flags, align;
  };
  Elf32Ehdr eh{};
  const uint8_t ident[16] = {0x7f, 'E', 'L', 'F', 1 /*ELFCLASS32*/,
                             1 /*ELFDATA2LSB*/, 1 /*EV_CURRENT*/, 0,
                             0, 0, 0, 0, 0, 0, 0, 0};
  std::memcpy(eh.ident, ident, 16);
  eh.type = 2;        // ET_EXEC
  eh.machine = 40;    // EM_ARM
  eh.version = 1;
  eh.entry = base;
  eh.phoff = sizeof(Elf32Ehdr);
  eh.flags = 0x05000000;  // EF_ARM_EABI_VER5
  eh.ehsize = sizeof(Elf32Ehdr);
  eh.phentsize = sizeof(Elf32Phdr);
  eh.phnum = 1;

  const uint32_t data_off = 0x1000;
  Elf32Phdr ph{};
  ph.type = 1;  // PT_LOAD
  ph.offset = data_off;
  ph.vaddr = ph.paddr = base;
  ph.filesz = ph.memsz = uint32_t(code.size());
  ph.flags = 5;  // PF_R | PF_X
  ph.align = 0x1000;

  std::FILE* o = std::fopen(dst.string().c_str(), "wb");
  if (!o) { err = "cannot open output"; return false; }
  bool ok = std::fwrite(&eh, 1, sizeof eh, o) == sizeof eh &&
            std::fwrite(&ph, 1, sizeof ph, o) == sizeof ph;
  std::vector<uint8_t> pad(data_off - sizeof eh - sizeof ph, 0);
  ok = ok && std::fwrite(pad.data(), 1, pad.size(), o) == pad.size();
  ok = ok && std::fwrite(code.data(), 1, code.size(), o) == code.size();
  std::fclose(o);
  if (!ok) err = "short write";
  return ok;
}

int cmd_payload(const char* path, bool scan) {
  std::FILE* f = nullptr;
  Loaded l;
  Report r;
  std::printf("romtool payload %s\n", path);
  if (!load(path, f, l, r)) { std::printf("RESULT: FAIL\n"); return 1; }

  const ExefsEntry* code_entry = nullptr;
  for (const auto& e : l.exefs)
    if (e.name == ".code") code_entry = &e;
  if (!code_entry) {
    std::printf("FAIL: no .code in ExeFS\nRESULT: FAIL\n");
    std::fclose(f);
    return 1;
  }
  std::vector<uint8_t> buf(code_entry->size);
  const uint64_t data = l.ncch.offset + uint64_t(l.ncch.exefs_off) * kMediaUnit + 0x200;
  if (!read_at(f, data + code_entry->offset, buf.data(), buf.size())) {
    std::printf("FAIL: short read of .code\nRESULT: FAIL\n");
    std::fclose(f);
    return 1;
  }

  const PayloadMetrics m = analyse_payload(buf);
  CodeSetInfo cs;
  const bool have_cs = parse_codeset(f, l.ncch, cs);

  std::printf("  .code          %zu B (%.2f MiB)  sha256 %s\n", buf.size(),
              double(buf.size()) / 1048576.0, sha256_hex(buf.data(), buf.size()).c_str());

  // Structural feasibility: an uncompressed .code is the flat sum of the
  // exheader's segments. If the ExeFS is too small to hold that, the payload is
  // either compressed or not the program image at all — a second, independent
  // reason to distrust it, and one no entropy statistic can supply.
  uint64_t required = 0;
  if (have_cs) {
    for (int i = 0; i < 3; ++i) required += cs.seg_size[i];
    std::printf("  exheader image text %u + rodata %u + data %u = %llu B (%.2f MiB)\n",
                cs.seg_size[0], cs.seg_size[1], cs.seg_size[2],
                (unsigned long long)required, double(required) / 1048576.0);
    std::printf("  stored/required %.1f %%  (bss %u B not stored)\n",
                required ? 100.0 * double(buf.size()) / double(required) : 0.0,
                cs.bss_size);
  } else {
    r.warn("exheader code set info", "unreadable, no size cross-check");
  }

  std::printf("  --- ARM sanity (gate: AL >= 60 %%, >= 1000 prologues/MiB) ---\n");
  const double prologues_per_mib =
      buf.empty() ? 0.0 : double(m.prologues) * 1048576.0 / double(buf.size());
  auto fact = [&](const char* what, const std::string& detail, bool ok) {
    if (ok)
      r.ok(what, detail);
    else
      r.bad(what, detail);
  };
  fact("words with cond == 0xE",
       [&] {
         char b[64];
         std::snprintf(b, sizeof b, "%.2f %% (uniform random 6.25 %%)",
                       m.al_fraction * 100.0);
         return std::string(b);
       }(),
       m.al_fraction >= 0.60);
  fact("STMDB sp!,{...,lr} prologues",
       [&] {
         char b[64];
         std::snprintf(b, sizeof b, "%zu (%.0f per MiB)", m.prologues,
                       prologues_per_mib);
         return std::string(b);
       }(),
       prologues_per_mib >= 1000.0);
  // The rest is reported, not gated: the verdict must be exactly the two
  // roadmap criteria, or a fixture cannot tell PASS and FAIL apart cleanly.
  std::printf("  info  BX lr epilogues          %zu\n", m.epilogues);
  // Thumb would dodge the cond test, so it gets its own number: real Thumb code
  // beats chance on push/pop halfwords, noise sits at or below it.
  std::printf("  info  Thumb B5xx/BDxx          %zu/%zu (chance %.0f)\n", m.thumb_push,
              m.thumb_pop, double(buf.size() / 2) / 256.0);
  std::printf("  info  printable runs >= 8 B    %zu (0 = no rodata strings)\n",
              m.printable_runs);
  std::printf("  info  byte entropy             %.2f bits/byte, %zu distinct "
              "(code ~6.0-6.5, compressed ~7.99)\n",
              m.entropy, m.defined_bytes);

  // Codec table: a documented 3DS payload codec leaves a signature. Their
  // absence is the cheapest falsification of "it is compressed".
  std::printf("  --- documented codec signatures ---\n");
  bool any_sig = false;
  auto sig = [&](const char* name, bool present, const char* how) {
    std::printf("  %-6s %-22s %s\n", present ? "HIT" : "none", name, how);
    any_sig = any_sig || present;
  };
  sig("BLZ", buf.size() > 8 && std::memcmp(&buf[4], "BLZ", 3) == 0, "magic at +4");
  sig("LZ10 / LZ11", !buf.empty() && (buf[0] == 0x10 || buf[0] == 0x11),
      "type byte at +0");
  sig("Yaz0", buf.size() > 4 && std::memcmp(buf.data(), "Yaz0", 4) == 0, "magic at +0");
  sig("LZ4 frame", buf.size() > 4 && u32le(buf.data()) == 0x184D2204u, "magic at +0");
  sig("zlib", buf.size() > 2 && buf[0] == 0x78 && buf[1] == 0x9c, "0x78 0x9c at +0");
  sig("gzip", buf.size() > 2 && buf[0] == 0x1f && buf[1] == 0x8b, "0x1f 0x8b at +0");
  if (!any_sig) std::printf("  => no documented 3DS codec header on this payload\n");

  if (scan) {
    const SweepResult s = sweep_media(f, fs::file_size(path));
    std::printf("  --- whole-media sweep, every 2 KiB window ---\n");
    std::printf("  %zu windows, best AL %.2f %% at 0x%08llx\n", s.windows,
                s.max_al * 100.0, (unsigned long long)s.max_off);
    std::printf("  %zu window(s) with AL >= 60 %%, %zu with AL >= 60 %% AND a "
                "prologue density of code\n",
                s.al_strong, s.code_like);
    if (s.al_strong > s.code_like && s.al_only_off)
      std::printf("  => AL-only windows are asset data, not code: first at "
                  "0x%08llx, 0 prologues\n",
                  (unsigned long long)s.al_only_off);
    if (s.code_like == 0 && s.windows > 0)
      std::printf("  => no ARM code function layout anywhere in this container\n");
    else if (s.code_like > 0)
      std::printf("  => code-like layout present at 0x%08llx - check what that is\n",
                  (unsigned long long)s.max_off);
  }

  std::fclose(f);
  const bool arm_code = m.al_fraction >= 0.60 && prologues_per_mib >= 1000.0;
  std::printf("VERDICT: .code %s\n",
              arm_code ? "looks like an ARM program image"
                       : "is NOT an ARM program image - do not recompile it");
  std::printf("RESULT: %s\n", arm_code ? "PASS" : "FAIL");
  return arm_code ? 0 : 1;
}

int cmd_elf(const char* path, const fs::path& out, uint32_t base) {
  std::FILE* f = nullptr;
  Loaded l;
  Report r;
  if (!load(path, f, l, r)) { std::printf("RESULT: FAIL\n"); return 1; }

  const ExefsEntry* code_entry = nullptr;
  for (const auto& e : l.exefs)
    if (e.name == ".code") code_entry = &e;
  if (!code_entry) {
    std::printf("FAIL: no .code in ExeFS\nRESULT: FAIL\n");
    std::fclose(f);
    return 1;
  }
  std::vector<uint8_t> buf(code_entry->size);
  const uint64_t data = l.ncch.offset + uint64_t(l.ncch.exefs_off) * kMediaUnit + 0x200;
  if (!read_at(f, data + code_entry->offset, buf.data(), buf.size())) {
    std::printf("FAIL: short read of .code\nRESULT: FAIL\n");
    std::fclose(f);
    return 1;
  }
  std::fclose(f);

  std::error_code ec;
  fs::create_directories(out, ec);
  fs::path dst = out / "code.elf";
  std::string err;
  if (!write_elf32_arm(dst, buf, base, err)) {
    std::printf("FAIL: %s\nRESULT: FAIL\n", err.c_str());
    return 1;
  }
  std::printf("wrote %s\n", dst.string().c_str());
  std::printf("  ELF32 LE ARM ET_EXEC, 1 x PT_LOAD RX\n");
  std::printf("  vaddr/entry 0x%08x, %zu bytes (%zu bytes of .code)\n", base,
              buf.size(), buf.size());
  std::printf("  sha256 %s\n", sha256_hex(buf.data(), buf.size()).c_str());
  std::printf("  NOT the real text/rodata/data split (undecoded exheader); analysis only\n");
  std::printf("RESULT: PASS\n");
  return 0;
}

int cmd_extract(const char* path, const fs::path& out) {
  std::FILE* f = nullptr;
  Loaded l;
  Report r;
  if (!load(path, f, l, r)) { std::printf("RESULT: FAIL\n"); return 1; }

  std::error_code ec;
  fs::create_directories(out, ec);
  fs::path exefs_dir = out / "exefs";
  fs::create_directories(exefs_dir, ec);

  std::map<std::string, std::pair<uint64_t, std::string>> manifest;
  const uint64_t data = l.ncch.offset + uint64_t(l.ncch.exefs_off) * kMediaUnit + 0x200;
  for (const auto& e : l.exefs) {
    std::vector<uint8_t> buf(e.size);
    if (!read_at(f, data + e.offset, buf.data(), buf.size())) continue;
    std::string fn = e.name == ".code" ? "code.bin" : e.name;
    fs::path dst = exefs_dir / fn;
    std::FILE* o = std::fopen(dst.string().c_str(), "wb");
    if (!o) continue;
    std::fwrite(buf.data(), 1, buf.size(), o);
    std::fclose(o);
    manifest[fn] = {buf.size(), sha256_hex(buf.data(), buf.size())};
  }
  auto names = romfs_name_scan(f, l.ncch, 0x20000);
  std::fclose(f);

  fs::path names_file = out / "romfs-names.txt";
  std::FILE* nf = std::fopen(names_file.string().c_str(), "wb");
  if (nf) {
    for (const auto& n : names) std::fprintf(nf, "%s\n", n.c_str());
    std::fclose(nf);
  }

  // Deterministic manifest: sorted keys, no timestamps.
  fs::path mf = out / "manifest.json";
  std::FILE* m = std::fopen(mf.string().c_str(), "wb");
  if (!m) return 1;
  std::fprintf(m, "{\n  \"source_sha256_is_omitted\": true,\n  \"product_code\": \"%s\",\n",
               l.ncch.product_code.c_str());
  std::fprintf(m, "  \"program_id\": \"%016llx\",\n", (unsigned long long)l.ncch.program_id);
  std::fprintf(m, "  \"exefs\": {\n");
  size_t i = 0;
  for (const auto& [name, info] : manifest)
    std::fprintf(m, "    \"%s\": {\"size\": %llu, \"sha256\": \"%s\"}%s\n", name.c_str(),
                 (unsigned long long)info.first, info.second.c_str(),
                 ++i == manifest.size() ? "" : ",");
  std::fprintf(m, "  },\n  \"romfs_name_inventory\": %zu\n}\n", names.size());
  std::fclose(m);

  std::printf("extracted %zu ExeFS files -> %s\n", manifest.size(), out.string().c_str());
  for (const auto& [name, info] : manifest)
    std::printf("  %-10s %8llu B  %s\n", name.c_str(),
                (unsigned long long)info.first, info.second.c_str());
  std::printf("RESULT: PASS\n");
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr,
                 "usage:\n"
                 "  romtool verif   <rom.cci>\n"
                 "  romtool list    <rom.cci> [--json]\n"
                 "  romtool extract <rom.cci> --out DIR\n"
                 "  romtool elf     <rom.cci> --out DIR [--base 0x00100000]\n"
                 "  romtool payload <rom.cci> [--scan]\n");
    return 2;
  }
  std::string cmd = argv[1];
  if (cmd == "verif") return cmd_verif(argv[2]);
  if (cmd == "payload") {
    bool scan = false;
    for (int i = 3; i < argc; ++i)
      if (std::string(argv[i]) == "--scan") scan = true;
    return cmd_payload(argv[2], scan);
  }
  if (cmd == "list") {
    bool json = argc > 3 && std::string(argv[3]) == "--json";
    return cmd_list(argv[2], json);
  }
  if (cmd == "elf") {
    fs::path out = "build/import";
    uint32_t base = 0x00100000;
    for (int i = 3; i + 1 < argc; ++i) {
      std::string a = argv[i];
      if (a == "--out") out = argv[i + 1];
      if (a == "--base") base = uint32_t(std::strtoul(argv[i + 1], nullptr, 0));
    }
    return cmd_elf(argv[2], out, base);
  }
  if (cmd == "extract") {
    fs::path out = "build/import";
    for (int i = 3; i + 1 < argc; ++i)
      if (std::string(argv[i]) == "--out") out = argv[i + 1];
    return cmd_extract(argv[2], out);
  }
  std::fprintf(stderr, "unknown command: %s\n", cmd.c_str());
  return 2;
}
