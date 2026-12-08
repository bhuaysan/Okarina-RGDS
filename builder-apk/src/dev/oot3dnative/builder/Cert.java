// A self-signed X.509 v3 certificate in DER, made without a library: the structure of RFC 5280
// section 4.1 (Certificate = tbsCertificate, signatureAlgorithm, signatureValue; TBSCertificate =
// [0] version, serialNumber, signature, issuer, validity, subject, subjectPublicKeyInfo), DER as
// X.690 (tag, definite length, contents). sha256WithRSAEncryption is OID 1.2.840.113549.1.1.11
// with NULL parameters (RFC 4055 section 5), commonName 2.5.4.3 (RFC 5280 appendix A.1). Validity
// as RFC 5280 4.1.2.5: UTCTime for dates through 2049, GeneralizedTime from 2050.
//
// What it holds is the PC builder's key (builder/oot3d_builder/keys.py): subject = issuer =
// CN=<name>, a random positive serial, valid from a day before it was made for VALID_YEARS.
// The JDK's and Android's own CertificateFactory parse it and its signature verifies with the
// key (PlayerKey checks both before keeping a key); apksigner checks it again (tests/builder-apk).
package dev.oot3dnative.builder;

import java.io.ByteArrayOutputStream;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.KeyPair;
import java.security.SecureRandom;
import java.security.Signature;
import java.text.SimpleDateFormat;
import java.util.Calendar;
import java.util.Date;
import java.util.Locale;
import java.util.TimeZone;

final class Cert {
    static final int VALID_YEARS = 50;
    static final byte[] SHA256_RSA = {0x06, 0x09, 0x2a, (byte) 0x86, 0x48, (byte) 0x86, (byte) 0xf7,
                                      0x0d, 0x01, 0x01, 0x0b};
    static final byte[] CN = {0x06, 0x03, 0x55, 0x04, 0x03};
    static final int SEQUENCE = 0x30, SET = 0x31, INTEGER = 0x02, BIT_STRING = 0x03, UTF8 = 0x0c,
                     UTC_TIME = 0x17, GENERALIZED_TIME = 0x18, VERSION_TAG = 0xa0;

    private Cert() {}

    static byte[] tlv(int tag, byte[]... parts) {
        final ByteArrayOutputStream body = new ByteArrayOutputStream();
        for (byte[] p : parts) body.write(p, 0, p.length);
        final int n = body.size();
        final ByteArrayOutputStream o = new ByteArrayOutputStream();
        o.write(tag);
        if (n < 0x80) {
            o.write(n);
        } else if (n < 0x100) {
            o.write(0x81);
            o.write(n);
        } else if (n < 0x10000) {
            o.write(0x82);
            o.write(n >> 8);
            o.write(n);
        } else {
            throw new IllegalArgumentException("a DER field of " + n + " bytes");  // a certificate is ~800
        }
        o.write(body.toByteArray(), 0, n);
        return o.toByteArray();
    }

    static byte[] time(Date d) {
        final Calendar c = Calendar.getInstance(TimeZone.getTimeZone("UTC"), Locale.ROOT);
        c.setTime(d);
        final boolean utc = c.get(Calendar.YEAR) < 2050;
        final SimpleDateFormat f = new SimpleDateFormat(utc ? "yyMMddHHmmss'Z'" : "yyyyMMddHHmmss'Z'", Locale.ROOT);
        f.setTimeZone(TimeZone.getTimeZone("UTC"));
        return tlv(utc ? UTC_TIME : GENERALIZED_TIME, f.format(d).getBytes(StandardCharsets.US_ASCII));
    }

    /** The certificate of kp's public half, CN=name, signed with kp's private half, made at now (ms). */
    static byte[] selfSigned(KeyPair kp, String name, long now, SecureRandom random) throws GeneralSecurityException {
        final byte[] alg = tlv(SEQUENCE, SHA256_RSA, new byte[] {0x05, 0x00});
        final byte[] dn = tlv(SEQUENCE, tlv(SET, tlv(SEQUENCE, CN, tlv(UTF8, name.getBytes(StandardCharsets.UTF_8)))));
        final Calendar until = Calendar.getInstance(TimeZone.getTimeZone("UTC"), Locale.ROOT);
        until.setTimeInMillis(now);
        until.add(Calendar.YEAR, VALID_YEARS);
        final byte[] validity = tlv(SEQUENCE, time(new Date(now - 86400000L)), time(until.getTime()));
        // A positive serial of at most 64 bits (RFC 5280 4.1.2.2: at most 20 octets, positive).
        final byte[] serial = tlv(INTEGER, new BigInteger(63, random).add(BigInteger.ONE).toByteArray());
        final byte[] version = tlv(VERSION_TAG, tlv(INTEGER, new byte[] {2}));  // v3
        final byte[] tbs = tlv(SEQUENCE, version, serial, alg, dn, validity, dn, kp.getPublic().getEncoded());
        final Signature s = Signature.getInstance("SHA256withRSA");
        s.initSign(kp.getPrivate());
        s.update(tbs);
        final byte[] sig = s.sign();
        final byte[] bits = new byte[sig.length + 1];  // no unused bits
        System.arraycopy(sig, 0, bits, 1, sig.length);
        return tlv(SEQUENCE, tbs, alg, tlv(BIT_STRING, bits));
    }
}
