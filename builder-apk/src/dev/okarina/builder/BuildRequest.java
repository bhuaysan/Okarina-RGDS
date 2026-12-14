// One build the driver asks for, without a screen (ROADMAP item 155 step 3; step 4's screens will
// make the same request). The app reads it from an intent's string extras:
//   request   a number larger than every request this builder has run (the driver passes the
//             time in ms): the trigger is one-shot, see fresh()
//   cmd       build      build and install; on a key mismatch report "reinstall needed" and stop
//             reinstall  as build, but on a key mismatch uninstall the game first (saves kept)
//   rom       the player's decrypted dump (D7)
//   romfs     optional, its RomFS range, "<offset>:<size>" (decimal or 0x hex), as tools/run-guest.sh's --romfs
//   elf       optional, the game's code.elf made from the dump on the PC
//             romfs and elf come together or not at all: without them the builder checks the dump
//             and makes both itself (Dump, the request the screens make; step 4)
//   settings  optional, "key=value,key=value": settings.properties' values over the defaults
//
// Why one-shot by a number and not by the intent: Android re-creates an activity with the intent
// that first started it after its process was killed - an app-op change does that - and spike
// S36's prototype then ran an old build again. The app writes a request's number as "last run"
// before the build starts (synchronously), and runs only a request whose number is larger, so a
// re-delivered or repeated intent never builds twice, even after a crash mid-build.
package dev.okarina.builder;

import java.nio.charset.StandardCharsets;
import java.util.LinkedHashMap;
import java.util.Map;

public final class BuildRequest {
    public enum Command {
        BUILD, REINSTALL
    }

    /** The intent's string extras (Intent.getStringExtra on the device, a map in tests). */
    public interface Extras {
        String get(String name);
    }

    public final long id;
    public final Command command;
    public final String rom, elf;  // elf null: the builder reads code.elf and the range from the dump
    public final long romfsOffset, romfsSize;
    public final byte[] settings;

    private BuildRequest(long id, Command command, String rom, long romfsOffset, long romfsSize, String elf,
                         byte[] settings) {
        this.id = id;
        this.command = command;
        this.rom = rom;
        this.romfsOffset = romfsOffset;
        this.romfsSize = romfsSize;
        this.elf = elf;
        this.settings = settings;
    }

    /** Whether a request numbered id may run after the request numbered lastRun ran (0: none yet). */
    public static boolean fresh(long id, long lastRun) {
        return id > lastRun;
    }

    /** The request in x, or null if x holds no request extra (an intent that asks for nothing). */
    public static BuildRequest parse(Extras x) throws ApkException {
        final String req = x.get("request");
        if (req == null) return null;
        final long id = number("request", req);
        if (id <= 0) throw new ApkException("request " + req + " is not a positive number");
        final String cmd = need(x, "cmd");
        final Command c;
        if (cmd.equals("build")) {
            c = Command.BUILD;
        } else if (cmd.equals("reinstall")) {
            c = Command.REINSTALL;
        } else {
            throw new ApkException("cmd " + cmd + " is neither build nor reinstall");
        }
        final String range = x.get("romfs"), elf = x.get("elf");
        final boolean noRange = range == null || range.isEmpty(), noElf = elf == null || elf.isEmpty();
        if (noRange != noElf) throw new ApkException("the request has " + (noElf ? "romfs but no elf" : "elf but no romfs")
                + ": give both, or neither to have the builder read the dump itself");
        if (noRange) return new BuildRequest(id, c, need(x, "rom"), 0, 0, null, settings(x.get("settings")));
        final int colon = range.indexOf(':');
        if (colon < 0) throw new ApkException("romfs " + range + " is not <offset>:<size>");
        final long off = number("romfs offset", range.substring(0, colon));
        final long size = number("romfs size", range.substring(colon + 1));
        if (off < 0 || size <= 0) throw new ApkException("romfs " + range + " is not a range of the dump");
        return new BuildRequest(id, c, need(x, "rom"), off, size, elf, settings(x.get("settings")));
    }

    // settings.properties as the PC builder writes it (builder/oot3d_builder/settings.py): the same
    // keys in the same order, its defaults (D46/D47: 2x, 4:3 with the 1:1 HUD, aim by motion on,
    // counter hidden, sound always on) and its ranges; the app (Settings.java) refuses any other.
    static final String[] KEYS = {"native", "lever", "audio", "gyro", "gyrosens", "gyroinvert", "counter", "lang"};
    static final long[] DEFAULTS = {2, 24, 1, 1, 100, 0, 0, 0};

    static boolean allowed(String key, long v) {
        switch (key) {
            case "native": return v >= 0 && v <= 2;        // 0 the 3DS size, 1 the panel's, 2 twice
            case "lever": return v == 0 || v == 24;        // 8 panel + 16 1:1 HUD, both or none
            case "audio": return v == 1;                   // no setting: sound is always on
            case "gyro": case "counter": return v == 0 || v == 1;
            case "gyrosens": return v >= 1 && v <= 1000;
            case "gyroinvert": return v >= 0 && v <= 3;    // none, yaw, pitch, both
            case "lang": return v >= 0 && v <= 5;          // 0 the device's, 1-5 EN FR DE IT ES
            default: return false;
        }
    }

    /** settings.properties' bytes: the defaults, with spec's "key=value,..." over them. */
    public static byte[] settings(String spec) throws ApkException {
        final Map<String, Long> v = new LinkedHashMap<>();
        for (int i = 0; i < KEYS.length; i++) v.put(KEYS[i], DEFAULTS[i]);
        if (spec != null && !spec.isEmpty()) {
            for (String pair : spec.split(",", -1)) {
                final int eq = pair.indexOf('=');
                final String key = eq < 0 ? pair : pair.substring(0, eq);
                if (eq < 0 || !v.containsKey(key)) throw new ApkException("setting " + pair + " is not one of " + String.join(", ", KEYS) + " = <number>");
                final long n = number("setting " + key, pair.substring(eq + 1));
                if (!allowed(key, n)) throw new ApkException("setting " + key + "=" + n + " is out of its range");
                v.put(key, n);
            }
        }
        final StringBuilder s = new StringBuilder("# Okarina RGDS settings, written by the builder APK\n");
        for (Map.Entry<String, Long> e : v.entrySet()) s.append(e.getKey()).append('=').append(e.getValue()).append('\n');
        return s.toString().getBytes(StandardCharsets.US_ASCII);
    }

    /**
     * A settings file's text (the settings screen writes the builder's files/settings.properties,
     * Settings.fileText: comment, then key=value lines) as a request's settings extra,
     * "key=value,...": comments and blank lines dropped, nothing else changed - settings() judges it.
     */
    public static String specFrom(String text) {
        final StringBuilder s = new StringBuilder();
        for (String line : text.split("\n", -1)) {
            final String l = line.trim();
            if (l.isEmpty() || l.startsWith("#")) continue;
            if (s.length() > 0) s.append(',');
            s.append(l);
        }
        return s.toString();
    }

    private static String need(Extras x, String name) throws ApkException {
        final String s = x.get(name);
        if (s == null || s.isEmpty()) throw new ApkException("the request has no " + name);
        return s;
    }

    private static long number(String what, String s) throws ApkException {
        try {
            return Long.decode(s.trim());
        } catch (NumberFormatException e) {
            throw new ApkException(what + " " + s + " is not a number");
        }
    }
}
