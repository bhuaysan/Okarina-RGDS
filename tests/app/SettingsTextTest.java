// Host test of app/src/dev/okarina/app/SettingsText.java (ROADMAP item 144 slice 4): every
// word exists in both languages, the labels by value. With "dump" it prints the words that are
// the builder window's as "<lang>\t<key>\t<text>" for tests/app/check-settings-words.py.
package dev.okarina.app;

public final class SettingsTextTest {
    public static void main(String[] args) {
        if (args.length == 1 && args[0].equals("dump")) {
            for (boolean de : new boolean[] {false, true})
                for (String k : SettingsText.FROM_GUI)
                    System.out.println((de ? "de" : "en") + "\t" + k + "\t" + SettingsText.get(k, de));
            return;
        }
        int failures = 0;
        final String[] own = {"title", "on", "off", "done", "next_start", "next_build", "builder_defaults", "not_saved",
                              "resolution_help", "resolution_help_dds", "aspect_help"};
        for (String[] keys : new String[][] {SettingsText.FROM_GUI, own})
            for (String k : keys) {
                final String en = SettingsText.get(k, false), de = SettingsText.get(k, true);
                if (en.isEmpty() || de.isEmpty()) {
                    System.out.println("FAIL empty word " + k);
                    ++failures;
                }
            }
        // A built game's status line (item 155 step 5): its first sentence is the shell's, and it
        // no longer sends the player to the builder to change a setting.
        for (boolean de : new boolean[] {false, true}) {
            final String b = SettingsText.get("builder_defaults", de);
            if (!b.startsWith(SettingsText.get("next_start", de)) || b.contains("APK")) {
                System.out.println("FAIL builder_defaults (" + (de ? "de" : "en") + "): " + b);
                ++failures;
            }
        }
        if (!SettingsText.resolutionLabel(2, false).equals("2x") || !SettingsText.resolutionLabel(1, false).equals("Panel")
                || !SettingsText.resolutionLabel(0, false).equals("3DS")
                || !SettingsText.resolutionLabel(2, true).equals("3x") || !SettingsText.resolutionLabel(0, true).equals("3DS")) {
            System.out.println("FAIL resolution labels are not 2x, Panel, 3DS, and 3x, 3DS on the RG DDS");
            ++failures;
        }
        if (!SettingsText.invertLabel(1, false).equals("Left / right")
                || !SettingsText.invertLabel(2, true).equals("Oben / unten")) {
            System.out.println("FAIL invert labels by bit (1 yaw, 2 pitch)");
            ++failures;
        }
        System.out.println(failures == 0 ? "PASS settings-text" : "FAIL settings-text");
        if (failures != 0) System.exit(1);
    }
}
