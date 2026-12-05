// Host test of app/src/dev/oot3dnative/app/Settings.java (ROADMAP item 138): the value order
// extra > settings.properties > constant, the refusal of a bad value by name, and the stamp that
// decides whether the unpacked code.elf is current. Run by tests/app/run.sh; last line
// "PASS settings" or the first failure and exit 1.
package dev.oot3dnative.app;

import java.util.HashMap;
import java.util.Map;
import java.util.Properties;

public final class SettingsTest {
    private static int failures;

    private static void check(boolean ok, String what) {
        if (ok) return;
        System.out.println("FAIL " + what);
        ++failures;
    }

    private static Properties props(String... kv) {
        final Properties p = new Properties();
        for (int i = 0; i < kv.length; i += 2) p.setProperty(kv[i], kv[i + 1]);
        return p;
    }

    private static String refusal(Map<String, Object> extras, Properties file) {
        try {
            Settings.resolve(extras, file);
            return null;
        } catch (Settings.Refused r) {
            return r.getMessage();
        }
    }

    public static void main(String[] args) throws Exception {
        // No extras, no file: today's constants (-1: the native side decides).
        Settings d = Settings.resolve(null, null);
        check(d.get("native") == -1 && d.get("lever") == -1 && d.get("audio") == 1
                  && d.get("gyro") == 1 && d.get("gyrosens") == 100 && d.get("gyroinvert") == 0
                  && d.get("counter") == 0, "the defaults are not today's constants");
        check(d.from("native").equals("default") && d.from("counter").equals("default"),
              "the defaults do not say default");

        // The file replaces the constant ...
        final Properties file = props("native", "1", "lever", "8", "audio", "0", "gyrosens", " 250 ");
        Settings f = Settings.resolve(new HashMap<>(), file);
        check(f.get("native") == 1 && f.from("native").equals("file"), "native 1 from the file");
        check(f.get("lever") == 8 && f.get("audio") == 0 && f.get("gyrosens") == 250,
              "lever, audio, gyrosens from the file (a value is trimmed)");
        check(f.get("gyro") == 1 && f.from("gyro").equals("default"), "gyro stays the constant");

        // ... and an extra replaces the file, for that key only.
        final Map<String, Object> extras = new HashMap<>();
        extras.put("native", 2);
        extras.put("audio", 1);
        extras.put("place", 3);  // an extra that is no setting is not Settings' business
        Settings e = Settings.resolve(extras, file);
        check(e.get("native") == 2 && e.from("native").equals("extra"), "the extra wins over the file");
        check(e.get("audio") == 1 && e.from("audio").equals("extra"), "audio: the extra wins");
        check(e.get("lever") == 8 && e.from("lever").equals("file"), "lever stays the file's");
        // The extras keep their old leniency: native 7 is passed on (the app reads it as 1x).
        extras.put("native", 7);
        check(Settings.resolve(extras, null).get("native") == 7, "an extra is not range-checked");
        // An extra of another type is refused by name.
        extras.put("lever", "8");
        final String badType = refusal(extras, null);
        check(badType != null && badType.contains("lever"), "a string extra for lever is refused by name");

        // A bad value in the file is refused by name, never defaulted - also under an extra.
        final String[][] bad = {{"native", "3"}, {"native", "two"}, {"native", ""}, {"lever", "-1"},
                                {"lever", "256"}, {"audio", "2"}, {"gyro", "yes"},
                                {"gyrosens", "0"}, {"gyrosens", "1001"}, {"gyrosens", "1.5"},
                                {"gyroinvert", "4"}, {"counter", "-1"}, {"counter", "0x1"}};
        for (String[] b : bad) {
            final String why = refusal(null, props(b[0], b[1]));
            check(why != null && why.contains(b[0]), b[0] + " = \"" + b[1] + "\" is not refused by name");
            final Map<String, Object> over = new HashMap<>();
            over.put(b[0], 1);
            check(refusal(over, props(b[0], b[1])) != null,
                  b[0] + " = \"" + b[1] + "\" is accepted because an extra overrides it");
        }
        final String unknown = refusal(null, props("nativ", "1"));
        check(unknown != null && unknown.contains("nativ"), "an unknown key is not refused by name");
        // The edges that are good.
        check(refusal(null, props("native", "0", "lever", "0", "lever", "255", "gyrosens", "1",
                                  "gyroinvert", "3", "counter", "1")) == null, "good edges refused");
        check(Settings.resolve(null, props("gyrosens", "1000")).get("gyrosens") == 1000, "1000 refused");

        // The unpacked code.elf is current only for the same update time, size and CRC.
        final String stamp = Settings.stampFor(1700000000000L, 123456L, 99L);
        check(Settings.unpackedCurrent(stamp, 1700000000000L, 123456L, 99L), "the stamp does not match itself");
        check(Settings.unpackedCurrent(stamp + "\n", 1700000000000L, 123456L, 99L), "a newline breaks the stamp");
        check(!Settings.unpackedCurrent(stamp, 1700000000001L, 123456L, 99L), "a new APK does not unpack again");
        check(!Settings.unpackedCurrent(stamp, 1700000000000L, 123455L, 99L), "a cut file is current");
        check(!Settings.unpackedCurrent(stamp, 1700000000000L, 123456L, 98L), "a changed file is current");
        check(!Settings.unpackedCurrent(null, 1700000000000L, 123456L, 99L), "no stamp is current");

        // The logcat line names every setting and where it came from.
        final String line = e.describe();
        check(line.contains("native 2 (extra)") && line.contains("lever 8 (file)") && line.contains("gyro 1 (default)"),
              "the settings line: " + line);

        // The settings screen (item 144 slice 4): what a file means on the screen ...
        Settings dflt = Settings.resolve(null, null);
        check(dflt.resolution() == 2 && dflt.aspect() && dflt.sensitivity() == 100,
              "the defaults on the screen are 2x, 4:3 on (D46/D47), 100 %");
        check(Settings.resolve(null, props("native", "0", "lever", "0")).resolution() == 0
                  && !Settings.resolve(null, props("lever", "0")).aspect(),
              "native 0 is 3DS (1x), lever 0 is 4:3 off");
        check(Settings.resolve(null, props("native", "1", "lever", "8")).resolution() == 1
                  && Settings.resolve(null, props("lever", "8")).aspect()
                  && !Settings.resolve(null, props("lever", "16")).aspect(),
              "native 1 is Panel; a lever with bit 3 is 4:3, without it not");
        check(Settings.resolve(null, props("gyrosens", "1")).sensitivity() == 10
                  && Settings.resolve(null, props("gyrosens", "1000")).sensitivity() == 300
                  && Settings.resolve(null, props("gyrosens", "103")).sensitivity() == 105,
              "the CLI's 1-1000 is clamped to 10-300 and snapped to steps of 5");
        // ... and what it writes: all seven keys, read back to the same values, sound on.
        for (int res = 0; res <= 2; ++res)
            for (int inv = 0; inv <= 3; ++inv)
                for (boolean flag : new boolean[] {false, true}) {
                    final Properties w = new Properties();
                    w.load(new java.io.StringReader(
                            Settings.fileText(res, flag, !flag, 10 + 5 * inv, inv, flag)));
                    check(w.stringPropertyNames().size() == 7, "the screen writes all seven keys");
                    final Settings back = Settings.resolve(null, w);
                    check(back.resolution() == res && back.aspect() == flag
                              && (back.get("gyro") != 0) == !flag
                              && back.sensitivity() == 10 + 5 * inv && back.get("gyroinvert") == inv
                              && (back.get("counter") != 0) == flag && back.get("audio") == 1
                              && back.from("native").equals("file"),
                          "the screen's file reads back to its values (" + res + ", " + inv + ")");
                }
        boolean refused = false;
        try {
            Settings.fileText(0, true, true, 301, 0, false);
        } catch (IllegalArgumentException x) {
            refused = true;
        }
        check(refused, "a sensitivity out of the screen's range is not written");

        // The gamepad on the screen's rows: left/right stop at the ends, A wraps.
        check(Settings.step(0, 3, -1, false) == 0 && Settings.step(2, 3, 1, false) == 2
                  && Settings.step(1, 3, 1, false) == 2 && Settings.step(1, 3, -1, false) == 0,
              "left/right move one place and stop at the ends");
        check(Settings.step(2, 3, 1, true) == 0 && Settings.step(3, 4, 1, true) == 0
                  && Settings.step(0, 4, 1, true) == 1 && Settings.step(0, 2, -1, true) == 1,
              "A moves one place right and wraps");
        check(Settings.RESOLUTIONS[Settings.resolutionIndex(2)] == 2
                  && Settings.RESOLUTIONS[Settings.resolutionIndex(1)] == 1
                  && Settings.RESOLUTIONS[Settings.resolutionIndex(0)] == 0
                  && Settings.resolutionIndex(2) == 0 && Settings.resolutionIndex(0) == 2,
              "the resolution's segments are 2x, Panel, 3DS left to right");
        check(Settings.RESOLUTIONS[Settings.step(Settings.resolutionIndex(2), 3, 1, true)] == 1
                  && Settings.RESOLUTIONS[Settings.step(Settings.resolutionIndex(1), 3, 1, true)] == 0
                  && Settings.RESOLUTIONS[Settings.step(Settings.resolutionIndex(0), 3, 1, true)] == 2,
              "A steps the resolution 2x, Panel, 3DS, 2x as the old button did");
        check(Settings.sensStep(100, 1) == 105 && Settings.sensStep(100, -1) == 95
                  && Settings.sensStep(Settings.SENS_MAX, 1) == Settings.SENS_MAX
                  && Settings.sensStep(Settings.SENS_MIN, -1) == Settings.SENS_MIN,
              "the bar moves 5 % a press within 10-300");

        if (failures != 0) System.exit(1);
        System.out.println("PASS settings");
    }
}
