// The game APK: the template's entries as they are, plus the game's three assets, signed with
// APK Signature Scheme v2 (V2Signer) - the zip builder/oot3d_builder/apk.py's assemble() writes,
// byte for byte (tests/builder-apk compares the two), written once, in order, to an OutputStream.
//
// The format is PKWARE's APPNOTE (local file header 0x04034b50, central directory header
// 0x02014b50, end of central directory 0x06054b50). The template's entries are copied raw from
// their local headers (compressed bytes, CRC and sizes from its central directory), so nothing of
// the shell is recompressed and a signed template's signing block is never copied; its launcher
// icon may be replaced (STORED). Then assets/settings.properties and assets/game/code.elf
// (deflated, level 9, as apk.py) and assets/game/romfs.bin (STORED: the game maps it in place from
// the installed APK, docs/builder.md). Alignment, as zipalign -p 4 checks it: a STORED entry's data
// starts on a 4-byte boundary, a STORED .so on 4096; the padding is an extra block of the private
// id 0xD935 in the local header; the central directory carries no extra. New entries carry one
// fixed time (DOS 2008-01-01 00:00), so the same inputs give the same bytes.
//
// Zip64 is never written: scheme v2 needs the central directory right before the end record
// (docs/reference/APK Signature Scheme v2 - source.android.com.html, "Verification" step 1).
//
// Streaming (no seek, no intermediate file): every local header holds its entry's CRC and sizes,
// so they are known before writing. plan() reads the template (1.9 MB) and deflates settings and
// code.elf (4.8 MB) in memory, takes the RomFS's size from its Source and its CRC-32 from the
// caller (crc32(), a first pass over it, or a pass the caller makes anyway, e.g. the dump's check);
// from these the offsets, the central directory and the end record follow before the first byte.
// write() streams the RomFS a second time, checks its CRC and length against the plan and refuses
// the APK if they changed. size() is the signed APK's exact length (a session's openWrite wants it).
package dev.oot3dnative.builder;

import java.io.ByteArrayOutputStream;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.zip.CRC32;
import java.util.zip.DataFormatException;
import java.util.zip.Deflater;
import java.util.zip.Inflater;

public final class GameApk {
    // Format 3 (ROADMAP item 144 slice 5): the template may be the release shell, signed.
    public static final int TEMPLATE_FORMAT = 3;
    public static final String TEMPLATE_PACKAGE = "dev.oot3dnative.game";
    public static final String TEMPLATE_JSON = "assets/template.json";
    public static final String SETTINGS_NAME = "assets/settings.properties";
    public static final String ELF_NAME = "assets/game/code.elf";
    public static final String ROMFS_NAME = "assets/game/romfs.bin";
    static final String[] RESERVED_PREFIXES = {"assets/game/", "META-INF/"};

    static final int LOCAL_SIG = 0x04034b50, CENTRAL_SIG = 0x02014b50, EOCD_SIG = 0x06054b50;
    static final int LOCAL_FIXED = 30, CENTRAL_FIXED = 46, EOCD_SIZE = 22;
    static final int PAD_EXTRA_ID = 0xD935;
    static final int STORED = 0, DEFLATED = 8;
    static final long LIMIT32 = 0xffffffffL;
    static final int LIMIT16 = 0xffff;
    static final int COPY = 1 << 20;
    static final int DOS_TIME = 0, DOS_DATE = (28 << 9) | (1 << 5) | 1;

    /** The RomFS: size() bytes, read from the start of the stream open() returns. */
    public interface Source {
        long size();

        /** A stream at the RomFS's first byte; the core reads exactly size() bytes of it. */
        InputStream open() throws IOException;
    }

    /** A range of a file: the dump's RomFS (its offset and size), or a romfs.bin whole. */
    public static final class FileRange implements Source {
        private final String path;
        private final long offset, size;

        public FileRange(String path, long offset, long size) {
            this.path = path;
            this.offset = offset;
            this.size = size;
        }

        @Override
        public long size() {
            return size;
        }

