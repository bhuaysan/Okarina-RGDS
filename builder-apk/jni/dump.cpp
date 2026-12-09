// The builder's own reading of the player's dump (ROADMAP item 155 step 4, D58): the check, the
// RomFS's range, code.elf and the ExeFS icon, made on the device by romtool's core
// (romtool/src/romcore.h, compiled in with -DROMTOOL_NO_MAIN as the app's import does,
// app/jni/import.cpp). Java side: builder-apk/src/dev/oot3dnative/builder/Dump.java. The same
// source is built for the host JVM by tests/builder-apk/run.sh, which compares the APK the core
// builds through it with the PC builder's from the same dump.
// One prepare at a time (g_mu); a stop names the prepare it is for (`id`, increasing in the
// process), so a late stop cannot end a later prepare.
#include <jni.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>

#include "romcore.h"

namespace {

std::mutex g_mu;
std::atomic<uint64_t> g_done{0}, g_total{0};
std::atomic<int64_t> g_stop{0};

struct Ctx {
  int64_t id;
};

bool on_progress(void* ctx, uint64_t done, uint64_t total) {
  g_total.store(total);
  g_done.store(done);
  return static_cast<Ctx*>(ctx)->id > g_stop.load();
}

// A refusal's detail may quote hashes read from the ROM ("expected <hex> got <hex>"): no
// ROM-derived bytes leave this file (AGENTS.md section 1), so it is cut there, as import.cpp does.
std::string clean(std::string d) {
  if (const size_t at = d.find(" expected "); at != std::string::npos) d.resize(at);
  for (char& c : d)
    if (c == '\n') c = ' ';
  return d;
}

std::string utf(JNIEnv* env, jstring s) {
  const char* p = env->GetStringUTFChars(s, nullptr);
  std::string out = p ? p : "";
  if (p) env->ReleaseStringUTFChars(s, p);
  return out;
}

}  // namespace

// "<kind>\n<romfs offset>\n<romfs size>\n<detail>": romcore::check's verdict on the dump (kind
// is romcore::kind_name's, or "elf" when the dump passed but code.elf could not be made); on ok
// <work>/code.elf is romtool elf's file. Any earlier <work>/code.elf is removed first, so a
// refusal never leaves one behind for a later build to take. work must exist.
extern "C" JNIEXPORT jstring JNICALL Java_dev_oot3dnative_builder_Dump_prepare(
    JNIEnv* env, jclass, jstring rom, jstring work, jlong id) {
  const std::string r = utf(env, rom), w = utf(env, work);
  std::string result;
  {
    std::lock_guard<std::mutex> l(g_mu);
    g_done.store(0);
    g_total.store(0);
    Ctx ctx{int64_t(id)};
    std::error_code ec;
    std::filesystem::remove(std::filesystem::path(w) / "code.elf", ec);
    romcore::Check c;
    if (ctx.id <= g_stop.load()) {
      c.kind = romcore::Kind::stopped;
      c.detail = "stopped before it began";
    } else {
      c = romcore::check(r.c_str(), on_progress, &ctx);
    }
    std::string kind = romcore::kind_name(c.kind);
    if (c.kind == romcore::Kind::ok) {
      std::string err;
      if (!romcore::write_code_elf(r.c_str(), w.c_str(), &err)) {
        kind = "elf";
        c.detail = err;
        std::filesystem::remove(std::filesystem::path(w) / "code.elf", ec);
      }
    }
    result = kind + "\n" + std::to_string(c.romfs_offset) + "\n" + std::to_string(c.romfs_size) +
             "\n" + clean(c.detail);
  }
  return env->NewStringUTF(result.c_str());
}

// One ExeFS file of the dump (the "icon" SMDH), or null when it has none or it is larger than max.
extern "C" JNIEXPORT jbyteArray JNICALL Java_dev_oot3dnative_builder_Dump_exefsFile(
    JNIEnv* env, jclass, jstring rom, jstring name, jint max) {
  const std::string r = utf(env, rom), n = utf(env, name);
  std::string data, err;
  if (max <= 0 || !romcore::read_exefs_file(r.c_str(), n.c_str(), uint32_t(max), &data, &err))
    return nullptr;
  jbyteArray a = env->NewByteArray(jsize(data.size()));
  if (a)
    env->SetByteArrayRegion(a, 0, jsize(data.size()), reinterpret_cast<const jbyte*>(data.data()));
  return a;
}

// The running prepare's bytes hashed so far, and of how many (0 before its tree is read).
extern "C" JNIEXPORT jlong JNICALL Java_dev_oot3dnative_builder_Dump_done(JNIEnv*, jclass) {
  return jlong(g_done.load());
}
extern "C" JNIEXPORT jlong JNICALL Java_dev_oot3dnative_builder_Dump_total(JNIEnv*, jclass) {
  return jlong(g_total.load());
}

// Stops the prepare `id` (and any earlier one) at its next progress report.
extern "C" JNIEXPORT void JNICALL Java_dev_oot3dnative_builder_Dump_stop(JNIEnv*, jclass, jlong id) {
  int64_t was = g_stop.load();
  while (was < id && !g_stop.compare_exchange_weak(was, id)) {
  }
}
