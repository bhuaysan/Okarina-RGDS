// The player's dump read by the builder itself: romtool's core
// checks it (the same checks as the PC builder's rom.py and `romtool verif`), gives the RomFS's
// range and writes code.elf; its ExeFS icon becomes the launcher icon. The native half is
// builder-apk/jni/dump.cpp (liboot3dbuilder.so: arm64 in the builder APK, the host's in
// tests/builder-apk); nothing of romcore's logic is repeated here.
package dev.okarina.builder;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;

public final class Dump {
    static {
        System.loadLibrary("oot3dbuilder");
    }

    // An SMDH is 0x36C0 bytes (docs/reference/SMDH - 3dbrew.html); a larger "icon" is no SMDH
    // this builder reads, and the header field that sizes it is covered by no hash.
    static final int ICON_MAX = 0x10000;

    private Dump() {}

    static native String prepare(String rom, String work, long id);

    static native byte[] exefsFile(String rom, String name, int max);

    /** The running check's bytes hashed so far, and of how many (0 before its hash tree is read). */
    public static native long done();

    public static native long total();

    /** Stops the check numbered id (and any earlier one) at its next progress report. */
    public static native void stop(long id);

    /** dump.cpp's verdict: kind (romcore's kind_name, "elf", or "ok"), the RomFS range, the detail. */
    public static final class Result {
        public final String kind, detail;
        public final long romfsOffset, romfsSize;

        Result(String kind, long romfsOffset, long romfsSize, String detail) {
            this.kind = kind;
            this.romfsOffset = romfsOffset;
            this.romfsSize = romfsSize;
            this.detail = detail;
        }

        public boolean ok() {
            return kind.equals("ok") && romfsSize > 0;
        }

        /** "<kind>\n<offset>\n<size>\n<detail>"; anything else is a failure of kind "native". */
        public static Result parse(String s) {
            final String[] p = s == null ? new String[0] : s.split("\n", 4);
            if (p.length < 4) return new Result("native", 0, 0, "the dump's check gave no result");
            try {
                return new Result(p[0], Long.parseLong(p[1]), Long.parseLong(p[2]), p[3]);
            } catch (NumberFormatException e) {
                return new Result("native", 0, 0, "the dump's check gave no range: " + p[1] + " " + p[2]);
            }
        }
    }

    /** What a build needs from the dump: the verdict and, when it is ok, code.elf and the icon. */
    public static final class Prepared {
        public final Result result;
        public final byte[] elf, iconPng;

        Prepared(Result result, byte[] elf, byte[] iconPng) {
            this.result = result;
            this.elf = elf;
            this.iconPng = iconPng;
        }
    }

    /**
     * Checks rom and makes code.elf in work (a directory of the builder's own; made if missing)
     * and the icon. id numbers this check for stop(); larger than every earlier one.
     */
    public static Prepared prepare(String rom, File work, long id) throws IOException {
        if (!work.isDirectory() && !work.mkdirs()) throw new IOException("cannot make " + work);
        final Result r = Result.parse(prepare(rom, work.getPath(), id));
        if (!r.ok()) return new Prepared(r, null, null);
        final File elf = new File(work, "code.elf");
        final byte[] code;
        try {
            code = Files.readAllBytes(elf.toPath());
        } finally {
            Files.deleteIfExists(elf.toPath());
        }
        // A dump without an icon keeps the template's placeholder, as the PC builder does.
        return new Prepared(r, code, Icon.png(exefsFile(rom, "icon", ICON_MAX)));
    }

    /** The game APK from a prepared dump: its RomFS range read in place from rom. */
    public static GameApk plan(byte[] template, String game, byte[] settings, String rom, Prepared p, V2Signer signer)
            throws IOException {
        if (!p.result.ok()) throw new ApkException("the dump was refused: " + p.result.kind);
        final GameApk.Source romfs = new GameApk.FileRange(rom, p.result.romfsOffset, p.result.romfsSize);
        return GameApk.plan(template, game, settings, p.elf, romfs, GameApk.crc32(romfs), p.iconPng, signer);
    }
}