        @Override
        public InputStream open() throws IOException {
            final FileInputStream in = new FileInputStream(path);
            try {
                in.getChannel().position(offset);
            } catch (IOException e) {
                in.close();
                throw e;
            }
            return in;
        }
    }

    private static final class Entry {
        byte[] name;
        int version, flags, method, time, date;
        long crc, csize, usize, offset;
        byte[] header;   // the local header with its pad block
        byte[] data;     // the entry's bytes as stored (null: the RomFS)
        int dataOff;
    }

    private final List<Entry> entries = new ArrayList<>();
    private final Source romfs;
    private final V2Signer signer;
    private byte[] central, eocd;
    private long entriesEnd;
    private boolean written;

    private GameApk(Source romfs, V2Signer signer) {
        this.romfs = romfs;
        this.signer = signer;
    }

    /** The CRC-32 of the source's size() bytes (zip's CRC, APPNOTE 4.4.7). */
    public static long crc32(Source src) throws IOException {
        final CRC32 crc = new CRC32();
        final byte[] buf = new byte[COPY];
        try (InputStream in = src.open()) {
            for (long left = src.size(); left > 0; ) {
                final int got = in.read(buf, 0, (int) Math.min(buf.length, left));
                if (got < 0) throw new ApkException("the RomFS ended " + left + " bytes early");
                crc.update(buf, 0, got);
                left -= got;
            }
        }
        return crc.getValue();
    }

    /**
     * Plans the APK: template (the shell's zip, checked as apk.py's check_template does),
     * settings (settings.properties' bytes), codeElf, the RomFS and its CRC-32, iconPng (the
     * launcher icon replacing the template's, or null), signed by signer.
     */
    public static GameApk plan(byte[] template, byte[] settings, byte[] codeElf, Source romfs,
                               long romfsCrc, byte[] iconPng, V2Signer signer) throws IOException {
        return plan(template, TEMPLATE_PACKAGE, settings, codeElf, romfs, romfsCrc, iconPng, signer);
    }

    /**
     * As above, for a template whose package must be gamePackage (GameTarget says which one a
     * builder may build: the release builder only TEMPLATE_PACKAGE).
     */
    public static GameApk plan(byte[] template, String gamePackage, byte[] settings, byte[] codeElf, Source romfs,
                               long romfsCrc, byte[] iconPng, V2Signer signer) throws IOException {
        final GameApk g = new GameApk(romfs, signer);
        final Template t = new Template(template, gamePackage);
        for (Entry e : t.entries) {
            if (iconPng != null && e.name.length == t.icon.length && Arrays.equals(e.name, t.icon)) {
                g.add(newEntry(t.iconName, STORED, iconPng));
            } else {
                g.add(e);
            }
        }
        g.add(newEntry(SETTINGS_NAME, DEFLATED, settings));
        g.add(newEntry(ELF_NAME, DEFLATED, codeElf));
        final Entry r = new Entry();
        r.name = ROMFS_NAME.getBytes(StandardCharsets.US_ASCII);
        r.version = 20;
        r.method = STORED;
        r.time = DOS_TIME;
        r.date = DOS_DATE;
        r.crc = romfsCrc & LIMIT32;
        r.csize = r.usize = check32(ROMFS_NAME, romfs.size());
        g.add(r);
        g.finishPlan();
        return g;
    }

    /** The signed APK's length in bytes. */
    public long size() {
        return entriesEnd + signer.blockSize() + central.length + EOCD_SIZE;
    }

    /** Writes the signed APK to out (not closed); refused if the RomFS differs from the plan. */
    public void write(OutputStream out) throws IOException, GeneralSecurityException {
        if (written) throw new ApkException("the APK was already written");
        written = true;
        final V2Signer.Section1 s = signer.begin(out, entriesEnd);
        for (Entry e : entries) {
            s.write(e.header);
            if (e.data != null) {
                s.write(e.data, e.dataOff, (int) e.csize);
            } else {
                copyRomfs(s, e);
            }
        }
        s.finish(central, eocd);
    }

