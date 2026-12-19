// The settings screen's words (ROADMAP item 144 slice 4), English and German, without Android
// classes so tests/app/SettingsTextTest.java checks them on the host. Where the builder window
// has a word for the same setting (builder/oot3d_builder/gui.py: resolution, 4:3, aim by motion,
// sensitivity, invert, frame counter and their help lines), the screen uses it; the rest is the
// screen's own.
package dev.okarina.app;

final class SettingsText {
    private SettingsText() {
    }

    // The keys whose words are gui.py's (T[lang][key]); tests/app/check-settings-words.py
    // compares them. The help lines of the resolution and of 4:3 are the screen's own: it knows
    // which device it runs on, the window has to name both.
    static final String[] FROM_GUI = {"resolution", "aspect", "gyro",
             "gyro_help", "sens", "invert", "inv_none", "inv_yaw", "inv_pitch", "inv_both",
            "counter", "counter_help", "language", "language_help", "lang_device", "lang_en", "lang_fr",
            "lang_de", "lang_it", "lang_es"};

    static String get(String key, boolean de) {
        switch (key) {
            case "resolution": return de ? "Auflösung" : "Resolution";
            case "resolution_help":
                return de ? "2x am schärfsten, Panel passend zum Bildschirm, 3DS am schnellsten."
                          : "2x is the sharpest, Panel fits the screens, 3DS is the fastest.";
            // The RG DDS: 3x is its panels' own size and fills both, the top one in 5:3.
            case "resolution_help_dds":
                return de ? "3x füllt beide Bildschirme genau, den oberen in 5:3. 3DS ist am schnellsten."
                          : "3x fills both screens exactly, the top one in 5:3. 3DS is the fastest.";
            case "aspect": return de ? "Seitenverhältnis 4:3" : "4:3 aspect ratio";
            case "aspect_help":
                return de ? "Füllt den oberen Bildschirm, ohne schwarze Balken."
                          : "Fills the top screen, no black bars.";
            case "gyro": return de ? "Zielen per Bewegung" : "Aim by motion";
            case "gyro_help": return de ? "Zum Zielen das Gerät neigen." : "Tilt the device to aim.";
            case "sens": return de ? "Empfindlichkeit" : "Sensitivity";
            case "invert": return de ? "Umkehren" : "Invert";
            case "inv_none": return de ? "Nein" : "None";
            case "inv_yaw": return de ? "Links / rechts" : "Left / right";
            case "inv_pitch": return de ? "Oben / unten" : "Up / down";
            case "inv_both": return de ? "Beides" : "Both";
            case "counter": return de ? "Bildzähler" : "Frame counter";
            case "counter_help":
                return de ? "Den Bildzähler von Anfang an zeigen. R3 schaltet ihn um."
                          : "Show the frame counter from the start. R3 toggles it.";
            case "language": return de ? "Sprache des Spiels" : "Game language";
            case "language_help":
                return de ? "Wenn deine Version sie hat, sonst Englisch. Das Menü im Spiel kann sie ändern."
                          : "If your version has it, else English. The in-game menu can change it.";
            case "lang_device": return de ? "Gerät" : "Device";
            case "lang_en": return de ? "Englisch" : "English";
            case "lang_fr": return de ? "Französisch" : "French";
            case "lang_de": return de ? "Deutsch" : "German";
            case "lang_it": return de ? "Italienisch" : "Italian";
            case "lang_es": return de ? "Spanisch" : "Spanish";
            // The screen's own words.
            case "title": return de ? "Einstellungen" : "Settings";
            case "on": return de ? "An" : "On";
            case "off": return de ? "Aus" : "Off";
            case "done": return de ? "Fertig" : "Done";
            case "next_start":
                return de ? "Änderungen gelten ab dem nächsten Start des Spiels."
                          : "Changes take effect the next time the game starts.";
            case "next_build":
                return de ? "Änderungen gelten ab dem nächsten Bau des Spiels."
                          : "Changes take effect the next time the game is built.";
            // A built game (ROADMAP item 155 step 5): the builder's values are the defaults.
            case "builder_defaults":
                return de ? "Änderungen gelten ab dem nächsten Start des Spiels. Sie bleiben bei "
                            + "einem neuen Bau, außer der Builder ändert dieselbe Einstellung."
                          : "Changes take effect the next time the game starts. They stay when the "
                            + "game is built again, unless the builder changes the same setting.";
            case "not_saved":
                return de ? "Die Einstellungen ließen sich nicht speichern: "
                          : "The settings could not be saved: ";
            default: throw new IllegalArgumentException(key);
        }
    }

    // The resolution's three choices by app value (native 2, 1, 0): the window's labels, which
    // are the same in both languages. On the RG DDS native 2 is 3x (Settings.resolutions).
    static String resolutionLabel(int resolution, boolean dds) {
        return resolution == 2 ? (dds ? "3x" : "2x") : resolution == 1 ? "Panel" : "3DS";
    }

    // gyroinvert 0-3: none, left/right (bit 0, yaw), up/down (bit 1, pitch), both.
    // language 0-5 (Settings.LANGUAGES): the device's, English, French, German, Italian, Spanish.
    static String languageLabel(int language, boolean de) {
        final String[] k = {"lang_device", "lang_en", "lang_fr", "lang_de", "lang_it", "lang_es"};
        return get(k[language >= 0 && language < k.length ? language : 0], de);
    }

    static String invertLabel(int invert, boolean de) {
        final String[] k = {"inv_none", "inv_yaw", "inv_pitch", "inv_both"};
        return get(k[invert & 3], de);
    }
}
