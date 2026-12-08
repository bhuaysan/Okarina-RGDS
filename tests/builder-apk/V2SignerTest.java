// V2Signer's refusals and its promised length, on the host JVM (apksigner and the byte-for-byte
// comparison with sign.py are in run.sh). Usage: V2SignerTest <key a.pem> <key b.pem>
// Prints one "ok:" line per check, then "PASS v2signer"; a failed check prints "FAIL: ..." and exits 1.
package dev.oot3dnative.builder;

import java.io.ByteArrayOutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Path;
import java.security.GeneralSecurityException;

final class V2SignerTest {
    static boolean failed;

    static void check(boolean cond, String what) {
        System.out.println((cond ? "ok:   " : "FAIL: ") + what);
        if (!cond) failed = true;
    }

    interface Body {
        void run() throws Exception;
    }

    /** body must throw an exception of type want whose message holds words. */
    static void refuses(String what, Class<?> want, String words, Body body) {
        try {
            body.run();
            check(false, what + ": no refusal");
        } catch (Exception e) {
            check(want.isInstance(e) && String.valueOf(e.getMessage()).contains(words),
                  what + " (" + e.getClass().getSimpleName() + ": " + e.getMessage() + ")");
        }
    }

    static byte[] eocd(long cdOff, int cdSize) {
        return ByteBuffer.allocate(22).order(ByteOrder.LITTLE_ENDIAN).putInt(0x06054b50).putShort((short) 0)
                .putShort((short) 0).putShort((short) 1).putShort((short) 1).putInt(cdSize).putInt((int) cdOff)
                .putShort((short) 0).array();
    }

    public static void main(String[] args) throws Exception {
        final Pem a = new Pem(Path.of(args[0])), b = new Pem(Path.of(args[1]));
        refuses("a certificate of another key is refused", GeneralSecurityException.class,
                "not the signing key's", () -> new V2Signer(a.key, b.cert));
        final V2Signer s = new V2Signer(a.key, a.cert);
        final byte[] central = new byte[46 + 3];

        final ByteArrayOutputStream over = new ByteArrayOutputStream();
        final V2Signer.Section1 o = s.begin(over, 10);
        o.write(new byte[6]);
        refuses("entries longer than planned are refused", ApkException.class, "longer than planned",
                () -> o.write(new byte[5]));
        check(over.size() == 6, "nothing past the planned length reaches the output (" + over.size() + " bytes)");

        final V2Signer.Section1 shortS = s.begin(new ByteArrayOutputStream(), 10);
        shortS.write(new byte[9]);
        refuses("entries shorter than planned are refused at finish", ApkException.class, "planned 10",
                () -> shortS.finish(central, eocd(10, central.length)));

        final V2Signer.Section1 badEnd = s.begin(new ByteArrayOutputStream(), 10);
        badEnd.write(new byte[10]);
        refuses("an end record whose central directory is not right after the entries is refused",
                ApkException.class, "end record", () -> badEnd.finish(central, eocd(9, central.length)));
        refuses("an end record with another central directory size is refused",
                ApkException.class, "end record", () -> badEnd.finish(central, eocd(10, central.length + 1)));
        final byte[] comment = eocd(10, central.length);
        comment[20] = 1;
        refuses("an end record that announces a comment is refused",
                ApkException.class, "end record", () -> badEnd.finish(central, comment));
        final byte[] noSig = eocd(10, central.length);
        noSig[0] = 0;
        refuses("an end record without its signature is refused",
                ApkException.class, "end record", () -> badEnd.finish(central, noSig));

        final ByteArrayOutputStream ok = new ByteArrayOutputStream();
        final V2Signer.Section1 good = s.begin(ok, 10);
        good.write(new byte[10]);
        good.finish(central, eocd(10, central.length));
        check(ok.size() == 10 + s.blockSize() + central.length + 22,
              "the signed output is entries + blockSize() + central directory + end record (" + ok.size() + " bytes)");
        final ByteBuffer tail = ByteBuffer.wrap(ok.toByteArray()).order(ByteOrder.LITTLE_ENDIAN);
        check(tail.getInt(ok.size() - 22 + 16) == 10 + s.blockSize(),
              "the written end record's central directory offset moved past the signing block");
        refuses("a second finish is refused", ApkException.class, "twice", () -> good.finish(central, eocd(10, central.length)));
        refuses("writing after the end is refused", ApkException.class, "after its end", () -> good.write(1));
        refuses("entries too long for a zip without Zip64 are refused", ApkException.class, "Zip64",
                () -> s.begin(new ByteArrayOutputStream(), 0xffffffffL - s.blockSize()));

        if (failed) System.exit(1);
        System.out.println("PASS v2signer");
    }
}