    private void copyRomfs(OutputStream s, Entry e) throws IOException {
        final CRC32 crc = new CRC32();
        final byte[] buf = new byte[COPY];
        try (InputStream in = romfs.open()) {
            for (long left = e.usize; left > 0; ) {
                final int got = in.read(buf, 0, (int) Math.min(buf.length, left));
                if (got < 0) throw new ApkException("the RomFS ended " + left + " bytes early");
                crc.update(buf, 0, got);
                s.write(buf, 0, got);
                left -= got;
            }
        }
        if (crc.getValue() != e.crc) {
            throw new ApkException("the RomFS changed since its CRC was taken (CRC " + Long.toHexString(crc.getValue())
                    + ", planned " + Long.toHexString(e.crc) + "): the APK is incomplete");
        }
    }

    private static long check32(String what, long n) throws ApkException {
        if (n >= LIMIT32) {
            throw new ApkException(what + " is " + n + " bytes: the APK would need Zip64, which an APK"
                    + " signed with scheme v2 cannot hold");
        }
        return n;
    }

    static int alignment(byte[] name, int method) {
        if (method != STORED) return 1;
        final int n = name.length;
        return n >= 3 && name[n - 3] == '.' && name[n - 2] == 's' && name[n - 1] == 'o' ? 4096 : 4;
    }

    private static Entry newEntry(String name, int method, byte[] data) throws ApkException {
        final Entry e = new Entry();
        e.name = name.getBytes(StandardCharsets.US_ASCII);
        e.version = 20;
        e.method = method;
        e.time = DOS_TIME;
        e.date = DOS_DATE;
        final CRC32 crc = new CRC32();
        crc.update(data, 0, data.length);
        e.crc = crc.getValue();
        e.usize = check32(name, data.length);
        e.data = method == DEFLATED ? deflate(data) : data;
        e.csize = check32(name, e.data.length);
        return e;
    }

    // zlib level 9, raw deflate (window bits -15), memLevel 8: apk.py's compressobj(9, DEFLATED, -15).
    private static byte[] deflate(byte[] data) {
        final Deflater d = new Deflater(9, true);
        try {
            d.setInput(data);
            d.finish();
            final ByteArrayOutputStream o = new ByteArrayOutputStream(data.length / 2 + 64);
            final byte[] buf = new byte[1 << 16];
            while (!d.finished()) o.write(buf, 0, d.deflate(buf));
            return o.toByteArray();
        } finally {
            d.end();
        }
    }

    /** Places e after the entries so far: its local header, padded so its data starts aligned. */
    private void add(Entry e) throws ApkException {
        e.offset = check32("the offset of " + new String(e.name, StandardCharsets.UTF_8), entriesEnd);
        final int align = alignment(e.name, e.method);
        int extra = 0;
        if (align > 1) {
            final long base = e.offset + LOCAL_FIXED + e.name.length + 4;  // data start with an empty pad block
            extra = 4 + (int) ((align - base % align) % align);
        }
        final ByteBuffer b = ByteBuffer.allocate(LOCAL_FIXED + e.name.length + extra).order(ByteOrder.LITTLE_ENDIAN);
        b.putInt(LOCAL_SIG).putShort((short) e.version).putShort((short) e.flags).putShort((short) e.method)
                .putShort((short) e.time).putShort((short) e.date).putInt((int) e.crc).putInt((int) e.csize)
                .putInt((int) e.usize).putShort((short) e.name.length).putShort((short) extra).put(e.name);
        if (extra > 0) b.putShort((short) PAD_EXTRA_ID).putShort((short) (extra - 4));
        e.header = b.array();
        entriesEnd = e.offset + e.header.length + e.csize;
        entries.add(e);
    }

