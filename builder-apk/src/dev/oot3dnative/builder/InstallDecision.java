// Before a build is installed: may it go to Android as an install or update, or must the game be
// reinstalled first? ROADMAP item 155 step 3, D58.
//
// Android updates an installed app only from an APK signed with the app's signing key
// (docs/reference/Sign your app - developer.android.com.txt: "the signing key never changes during
// the lifetime of your app", "if you lose your app's signing key, you lose the ability to update
// your app"). This builder never rotates its key, so the installed game's signer must be the
// builder's one certificate. The app layer reads the installed game's signers with
// PackageManager.getPackageInfo(<game>, GET_SIGNING_CERTIFICATES), SigningInfo's
// getApkContentsSigners() (docs/reference/SigningInfo - developer.android.com.txt): one
// certificate per signer of the installed APK, as DER.
//
// Different signer - the builder was reinstalled and made a new key (PlayerKey: no backup, owner
// 2026-12-08), or the game came from another builder - means the update would fail; the builder
// does not try it, it reports REINSTALL_NEEDED with the player-words below and, when asked,
// uninstalls the game and installs the new build fresh. The saves outlive that: since item 140 a
// packaged game keeps them in shared storage, OoT3D-Native/saves.
package dev.oot3dnative.builder;

import java.util.Arrays;

public final class InstallDecision {
    public enum Action {
        /** The game is not installed: a first install (Android asks once, "Install"). */
        INSTALL,
        /** Installed with the builder's certificate: an update, saves and private files kept. */
        UPDATE,
        /** Installed with another certificate: uninstall first, then install; saves kept. */
        REINSTALL_NEEDED
    }

    // The player-words of REINSTALL_NEEDED, English and German like the PC builder's window
    // (builder/oot3d_builder/gui.py); step 4's screens show them, the driver prints them.
    public static final String REINSTALL_EN = "The game has to be reinstalled once; your saves are kept."
            + " This builder has a new signing key, so it cannot update the game that is installed."
            + " Android will ask you to uninstall the game and then to install it again.";
    public static final String REINSTALL_DE = "Das Spiel muss einmal neu installiert werden; deine"
            + " Spielstände bleiben erhalten. Dieser Builder hat einen neuen Signaturschlüssel und kann das"
            + " installierte Spiel deshalb nicht aktualisieren. Android fragt dich, ob du das Spiel"
            + " deinstallieren und dann wieder installieren willst.";

    private InstallDecision() {}

    /**
     * builderCert: the builder's certificate (DER); installedSigners: the installed game's signer
     * certificates (DER), or null if the game is not installed.
     */
    public static Action decide(byte[] builderCert, byte[][] installedSigners) throws ApkException {
        if (builderCert == null || builderCert.length == 0) throw new ApkException("the builder has no certificate");
        if (installedSigners == null) return Action.INSTALL;
        if (installedSigners.length == 0) {
            // An installed package always has a signer; none means the lookup failed, and a guess
            // either way could uninstall the player's game for nothing.
            throw new ApkException("the installed game reports no signing certificate: cannot tell whether"
                    + " this build may update it");
        }
        return installedSigners.length == 1 && Arrays.equals(installedSigners[0], builderCert)
                ? Action.UPDATE : Action.REINSTALL_NEEDED;
    }
}
