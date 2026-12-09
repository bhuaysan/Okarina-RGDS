// The builder's reading of a dump at its edges (ROADMAP item 155 step 4): the native half
// (builder-apk/jni/dump.cpp, romcore) on synthetic dumps that are cut short or carry header
// fields out of range must refuse them - never read past what it may, never crash the VM - and a
// refusal leaves no code.elf behind even when an earlier one lies in the work directory. The icon
// (Icon.png) takes exactly the SMDH sizes and magic the PC builder's icon.py takes.
// Usage: DumpEdgeTest <aqee.cci> <encrypted.cci> <scratch dir>
//   (java -Djava.library.path=<dir of liboot3dbuilder.so>). Prints ok:/FAIL:, then "PASS dump-edge".
package dev.oot3dnative.builder;

import java.io.File;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;

final class DumpEdgeTest {
    static boolean failed;
    static long id = 1;

    static void check(boolean ok, String what) {
        System.out.println((ok ? "ok:   " : "FAIL: ") + what);
        failed |= !ok;
    }

    static byte[] smdh(int size, String magic) {
        final byte[] b = new byte[size];
        for (int i = 0; i < 4 && i < size; i++) b[i] = (byte) magic.charAt(i);
        return b;
    }

    static int u32(byte[] d, int at) {
        return ByteBuffer.wrap(d).order(ByteOrder.LITTLE_ENDIAN).getInt(at);
    }

    static void put32(byte[] d, int at, int v) {
        ByteBuffer.wrap(d).order(ByteOrder.LITTLE_ENDIAN).putInt(at, v);
    }

    /** Where the ExeFS header's "icon" entry lies in dump d (NCSD 0x120, NCCH +0x1A0: 3dbrew). */
    static int iconEntry(byte[] d) {
        final int ncch = u32(d, 0x120) * 0x200;
        final int exefs = ncch + u32(d, ncch + 0x1A0) * 0x200;
        for (int i = 0; i < 10; i++)
            if (d[exefs + 16 * i] == 'i' && d[exefs + 16 * i + 1] == 'c' && d[exefs + 16 * i + 4] == 0) return exefs + 16 * i;
        throw new IllegalStateException("the fixture has no icon entry");
    }

    static Path write(Path dir, String name, byte[] d) throws Exception {
        final Path p = dir.resolve(name);
        Files.write(p, d);
        return p;
    }

