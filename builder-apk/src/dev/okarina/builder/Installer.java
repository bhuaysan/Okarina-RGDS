// One request. Only the staged session survives Android's uninstall dialog.
package dev.okarina.builder;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.nio.file.attribute.BasicFileAttributes;
import java.util.Arrays;
import java.util.Objects;

public abstract class Installer {
    public interface Session {
        void commit() throws IOException;
        void abandon();
    }

    /** Android returns asynchronously. Consume a staged session at most once. */
    public static final class Pending {
        private Session session;

        private Pending(Session session) {
            this.session = session;
        }

        public synchronized void cancel() {
            if (session == null) return;
            final Session staged = session;
            session = null;
            staged.abandon();
        }

        public synchronized void install() throws IOException {
            if (session == null) throw new IOException("the install session has already ended");
            try {
                session.commit();
                session = null;
            } finally {
                cancel();
            }
        }
    }

    protected abstract void checked(Dump.Prepared dump);
    protected abstract void refused(Dump.Result result);
    protected abstract void ask();
    protected abstract Session stage(Dump.Prepared dump) throws Exception;
    protected abstract void uninstall(Pending pending) throws Exception;

    public final void run(BuildRequest r, InstallDecision.Action action, File work) throws Exception {
        final boolean replace = action == InstallDecision.Action.REINSTALL_NEEDED;
        // A confirmed request checks again: the player can replace the file while deciding.
        // Even the driver's explicit ELF/range must not bypass validation on a reinstall.
        final Path path = Paths.get(r.rom);
        final BasicFileAttributes before = replace ? Files.readAttributes(path, BasicFileAttributes.class) : null;
        final Dump.Prepared dump = replace || r.elf == null ? Dump.prepare(r.rom, work, r.id) : null;
        if (dump != null && !dump.result.ok()) {
            refused(dump.result);
            return;
        }
        if (replace && r.elf != null && (r.romfsOffset != dump.result.romfsOffset
                || r.romfsSize != dump.result.romfsSize || !Arrays.equals(dump.elf, Files.readAllBytes(Paths.get(r.elf))))) {
            throw new ApkException("the supplied ELF or RomFS range does not match the dump");
        }
        if (dump != null) checked(dump);
        if (replace && r.command == BuildRequest.Command.BUILD) {
            unchanged(path, before);
            ask();
            return;
        }

        final Pending pending = new Pending(stage(dump));
        if (!replace) {
            pending.install();
            return;
        }
        try {
            unchanged(path, before);
            uninstall(pending);
        } catch (Throwable t) {
            pending.cancel();
            throw t;
        }
    }

    private static void unchanged(Path path, BasicFileAttributes before) throws IOException {
        final BasicFileAttributes now = Files.readAttributes(path, BasicFileAttributes.class);
        if (now.size() != before.size() || !now.lastModifiedTime().equals(before.lastModifiedTime())
                || !Objects.equals(now.fileKey(), before.fileKey())) {
            throw new ApkException("the dump changed during the build; try again");
        }
    }
}
