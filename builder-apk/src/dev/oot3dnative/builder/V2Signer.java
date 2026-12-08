// APK Signature Scheme v2, one signer, RSASSA-PKCS1-v1_5 with SHA2-256, computed while the APK is
// written: the same bytes as builder/oot3d_builder/sign.py's sign_in_place, without a file to
// sign in place (the output may be a PackageInstaller session, which is written once, in order).
//
// Source: docs/reference/APK Signature Scheme v2 - source.android.com.html (the public
// specification), quoted as [spec, <section>]:
// - [spec, APK signing block / Format]: "size of block in bytes (excluding this field) (uint64)",
//   "Sequence of uint64-length-prefixed ID-value pairs: ID (uint32), value", "size of block in
//   bytes - same as the very first field (uint64)", "magic 'APK Sig Block 42' (16 bytes)"; the
//   block sits "immediately before the ZIP Central Directory"; the v2 block's ID is 0x7109871a.
// - [spec, APK signature scheme v2 block / Format]: "all numeric values are little-endian, all
//   length-prefixed fields use uint32 for length": signers > signer > (signed data, signatures,
//   public key); signed data > (digests, certificates, additional attributes).
// - [spec, Signature algorithm IDs]: 0x0103 "RSASSA-PKCS1-v1_5 with SHA2-256 digest".
// - [spec, Integrity-protected contents]: sections 1 (entries, up to the signing block), 3
//   (central directory) and 4 (end of central directory) "split into consecutive 1 MB (2^20
//   bytes) chunks"; a chunk's digest is over "byte 0xa5, the chunk's length in bytes
//   (little-endian uint32), and the chunk's contents"; the top-level digest over "byte 0x5a, the
//   number of chunks (little-endian uint32), and the concatenation of digests of the chunks in the
//   order the chunks appear in the APK"; in section 4 "the field containing the offset of ZIP
//   Central Directory must be treated as containing the offset of the APK signing block".
// - [spec, Verification] step 3: the signature is verified "against signed data using public
//   key"; the "SubjectPublicKeyInfo of the first certificate" must equal the public key.
// The signature covers the signed data's bytes without their own length prefix.
//
// Streaming: section 1 is hashed as it passes to the output. Its length must be known before the
// first byte (Section1's constructor), so each chunk's length prefix is hashed before its bytes;
// the caller plans the zip's entries up front (GameApk). The central directory and the end record
// are small and given whole at the end; the signing block's length depends only on the key and
// the certificate (an RSA signature is as long as the modulus), so the final APK's length is known
// before writing too (blockSize()).
package dev.oot3dnative.builder;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.MessageDigest;
import java.security.PrivateKey;
import java.security.PublicKey;
import java.security.Signature;
import java.security.cert.CertificateFactory;
import java.security.interfaces.RSAKey;
import java.security.interfaces.RSAPublicKey;

public final class V2Signer {
    static final int CHUNK = 1 << 20;
    static final int V2_BLOCK_ID = 0x7109871a;
    static final int RSA_PKCS1_SHA256 = 0x0103;
    static final byte[] MAGIC = "APK Sig Block 42".getBytes(StandardCharsets.US_ASCII);
    static final int EOCD_SIG = 0x06054b50;
    static final int EOCD_SIZE = 22;
    static final int EOCD_CD_SIZE = 12;    // APPNOTE 4.3.16: size of the central directory
    static final int EOCD_CD_OFFSET = 16;  // offset of start of central directory
    static final int EOCD_COMMENT = 20;
    static final long LIMIT32 = 0xffffffffL;

    private final PrivateKey key;
    private final byte[] cert;
    private final byte[] spki;
    private final int signatureLength;
    private final int blockSize;

