// Real JNI preparation, synthetic dumps and a disposable installer session.
package dev.okarina.builder;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Map;

final class InstallerTest extends Installer {
    private static long id;
    private static final byte[] KEY = {1};
    private static final byte[][] OTHER = {{2}};
    private String events = "";
    private Pending pending;
    private Path change;
    private String fail = "";

    @Override protected void checked(Dump.Prepared dump) {
        if (dump.elf.length == 0) throw new AssertionError("empty ELF");
        events += "checked ";
    }

    @Override protected void refused(Dump.Result result) {
        events += "refused ";
    }

    @Override protected void ask() {
        events += "ask ";
    }

    @Override protected Session stage(Dump.Prepared dump) throws IOException {
        events += "stage ";
        if (change != null) Files.write(change, new byte[0]);
        if (fail.equals("stage")) throw new IOException("write failed");
        return new Session() {
            @Override public void commit() throws IOException {
                events += "commit ";
                if (fail.equals("commit")) throw new IOException("commit failed");
            }

            @Override public void abandon() {
                events += "abandon ";
            }
        };
    }

    @Override protected void uninstall(Pending session) throws IOException {
        events += "uninstall ";
        if (fail.equals("uninstall")) throw new IOException("dialog failed");
        pending = session;
    }

    private void start(Path rom, String cmd, byte[][] signers) throws Exception {
        final Map<String, String> x = Map.of("request", Long.toString(++id), "cmd", cmd, "rom", rom.toString());
        final Path work = rom.resolveSibling("work");
        try {
            run(BuildRequest.parse(x::get), InstallDecision.decide(KEY, signers), work.toFile());
        } catch (IOException e) {
            events += "error ";
        }
        if (Files.exists(work.resolve("code.elf"))) throw new AssertionError("ELF left behind");
    }

    private void expect(String expected) {
        if (!events.trim().equals(expected)) throw new AssertionError("expected " + expected + ", got " + events);
        events = "";
    }

    public static void main(String[] args) throws Exception {
        final Path dir = Path.of(args[0]), good = dir.resolve("aqee.cci"), copy = dir.resolve("selected.cci");
        final InstallerTest t = new InstallerTest();
        Files.write(dir.resolve("empty.cci"), new byte[0]);
        Files.write(dir.resolve("short.cci"), java.util.Arrays.copyOf(Files.readAllBytes(good), 512));
        for (String cmd : new String[] {"build", "reinstall"}) {
            t.start(dir.resolve("missing.cci"), cmd, OTHER);
            t.expect("error");
            for (String name : new String[] {"empty", "short", "foreign", "otherbuild", "encrypted", "badmerkle"}) {
                t.start(dir.resolve(name + ".cci"), cmd, OTHER);
                t.expect("refused");
            }
        }
        t.start(good, "build", null);
        t.expect("checked stage commit");
        t.start(good, "build", new byte[][] {KEY});
        t.expect("checked stage commit");

        Files.copy(good, copy);
        t.start(copy, "build", OTHER);
        t.expect("checked ask");
        Files.write(copy, new byte[0]);
        t.start(copy, "reinstall", OTHER);
        t.expect("refused");
        Files.write(copy, Files.readAllBytes(good));
        t.change = copy;
        t.start(copy, "reinstall", OTHER);
        t.expect("checked stage abandon error");
        t.change = null;
        t.start(good, "reinstall", OTHER);
        t.pending.cancel();
        t.expect("checked stage uninstall abandon");
        Files.write(copy, Files.readAllBytes(good));
        t.start(copy, "reinstall", OTHER);
        Files.delete(copy);
        t.pending.install();
        t.expect("checked stage uninstall commit");

        t.fail = "stage";
        t.start(good, "reinstall", OTHER);
        t.expect("checked stage error");
        t.fail = "uninstall";
        t.start(good, "reinstall", OTHER);
        t.expect("checked stage uninstall abandon error");
        t.fail = "commit";
        t.start(good, "build", null);
        t.expect("checked stage commit abandon error");
        System.out.println("PASS installer");
    }
}
