// PlayerKey on the host JVM: made once, reused, refused when damaged, never made again.
// Usage: PlayerKeyTest <empty dir> <PC builder key dir A> <PC builder key dir B>
// (key dirs: tests/builder-apk/pyref.py key). Prints "ok:" lines, then "PASS playerkey"; leaves
// the key it made in <empty dir>/signing-key.pem for run.sh's apksigner and keys.py checks.
package dev.oot3dnative.builder;

import java.io.ByteArrayInputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.attribute.PosixFilePermission;
import java.security.SecureRandom;
import java.security.cert.CertificateFactory;
import java.security.cert.X509Certificate;
import java.util.Arrays;
import java.util.Calendar;
import java.util.EnumSet;
import java.util.TimeZone;

final class PlayerKeyTest {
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

    /** A storage holding fixed bytes that another build "wins" against. */
    static final class Raced implements PlayerKey.Storage {
        byte[] file;
        final byte[] theirs;
        int creates;

        Raced(byte[] theirs) {
            this.theirs = theirs;
        }

        @Override
        public byte[] read() {
            return file;
        }

        @Override
        public boolean createOnce(byte[] data) {
            creates++;
            file = theirs;  // the other build's file appeared between read() and here
            return false;
        }
    }

    public static void main(String[] args) throws Exception {
        final Path dir = Path.of(args[0]);
        final Path a = Path.of(args[1]), b = Path.of(args[2]);
        final SecureRandom rnd = new SecureRandom();
        final long now = System.currentTimeMillis();

        // First build: the key is made and kept; second build: the same key and certificate.
        final PlayerKey.FileStorage fs = new PlayerKey.FileStorage(dir);
        final PlayerKey k1 = PlayerKey.loadOrMake(fs, now, rnd);
        check(k1.made && Files.isRegularFile(fs.path()), "the first build makes the key and keeps it in " + PlayerKey.FILE);
        final byte[] file1 = Files.readAllBytes(fs.path());
        final PlayerKey k2 = PlayerKey.loadOrMake(fs, now + 1000, rnd);
        check(!k2.made && Arrays.equals(k1.cert, k2.cert) && Arrays.equals(k1.key.getEncoded(), k2.key.getEncoded()),
              "the second build reuses it: same certificate, same key");
        check(Arrays.equals(file1, Files.readAllBytes(fs.path())), "and leaves the file as it was");
        check(Files.getPosixFilePermissions(fs.path()).equals(EnumSet.of(PosixFilePermission.OWNER_READ, PosixFilePermission.OWNER_WRITE)),
              "the key file is readable by its owner only (" + Files.getPosixFilePermissions(fs.path()) + ")");
        try (var l = Files.list(dir)) {
            check(l.count() == 1, "no temporary file is left beside it");
        }

        // The certificate: what keys.py makes (RSA 2048, e 65537, CN, valid 50 years).
        final X509Certificate c = (X509Certificate) CertificateFactory.getInstance("X.509")
                .generateCertificate(new ByteArrayInputStream(k1.cert));
        final java.security.interfaces.RSAPublicKey pub = (java.security.interfaces.RSAPublicKey) c.getPublicKey();
        final Calendar until = Calendar.getInstance(TimeZone.getTimeZone("UTC"));
        until.setTime(c.getNotAfter());
        final Calendar made = Calendar.getInstance(TimeZone.getTimeZone("UTC"));
        made.setTimeInMillis(now);
        check(pub.getModulus().bitLength() == 2048 && pub.getPublicExponent().intValue() == 65537
              && c.getSubjectX500Principal().getName().equals("CN=OoT3D-Native player key")
              && c.getIssuerX500Principal().equals(c.getSubjectX500Principal())
              && c.getVersion() == 3 && c.getSigAlgName().equals("SHA256withRSA")
              && until.get(Calendar.YEAR) == made.get(Calendar.YEAR) + 50
              && c.getNotBefore().getTime() < now && c.getSerialNumber().signum() > 0,
              "certificate: RSA 2048, e 65537, CN=OoT3D-Native player key, self-issued, v3, SHA256withRSA, "
              + c.getNotBefore() + " to " + c.getNotAfter());
        c.verify(pub);
        check(true, "the certificate's signature verifies with its own key");
        new V2Signer(k1.key, k1.cert);
        check(true, "V2Signer takes the key and certificate");

        // The PC builder's key file reads as the same key (one format for both builders).
        final Pem pa = new Pem(a.resolve(PlayerKey.FILE));
        final PlayerKey ka = PlayerKey.loadOrMake(new PlayerKey.FileStorage(a), now, rnd);
        check(!ka.made && Arrays.equals(ka.cert, pa.cert) && Arrays.equals(ka.key.getEncoded(), pa.key.getEncoded()),
              "the PC builder's signing-key.pem loads as its key and certificate");

        // A damaged file stops the build and is not replaced.
        final Path bad = dir.resolve("bad");
        Files.createDirectories(bad);
        final byte[] cut = Arrays.copyOf(file1, file1.length / 2);
        Files.write(bad.resolve(PlayerKey.FILE), cut);
        refuses("a key file cut in half is refused", "is not made again",
                () -> PlayerKey.loadOrMake(new PlayerKey.FileStorage(bad), now, rnd));
        check(Arrays.equals(cut, Files.readAllBytes(bad.resolve(PlayerKey.FILE))), "and left as it was");
        Files.write(bad.resolve(PlayerKey.FILE), new byte[0]);
        refuses("an empty key file is refused", "holds no whole PRIVATE KEY",
                () -> PlayerKey.loadOrMake(new PlayerKey.FileStorage(bad), now, rnd));
        // A key with another key's certificate.
        final String ta = new String(Files.readAllBytes(a.resolve(PlayerKey.FILE)), StandardCharsets.US_ASCII);
        final String tb = new String(Files.readAllBytes(b.resolve(PlayerKey.FILE)), StandardCharsets.US_ASCII);
        final String mixed = ta.substring(0, ta.indexOf("-----BEGIN CERTIFICATE")) + tb.substring(tb.indexOf("-----BEGIN CERTIFICATE"));
        Files.write(bad.resolve(PlayerKey.FILE), mixed.getBytes(StandardCharsets.US_ASCII));
        refuses("a key with another key's certificate is refused", "does not belong to its key",
                () -> PlayerKey.loadOrMake(new PlayerKey.FileStorage(bad), now, rnd));

        // A certificate of the key's own public half, but signed by another key: not self-signed,
        // so the file is damaged (the modulus check alone passes it).
        final Pem pb = new Pem(b.resolve(PlayerKey.FILE));
        final java.security.PublicKey pubA = CertificateFactory.getInstance("X.509")
                .generateCertificate(new ByteArrayInputStream(pa.cert)).getPublicKey();
        final byte[] forged = Cert.selfSigned(new java.security.KeyPair(pubA, pb.key), PlayerKey.NAME, now, rnd);
        final String notSelf = ta.substring(0, ta.indexOf("-----BEGIN CERTIFICATE")) + PlayerKey.pem("CERTIFICATE", forged);
        Files.write(bad.resolve(PlayerKey.FILE), notSelf.getBytes(StandardCharsets.US_ASCII));
        refuses("a certificate of the key signed by another key is refused", "is not made again",
                () -> PlayerKey.loadOrMake(new PlayerKey.FileStorage(bad), now, rnd));
        check(Arrays.equals(notSelf.getBytes(StandardCharsets.US_ASCII), Files.readAllBytes(bad.resolve(PlayerKey.FILE))),
              "and left as it was");

        // Two builds at once: the one that kept its file first wins, the other uses that key.
        final Raced r = new Raced(Files.readAllBytes(b.resolve(PlayerKey.FILE)));
        final PlayerKey kr = PlayerKey.loadOrMake(r, now, rnd);
        check(r.creates == 1 && !kr.made && Arrays.equals(kr.cert, new Pem(b.resolve(PlayerKey.FILE)).cert),
              "a key file made by another build in between is the one used");
        // And the file storage refuses to overwrite one that exists.
        check(!fs.createOnce("other".getBytes(StandardCharsets.US_ASCII)) && Arrays.equals(file1, Files.readAllBytes(fs.path())),
              "FileStorage.createOnce never replaces an existing key file");

        if (failed) System.exit(1);
        System.out.println("PASS playerkey");
    }
}
