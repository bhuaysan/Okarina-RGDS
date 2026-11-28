#!/usr/bin/env python3
"""Synthetic tones for the DSP mixer's programs (round 098) and an independent model of the mix.

  dsp_mix.py header <out.h>          write the tones as a C header (tests/guest/dsp_mix_tones.h)
  dsp_mix.py check <program> <wav>   model what <program> (t_dsp_mix_pcm, t_dsp_mix_adpcm,
                                     t_dsp_mix_aux) makes
                                     and compare it with the guest's --audio-out file

Every sample here is made by this script: a PCM16 sine, a PCM8 square and a tone encoded as DSP
ADPCM by our own small encoder. The decoding rule is the one saved in
docs/reference/DSP (File Format) - Retro Modding Wiki.html ("ADPCM Data" and its example
function): 8-byte frames, a header byte (bottom 4 bits the scale exponent, top 4 bits the
coefficient pair), 14 four-bit samples high nibble first,
sample = clamp((nibble * scale << 11) + 1024 + c1 * hist1 + c2 * hist2) >> 11).
The encoder only searches, frame by frame, for the header and nibbles whose decoding is closest
to the tone; it decodes with the same rule, so what it writes is exactly what a decoder makes.
The mixing rules (rate, interpolation, gains, master volume, saturation) are the ones
runtime/hle/ipc_dsp.cpp states with its ledger rows A264, A271-A278; this is a second,
separate implementation of them, so a change to either shows up here.
"""
import math
import struct
import sys

FRAME = 160                      # samples per audio frame (DSP Memory Region - 3dbrew.html)
RATE = 32728                     # Hardware - 3dbrew.html


def clamp16(v):
    return -32768 if v < -32768 else 32767 if v > 32767 else v


# ---- The tones ---------------------------------------------------------------------------

def sine16():                    # PCM16: one period of 64 samples, amplitude 30000
    return [int(round(30000 * math.sin(2 * math.pi * n / 64))) for n in range(64)]


def square8():                   # PCM8: 50 samples of +100, 50 of -100
    return [100] * 50 + [-100] * 50


# Our own eight coefficient pairs (s5.11), made up for these tests.
COEFS = [(0, 0), (2048, 0), (4096, -2048), (3584, -1536), (3072, -1024), (3900, -1950),
         (1024, 512), (-1024, 0)]


def tone():                      # the tone to encode: two sines, 1000 + 210 samples
    return [int(round(11000 * math.sin(2 * math.pi * n / 37.5) +
                      5000 * math.sin(2 * math.pi * n / 91.0 + 0.3))) for n in range(1000 + 210)]