    private void finishPlan() throws ApkException {
        if (entries.size() >= LIMIT16) throw new ApkException(entries.size() + " entries: the APK would need Zip64");
        check32("the central directory's offset", entriesEnd);
        final ByteArrayOutputStream c = new ByteArrayOutputStream();
        for (Entry e : entries) {
            final ByteBuffer b = ByteBuffer.allocate(CENTRAL_FIXED).order(ByteOrder.LITTLE_ENDIAN);
            b.putInt(CENTRAL_SIG).putShort((short) e.version).putShort((short) e.version).putShort((short) e.flags)
                    .putShort((short) e.method).putShort((short) e.time).putShort((short) e.date).putInt((int) e.crc)
                    .putInt((int) e.csize).putInt((int) e.usize).putShort((short) e.name.length).putShort((short) 0)
                    .putShort((short) 0).putShort((short) 0).putShort((short) 0).putInt(0).putInt((int) e.offset);
            c.write(b.array(), 0, CENTRAL_FIXED);
            c.write(e.name, 0, e.name.length);
        }
        central = c.toByteArray();
        check32("the central directory", central.length);
        eocd = ByteBuffer.allocate(EOCD_SIZE).order(ByteOrder.LITTLE_ENDIAN).putInt(EOCD_SIG).putShort((short) 0)
                .putShort((short) 0).putShort((short) entries.size()).putShort((short) entries.size())
                .putInt(central.length).putInt((int) entriesEnd).putShort((short) 0).array();
        // The signed APK must fit as V2Signer.finish() checks it, refused here before any byte
        // is written rather than after the RomFS has streamed.
        signer.begin(OutputStream.nullOutputStream(), entriesEnd);
        if (size() > LIMIT32) {
            throw new ApkException("the signed APK would be " + size() + " bytes: it would need Zip64,"
                    + " which scheme v2 cannot hold");
        }
    }

    /** The template's entries, read from its central directory, and its launcher icon's name. */
    private static final class Template {
        final List<Entry> entries = new ArrayList<>();
        byte[] icon;
        String iconName;

