// Test helper: the PC builder's key file (builder/oot3d_builder/keys.py: a PKCS#8 "PRIVATE KEY"
// and an X.509 "CERTIFICATE" in one PEM file, RFC 7468) read on the host JVM. The device's key
// handling is item 155 step 3; this only feeds the core the same key the PC builder signs with.
package dev.oot3dnative.builder;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.KeyFactory;
import java.security.PrivateKey;
import java.security.spec.PKCS8EncodedKeySpec;
import java.util.Base64;

final class Pem {
    final PrivateKey key;
    final byte[] cert;

    Pem(Path file) throws Exception {
        final String text = new String(Files.readAllBytes(file), StandardCharsets.US_ASCII);
        key = KeyFactory.getInstance("RSA").generatePrivate(new PKCS8EncodedKeySpec(block(text, "PRIVATE KEY")));
        cert = block(text, "CERTIFICATE");
    }

    static byte[] block(String text, String label) {
        final String begin = "-----BEGIN " + label + "-----", end = "-----END " + label + "-----";
        final int a = text.indexOf(begin), b = text.indexOf(end);
        if (a < 0 || b < a) throw new IllegalArgumentException("no " + label + " in the PEM file");
        return Base64.getMimeDecoder().decode(text.substring(a + begin.length(), b));
    }
}
