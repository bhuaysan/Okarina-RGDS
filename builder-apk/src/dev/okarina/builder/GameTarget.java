// Which game package a builder builds, and so which installed app its install may update or, on
// a key mismatch, uninstall (InstallDecision).
//
// The release builder builds only dev.okarina.game (GameApk.TEMPLATE_PACKAGE, the package
// app/build.sh --template writes). A debuggable builder - built by builder-apk/build.sh --debug,
// which makes aapt2 write android:debuggable="true" into its manifest - builds only
// dev.okarina.s36game, the development package of spike S36 and round 263's device run: the
// owner's player app dev.okarina.game on the RG DS is signed with another key, so a debug
// builder aimed at it would see "reinstall needed" and could uninstall it; it never is.
//
// How the release path is pinned: the app passes its own ApplicationInfo.FLAG_DEBUGGABLE, which
// comes from the builder APK's manifest and is covered by that APK's signature, so no extra,
// file or setting at run time can change the target; GameApk.plan refuses a template whose
// assets/template.json names another package than the one returned here.
package dev.okarina.builder;

public final class GameTarget {
    public static final String RELEASE = GameApk.TEMPLATE_PACKAGE;
    public static final String DEVELOPMENT = "dev.okarina.s36game";

    /**
     * The game's own run-time settings screen (the app's SettingsScreen, exported in the template's
     * manifest). It writes files/settings-override.properties in the game's storage, so it must run
     * in the game's process: the builder starts it by this class name in gamePackage().
     */
    public static final String SETTINGS_CLASS = "dev.okarina.app.SettingsScreen";

    private GameTarget() {}

    /** The one game package a builder may build; debuggable is the builder APK's own flag. */
    public static String gamePackage(boolean debuggable) {
        return debuggable ? DEVELOPMENT : RELEASE;
    }
}
