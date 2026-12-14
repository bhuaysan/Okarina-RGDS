// The driver's decisions on the host JVM: install, update or "reinstall needed" (InstallDecision),
// the one-shot request (BuildRequest) and its settings. Usage: DriverTest <settings out> <key A pem>
// <key B pem>: writes the default settings.properties to <settings out> (run.sh compares it with
// the PC builder's), prints "ok:" lines, then "PASS driver".
package dev.okarina.builder;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.HashMap;
import java.util.Map;

final class DriverTest {
    static boolean failed;

    static void check(boolean cond, String what) {
        System.out.println((cond ? "ok:   " : "FAIL: ") + what);
        if (!cond) failed = true;
    }

    interface Body {
        void run() throws Exception;
    }

    static void refuses(String what, String words, Body body) {
        try {
            body.run();
            check(false, what + ": no refusal");
        } catch (Exception e) {
            check(e instanceof ApkException && String.valueOf(e.getMessage()).contains(words),
                  what + " (" + e.getClass().getSimpleName() + ": " + e.getMessage() + ")");
        }
    }

    static BuildRequest.Extras extras(String... kv) {
        final Map<String, String> m = new HashMap<>();
        for (int i = 0; i < kv.length; i += 2) m.put(kv[i], kv[i + 1]);
        return m::get;
    }

    static final String[] GOOD = {"request", "1733700000123", "cmd", "build", "rom", "/storage/emulated/0/Okarina-RGDS/game.cci",
                                  "romfs", "0x2fd800:0x1c00c3f0", "elf", "/data/local/tmp/oot3ds/code.elf"};

    static String[] with(String key, String value) {
        final String[] r = GOOD.clone();
        for (int i = 0; i < r.length; i += 2) {
            if (r[i].equals(key)) {
                r[i + 1] = value;
                return r;
            }
        }
        final String[] longer = java.util.Arrays.copyOf(r, r.length + 2);
        longer[r.length] = key;
        longer[r.length + 1] = value;
        return longer;
    }

    static String[] without(String key) {
        final java.util.List<String> l = new java.util.ArrayList<>();
        for (int i = 0; i < GOOD.length; i += 2) {
            if (!GOOD[i].equals(key)) {
                l.add(GOOD[i]);
                l.add(GOOD[i + 1]);
            }
        }
        return l.toArray(new String[0]);
    }