    /** key: RSA; certDer: an X.509 certificate of the key's public half (the first and only one). */
    public V2Signer(PrivateKey key, byte[] certDer) throws GeneralSecurityException {
        final PublicKey pub = CertificateFactory.getInstance("X.509")
                .generateCertificate(new ByteArrayInputStream(certDer)).getPublicKey();
        if (!(pub instanceof RSAPublicKey) || !(key instanceof RSAKey)) {
            throw new GeneralSecurityException("the signing key and its certificate must be RSA");
        }
        // The certificate must carry the key's public half, else every APK fails verification
        // [spec, Verification step 3]; the public exponent is the certificate's own.
        if (!((RSAPublicKey) pub).getModulus().equals(((RSAKey) key).getModulus())) {
            throw new GeneralSecurityException("the certificate is not the signing key's");
        }
        this.key = key;
        this.cert = certDer.clone();
        this.spki = pub.getEncoded();
        // RFC 8017 8.2.1: an RSASSA-PKCS1-v1_5 signature is k octets, k the modulus' length.
        this.signatureLength = (((RSAKey) key).getModulus().bitLength() + 7) / 8;
        this.blockSize = block(new byte[32], new byte[signatureLength]).length;
    }

    /** The signing block's length in bytes, the same for every APK this signer signs. */
    public int blockSize() {
        return blockSize;
    }

    /**
     * Starts an APK on out: section 1 (the zip's entries, exactly entriesLength bytes) is written
     * through the returned stream, then finish() writes the signing block, the central directory
     * and the end record. out is not closed.
     */
    public Section1 begin(OutputStream out, long entriesLength) throws ApkException {
        if (entriesLength < 0 || entriesLength + blockSize >= LIMIT32) {
            throw new ApkException("the APK's entries take " + entriesLength
                    + " bytes: the signed APK would need Zip64, which scheme v2 cannot hold");
        }
        return new Section1(out, entriesLength);
    }

    public final class Section1 extends OutputStream {
        private final OutputStream out;
        private final long length;
        private final MessageDigest md;
        private final ByteArrayOutputStream digests = new ByteArrayOutputStream();
        private long pos;
        private int chunkLeft;
        private boolean finished;

        Section1(OutputStream out, long length) throws ApkException {
            this.out = out;
            this.length = length;
            this.md = sha256();
        }

        @Override
        public void write(int b) throws IOException {
            write(new byte[] {(byte) b}, 0, 1);
        }

        @Override
        public void write(byte[] b, int off, int len) throws IOException {
            if (finished) throw new ApkException("the APK's entries were written after its end");
            if (len > length - pos) {
                throw new ApkException("the APK's entries are longer than planned (" + length + " bytes)");
            }
            out.write(b, off, len);
            while (len > 0) {
                if (chunkLeft == 0) {
                    chunkLeft = (int) Math.min(CHUNK, length - pos);
                    md.update((byte) 0xa5);
                    md.update(u32(chunkLeft));
                }
                final int n = Math.min(len, chunkLeft);
                md.update(b, off, n);
                off += n;
                len -= n;
                pos += n;
                chunkLeft -= n;
                if (chunkLeft == 0) digests.write(md.digest(), 0, 32);
            }
        }

        @Override
        public void flush() throws IOException {
            out.flush();
        }

        /** Section 1 is closed by finish(), never by close(): close() only flushes. */
        @Override
        public void close() throws IOException {
            flush();
        }

