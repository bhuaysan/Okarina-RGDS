// GameApk's refusals and its promises on the host JVM (apksigner, zipalign and the byte-for-byte
// comparison with the PC builder are in run.sh). Usage: GameApkTest <inputs dir> <key.pem>
// (inputs: tests/builder-apk/pyref.py inputs). Prints "ok:" lines, then "PASS gameapk".
package dev.oot3dnative.builder;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.Path;

final class GameApkTest {
    static boolean failed;

    static void check(boolean cond, String what) {
        System.out.println((cond ? "ok:   " : "FAIL: ") + what);
        if (!cond) failed = true;
    }

    interface Body {
        void run() throws Exception;
    }

    static void refuses(String what, String words, Body body) {
        try {
            body.run();
            check(false, what + ": no refusal");
        } catch (Exception e) {
            check(e instanceof ApkException && String.valueOf(e.getMessage()).contains(words),
                  what + " (" + e.getClass().getSimpleName() + ": " + e.getMessage() + ")");
        }
    }

    /** A RomFS in memory whose bytes may change between the CRC pass and the write. */
    static final class Mem implements GameApk.Source {
        byte[] data;
        final long size;

        Mem(byte[] data, long size) {
            this.data = data;
            this.size = size;
        }

        @Override
        public long size() {
            return size;
        }

        @Override
        public InputStream open() {
            return new ByteArrayInputStream(data);
        }
    }

