// The player's signing key on the device: made on the first build, kept, reused for every later
// build, so a rebuild installs as an update (Android updates an app only from an APK signed by
// the same certificate). ROADMAP item 155 step 3, D58.
//
// The same key as the PC builder's (builder/oot3d_builder/keys.py): RSA 2048, public exponent
// 65537, a self-signed certificate CN=OoT3D-Native player key (Cert), in one PEM file
// signing-key.pem - a PKCS#8 "PRIVATE KEY" block and a "CERTIFICATE" block (RFC 7468), so either
// builder's file reads in the other.
//
// Kept as a private file, not in the Android Keystore: the key and certificate are then the ones
// this class makes and the host tests check (a Keystore key comes with a certificate the system
// makes), V2Signer signs with them on the host and on the device alike, and S36 made and used
// this very form on the RG DS. A Keystore key's one gain, that it cannot be read out, buys
// nothing here: nothing exports the key, and it dies with the builder's data either way.
// No backup, no export, no import (owner 2026-12-08, D58): saves and savestates live in shared
// storage since item 140 and outlive an uninstall, so a lost key costs one guided reinstall
// (InstallDecision). The app keeps the file in getNoBackupFilesDir() and its manifest says
// allowBackup="false", so no cloud or device-transfer backup carries the key either.
//
// Once the file exists it is only read: a damaged file stops the build rather than being made
// again (keys.py's rule), because a new key cannot update the installed game. The file is
// written whole under a temporary name and then moved to its final name, which fails if
// another build made it first; that one is then used.
package dev.oot3dnative.builder;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.FileAlreadyExistsException;
import java.nio.file.Files;
import java.nio.file.NoSuchFileException;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.security.GeneralSecurityException;
import java.security.KeyFactory;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.PrivateKey;
import java.security.SecureRandom;
import java.security.cert.CertificateFactory;
import java.security.cert.X509Certificate;
import java.security.interfaces.RSAPrivateKey;
import java.security.interfaces.RSAPublicKey;
import java.security.spec.PKCS8EncodedKeySpec;
import java.security.spec.RSAKeyGenParameterSpec;
import java.util.Base64;

public final class PlayerKey {
    public static final String FILE = "signing-key.pem";
    public static final String NAME = "OoT3D-Native player key";
    static final int BITS = 2048;

    /** Where the key file lives; FileStorage on the host and on the device, a fake in tests. */
    public interface Storage {
        /** The file's bytes, or null if there is none. */
        byte[] read() throws IOException;

        /** Writes data as the file unless one exists; false if one did (then read() it). */
        boolean createOnce(byte[] data) throws IOException;
    }

    /** The key file in a directory (on the device the builder's getNoBackupFilesDir()). */
    public static final class FileStorage implements Storage {
        private final Path file;

        public FileStorage(Path dir) {
            this.file = dir.resolve(FILE);
        }

        public Path path() {
            return file;
        }

        @Override
        public byte[] read() throws IOException {
            try {
                return Files.readAllBytes(file);
            } catch (NoSuchFileException e) {
                return null;
            }
        }

        @Override
        public boolean createOnce(byte[] data) throws IOException {
            Files.createDirectories(file.getParent());
            final Path tmp = Files.createTempFile(file.getParent(), ".signing-key-", ".tmp");
            try {
                try (OutputStream o = Files.newOutputStream(tmp, StandardOpenOption.WRITE)) {
                    o.write(data);
                }
                // fsync before the name appears, so a crash leaves no empty key file behind.
                try (java.nio.channels.FileChannel c = java.nio.channels.FileChannel.open(tmp, StandardOpenOption.WRITE)) {
                    c.force(true);
                }
                // A move without REPLACE_EXISTING refuses an existing file; not a hard link,
                // which an app's SELinux domain may not be allowed to make. Its check-then-rename
                // is not atomic against another process, but one builder process makes the key,
                // and synchronized (loadOrMake) orders its builds.
                try {
                    Files.move(tmp, file);
                    return true;
                } catch (FileAlreadyExistsException e) {
                    return false;  // another build was first: its key is the key
                }
            } finally {
                Files.deleteIfExists(tmp);
            }
        }
    }

    public final PrivateKey key;
    public final byte[] cert;
    /** Whether this call made the key (the first build). */
    public final boolean made;

    private PlayerKey(PrivateKey key, byte[] cert, boolean made) {
        this.key = key;
        this.cert = cert;
        this.made = made;
    }

    /** The kept key, or a new one made and kept now if there is none. */
    public static synchronized PlayerKey loadOrMake(Storage s, long now, SecureRandom random) throws IOException, GeneralSecurityException {
        final byte[] have = s.read();
        if (have != null) return parse(have, false);
        final byte[] pem = make(now, random);
        final PlayerKey mine = parse(pem, true);
        if (s.createOnce(pem)) return mine;
        final byte[] theirs = s.read();
        if (theirs == null) throw new ApkException("the signing key file vanished right after another build made it");
        return parse(theirs, false);
    }

    static byte[] make(long now, SecureRandom random) throws GeneralSecurityException {
        final KeyPairGenerator g = KeyPairGenerator.getInstance("RSA");
        g.initialize(new RSAKeyGenParameterSpec(BITS, RSAKeyGenParameterSpec.F4), random);
        final KeyPair kp = g.generateKeyPair();
        final byte[] cert = Cert.selfSigned(kp, NAME, now, random);
        return (pem("PRIVATE KEY", kp.getPrivate().getEncoded()) + pem("CERTIFICATE", cert))
                .getBytes(StandardCharsets.US_ASCII);
    }

    /** The key and certificate of a PEM file, checked to belong together. */
    static PlayerKey parse(byte[] file, boolean made) throws ApkException {
        final String text = new String(file, StandardCharsets.US_ASCII);
        final PrivateKey key;
        final X509Certificate c;
        try {
            key = KeyFactory.getInstance("RSA").generatePrivate(new PKCS8EncodedKeySpec(block(text, "PRIVATE KEY")));
            c = (X509Certificate) CertificateFactory.getInstance("X.509")
                    .generateCertificate(new ByteArrayInputStream(block(text, "CERTIFICATE")));
            if (!(key instanceof RSAPrivateKey) || !(c.getPublicKey() instanceof RSAPublicKey)
                    || !((RSAPrivateKey) key).getModulus().equals(((RSAPublicKey) c.getPublicKey()).getModulus())) {
                throw new ApkException("the signing key file's certificate does not belong to its key");
            }
            c.verify(c.getPublicKey());  // self-signed by this key
            return new PlayerKey(key, c.getEncoded(), made);
        } catch (GeneralSecurityException | IllegalArgumentException e) {
            throw new ApkException("the signing key file cannot be read (" + e.getMessage() + "); it is not made"
                    + " again, because a new key cannot update the installed game");
        }
    }

    static String pem(String label, byte[] der) {
        return "-----BEGIN " + label + "-----\n"
                + Base64.getMimeEncoder(64, new byte[] {'\n'}).encodeToString(der)
                + "\n-----END " + label + "-----\n";
    }

    /** A PEM block's bytes; IllegalArgumentException (parse() words it) if there is none. */
    static byte[] block(String text, String label) {
        final String begin = "-----BEGIN " + label + "-----", end = "-----END " + label + "-----";
        final int a = text.indexOf(begin), b = a < 0 ? -1 : text.indexOf(end, a);
        if (a < 0 || b < 0) throw new IllegalArgumentException("it holds no whole " + label);
        return Base64.getMimeDecoder().decode(text.substring(a + begin.length(), b));
    }
}
