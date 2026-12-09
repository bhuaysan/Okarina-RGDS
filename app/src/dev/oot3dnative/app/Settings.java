// The app's defaults from assets/settings.properties (ROADMAP item 138, docs/builder.md), or in
// the shell without one from files/settings.properties, which the settings screen writes (item
// 144 slice 4): the keys are the intent extras' names (Main.java), and a value comes from, in
// this order, the intent extra, the file, today's constant. No Android classes here, so tests/app/SettingsTest.java runs
// it on the host.
// A value in the file that is not a whole number, is out of its range or has a name no extra has
// is refused by name (Refused); it is never replaced by the default. An extra stays as lenient as
// it always was (native: any other value is 1x), only its type is checked.
package dev.oot3dnative.app;

import java.util.Map;
import java.util.Properties;

final class Settings {
    static final class Refused extends Exception {
        private static final long serialVersionUID = 1L;

        Refused(String why) {
            super(why);
        }
    }

    // name, default (today's constant; -1: the native side decides, resolve_lever/resolve_native),
    // the file's smallest and largest value.
    private static final String[] KEYS = {"native", "lever", "audio", "gyro", "gyrosens",
                                          "gyroinvert", "counter"};
    private static final int[] DEFAULT = {-1, -1, 1, 1, 100, 0, 0};
    private static final int[] MIN = {0, 0, 0, 0, 1, 0, 0};
    private static final int[] MAX = {2, 255, 1, 1, 1000, 3, 1};

    static final String EXTRA = "extra", FILE = "file", FALLBACK = "default";

    private final int[] value = new int[KEYS.length];
    private final String[] source = new String[KEYS.length];

    private Settings() {
    }

    private static int index(String key) {
        for (int i = 0; i < KEYS.length; ++i) if (KEYS[i].equals(key)) return i;
        throw new IllegalArgumentException(key);
    }

    // extras: the intent's extras by name (null: none); file: the properties file (null: none).
    static Settings resolve(Map<String, Object> extras, Properties file) throws Refused {
        if (file != null) {
            for (String name : file.stringPropertyNames()) {
                boolean known = false;
                for (String k : KEYS) known |= k.equals(name);
                if (!known) {
                    throw new Refused("settings.properties: \"" + name + "\" is not a setting");
                }
            }
        }
        final Settings s = new Settings();
        for (int i = 0; i < KEYS.length; ++i) {
            final String k = KEYS[i];
            final Object e = extras == null ? null : extras.get(k);
            if (e != null) {
                if (!(e instanceof Integer)) {
                    throw new Refused("extra " + k + " is not a whole number: " + e);
                }
                s.value[i] = (Integer) e;
                s.source[i] = EXTRA;
            }
            // The file's value is checked even when an extra overrides it: a bad file is bad
            // whichever extra is given.
            final String f = file == null ? null : file.getProperty(k);
            if (f != null) {
                final int v = parse(k, f, MIN[i], MAX[i]);
                if (e == null) {
                    s.value[i] = v;
                    s.source[i] = FILE;
                }
            }
            if (s.source[i] == null) {
                s.value[i] = DEFAULT[i];
                s.source[i] = FALLBACK;
            }
        }
        return s;
    }

    private static int parse(String key, String text, int min, int max) throws Refused {
        final int v;
        try {
            v = Integer.parseInt(text.trim());
        } catch (NumberFormatException x) {
            throw new Refused("settings.properties: " + key + " = \"" + text
                              + "\" is not a whole number");
        }
        if (v < min || v > max) {
            throw new Refused("settings.properties: " + key + " = " + v + " is not in " + min
                              + " to " + max);
        }
        return v;
    }

    int get(String key) {
        return value[index(key)];
    }

    String from(String key) {
        return source[index(key)];
    }

    // One line for logcat: every setting with where it came from.
    String describe() {
        final StringBuilder b = new StringBuilder("settings:");
        for (int i = 0; i < KEYS.length; ++i) {
            b.append(' ').append(KEYS[i]).append(' ').append(value[i]).append(" (")
                    .append(source[i]).append(')');
        }
        return b.toString();
    }

