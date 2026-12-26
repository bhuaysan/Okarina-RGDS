package dev.okarina.app;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.attribute.BasicFileAttributes;

// The guest requires files/game. Only swap a fully stamped import into
// that location. Shared saves and states never enter this directory.
final class GameStore {
    // Keep this only for the current import. A remembered filename is never
    // enough to authorize removal after a rescan or a card swap.
    static final class Original {
        final File file;
        private final BasicFileAttributes before;

        private Original(File file, BasicFileAttributes before) {
            this.file = file;
            this.before = before;
        }

        static Original capture(File file) {
            try {
                BasicFileAttributes attrs = Files.readAttributes(file.toPath(),
                        BasicFileAttributes.class, LinkOption.NOFOLLOW_LINKS);
                if (attrs.isRegularFile() && attrs.fileKey() != null)
                    return new Original(file, attrs);
            } catch (IOException | SecurityException ignored) {
                // Import can still proceed without offering deletion.
            }
            return null;
        }

        long size() { return before.size(); }

        boolean deleteIfUnchanged() throws IOException {
            Original now = capture(file);
            if (now == null || !before.fileKey().equals(now.before.fileKey())
                    || size() != now.size()
                    || !before.lastModifiedTime().equals(now.before.lastModifiedTime())) return false;
            Files.delete(file.toPath());
            return true;
        }
    }

    final File files;
    private final File game, previous, card;
    final File staging;

    GameStore(File files) {
        this(files, null);
    }

    GameStore(File files, File card) {
        this.files = files;
        this.card = card;
        game = new File(files, "game");
        previous = new File(files, "game.previous");
        staging = new File(files, "game.next");
    }

    // A private link travels with the executable and stamp in the same
    // atomic rename. Only the large read-only RomFS lives on the card.
    // Never use a path read from the card to choose a file to overwrite.
    private File slot(int index) {
        return new File(card, "game-" + index);
    }

    private int activeSlot() throws IOException {
        Path link = new File(game, "romfs.bin").toPath();
        if (!Files.isSymbolicLink(link)) {
            if (!game.exists()) return -1;
            throw new IOException("Missing private SD installation link");
        }
        Path target = Files.readSymbolicLink(link);
        for (int i = 0; i < 2; i++)
            if (new File(slot(i), "romfs.bin").toPath().equals(target)) return i;
        throw new IOException("Installation belongs to another SD card");
    }

    File prepareData() throws IOException {
        if (card == null) return staging;
        File data = slot(activeSlot() == 0 ? 1 : 0);
        if (!data.isDirectory() && !data.mkdirs()) throw new IOException("Cannot create " + data);
        for (String file : new String[] {"romfs.bin", "romfs.bin.part"})
            Files.deleteIfExists(new File(data, file).toPath());
        Path link = new File(staging, "romfs.bin").toPath();
        Files.deleteIfExists(link);
        Files.createSymbolicLink(link, new File(data, "romfs.bin").toPath());
        return data;
    }

    void recover() throws IOException {
        if (previous.exists() && !game.exists() && !previous.renameTo(game))
            throw new IOException("Cannot restore " + game);
        if (card != null && game.isDirectory()) {
            int active = activeSlot();
            if (previous.isDirectory())
                Files.deleteIfExists(new File(slot(1 - active), "romfs.bin").toPath());
        }
        if (previous.isDirectory()) {
            for (String file : new String[] {"romfs.bin", "code.elf", "stamp", "stamp.tmp",
                                            "romfs.bin.part", "code.elf.part"})
                new File(previous, file).delete();
            if (!previous.delete()) throw new IOException("Cannot clean up " + previous);
        }
    }

    void publish() throws IOException {
        if (!new File(staging, "stamp").isFile()) throw new IOException("Missing import stamp");
        recover();
        if (game.exists() && !game.renameTo(previous)) throw new IOException("Cannot move " + game);
        if (!staging.renameTo(game)) {
            recover();
            throw new IOException("Cannot install " + game);
        }
        recover();
    }
}
