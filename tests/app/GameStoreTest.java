package dev.okarina.app;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;

public final class GameStoreTest {
    public static void main(String[] args) throws IOException {
        Path root = Files.createTempDirectory(Path.of(args[0]), "game-store");
        GameStore store = new GameStore(root.toFile());
        Path live = root.resolve("game"), old = root.resolve("game.previous");
        Path next = store.staging.toPath();
        Files.createDirectory(next);
        Files.writeString(next.resolve("stamp"), "one");
        store.publish();
        Files.createDirectory(next);
        Files.writeString(next.resolve("romfs.bin.part"), "unfinished");
        try {
            store.publish();
            throw new AssertionError("an unfinished import replaced the live game");
        } catch (IOException expected) {
            if (!Files.readString(live.resolve("stamp")).equals("one")) throw expected;
        }
        Files.move(live, old);
        store.recover();
        if (!Files.readString(live.resolve("stamp")).equals("one"))
            throw new AssertionError("interrupted rename lost the live game");
        Files.delete(next.resolve("romfs.bin.part"));
        Files.writeString(next.resolve("stamp"), "two");
        store.publish();
        if (Files.exists(old) || !Files.readString(live.resolve("stamp")).equals("two"))
            throw new AssertionError("replacement did not finish");
        Files.createDirectory(old);
        Files.writeString(old.resolve("stamp"), "one");
        store.recover();
        if (Files.exists(old) || !Files.readString(live.resolve("stamp")).equals("two"))
            throw new AssertionError("cleanup after publication failed");
    }
}