    public static void main(String[] args) throws Exception {
        final Path in = Path.of(args[0]);
        final Pem pem = new Pem(Path.of(args[1]));
        final V2Signer signer = new V2Signer(pem.key, pem.cert);
        final byte[] settings = Files.readAllBytes(in.resolve("settings.properties"));
        final byte[] elf = Files.readAllBytes(in.resolve("code.elf"));
        final byte[] romfs = new byte[3000];
        for (int i = 0; i < romfs.length; i++) romfs[i] = (byte) (i * 7);

        final String[][] bad = {
            {"v2", "template format 2 is not 3"},
            {"pkg", "package dev.oot3dnative.app is not dev.oot3dnative.game"},
            {"noicon", "names no launcher icon"},
            {"notjson", "not a JSON object"},
            {"game", "already holds assets/game/romfs.bin"},
            {"metainf", "already holds META-INF/CERT.RSA"},
            {"settings", "already holds assets/settings.properties"},
            {"bzip", "uses compression 12"},
            {"dup", "appears twice"},
            {"notzip", "not a zip"},
        };
        for (String[] b : bad) {
            final byte[] t = Files.readAllBytes(in.resolve("template-" + b[0] + ".apk"));
            refuses("template-" + b[0] + ".apk is refused", b[1],
                    () -> GameApk.plan(t, settings, elf, new Mem(romfs, romfs.length), 0, null, signer));
        }

        final byte[] template = Files.readAllBytes(in.resolve("template.apk"));
        final Mem m = new Mem(romfs.clone(), romfs.length);
        final GameApk g = GameApk.plan(template, settings, elf, m, GameApk.crc32(m), null, signer);
        final ByteArrayOutputStream out = new ByteArrayOutputStream();
        g.write(out);
        check(out.size() == g.size(), "size() is the written APK's length (" + out.size() + " bytes)");
        refuses("a second write is refused", "already written", () -> g.write(new ByteArrayOutputStream()));

        final Mem changed = new Mem(romfs.clone(), romfs.length);
        final GameApk g2 = GameApk.plan(template, settings, elf, changed, GameApk.crc32(changed), null, signer);
        changed.data[1234] ^= 1;
        final ByteArrayOutputStream partial = new ByteArrayOutputStream();
        refuses("a RomFS changed after its CRC was taken is refused", "changed since its CRC", () -> g2.write(partial));
        check(partial.size() < g2.size(), "and its APK is left short of the planned length (" + partial.size() + " < " + g2.size() + ")");

        final Mem shortR = new Mem(new byte[100], 200);
        refuses("a RomFS shorter than its size is refused by crc32", "ended 100 bytes early", () -> GameApk.crc32(shortR));
        final GameApk g3 = GameApk.plan(template, settings, elf, shortR, 0, null, signer);
        refuses("and by write", "ended 100 bytes early", () -> g3.write(new ByteArrayOutputStream()));

        refuses("a RomFS that would need Zip64 is refused at plan", "Zip64",
                () -> GameApk.plan(template, settings, elf, new Mem(romfs, 0xffffffffL), 0, null, signer));
        // Entries that fit in 32 bits, but not once the signing block is added: the APK is
        // 9 bytes past 4 GiB.
        final long fits = 0xffffffffL - (g.size() - romfs.length) + 10;
        refuses("an APK whose signed length would need Zip64 is refused at plan", "scheme v2 cannot hold",
                () -> GameApk.plan(template, settings, elf, new Mem(romfs, fits), 0, null, signer));

        // Damaged templates, made from template.apk (no comment: its end record is the last 22
        // bytes; its first central directory entry is its first local entry, at offset 0).
        final ByteBuffer z = ByteBuffer.wrap(template).order(ByteOrder.LITTLE_ENDIAN);
        final int eocd = template.length - 22, cd = z.getInt(eocd + 16);
        final byte[] encrypted = template.clone();
        encrypted[cd + 8] |= 1;
        refuses("a template entry with the encrypted flag is refused", "is encrypted",
                () -> GameApk.plan(encrypted, settings, elf, new Mem(romfs, romfs.length), 0, null, signer));
        final byte[] cut = template.clone();
        ByteBuffer.wrap(cut).order(ByteOrder.LITTLE_ENDIAN).putInt(cd + 20, 0x7fff0000);
        refuses("a template entry whose data runs past the central directory is refused", "is cut short",
                () -> GameApk.plan(cut, settings, elf, new Mem(romfs, romfs.length), 0, null, signer));
        final byte[] gap = new byte[template.length + 4];
        System.arraycopy(template, 0, gap, 0, eocd);
        System.arraycopy(template, eocd, gap, eocd + 4, 22);
        refuses("a template with bytes between its central directory and end record is refused",
                "does not end at its end record",
                () -> GameApk.plan(gap, settings, elf, new Mem(romfs, romfs.length), 0, null, signer));
        final byte[] noLocal = template.clone();
        ByteBuffer.wrap(noLocal).order(ByteOrder.LITTLE_ENDIAN).putInt(cd + 42, 1);
        refuses("a template entry whose local header offset holds no local header is refused", "no local header",
                () -> GameApk.plan(noLocal, settings, elf, new Mem(romfs, romfs.length), 0, null, signer));

        // GameTarget: the release builder plans only dev.oot3dnative.game, a debuggable one only
        // the development package, so neither reaches the other's app.
        final byte[] dev = Files.readAllBytes(in.resolve("template-dev.apk"));
        check(GameTarget.gamePackage(false).equals("dev.oot3dnative.game")
              && GameTarget.gamePackage(true).equals("dev.oot3dnative.s36game"),
              "GameTarget: release builds dev.oot3dnative.game, debuggable dev.oot3dnative.s36game");
        final Mem md = new Mem(romfs, romfs.length);
        final GameApk gd = GameApk.plan(dev, GameTarget.gamePackage(true), settings, elf, md, GameApk.crc32(md), null, signer);
        check(gd.size() > dev.length, "a debuggable builder plans the development template");
        refuses("the release builder refuses the development template", "package dev.oot3dnative.s36game is not dev.oot3dnative.game",
                () -> GameApk.plan(dev, GameTarget.gamePackage(false), settings, elf, new Mem(romfs, romfs.length), 0, null, signer));
        refuses("a debuggable builder refuses the release template", "package dev.oot3dnative.game is not dev.oot3dnative.s36game",
                () -> GameApk.plan(template, GameTarget.gamePackage(true), settings, elf, new Mem(romfs, romfs.length), 0, null, signer));

        if (failed) System.exit(1);
        System.out.println("PASS gameapk");
    }
}