        /**
         * Writes the signing block, central (the central directory as the unsigned zip has it,
         * its entries' offsets unchanged) and the end record. eocd is the unsigned zip's end
         * record (22 bytes, no comment): its central directory offset must be the entries'
         * length, its size central's length; the written copy's offset moves past the block.
         */
        public void finish(byte[] central, byte[] eocd) throws IOException, GeneralSecurityException {
            if (finished) throw new ApkException("the APK was finished twice");
            if (pos != length) {
                throw new ApkException("the APK's entries are " + pos + " bytes, planned " + length);
            }
            final ByteBuffer e = ByteBuffer.wrap(eocd).order(ByteOrder.LITTLE_ENDIAN);
            if (eocd.length != EOCD_SIZE || e.getInt(0) != EOCD_SIG || e.getShort(EOCD_COMMENT) != 0
                    || (e.getInt(EOCD_CD_OFFSET) & LIMIT32) != length
                    || (e.getInt(EOCD_CD_SIZE) & LIMIT32) != central.length) {
                throw new ApkException("the end record does not describe the central directory right after the entries");
            }
            final long end = length + blockSize + central.length + EOCD_SIZE;
            if (end > LIMIT32) throw new ApkException("the signed APK would need Zip64");
            finished = true;
            // Section 4 as digested: its offset field holds the signing block's offset, which
            // is where the unsigned zip's central directory starts (= length).
            chunks(md, digests, central);
            chunks(md, digests, eocd);
            final byte[] all = digests.toByteArray();
            md.update((byte) 0x5a);
            md.update(u32(all.length / 32));
            md.update(all);
            final byte[] digest = md.digest();
            final byte[] signedData = signedData(digest);
            final Signature s = Signature.getInstance("SHA256withRSA");
            s.initSign(key);
            s.update(signedData);
            final byte[] signature = s.sign();
            if (signature.length != signatureLength) {
                throw new GeneralSecurityException("the RSA signature is " + signature.length
                        + " bytes, the modulus " + signatureLength);
            }
            final byte[] block = block(digest, signature);
            final byte[] tail = eocd.clone();
            ByteBuffer.wrap(tail).order(ByteOrder.LITTLE_ENDIAN).putInt(EOCD_CD_OFFSET, (int) (length + block.length));
            out.write(block);
            out.write(central);
            out.write(tail);
        }
    }

    private static MessageDigest sha256() throws ApkException {
        try {
            return MessageDigest.getInstance("SHA-256");
        } catch (GeneralSecurityException ex) {
            throw new ApkException("no SHA-256: " + ex.getMessage());
        }
    }

    private static void chunks(MessageDigest md, ByteArrayOutputStream digests, byte[] section) {
        for (int p = 0; p < section.length; p += CHUNK) {
            final int n = Math.min(CHUNK, section.length - p);
            md.update((byte) 0xa5);
            md.update(u32(n));
            md.update(section, p, n);
            digests.write(md.digest(), 0, 32);
        }
    }

    private byte[] signedData(byte[] digest) {
        final byte[] digests = lp(lp(u32(RSA_PKCS1_SHA256), lp(digest)));
        final byte[] certificates = lp(lp(cert));
        final byte[] attributes = lp();
        return cat(digests, certificates, attributes);
    }

    /** The APK signing block holding one v2 signer. */
    private byte[] block(byte[] digest, byte[] signature) {
        final byte[] signer = cat(lp(signedData(digest)), lp(lp(u32(RSA_PKCS1_SHA256), lp(signature))), lp(spki));
        final byte[] v2 = lp(lp(signer));
        final long pair = 4 + v2.length;
        final long size = 8 + pair + 8 + MAGIC.length;  // everything after the first size field
        return ByteBuffer.allocate((int) (8 + size)).order(ByteOrder.LITTLE_ENDIAN)
                .putLong(size).putLong(pair).putInt(V2_BLOCK_ID).put(v2).putLong(size).put(MAGIC).array();
    }

    static byte[] u32(int v) {
        return ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN).putInt(v).array();
    }

    /** The parts, uint32-length-prefixed as one field. */
    static byte[] lp(byte[]... parts) {
        final byte[] body = cat(parts);
        return cat(u32(body.length), body);
    }

    static byte[] cat(byte[]... parts) {
        int n = 0;
        for (byte[] p : parts) n += p.length;
        final byte[] o = new byte[n];
        n = 0;
        for (byte[] p : parts) {
            System.arraycopy(p, 0, o, n, p.length);
            n += p.length;
        }
        return o;
    }
}
