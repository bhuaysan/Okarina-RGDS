// Host test of app/src/dev/okarina/app/SharedFolder.java (ROADMAP item 160, D61): the one-time
// move of the shared folder OoT3D-Native/ to Okarina-RGDS/ on real directories of the host's file
// system, under a fresh root per case (the argument). Last line "PASS shared-folder".
package dev.okarina.app;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

public final class SharedFolderTest {
    private static int failures;

    private static void check(boolean ok, String what) {
        if (ok) return;
        System.out.println("FAIL " + what);
        ++failures;
    }

    private static void write(File f, String text) throws IOException {
        f.getParentFile().mkdirs();
        Files.write(f.toPath(), text.getBytes(StandardCharsets.UTF_8));
    }

    private static String read(File f) throws IOException {
        return f.isFile() ? new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8) : null;
    }

    private static File root(File base, String name) {
        final File r = new File(base, name);
        check(r.mkdirs(), "the case's root " + r + " cannot be made");
        return r;
    }

    public static void main(String[] args) throws IOException {
        final File base = new File(args[0]);
        check(SharedFolder.NAME.equals("Okarina-RGDS") && SharedFolder.OLD_NAME.equals("OoT3D-Native"),
              "the two names");
        check(GameImport.FOLDER.equals(SharedFolder.NAME), "the import's folder is the shared one");

        // Neither folder: nothing is made (the callers make Okarina-RGDS/ as before).
        File r = root(base, "neither");
        check(SharedFolder.settle(r) == SharedFolder.Outcome.NONE, "neither: NONE");
        check(r.list().length == 0, "neither: nothing made");

        // Only the old one: renamed, its files (saves, states, logs, the ROM) all there, the old
        // name gone; the same inode, so a move and not a copy.
        r = root(base, "old");
        final File old = new File(r, "OoT3D-Native"), now = new File(r, "Okarina-RGDS");
        write(new File(old, "saves/savedata/save00.bin"), "save");
        write(new File(old, "states/quick/renderer.bin"), "state");
        write(new File(old, "logs/20261209-120000.txt"), "log");
        write(new File(old, "game.cci"), "rom");
        final Object inode = Files.getAttribute(old.toPath(), "unix:ino");
        check(SharedFolder.settle(r) == SharedFolder.Outcome.MOVED, "old only: MOVED");
        check(!old.exists(), "old only: the old name is gone");
        check("save".equals(read(new File(now, "saves/savedata/save00.bin")))
              && "state".equals(read(new File(now, "states/quick/renderer.bin")))
              && "log".equals(read(new File(now, "logs/20261209-120000.txt")))
              && "rom".equals(read(new File(now, "game.cci"))),
              "old only: every file under the new name with its contents");
        check(inode.equals(Files.getAttribute(now.toPath(), "unix:ino")), "old only: renamed, not copied");
        // A second start: nothing left to do.
        check(SharedFolder.settle(r) == SharedFolder.Outcome.CURRENT, "after the move: CURRENT");
        check(SharedFolder.refusal(SharedFolder.Outcome.CURRENT, r, false) == null
              && SharedFolder.refusal(SharedFolder.Outcome.MOVED, r, true) == null
              && SharedFolder.refusal(SharedFolder.Outcome.NONE, r, false) == null,
              "no refusal for NONE, CURRENT, MOVED");

        // Both: nothing merged, moved or deleted, also with an empty new folder (which a rename
        // would replace); refused with both paths named, English and German.
        for (boolean emptyNew : new boolean[] {false, true}) {
            r = root(base, emptyNew ? "both-empty" : "both");
            final File o = new File(r, "OoT3D-Native"), n = new File(r, "Okarina-RGDS");
            write(new File(o, "saves/savedata/save00.bin"), "old save");
            if (emptyNew) check(n.mkdirs(), "both: the empty new folder");
            else write(new File(n, "saves/savedata/save00.bin"), "new save");
            check(SharedFolder.settle(r) == SharedFolder.Outcome.BOTH, "both: BOTH (empty new " + emptyNew + ")");
            check("old save".equals(read(new File(o, "saves/savedata/save00.bin"))), "both: the old save kept");
            check(emptyNew ? n.isDirectory() && n.list().length == 0
                           : "new save".equals(read(new File(n, "saves/savedata/save00.bin"))),
                  "both: the new folder as it was (empty new " + emptyNew + ")");
            for (boolean de : new boolean[] {false, true}) {
                final String why = SharedFolder.refusal(SharedFolder.Outcome.BOTH, r, de);
                check(why != null && why.contains(o.getPath()) && why.contains(n.getPath()),
                      "both: the refusal names both paths (" + (de ? "de" : "en") + "): " + why);
            }
        }
        // A file under the new name counts as there: never replaced.
        r = root(base, "file-new");
        write(new File(r, "OoT3D-Native/saves/savedata/save00.bin"), "old save");
        write(new File(r, "Okarina-RGDS"), "a file");
        check(SharedFolder.settle(r) == SharedFolder.Outcome.BOTH
              && "a file".equals(read(new File(r, "Okarina-RGDS")))
              && "old save".equals(read(new File(r, "OoT3D-Native/saves/savedata/save00.bin"))),
              "a file under the new name: BOTH, both kept");

        // The rename fails (the root not writable): refused, the old folder whole, no new one.
        r = root(base, "readonly");
        write(new File(r, "OoT3D-Native/saves/savedata/save00.bin"), "old save");
        check(r.setWritable(false, false), "the read-only root");
        final SharedFolder.Outcome ro = SharedFolder.settle(r);
        r.setWritable(true, false);
        check(ro == SharedFolder.Outcome.FAILED, "a failed rename: FAILED, got " + ro);
        check("old save".equals(read(new File(r, "OoT3D-Native/saves/savedata/save00.bin")))
              && !new File(r, "Okarina-RGDS").exists(), "a failed rename: the old folder whole, no new one");
        for (boolean de : new boolean[] {false, true}) {
            final String why = SharedFolder.refusal(SharedFolder.Outcome.FAILED, r, de);
            check(why != null && why.contains(new File(r, "OoT3D-Native").getPath())
                  && why.contains(new File(r, "Okarina-RGDS").getPath()),
                  "a failed rename: the refusal names both paths (" + (de ? "de" : "en") + "): " + why);
        }
        // A file under the old name is no folder to move: refused, kept.
        r = root(base, "file-old");
        write(new File(r, "OoT3D-Native"), "a file");
        check(SharedFolder.settle(r) == SharedFolder.Outcome.FAILED
              && "a file".equals(read(new File(r, "OoT3D-Native"))) && !new File(r, "Okarina-RGDS").exists(),
              "a file under the old name: FAILED, kept, nothing made");
        check(!SharedFolder.refusal(SharedFolder.Outcome.BOTH, r, true)
                    .equals(SharedFolder.refusal(SharedFolder.Outcome.BOTH, r, false)),
              "the German refusal is German");

        System.out.println(failures == 0 ? "PASS shared-folder" : "FAIL shared-folder: " + failures);
    }
}
