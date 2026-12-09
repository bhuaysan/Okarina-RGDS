// Test driver: the build the builder APK makes from a dump alone (ROADMAP item 155 step 4): Dump
// checks it through the host's liboot3dbuilder.so (builder-apk/jni/dump.cpp, romcore), makes
// code.elf and the icon, and Dump.plan builds the game with the default settings.
// Usage: HostDumpBuild <template.apk> <rom> <key.pem> <work dir> <out.apk>
//   (java -Djava.library.path=<dir of liboot3dbuilder.so>)
// Prints "BUILT <bytes> icon <yes|no>", or "REFUSED <kind> <detail>" with exit 3.
package dev.oot3dnative.builder;

import java.io.BufferedOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.Path;

final class HostDumpBuild {
    public static void main(String[] args) throws Exception {
        final Pem pem = new Pem(Path.of(args[2]));
        final Dump.Prepared p = Dump.prepare(args[1], new File(args[3]), System.nanoTime());
        if (!p.result.ok()) {
            System.out.println("REFUSED " + p.result.kind + " " + p.result.detail);
            System.exit(3);
        }
        if (new File(args[3], "code.elf").exists()) {
            System.out.println("FAIL: code.elf left behind in the work directory");
            System.exit(1);
        }
        final GameApk apk = Dump.plan(Files.readAllBytes(Path.of(args[0])), GameApk.TEMPLATE_PACKAGE,
                BuildRequest.settings(null), args[1], p, new V2Signer(pem.key, pem.cert));
        try (OutputStream out = new BufferedOutputStream(new FileOutputStream(args[4]), 1 << 16)) {
            apk.write(out);
        }
        System.out.println("BUILT " + Files.size(Path.of(args[4])) + " icon " + (p.iconPng != null ? "yes" : "no"));
    }
}
