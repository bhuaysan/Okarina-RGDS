// Test driver: one build by the core on the host JVM, written to a file through one stream.
// Usage: HostBuild <template.apk> <settings.properties> <code.elf> <rom> <romfs offset> <romfs size>
//                  <key.pem> <out.apk> [<icon.png>]
// Prints "BUILT <bytes> crc <ms> plan <ms> write <ms>"; fails if the file is not plan's size().
package dev.oot3dnative.builder;

import java.io.BufferedOutputStream;
import java.io.FileOutputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.Path;

final class HostBuild {
    public static void main(String[] args) throws Exception {
        final Pem pem = new Pem(Path.of(args[6]));
        final GameApk.Source romfs = new GameApk.FileRange(args[3], Long.decode(args[4]), Long.decode(args[5]));
        long t = System.nanoTime();
        final long crc = GameApk.crc32(romfs);
        final long crcMs = (System.nanoTime() - t) / 1000000;
        t = System.nanoTime();
        final GameApk apk = GameApk.plan(Files.readAllBytes(Path.of(args[0])), Files.readAllBytes(Path.of(args[1])),
                Files.readAllBytes(Path.of(args[2])), romfs, crc,
                args.length > 8 ? Files.readAllBytes(Path.of(args[8])) : null, new V2Signer(pem.key, pem.cert));
        final long planMs = (System.nanoTime() - t) / 1000000;
        t = System.nanoTime();
        try (OutputStream out = new BufferedOutputStream(new FileOutputStream(args[7]), 1 << 16)) {
            apk.write(out);
        }
        final long writeMs = (System.nanoTime() - t) / 1000000;
        final long size = Files.size(Path.of(args[7]));
        if (size != apk.size()) {
            System.out.println("FAIL: wrote " + size + " bytes, size() promised " + apk.size());
            System.exit(1);
        }
        System.out.println("BUILT " + size + " crc " + crcMs + " plan " + planMs + " write " + writeMs);
    }
}
