// Test driver: signs an unsigned zip (no comment, central directory right before the end record,
// as builder/oot3d_builder/apk.py writes one) through V2Signer, streaming it from the file once.
// Usage: SignZip <in.zip> <key.pem> <out.apk>; prints "SIGNED <bytes>".
package dev.oot3dnative.builder;

import java.io.BufferedOutputStream;
import java.io.FileOutputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;

final class SignZip {
    public static void main(String[] args) throws Exception {
        final Pem pem = new Pem(Path.of(args[1]));
        final byte[] zip = Files.readAllBytes(Path.of(args[0]));
        final byte[] eocd = Arrays.copyOfRange(zip, zip.length - 22, zip.length);
        final ByteBuffer e = ByteBuffer.wrap(eocd).order(ByteOrder.LITTLE_ENDIAN);
        final int cdSize = e.getInt(12), cdOff = e.getInt(16);
        final byte[] central = Arrays.copyOfRange(zip, cdOff, cdOff + cdSize);
        final V2Signer signer = new V2Signer(pem.key, pem.cert);
        try (OutputStream out = new BufferedOutputStream(new FileOutputStream(args[2]))) {
            final V2Signer.Section1 s = signer.begin(out, cdOff);
            // Odd-sized writes, so chunk boundaries fall inside a write.
            for (int p = 0; p < cdOff; ) {
                final int n = Math.min(cdOff - p, 77777);
                s.write(zip, p, n);
                p += n;
            }
            s.finish(central, eocd);
        }
        System.out.println("SIGNED " + Files.size(Path.of(args[2])));
    }
}