    // --- The settings screen (ROADMAP item 144 slice 4, SettingsScreen.java) -------------------
    // The screen offers the builder window's settings (docs/builder.md, "Settings"): resolution,
    // 4:3, aim by motion with its sensitivity (10-300 % in steps of 5, the window's slider) and
    // inversion, the frame counter; sound is always on (audio 1). What it writes is a whole file:
    // all seven keys, so no key falls back to a constant behind the player's back.
    static final int SENS_MIN = 10, SENS_MAX = 300, SENS_STEP = 5;
    // The lever with 4:3 on (D47: the top on the whole panel, its 2D draws at 1:1) and off.
    static final int LEVER_ASPECT = 24, LEVER_LETTERBOX = 0;

    // The resolution the screen shows: native 2 (2x) or 1 (Panel); -1 (the native side's default,
    // D46) is 2x; anything else is 1x (0, as app.cpp resolve_native reads it).
    int resolution() {
        final int n = get("native");
        return n < 0 ? 2 : (n == 1 || n == 2) ? n : 0;
    }

    // 4:3 is on when the lever has bit 3 (the top on the whole panel), or is the default (-1: 24).
    boolean aspect() {
        final int l = get("lever");
        return l < 0 || (l & 8) != 0;
    }

    // The sensitivity on the screen's scale: clamped to 10-300, snapped to steps of 5.
    int sensitivity() {
        final int v = Math.max(SENS_MIN, Math.min(SENS_MAX, get("gyrosens")));
        return Math.round(v / (float) SENS_STEP) * SENS_STEP;
    }

    // The screen's choices left to right: the resolution's segments 2x, Panel, 3DS (native 2, 1, 0).
    static final int[] RESOLUTIONS = {2, 1, 0};

    // The gamepad on a setting's row (docs/builder.md "The look on the device"): left/right move a
    // choice one place (dir -1, +1) and stop at its ends; A moves it one place right and wraps.
    static int step(int index, int count, int dir, boolean wrap) {
        final int i = index + dir;
        if (wrap) return ((i % count) + count) % count;
        return Math.max(0, Math.min(count - 1, i));
    }

    static int resolutionIndex(int resolution) {
        for (int i = 0; i < RESOLUTIONS.length; ++i) {
            if (RESOLUTIONS[i] == resolution) return i;
        }
        return RESOLUTIONS.length - 1;  // resolution() is 0, 1 or 2; 1x is the last
    }

    // The sensitivity's bar: one step of SENS_STEP per press, held within SENS_MIN..SENS_MAX.
    static int sensStep(int sensitivity, int dir) {
        return Math.max(SENS_MIN, Math.min(SENS_MAX, sensitivity + dir * SENS_STEP));
    }

    // files/settings.properties as the screen writes it; resolve() reads it back to these values.
    static String fileText(int resolution, boolean aspect, boolean gyro, int sensitivity,
                           int invert, boolean counter) {
        if (resolution < 0 || resolution > 2 || invert < 0 || invert > 3
                || sensitivity < SENS_MIN || sensitivity > SENS_MAX) {
            throw new IllegalArgumentException("a setting out of the screen's range");
        }
        return "# OoT3D-Native's settings, written by the settings screen on the device\n"
               + "native=" + resolution + "\n"
               + "lever=" + (aspect ? LEVER_ASPECT : LEVER_LETTERBOX) + "\n"
               + "audio=1\n"
               + "gyro=" + (gyro ? 1 : 0) + "\n"
               + "gyrosens=" + sensitivity + "\n"
               + "gyroinvert=" + invert + "\n"
               + "counter=" + (counter ? 1 : 0) + "\n";
    }

    // Whether the code.elf unpacked into files/ is the one this APK carries: `stamp` is what the
    // last unpacking wrote (stampFor), the rest what is true now (the package's update time, the
    // unpacked file's size and CRC-32). A new APK version has a new update time, so it unpacks
    // again; a file cut short or changed does not match its stamp.
    static boolean unpackedCurrent(String stamp, long updateTime, long size, long crc) {
        return stamp != null && stamp.trim().equals(stampFor(updateTime, size, crc));
    }

    static String stampFor(long updateTime, long size, long crc) {
        return updateTime + " " + size + " " + crc;
    }
}
