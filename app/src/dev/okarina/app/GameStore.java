package dev.okarina.app;

import java.io.File;
import java.io.IOException;

// The guest requires files/game. Only swap a fully stamped import into
// that location. Shared saves and states never enter this directory.
final class GameStore {
    private final File game, previous;
    final File staging;

    GameStore(File files) {
        game = new File(files, "game");
        previous = new File(files, "game.previous");
        staging = new File(files, "game.next");
    }

    void recover() throws IOException {
        if (previous.exists() && !game.exists() && !previous.renameTo(game))
            throw new IOException("Cannot restore " + game);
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