def adpcm_decode_frame(frame, n, h1, h2, coefs):
    """Decode n samples (n <= 14) of one 8-byte frame; returns (samples, h1, h2)."""
    header = frame[0]
    scale = 1 << (header & 0xF)
    c1, c2 = coefs[header >> 4]
    out = []
    for k in range(n):
        b = frame[1 + k // 2]
        nib = (b >> 4) if k % 2 == 0 else (b & 0xF)
        if nib >= 8:
            nib -= 16
        s = clamp16((nib * scale * 2048 + 1024 + c1 * h1 + c2 * h2) >> 11)
        h2, h1 = h1, s
        out.append(s)
    return out, h1, h2


def adpcm_encode(pcm, h1=0, h2=0):
    """Our encoder: per frame of 14 samples, every pair and scale, the closest decoding."""
    data = bytearray()
    for f in range(0, len(pcm), 14):
        want = pcm[f:f + 14]
        best = None
        for idx, (c1, c2) in enumerate(COEFS):
            for sh in range(13):
                a, b = h1, h2
                nibs, err = [], 0
                for w in want:
                    pred = c1 * a + c2 * b
                    # the nibble whose decoding is closest, searched over all 16
                    cand = min(range(-8, 8), key=lambda q: abs(
                        clamp16((q * (1 << sh) * 2048 + 1024 + pred) >> 11) - w))
                    s = clamp16((cand * (1 << sh) * 2048 + 1024 + pred) >> 11)
                    err += (s - w) ** 2
                    nibs.append(cand & 0xF)
                    b, a = a, s
                if best is None or err < best[0]:
                    best = (err, idx, sh, nibs, a, b)
        _, idx, sh, nibs, h1, h2 = best
        nibs += [0] * (14 - len(nibs))
        data.append(idx << 4 | sh)
        for k in range(0, 14, 2):
            data.append(nibs[k] << 4 | nibs[k + 1])
    return bytes(data), h1, h2


def adpcm_parts():
    """The ADPCM tone as two buffers: 1000 samples, then 210 looping ones with their context."""
    t = tone()
    first, h1, h2 = adpcm_encode(t[:1000])
    # The second buffer starts where the first's decoding ended: its context is that history.
    # 1000 = 71 * 14 + 6, so the first's last frame is partly used.
    second, _, _ = adpcm_encode(t[1000:], h1, h2)
    return first, second, (h1, h2)


# ---- The header --------------------------------------------------------------------------

def c_array(name, ctype, values, per_line=12):
    lines = []
    for i in range(0, len(values), per_line):
        lines.append("    " + ", ".join(str(v) for v in values[i:i + per_line]) + ",")
    return "static const %s %s[%d] = {\n%s\n};\n" % (ctype, name, len(values), "\n".join(lines))


def header_text():
    first, second, (h1, h2) = adpcm_parts()
    out = ["// Generated by tests/guest/dsp_mix.py header - do not edit. Synthetic tones (round 098):",
           "// a PCM16 sine, a PCM8 square and a tone encoded as DSP ADPCM by our own encoder.",
           "#ifndef TESTS_GUEST_DSP_MIX_TONES_H", "#define TESTS_GUEST_DSP_MIX_TONES_H", ""]
    out.append(c_array("kSine16", "int16_t", sine16()))
    out.append(c_array("kSquare8", "int8_t", square8()))
    out.append(c_array("kCoefs", "int16_t", [c for p in COEFS for c in p], 16))
    out.append(c_array("kAdpcm1", "uint8_t", list(first), 16))
    out.append(c_array("kAdpcm2", "uint8_t", list(second), 16))
    out.append("#define ADPCM1_SAMPLES 1000u\n#define ADPCM2_SAMPLES 210u")
    out.append("#define ADPCM2_HIST1 %d\n#define ADPCM2_HIST2 %d" % (h1, h2))
    out.append("#define ADPCM1_HEADER 0x%02xu\n#define ADPCM2_HEADER 0x%02xu" % (first[0], second[0]))
    out.append("\n#endif  // TESTS_GUEST_DSP_MIX_TONES_H")
    return "\n".join(out) + "\n"


# ---- The model of the mix ----------------------------------------------------------------

def f32(x):                      # a value as the guest's float holds it
    return struct.unpack("<f", struct.pack("<f", x))[0]


class Buffer:
    def __init__(self, codec, data, samples, looping, given=None, bid=0):
        self.codec, self.data, self.samples, self.looping = codec, data, samples, looping
        self.given, self.id = given, bid   # given: (hist1, hist2) or None


class Voice:
    def __init__(self, buf, rate, gains, coefs=None, queue=()):
        self.buf, self.rate, self.gains, self.coefs = buf, f32(rate), [f32(g) for g in gains], coefs
        self.queue = list(queue)
        self.pos = 0
        self.alive = True
        self.cur = self.prev = self.h1 = self.h2 = 0
        self.begin()

    def begin(self):
        self.decoded = -1
        if self.buf.codec == 2 and self.buf.given is not None:
            self.h1, self.h2 = self.buf.given

    def sample(self, n):
        b = self.buf
        if b.codec == 0:
            v = b.data[n]
            return (v - 256 if v >= 128 else v) * 256
        if b.codec == 1:
            return struct.unpack_from("<h", b.data, 2 * n)[0]
        frame = b.data[(n // 14) * 8:(n // 14) * 8 + 8]
        k = n % 14
        header = frame[0]
        c1, c2 = self.coefs[header >> 4]
        nib = (frame[1 + k // 2] >> 4) if k % 2 == 0 else (frame[1 + k // 2] & 0xF)
        if nib >= 8:
            nib -= 16
        s = clamp16((nib * (1 << (header & 0xF)) * 2048 + 1024 + c1 * self.h1 + c2 * self.h2) >> 11)
        self.h2, self.h1 = self.h1, s
        return s

    def decode_to(self, n):
        while self.decoded < n:
            self.prev, self.cur = self.cur, self.sample(self.decoded + 1)
            self.decoded += 1

    def next(self):
        while (self.pos >> 16) >= self.buf.samples:
            self.decode_to(self.buf.samples - 1)
            self.pos -= self.buf.samples << 16
            if self.buf.looping:
                self.begin()
                continue
            if not self.queue:
                self.alive, self.pos = False, 0
                return False
            self.buf = self.queue.pop(0)
            self.begin()
        return True

    def frame(self, mix):
        if not self.alive:
            return
        d = int(self.rate * FRAME * 65536.0)
        left = self.gains[0] + self.gains[2]
        right = self.gains[1] + self.gains[3]
        moved = 0
        for k in range(FRAME + 1):
            to = d * k // FRAME
            self.pos += to - moved
            moved = to
            if not self.next() or k == FRAME:
                return
            self.decode_to(self.pos >> 16)
            f = self.pos & 0xFFFF
            s = self.prev + (((self.cur - self.prev) * f) >> 16)
            mix[2 * k] += s * left
            mix[2 * k + 1] += s * right


def out_frame(mix, master):
    out = []
    for v in mix:
        v *= f32(master)
        out.append(32767 if v >= 32767.0 else -32768 if v <= -32768.0 else int(v))
    return out


def model_pcm():
    """t_dsp_mix_pcm: 8 audio frames; the master volume 1.0, from frame 6 on 4.0."""
    sine = struct.pack("<64h", *sine16())
    square = bytes(v & 0xFF for v in square8())
    voices = [Voice(Buffer(1, sine, 64, True), 1.0, [0.5, 0.25, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0]),
              Voice(Buffer(0, square, 100, True), 0.75, [0.25, 0, 0, 0.5, 1, 1, 0, 0, 0, 0, 0, 0])]
    frames = []
    for fr in range(1, 9):
        mix = [0.0] * (2 * FRAME)
        for v in voices:
            v.frame(mix)
        frames.append(out_frame(mix, 4.0 if fr >= 6 else 1.0))
    return frames


def model_adpcm():
    """t_dsp_mix_adpcm: 10 audio frames of the ADPCM tone, rate 1.25, then its loop buffer."""
    first, second, given = adpcm_parts()
    b2 = Buffer(2, second, 210, True, given, 2)
    v = Voice(Buffer(2, first, 1000, False, (0, 0), 1), 1.25, [0.75, 0.5, 0, 0], COEFS, [b2])
    frames = []
    for _ in range(10):
        mix = [0.0] * (2 * FRAME)
        v.frame(mix)
        frames.append(out_frame(mix, 1.0))
    return frames


def trunc32(v):
    """A double made an s32 as ipc_dsp.cpp's dsp_aux_frame does: saturated, else toward zero."""
    return 2147483647 if v >= 2147483647.0 else -2147483648 if v <= -2147483648.0 else int(v)


def model_aux():
    """t_dsp_mix_aux (round 121): the sine at rate 1.0 with mix 0, 1 and 2 gains; both aux buses
    enabled, volumes 0.5 and 1.0. Structure 8 of each area is modelled: each frame the samples
    in the current area come back by the bus's volume (left channels 0 + 2, right 1 + 3) and
    the frame's bus goes into the other area, planar; the program writes its effect output into
    it after frame 1, and disables bus 0 before frame 4."""
    sine = struct.pack("<64h", *sine16())
    v = Voice(Buffer(1, sine, 64, True), 1.0, [1, 0, 0, 0])   # its samples: mix[2k] = s
    g0 = [f32(g) for g in (0.5, 0.25, 0, 0)]
    send = [[f32(g) for g in (1.0, 0.5, 0, 0.25)], [f32(g) for g in (0.25, 0, 0, 0)]]
    vol = [0.5, 1.0]
    on = [True, True]
    area = {1: [[[0] * FRAME for _ in range(4)] for _ in range(2)],
            0: [[[0] * FRAME for _ in range(4)] for _ in range(2)]}
    cur = 1                       # the first frame's count is 5: area 1
    frames = []
    for fr in range(1, 5):
        if fr == 4:
            on[0] = False
        dry = [0.0] * (2 * FRAME)
        v.frame(dry)
        s = [int(dry[2 * k]) for k in range(FRAME)]
        mix = [0.0] * (2 * FRAME)
        for k in range(FRAME):
            mix[2 * k] += s[k] * (g0[0] + g0[2])
            mix[2 * k + 1] += s[k] * (g0[1] + g0[3])
        nxt = 1 - cur
        for b in range(2):
            if not on[b]:
                continue
            for c in range(4):
                for j in range(FRAME):
                    mix[2 * j + (c & 1)] += area[cur][b][c][j] * vol[b]
                    area[nxt][b][c][j] = trunc32(float(s[j]) * send[b][c])
        frames.append(out_frame(mix, 1.0))
        if fr == 1:               # the program's effect output, into the area frame 2 reads
            ret = [[1000, -4000, 2000, 0], [0, 600, 0, None]]
            for b in range(2):
                for c in range(4):
                    for j in range(FRAME):
                        area[nxt][b][c][j] = -j if ret[b][c] is None else ret[b][c]
        cur = nxt
    return frames


def model_aux_master():
    """t_dsp_mix_aux_master (falsify round 121): no input plays; bus 0 at volume 0.75, master
    0.5. Frame 1 returns nothing (structure 8 starts zero); frame 2 returns the program's effect
    output, channels 20000, -30000, 20000, 0, folded left = 0 + 2, right = 1 + 3, by the bus's
    volume, and only then by the master volume."""
    silent = [0.0] * (2 * FRAME)
    ret = [0.0] * (2 * FRAME)
    for j in range(FRAME):
        ret[2 * j] = (20000 + 20000) * 0.75
        ret[2 * j + 1] = (-30000 + 0) * 0.75
    return [out_frame(silent, 0.5), out_frame(ret, 0.5)]


def check(program, wav):
    frames = {"t_dsp_mix_pcm": model_pcm, "t_dsp_mix_adpcm": model_adpcm,
              "t_dsp_mix_aux": model_aux, "t_dsp_mix_aux_master": model_aux_master}[program]()
    d = open(wav, "rb").read()
    want_head = (b"RIFF" + struct.pack("<I", 36 + len(frames) * 640) + b"WAVEfmt " +
                 struct.pack("<IHHIIHH", 16, 1, 2, RATE, RATE * 4, 4, 16) + b"data" +
                 struct.pack("<I", len(frames) * 640))
    if d[:44] != want_head:
        print("FAIL: %s: WAV header %s, want %s" % (program, d[:44].hex(), want_head.hex()))
        return 1
    got = struct.unpack("<%dh" % ((len(d) - 44) // 2), d[44:])
    want = [s for f in frames for s in f]
    if len(got) != len(want):
        print("FAIL: %s: %d samples, want %d" % (program, len(got), len(want)))
        return 1
    for j, (g, w) in enumerate(zip(got, want)):
        if g != w:
            print("FAIL: %s: audio frame %d sample %d %s: %d, want %d" %
                  (program, j // 320 + 1, (j % 320) // 2, "LR"[j % 2], g, w))
            return 1
    clipped = sum(1 for s in want if s in (32767, -32768))
    print("PASS: %s: %d audio frames as modelled (%d samples saturated)" %
          (program, len(frames), clipped))
    return 0


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "header":
        text = header_text()
        if sys.argv[2] == "-":
            sys.stdout.write(text)
        else:
            open(sys.argv[2], "w").write(text)
        return 0
    if len(sys.argv) == 4 and sys.argv[1] == "check":
        return check(sys.argv[2], sys.argv[3])
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main())