        Template(byte[] zip, String gamePackage) throws ApkException {
            final ByteBuffer z = ByteBuffer.wrap(zip).order(ByteOrder.LITTLE_ENDIAN);
            // The end record: the last 22 bytes, or before a comment of up to 65535 bytes.
            int end = -1;
            for (int p = zip.length - EOCD_SIZE; p >= 0 && p >= zip.length - EOCD_SIZE - LIMIT16; p--) {
                if (z.getInt(p) == EOCD_SIG && p + EOCD_SIZE + (z.getShort(p + 20) & 0xffff) == zip.length) {
                    end = p;
                    break;
                }
            }
            if (end < 0) throw new ApkException("the template is not a zip: no end of central directory record");
            final int count = z.getShort(end + 10) & 0xffff;
            final long cdSize = z.getInt(end + 12) & LIMIT32, cdOff = z.getInt(end + 16) & LIMIT32;
            if (count == LIMIT16 || cdOff == LIMIT32 || cdSize == LIMIT32 || (z.getShort(end + 8) & 0xffff) != count) {
                throw new ApkException("the template uses Zip64 or spans disks");
            }
            if (cdOff + cdSize != end) {
                throw new ApkException("the template's central directory does not end at its end record");
            }
            final Set<String> names = new HashSet<>();
            final Map<String, Entry> byName = new HashMap<>();
            int p = (int) cdOff;
            for (int i = 0; i < count; i++) {
                if (p + CENTRAL_FIXED > end || z.getInt(p) != CENTRAL_SIG) {
                    throw new ApkException("the template's central directory is damaged at entry " + i);
                }
                final Entry e = new Entry();
                e.version = Math.max(20, zip[p + 6] & 0xff);  // "version needed to extract", its low byte
                final int flags = z.getShort(p + 8) & 0xffff;
                e.flags = flags & ~0x8;  // sizes go into the local header, no data descriptor is copied
                e.method = z.getShort(p + 10) & 0xffff;
                e.time = z.getShort(p + 12) & 0xffff;
                e.date = z.getShort(p + 14) & 0xffff;
                e.crc = z.getInt(p + 16) & LIMIT32;
                e.csize = z.getInt(p + 20) & LIMIT32;
                e.usize = z.getInt(p + 24) & LIMIT32;
                final int n = z.getShort(p + 28) & 0xffff, m = z.getShort(p + 30) & 0xffff, k = z.getShort(p + 32) & 0xffff;
                final long lho = z.getInt(p + 42) & LIMIT32;
                if (p + CENTRAL_FIXED + n + m + k > end) throw new ApkException("the template's central directory is cut short");
                e.name = Arrays.copyOfRange(zip, p + CENTRAL_FIXED, p + CENTRAL_FIXED + n);
                p += CENTRAL_FIXED + n + m + k;
                final String name = new String(e.name, (flags & 0x800) != 0 ? StandardCharsets.UTF_8 : StandardCharsets.ISO_8859_1);
                if (e.csize == LIMIT32 || e.usize == LIMIT32 || lho == LIMIT32) {
                    throw new ApkException("template entry " + name + " uses Zip64");
                }
                if (!names.add(name)) throw new ApkException("the template's entry " + name + " appears twice");
                if (name.equals(SETTINGS_NAME) || name.startsWith(RESERVED_PREFIXES[0]) || name.startsWith(RESERVED_PREFIXES[1])) {
                    throw new ApkException("the template already holds " + name
                            + " (a template carries no game data, settings or signature)");
                }
                if (e.method != STORED && e.method != DEFLATED) {
                    throw new ApkException("template entry " + name + " uses compression " + e.method);
                }
                if ((flags & 0x1) != 0) throw new ApkException("template entry " + name + " is encrypted");
                // The data follows the entry's local header, whose name and extra lengths may differ
                // from the central directory's.
                if (lho + LOCAL_FIXED > cdOff || z.getInt((int) lho) != LOCAL_SIG) {
                    throw new ApkException("template entry " + name + ": no local header at " + lho);
                }
                final long data = lho + LOCAL_FIXED + (z.getShort((int) lho + 26) & 0xffff) + (z.getShort((int) lho + 28) & 0xffff);
                if (data + e.csize > cdOff) throw new ApkException("template entry " + name + " is cut short");
                e.data = zip;
                e.dataOff = (int) data;
                entries.add(e);
                byName.put(name, e);
            }
            final Entry json = byName.get(TEMPLATE_JSON);
            if (json == null) throw new ApkException("the template is not an oot3d template: no " + TEMPLATE_JSON);
            final Map<String, Object> meta = Json.object(new String(contents(json), StandardCharsets.UTF_8));
            if (meta == null) throw new ApkException(TEMPLATE_JSON + " is not a JSON object of plain values");
            final Object format = meta.get("template");
            if (!(format instanceof Long) || (Long) format != TEMPLATE_FORMAT) {
                throw new ApkException("template format " + format + " is not " + TEMPLATE_FORMAT + ", the one this builder knows");
            }
            if (!gamePackage.equals(meta.get("package"))) {
                throw new ApkException("the template's package " + meta.get("package") + " is not " + gamePackage);
            }
            final Object icon = meta.get("icon");
            if (!(icon instanceof String) || !byName.containsKey(icon) || !((String) icon).endsWith(".png")) {
                throw new ApkException(TEMPLATE_JSON + " names no launcher icon PNG of the template");
            }
            if (!StandardCharsets.US_ASCII.newEncoder().canEncode((String) icon)) {
                throw new ApkException("the template's launcher icon " + icon + " has a name that is not ASCII");
            }
            this.iconName = (String) icon;
            this.icon = byName.get(icon).name;
        }

        private static byte[] contents(Entry e) throws ApkException {
            if (e.method == STORED) return Arrays.copyOfRange(e.data, e.dataOff, e.dataOff + (int) e.csize);
            final Inflater inf = new Inflater(true);
            try {
                inf.setInput(e.data, e.dataOff, (int) e.csize);
                final byte[] out = new byte[(int) e.usize];
                int n = 0;
                while (n < out.length) {
                    final int got = inf.inflate(out, n, out.length - n);
                    if (got == 0 && (inf.finished() || inf.needsInput() || inf.needsDictionary())) break;
                    n += got;
                }
                if (n != out.length) throw new ApkException("template entry " + TEMPLATE_JSON + " is damaged");
                return out;
            } catch (DataFormatException ex) {
                throw new ApkException("template entry " + TEMPLATE_JSON + " is damaged: " + ex.getMessage());
            } finally {
                inf.end();
            }
        }
    }
}