    public static void main(String[] args) throws Exception {
        final byte[] a = new Pem(Path.of(args[1])).cert, b = new Pem(Path.of(args[2])).cert;

        // InstallDecision: not installed -> install; the builder's certificate -> update;
        // another one, or more than one signer -> reinstall needed; no signer -> refused.
        check(InstallDecision.decide(a, null) == InstallDecision.Action.INSTALL, "not installed: install");
        check(InstallDecision.decide(a, new byte[][] {a.clone()}) == InstallDecision.Action.UPDATE,
              "installed with the builder's certificate: update");
        check(InstallDecision.decide(a, new byte[][] {b}) == InstallDecision.Action.REINSTALL_NEEDED,
              "installed with another certificate (a new key): reinstall needed");
        check(InstallDecision.decide(a, new byte[][] {a, b}) == InstallDecision.Action.REINSTALL_NEEDED,
              "installed with two signers, one the builder's: reinstall needed");
        // The builder's certificate last of two counts no more than first: only a lone signer
        // equal to the builder's is an update, whichever position a check looks at.
        check(InstallDecision.decide(a, new byte[][] {b, a}) == InstallDecision.Action.REINSTALL_NEEDED,
              "installed with two signers, the builder's last: reinstall needed");
        final byte[] flipped = a.clone();
        flipped[flipped.length - 1] ^= 1;
        check(InstallDecision.decide(a, new byte[][] {flipped}) == InstallDecision.Action.REINSTALL_NEEDED,
              "a certificate one bit off: reinstall needed");
        refuses("an installed game without a signer is refused, not guessed", "no signing certificate",
                () -> InstallDecision.decide(a, new byte[0][]));
        check(InstallDecision.REINSTALL_EN.startsWith("The game has to be reinstalled once; your saves are kept.")
              && InstallDecision.REINSTALL_DE.startsWith("Das Spiel muss einmal neu installiert werden; deine Spielstände bleiben erhalten."),
              "the reinstall message in English and German");

        // BuildRequest: the one-shot trigger.
        check(BuildRequest.parse(extras()) == null && BuildRequest.parse(extras("cmd", "build")) == null,
              "an intent without a request number asks for nothing (a re-created activity's empty intent)");
        final BuildRequest r = BuildRequest.parse(extras(GOOD));
        check(r.id == 1733700000123L && r.command == BuildRequest.Command.BUILD && r.romfsOffset == 0x2fd800
              && r.romfsSize == 0x1c00c3f0 && r.rom.endsWith("game.cci") && r.elf.endsWith("code.elf"),
              "a build request parses: number, command, dump, RomFS range, code.elf");
        check(BuildRequest.parse(extras(with("cmd", "reinstall"))).command == BuildRequest.Command.REINSTALL,
              "cmd reinstall parses");
        check(BuildRequest.fresh(r.id, 0) && BuildRequest.fresh(r.id, r.id - 1),
              "a request runs if its number is above the last one run");
        check(!BuildRequest.fresh(r.id, r.id) && !BuildRequest.fresh(r.id, r.id + 1),
              "the same request again (a re-delivered intent) or an older one does not run");
        refuses("cmd other than build/reinstall is refused", "neither build nor reinstall",
                () -> BuildRequest.parse(extras(with("cmd", "install"))));
        refuses("a request number that is no number is refused", "is not a number",
                () -> BuildRequest.parse(extras(with("request", "now"))));
        refuses("request 0 is refused", "not a positive number", () -> BuildRequest.parse(extras(with("request", "0"))));
        for (String k : new String[] {"cmd", "rom"}) {
            refuses("a request without " + k + " is refused", "has no " + k, () -> BuildRequest.parse(extras(without(k))));
        }
        // Step 4: without romfs and elf the builder reads the dump itself; one of them alone is refused.
        final String[] dumpOnly = {"request", "1733700000124", "cmd", "build", "rom", "/storage/emulated/0/Okarina-RGDS/game.cci"};
        final BuildRequest d = BuildRequest.parse(extras(dumpOnly));
        check(d.elf == null && d.romfsOffset == 0 && d.romfsSize == 0 && d.rom.endsWith("game.cci"),
              "a request without romfs and elf parses: the builder reads code.elf and the range from the dump");
        refuses("a request with romfs but no elf is refused", "romfs but no elf", () -> BuildRequest.parse(extras(without("elf"))));
        refuses("a request with elf but no romfs is refused", "elf but no romfs", () -> BuildRequest.parse(extras(without("romfs"))));
        refuses("a RomFS range without its size is refused", "not <offset>:<size>",
                () -> BuildRequest.parse(extras(with("romfs", "0x2fd800"))));
        refuses("an empty RomFS range is refused", "not a range", () -> BuildRequest.parse(extras(with("romfs", "0:0"))));

        // Settings: the PC builder's defaults; values over them; unknown keys and ranges refused.
        final String def = new String(BuildRequest.parse(extras(GOOD)).settings, StandardCharsets.US_ASCII);
        Files.write(Path.of(args[0]), def.getBytes(StandardCharsets.US_ASCII));
        check(def.endsWith("native=2\nlever=24\naudio=1\ngyro=1\ngyrosens=100\ngyroinvert=0\ncounter=0\nlang=0\n"),
              "default settings: native 2, lever 24, audio, gyro on, 100 %, no invert, no counter");
        final String panel = new String(BuildRequest.parse(extras(with("settings", "native=1,gyro=0"))).settings,
                StandardCharsets.US_ASCII);
        check(panel.endsWith("native=1\nlever=24\naudio=1\ngyro=0\ngyrosens=100\ngyroinvert=0\ncounter=0\nlang=0\n"),
              "settings native=1,gyro=0 over the defaults, in the same key order");
        refuses("an unknown setting is refused", "is not one of", () -> BuildRequest.parse(extras(with("settings", "skip=1"))));
        refuses("a setting out of range is refused", "out of its range", () -> BuildRequest.parse(extras(with("settings", "lever=8"))));
        refuses("a setting without a value is refused", "is not one of", () -> BuildRequest.parse(extras(with("settings", "native"))));
        refuses("sound off is refused (no setting)", "out of its range", () -> BuildRequest.parse(extras(with("settings", "audio=0"))));

        if (failed) System.exit(1);
        System.out.println("PASS driver");
    }
}
