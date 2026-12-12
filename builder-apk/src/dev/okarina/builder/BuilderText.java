// The builder screens' words (ROADMAP item 155 step 4), English and German as the app's screens,
// without android.* so tests/builder-apk/FlowTest.java checks them on the host. A dump's refusal
// uses the app's import words for the same romcore kind (GameImport.refusal, gui.py's), the
// settings screen is the app's own (SettingsScreen, SettingsText); these are the rest.
package dev.okarina.builder;

public final class BuilderText {
    private BuilderText() {}

    // The shared folder's name, dev.okarina.app.SharedFolder.NAME (FlowTest checks they agree).
    public static final String FOLDER = "Okarina-RGDS";

    /** Every key get() knows (the test checks each in both languages). */
    public static final String[] KEYS = {"title", "storage", "storage_button", "none", "search", "choose", "ready",
            "build", "rebuild", "settings", "game_settings", "game_settings_missing", "settings_line", "no_space", "install_permission", "install_button",
            "checking", "building", "writing", "waiting", "uninstalling", "refused_again", "reinstall_title",
            "reinstall_button", "cancel", "cancelled", "failed", "try_again", "done_install", "done_keep", "play",
            "back", "folder"};

    public static String get(String key, boolean de) {
        switch (key) {
            case "title": return "Okarina RGDS Builder";
            case "storage":
                return de ? "Erlaube \"Zugriff auf alle Dateien\" für den Builder, damit er dein entschlüsseltes "
                            + "Spielabbild in " + FOLDER + " lesen kann. Danach geht es hier weiter."
                          : "Allow \"All files access\" for the builder, so that it can read your decrypted "
                            + "dump in " + FOLDER + ". Then come back here.";
            case "storage_button": return de ? "Einstellung öffnen" : "Open the setting";
            case "none":
                return de ? "Lege dein entschlüsseltes Spielabbild von Ocarina of Time 3D (USA, "
                            + "Europa oder Japan) als .cci oder .3ds in den Ordner " + FOLDER
                            + " auf diesem Gerät und tippe dann auf Erneut suchen. Eine .cia oder "
                            + ".cxi wird nicht genommen."
                          : "Put your decrypted dump of Ocarina of Time 3D (US, Europe or Japan) "
                            + "as a .cci or .3ds into the folder " + FOLDER
                            + " on this device, then tap Search again. A .cia or .cxi is not "
                            + "taken.";
            case "search": return de ? "Erneut suchen" : "Search again";
            case "choose":
                return de ? "In " + FOLDER + " liegen mehrere Spielabbilder. Aus welchem soll das Spiel gebaut werden?"
                          : FOLDER + " holds several dumps. Which one should the game be built from?";
            case "ready":
                return de ? "Der Builder prüft dein Spielabbild, baut daraus das Spiel als eigene App und "
                            + "installiert es. Das dauert etwa eine halbe Minute."
                          : "The builder checks your dump, builds the game from it as an app of its own and "
                            + "installs it. This takes about half a minute.";
            case "build": return de ? "Bauen und installieren" : "Build and install";
            case "rebuild": return de ? "Mit diesen Einstellungen neu bauen" : "Rebuild with these settings";
            case "settings": return de ? "Bau-Einstellungen" : "Build settings";
            case "game_settings": return de ? "Spiel-Einstellungen" : "Game settings";
            case "game_settings_missing":
                return de ? "Die Spiel-Einstellungen lassen sich nicht öffnen. Ist das Spiel installiert?"
                          : "The game's settings cannot be opened. Is the game installed?";
            case "settings_line":
                return de ? "Das Spiel ist installiert. Ein neuer Bau mit anderen Einstellungen wird als "
                            + "Aktualisierung installiert; deine Spielstände bleiben."
                          : "The game is installed. A new build with other settings installs as an update; "
                            + "your saves stay.";
            case "no_space":
                return de ? "Zu wenig freier Speicher. Der Bau braucht etwa " + gb(Flow.NEED_BYTES, true)
                            + " GB frei. Schaffe Platz und versuche es erneut."
                          : "Not enough free space. The build needs about " + gb(Flow.NEED_BYTES, false)
                            + " GB free. Free some space, then try again.";
            case "install_permission":
                return de ? "Erlaube \"Unbekannte Apps installieren\" für den Builder, damit er das Spiel "
                            + "installieren kann. Wenn du zurückkommst, geht der Bau von selbst weiter."
                          : "Allow \"Install unknown apps\" for the builder, so that it can install the game. "
                            + "When you come back, the build goes on by itself.";
            case "install_button": return de ? "Einstellung öffnen" : "Open the setting";
            case "checking": return de ? "Prüfe das Spielabbild …" : "Checking the dump …";
            case "building": return de ? "Baue das Spiel …" : "Building the game …";
            case "writing": return de ? "Schreibe das Spiel …" : "Writing the game …";
            case "waiting":
                return de ? "Android fragt jetzt, ob das Spiel installiert werden soll. Tippe auf Installieren."
                          : "Android now asks whether to install the game. Tap Install.";
            case "uninstalling":
                return de ? "Android fragt jetzt, ob das Spiel deinstalliert werden soll. Bestätige es; deine "
                            + "Spielstände in " + FOLDER + "/saves bleiben. Danach wird es neu installiert."
                          : "Android now asks whether to uninstall the game. Confirm it; your saves in "
                            + FOLDER + "/saves stay. Then it is installed again.";
            case "refused_again":
                return de ? "Lege ein passendes Spielabbild in " + FOLDER + " und tippe auf Erneut suchen."
                          : "Put a suitable dump into " + FOLDER + ", then tap Search again.";
            case "reinstall_title": return de ? "Neu installieren" : "Reinstall";
            case "reinstall_button": return de ? "Neu installieren" : "Reinstall";
            case "cancel": return de ? "Abbrechen" : "Cancel";
            case "cancelled":
                return de ? "Abgebrochen. Am installierten Spiel hat sich nichts geändert."
                          : "Cancelled. Nothing changed on the installed game.";
            case "failed": return de ? "Der Bau ist fehlgeschlagen." : "The build failed.";
            case "try_again": return de ? "Erneut versuchen" : "Try again";
            case "done_install":
                return de ? "Das Spiel ist installiert. Du findest es als Okarina RGDS in der App-Liste."
                          : "The game is installed. You find it as Okarina RGDS in the app list.";
            case "done_keep":
                return de ? "Behalte das Spielabbild, wenn du später mit anderen Einstellungen neu bauen willst."
                          : "Keep the dump if you want to rebuild with other settings later.";
            case "play": return de ? "Spielen" : "Play";
            case "back": return de ? "Zurück" : "Back";
            case "folder": return de ? "Der Ordner lässt sich nicht nutzen." : "The folder cannot be used.";
            default: throw new IllegalArgumentException(key);
        }
    }

    /** The reinstall's explanation: InstallDecision's words. */
    public static String reinstall(boolean de) {
        return de ? InstallDecision.REINSTALL_DE : InstallDecision.REINSTALL_EN;
    }

    /** The build's progress line: percent and phase. */
    public static String progress(int permille, String phaseKey, boolean de) {
        return permille / 10 + " % · " + get(phaseKey, de);
    }

    /** bytes in GB (GiB) with one decimal, a comma in German. */
    static String gb(long bytes, boolean de) {
        final long tenths = Math.round(bytes / (double) (1L << 30) * 10);
        return tenths / 10 + (de ? "," : ".") + tenths % 10;
    }
}
