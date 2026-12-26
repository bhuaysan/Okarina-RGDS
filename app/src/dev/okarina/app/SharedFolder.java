// The player's folder in shared storage: the ROM, saves/,
// states/ and logs/ live in <storage root>/Okarina-RGDS. Until D61 (owner 2026-12-09) it was
// OoT3D-Native; the first start of the game app or of the builder after the update moves the old
// folder once, so the player's saves stay. Without android.*, so tests/app/SharedFolderTest.java
// runs the rule on the host; Main.java (the game) and BuilderScreen.java (the builder APK, which
// compiles this file in) call it before they touch the folder, whichever starts first.
//
// The rule (owner 2026-12-09, item 160):
// - only the old folder exists: rename it to the new name, one rename(2) on the same volume
//   (File.renameTo), never a copy and a delete;
// - both exist: nothing is merged, moved or deleted; the start is refused, naming both paths;
// - the rename fails: the same refusal, nothing deleted;
// - neither exists, or only the new one: nothing to do (the callers make the folder as before).
// A race with a second app between the check and the rename loses nothing: rename(2) onto a
// directory that is not empty fails (ENOTEMPTY), onto a file fails (ENOTDIR), and only an empty
// directory would be replaced (docs/reference/rename(2) - Linux man-pages 6.19.txt: "newpath
// must either not exist, or it must specify an empty directory"; ENOTEMPTY, ENOTDIR).
// ASSUMPTION: File.renameTo is one rename(2) of the two paths on Android (and on the host JVM the
// test runs on) and returns false when it fails; flips if a device run logs "folder: MOVED" with
// the old folder still present, or a partial copy under the new name.
package dev.okarina.app;

import java.io.File;
import java.util.LinkedHashMap;
import java.util.Map;

public final class SharedFolder {
    private SharedFolder() {
    }

    /** The folder's name under the shared storage's root. */
    public static final String NAME = "Okarina-RGDS";
    /** Its name before D61, moved once by settle(). */
    public static final String OLD_NAME = "OoT3D-Native";

    // Keep only the volume ID in preferences. Resolve it against Android's
    // current mounts on each scan and again before starting the game.
    static final class Volumes {
        static final String INTERNAL = "internal";
        private final Map<String, File> roots = new LinkedHashMap<>();

        Volumes(File primary) {
            roots.put(INTERNAL, primary);
        }

        void addCard(String uuid, File root) {
            if (uuid != null && !uuid.isEmpty() && root != null && !roots.containsValue(root))
                roots.putIfAbsent(uuid, root);
        }

        String[] ids() { return roots.keySet().toArray(new String[0]); }

        File resolve(String id) {
            // Ask on the first launch with a card. Never silently substitute
            // internal storage for a remembered card that is missing.
            if (id == null && roots.size() == 1) return roots.get(INTERNAL);
            return roots.get(id);
        }
    }

    /** What settle() found or did. */
    public enum Outcome {
        NONE,     // neither folder: nothing done
        CURRENT,  // the new folder is there (and no old one): nothing done
        MOVED,    // the old folder was renamed to the new name now
        BOTH,     // both exist: refused, nothing touched
        FAILED    // the rename failed: refused, nothing deleted
    }

    /** Applies the rule under root (the shared storage's root). */
    public static Outcome settle(File root) {
        final File old = new File(root, OLD_NAME), now = new File(root, NAME);
        // exists() and not isDirectory(): anything at either name counts, so a file named like
        // the new folder is never replaced and a file named like the old one is never moved.
        final boolean hasOld = old.exists(), hasNew = now.exists();
        if (!hasOld) return hasNew ? Outcome.CURRENT : Outcome.NONE;
        if (hasNew) return Outcome.BOTH;
        if (!old.isDirectory()) return Outcome.FAILED;
        return old.renameTo(now) ? Outcome.MOVED : Outcome.FAILED;
    }

    /** After settle(), create the import folder if missing. A null listing means
     * the folder is unavailable, distinct from an empty first-run folder. */
    static String[] listForImport(File folder) {
        if (!folder.isDirectory() && !folder.mkdir() && !folder.isDirectory()) return null;
        return folder.list();
    }

    /** The refusal for BOTH or FAILED, naming both paths; null for the other outcomes. */
    public static String refusal(Outcome o, File root, boolean de) {
        final String old = new File(root, OLD_NAME).getPath(), now = new File(root, NAME).getPath();
        switch (o) {
            case BOTH:
                return de ? "Es gibt zwei Ordner für deine Dateien: " + old + " (der alte Name) und "
                            + now + ". Okarina RGDS führt sie nicht zusammen und löscht nichts. "
                            + "Verschiebe, was du behalten willst, aus " + old + " nach " + now
                            + ", entferne " + old + " und starte erneut."
                          : "There are two folders for your files: " + old + " (the old name) and "
                            + now + ". Okarina RGDS does not merge them and deletes nothing. Move "
                            + "what you want to keep from " + old + " into " + now + ", remove "
                            + old + ", then start again.";
            case FAILED:
                return de ? "Der Ordner " + old + " ließ sich nicht in " + now + " umbenennen. "
                            + "Nichts wurde gelöscht. Benenne ihn selbst um (etwa mit einem "
                            + "Dateimanager) und starte erneut."
                          : "The folder " + old + " could not be renamed to " + now + ". Nothing "
                            + "was deleted. Rename it yourself (for example with a file manager), "
                            + "then start again.";
            default:
                return null;
        }
    }
}