    public static void main(String[] args) throws Exception {
        // Icon.png: the sizes and magic icon.py's decode_large takes, and nothing else.
        check(Icon.png(null) == null, "no icon file: the placeholder");
        check(Icon.png(smdh(0x36C0, "SMDH")) != null, "an SMDH of exactly 0x36c0 bytes: an icon");
        check(Icon.png(smdh(0x36BF, "SMDH")) == null, "an SMDH one byte short of the large icon: the placeholder, no exception");
        check(Icon.png(smdh(3, "SMD")) == null, "a 3-byte icon file: the placeholder, no exception");
        for (String bad : new String[] {"XMDH", "SXDH", "SMXH", "SMDX"})
            check(Icon.png(smdh(0x36C0, bad)) == null, "magic " + bad + ": the placeholder");

        // Result.parse: ok needs the kind and a RomFS range.
        check(Dump.Result.parse("ok\n4096\n0\n").ok() == false, "ok with an empty RomFS range is no ok");
        check(Dump.Result.parse("ok\n4096\n16\n").ok(), "ok with a range is ok");
        check(Dump.Result.parse("ok\n4096\n16").kind.equals("native"), "a result without its detail line is a native failure");
        check(Dump.Result.parse(null).kind.equals("native") && Dump.Result.parse("ok\nx\n1\n").kind.equals("native"),
              "no result or no number: a native failure");

        final Path good = Path.of(args[0]), enc = Path.of(args[1]), dir = Path.of(args[2]);
        Files.createDirectories(dir);
        final File work = dir.resolve("work").toFile();
        final byte[] d = Files.readAllBytes(good);

        // exefsFile: the icon by name, bounded by max; any other name or a smaller max gives null.
        final byte[] icon = Dump.exefsFile(good.toString(), "icon", Dump.ICON_MAX);
        check(icon != null && icon.length == u32(d, iconEntry(d) + 12), "exefsFile reads the icon whole");
        check(Dump.exefsFile(good.toString(), "icon", icon == null ? 0 : icon.length - 1) == null,
              "an icon one byte larger than max: null, nothing read");
        check(Dump.exefsFile(good.toString(), "icon", 0) == null && Dump.exefsFile(good.toString(), "icon", -1) == null,
              "max 0 or negative: null");
        check(Dump.exefsFile(good.toString(), "nope", Dump.ICON_MAX) == null, "a name the ExeFS lacks: null");
        check(Dump.exefsFile(dir.resolve("missing.cci").toString(), "icon", Dump.ICON_MAX) == null, "no such file: null");

        // Header fields no hash covers out of range: exefsFile refuses, prepare refuses, no crash.
        final int at = iconEntry(d);
        final int[][] crafted = {
            {0x7FFFFFF0, 0x36C0},           // offset far past the end
            {u32(d, at + 8), 0xFFFFFFF0},   // size of 4 GiB
            {0xFFFFFF00, 0x200},            // offset + size wraps 32 bits
            {d.length - (at + 0x200), 0x36C0},  // starts inside the file, ends past it
        };
        for (int[] c : crafted) {
            final byte[] x = d.clone();
            put32(x, at + 8, c[0]);
            put32(x, at + 12, c[1]);
            final Path p = write(dir, "crafted.cci", x);
            final byte[] got = Dump.exefsFile(p.toString(), "icon", Dump.ICON_MAX);
            check(got == null, String.format("icon entry offset 0x%x size 0x%x: exefsFile null", c[0], c[1]));
            final Dump.Prepared r = Dump.prepare(p.toString(), work, id++);
            check(!r.result.ok() && r.elf == null && !new File(work, "code.elf").exists(),
                  String.format("icon entry offset 0x%x size 0x%x: refused (%s), no code.elf", c[0], c[1], r.result.kind));
        }
        // The ExeFS or RomFS region itself out of the file.
        final int ncch = u32(d, 0x120) * 0x200;
        for (int field : new int[] {0x1A0, 0x1A4, 0x1B0, 0x1B4}) {
            final byte[] x = d.clone();
            put32(x, ncch + field, 0x7FFFFFFF);
            final Path p = write(dir, "crafted.cci", x);
            check(Dump.exefsFile(p.toString(), "icon", Dump.ICON_MAX) == null,
                  String.format("NCCH +0x%x out of the file: exefsFile null", field));
            final Dump.Prepared r = Dump.prepare(p.toString(), work, id++);
            check(!r.result.ok() && !new File(work, "code.elf").exists(),
                  String.format("NCCH +0x%x out of the file: refused (%s), no code.elf", field, r.result.kind));
        }

        // Cut short anywhere: refused by kind, no code.elf, no read past the end.
        for (int len : new int[] {0, 0x100, ncch + 0x100, at + 8, u32(d, ncch + 0x1A0) * 0x200 + ncch + 0x200 + 0x3100,
                                  u32(d, ncch + 0x1B0) * 0x200 + ncch + 0x40, d.length - 1}) {
            final Path p = write(dir, "cut.cci", Arrays.copyOf(d, len));
            final Dump.Prepared r = Dump.prepare(p.toString(), work, id++);
            check(!r.result.ok() && r.elf == null && !new File(work, "code.elf").exists(),
                  String.format("cut at 0x%x of 0x%x: refused (%s), no code.elf", len, d.length, r.result.kind));
            Dump.exefsFile(p.toString(), "icon", Dump.ICON_MAX);  // must not crash; null or the icon's bytes
        }

        // An earlier code.elf in the work directory does not outlive a refusal.
        work.mkdirs();
        Files.write(new File(work, "code.elf").toPath(), new byte[] {0x7f, 'E', 'L', 'F'});
        final Dump.Prepared r = Dump.prepare(enc.toString(), work, id++);
        check(r.result.kind.equals("encrypted") && !new File(work, "code.elf").exists(),
              "a refused dump removes an earlier code.elf (" + r.result.kind + ")");
        // And the good dump still prepares after all of the above.
        final Dump.Prepared ok = Dump.prepare(good.toString(), work, id++);
        check(ok.result.ok() && ok.elf != null && ok.iconPng != null && !new File(work, "code.elf").exists(),
              "the good dump still prepares: code.elf taken out of the work directory, the icon read");

        if (failed) System.exit(1);
        System.out.println("PASS dump-edge");
    }
}
