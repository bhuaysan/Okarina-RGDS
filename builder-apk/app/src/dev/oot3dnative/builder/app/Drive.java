// The builder driven without UI (ROADMAP item 155 step 3): one request (BuildRequest's extras)
// builds the game from the player's dump with the core and streams it straight into a
// PackageInstaller session (spike S36: no intermediate file, 452 MiB less). Step 4's screens will
// make the same request. Every state goes to logcat as "builder: <STATE> ..." (tag OoT3DBuilder)
// and to the text on screen:
//   KEY made|reused sha256=<certificate fingerprint>
//   DECISION install|update|reinstall-needed game=<package>
//   NEEDS-INSTALL-PERMISSION   "install unknown apps" is off: the system's switch is opened, and
//                              nothing is written - S36: a session committed without the grant
//                              ends "User rejected permissions" even after the switch is turned on
//   NEEDS-STORAGE              the dump cannot be read without all files access: its switch is opened
//   REINSTALL-NEEDED en=... de=...   (cmd build) the installed game has another signer; nothing done
//   UNINSTALLING               (cmd reinstall) the game is uninstalled first, Android asks
//   BUILDING / SESSION written=<bytes> ms=<ms>
//   CHECKED romfs=<offset>:<size> icon=dump|placeholder ms=<ms>   (a request without elf/romfs:
//                              the dump checked and code.elf made on the device, Dump)
//   REFUSED <kind> <detail>    the dump failed its check (romcore's kind); nothing was built
//   WAITING-FOR-USER           Android's dialog is up (the first install's "Install", an uninstall)
//   INSTALLED <package> versionCode=<n> firstInstall=<ms> lastUpdate=<ms>
//   FAILED <reason>            IGNORED <why>
//
// Only the adb shell may start this activity (the manifest guards it with android.permission.DUMP):
// a request names the code.elf the player's key signs into the game.
package dev.oot3dnative.builder.app;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.util.Log;
import android.widget.TextView;

import dev.oot3dnative.builder.BuildRequest;
import dev.oot3dnative.builder.Dump;
import dev.oot3dnative.builder.GameApk;
import dev.oot3dnative.builder.GameTarget;
import dev.oot3dnative.builder.InstallDecision;
import dev.oot3dnative.builder.PlayerKey;
import dev.oot3dnative.builder.V2Signer;

import java.io.BufferedOutputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.Paths;
import java.security.MessageDigest;
import java.security.SecureRandom;

public class Drive extends Activity {
    static final String TAG = "OoT3DBuilder";
    static final String PREFS = "builder";
    static final String LAST_REQUEST = "lastRequest", LAST_STATE = "lastState";
    static final String ACTION_INSTALLED = "dev.oot3dnative.builder.INSTALL_STATUS";
    static final String ACTION_UNINSTALLED = "dev.oot3dnative.builder.UNINSTALL_STATUS";

    // One build at a time in this process; a reinstall's request waits here across the uninstall.
    static final Object LOCK = new Object();
    static boolean busy;
    static BuildRequest afterUninstall;
    static boolean awaitingDeleteDialog;

    private TextView text;

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        text = new TextView(this);
        text.setPadding(32, 32, 32, 32);
        setContentView(text);
        show(getSharedPreferences(PREFS, MODE_PRIVATE).getString(LAST_STATE, "idle"));
        // A re-created activity (its process was killed, e.g. by an app-op change) gets its first
        // intent again: it never runs it (S36); BuildRequest's number would refuse it anyway.
        if (saved == null) handle(getIntent());
        setIntent(new Intent());
    }

    @Override
    protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        handle(i);
    }

    @Override
    protected void onResume() {
        super.onResume();
        // The system's uninstall dialog (the fallback below) returns no result: once it is gone,
        // the game is either uninstalled (go on with the fresh install) or not (cancelled).
        final boolean waiting;
        synchronized (LOCK) {
            waiting = awaitingDeleteDialog;
            awaitingDeleteDialog = false;
        }
        if (waiting) work(() -> afterDeleteDialog());
    }

    private void handle(Intent i) {
        final String action = i.getAction();
        if (ACTION_INSTALLED.equals(action)) {
            installStatus(i);
            return;
        }
        if (ACTION_UNINSTALLED.equals(action)) {
            uninstallStatus(i);
            return;
        }
        final BuildRequest r;
        try {
            r = BuildRequest.parse(i::getStringExtra);
        } catch (IOException e) {
            state("FAILED request: " + e.getMessage());
            return;
        }
        if (r == null) return;  // nothing asked (the launcher's intent, a re-created activity's empty one)
        final SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
        synchronized (LOCK) {
            final long last = p.getLong(LAST_REQUEST, 0);
            if (!BuildRequest.fresh(r.id, last)) {
                state("IGNORED request " + r.id + ": not above the last one run (" + last + ")");
                return;
            }
            if (busy) {
                state("IGNORED request " + r.id + ": a build is running");
                return;
            }
            // Written before the work starts, synchronously: a crash or a kill mid-build must not
            // let the same intent run again.
            if (!p.edit().putLong(LAST_REQUEST, r.id).commit()) {
                state("FAILED request " + r.id + ": its number could not be stored");
                return;
            }
            busy = true;
        }
        work(() -> run(r, false));
    }

    interface Job {
        void run() throws Exception;
    }

    private void work(Job job) {
        new Thread(() -> {
            try {
                job.run();
            } catch (Throwable t) {
                Log.e(TAG, "builder: FAILED", t);
                state("FAILED " + t.getClass().getSimpleName() + ": " + t.getMessage());
                done();
            }
        }, "builder").start();
    }

    private static void done() {
        synchronized (LOCK) {
            busy = false;
        }
    }

    private boolean debuggable() {
        return (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
    }

    /** The build: key, decision, permission, then the session. afterUninstall: the reinstall's second half. */
    private void run(BuildRequest r, boolean uninstalled) throws Exception {
        final String game = GameTarget.gamePackage(debuggable());
        final PlayerKey key = PlayerKey.loadOrMake(new PlayerKey.FileStorage(getNoBackupFilesDir().toPath()),
                System.currentTimeMillis(), new SecureRandom());
        state("KEY " + (key.made ? "made" : "reused") + " sha256=" + hex(MessageDigest.getInstance("SHA-256").digest(key.cert)));

        // The dump first: without all files access nothing else is worth starting.
        try (InputStream in = new FileInputStream(r.rom)) {
            in.read();
        } catch (IOException e) {
            if (!Environment.isExternalStorageManager()) {
                state("NEEDS-STORAGE the dump " + r.rom + " cannot be read without all files access;"
                        + " turn it on, then send the request again with a new number");
                startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName())));
                done();
                return;
            }
            throw e;
        }

        final InstallDecision.Action a = InstallDecision.decide(key.cert, signers(game));
        state("DECISION " + a.name().toLowerCase().replace('_', '-') + " game=" + game);
        if (a == InstallDecision.Action.REINSTALL_NEEDED && (r.command == BuildRequest.Command.BUILD || uninstalled)) {
            state("REINSTALL-NEEDED en=" + InstallDecision.REINSTALL_EN + " de=" + InstallDecision.REINSTALL_DE);
            done();
            return;
        }
        if (!getPackageManager().canRequestPackageInstalls()) {
            state("NEEDS-INSTALL-PERMISSION allow \"install unknown apps\" for the builder, then send the"
                    + " request again with a new number");
            startActivity(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + getPackageName())));
            done();
            return;
        }
        if (a == InstallDecision.Action.REINSTALL_NEEDED) {
            uninstall(game, r);
            return;
        }
        build(r, game, key);
    }

    private void build(BuildRequest r, String game, PlayerKey key) throws Exception {
        state("BUILDING game=" + game + " rom=" + r.rom);
        final long t0 = System.nanoTime();
        final byte[] template;
        try (InputStream in = getAssets().open("template.apk")) {
            template = readAll(in);
        }
        final GameApk apk;
        final long crcMs, planMs;
        if (r.elf == null) {
            // The request without elf/romfs (the screens' request): the dump checked and read here.
            final Dump.Prepared d = Dump.prepare(r.rom, new File(getCacheDir(), "dump"), r.id);
            if (!d.result.ok()) {
                state("REFUSED " + d.result.kind + " " + d.result.detail);
                done();
                return;
            }
            crcMs = ms(t0);
            state("CHECKED romfs=" + d.result.romfsOffset + ":" + d.result.romfsSize + " icon="
                    + (d.iconPng != null ? "dump" : "placeholder") + " ms=" + crcMs);
            apk = Dump.plan(template, game, r.settings, r.rom, d, new V2Signer(key.key, key.cert));
            planMs = ms(t0) - crcMs;
        } else {
            final byte[] elf = Files.readAllBytes(Paths.get(r.elf));
            final GameApk.Source romfs = new GameApk.FileRange(r.rom, r.romfsOffset, r.romfsSize);
            final long crc = GameApk.crc32(romfs);
            crcMs = ms(t0);
            apk = GameApk.plan(template, game, r.settings, elf, romfs, crc, null, new V2Signer(key.key, key.cert));
            planMs = ms(t0) - crcMs;
        }

        final PackageInstaller pi = getPackageManager().getPackageInstaller();
        final PackageInstaller.SessionParams p = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
        p.setAppPackageName(game);
        p.setSize(apk.size());
        // An update by this builder (the update owner) goes through without a dialog; a first
        // install still asks once (S36, docs/reference/PackageInstaller.SessionParams - developer.android.com.txt).
        p.setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_NOT_REQUIRED);
        final int id = pi.createSession(p);
        final PackageInstaller.Session s = pi.openSession(id);
        boolean committed = false;
        try {
            final long w0 = System.nanoTime();
            try (OutputStream o = s.openWrite("base.apk", 0, apk.size())) {
                final BufferedOutputStream b = new BufferedOutputStream(o, 1 << 20);
                apk.write(b);
                b.flush();
                s.fsync(o);
            }
            state("SESSION written=" + apk.size() + " ms=" + ms(w0) + " (crc " + crcMs + " plan " + planMs + ", build in all "
                    + ms(t0) + ")");
            s.commit(status(ACTION_INSTALLED, id).getIntentSender());
            committed = true;
        } finally {
            if (!committed) s.abandon();  // a failed write leaves no staged copy behind
            s.close();
        }
    }

    private PendingIntent status(String action, int code) {
        return PendingIntent.getActivity(this, code, new Intent(this, Drive.class).setAction(action),
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_MUTABLE);
    }

    @SuppressWarnings("deprecation")  // getParcelableExtra(String, Class) is API 33, the same here
    private void userAction(Intent i, String what) {
        final Intent ui = i.getParcelableExtra(Intent.EXTRA_INTENT);
        state("WAITING-FOR-USER " + what);
        if (ui != null) startActivity(ui);
    }

    private void installStatus(Intent i) {
        final int st = i.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
        if (st == PackageInstaller.STATUS_PENDING_USER_ACTION) {
            userAction(i, "install");
            return;
        }
        final String game = GameTarget.gamePackage(debuggable());
        if (st == PackageInstaller.STATUS_SUCCESS) {
            try {
                final PackageInfo info = getPackageManager().getPackageInfo(game, 0);
                state("INSTALLED " + game + " versionCode=" + info.getLongVersionCode() + " firstInstall="
                        + info.firstInstallTime + " lastUpdate=" + info.lastUpdateTime);
            } catch (PackageManager.NameNotFoundException e) {
                state("FAILED install reported success, but " + game + " is not installed");
            }
        } else {
            state("FAILED install status " + st + ": " + i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE));
        }
        done();
    }

    // ---- the reinstall: uninstall, then the build as a first install ----

    private void uninstall(String game, BuildRequest r) {
        synchronized (LOCK) {
            afterUninstall = r;
        }
        state("UNINSTALLING " + game + " (the saves in OoT3D-Native/saves stay)");
        try {
            getPackageManager().getPackageInstaller().uninstall(game, status(ACTION_UNINSTALLED, 0).getIntentSender());
        } catch (SecurityException e) {
            // PackageInstaller.uninstall is for the installer of record; a reinstalled builder is
            // not (S36: the game's installer becomes null). The system's own dialog then.
            deleteDialog(game, "refused: " + e.getMessage());
        }
    }

    /** The second route: the system's uninstall dialog, which returns no result (onResume checks). */
    private void deleteDialog(String game, String why) {
        Log.i(TAG, "builder: uninstall through the system's dialog (PackageInstaller.uninstall " + why + ")");
        synchronized (LOCK) {
            awaitingDeleteDialog = true;
        }
        runOnUiThread(() -> startActivity(new Intent(Intent.ACTION_DELETE, Uri.parse("package:" + game))));
        state("WAITING-FOR-USER uninstall (system dialog)");
    }

    private void uninstallStatus(Intent i) {
        final int st = i.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
        if (st == PackageInstaller.STATUS_PENDING_USER_ACTION) {
            userAction(i, "uninstall");
            return;
        }
        if (st == PackageInstaller.STATUS_SUCCESS) {
            work(this::continueAfterUninstall);
        } else if (st != PackageInstaller.STATUS_FAILURE_ABORTED) {
            // Not the player's "cancel": the other route may still work (installer of record).
            deleteDialog(GameTarget.gamePackage(debuggable()), "status " + st + ": "
                    + i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE));
        } else {
            synchronized (LOCK) {
                afterUninstall = null;
            }
            state("FAILED uninstall status " + st + ": " + i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE));
            done();
        }
    }

    private void afterDeleteDialog() throws Exception {
        final String game = GameTarget.gamePackage(debuggable());
        // The uninstaller may still be busy for a moment after its dialog closed.
        for (int n = 0; n < 60 && signers(game) != null; n++) Thread.sleep(250);
        if (signers(game) != null) {
            synchronized (LOCK) {
                afterUninstall = null;
            }
            state("FAILED reinstall: " + game + " is still installed (the uninstall was cancelled)");
            done();
            return;
        }
        continueAfterUninstall();
    }

    private void continueAfterUninstall() throws Exception {
        final BuildRequest r;
        synchronized (LOCK) {
            r = afterUninstall;
            afterUninstall = null;
        }
        if (r == null) {
            state("FAILED reinstall: the request was lost (the builder was restarted); send it again with a new number");
            done();
            return;
        }
        run(r, true);
    }

    // ---- helpers ----

    /** The installed game's signer certificates (DER), or null if it is not installed. */
    private byte[][] signers(String game) {
        try {
            final PackageInfo info = getPackageManager().getPackageInfo(game, PackageManager.GET_SIGNING_CERTIFICATES);
            if (info.signingInfo == null) return new byte[0][];
            final Signature[] s = info.signingInfo.getApkContentsSigners();
            final byte[][] der = new byte[s == null ? 0 : s.length][];
            for (int k = 0; k < der.length; k++) der[k] = s[k].toByteArray();
            return der;
        } catch (PackageManager.NameNotFoundException e) {
            return null;
        }
    }

    private void state(String s) {
        Log.i(TAG, "builder: " + s);
        getSharedPreferences(PREFS, MODE_PRIVATE).edit().putString(LAST_STATE, s).apply();
        show(s);
    }

    private void show(String s) {
        runOnUiThread(() -> text.setText("OoT3D-Native Builder (no screens yet)\n\n" + s));
    }

    static long ms(long t0) {
        return (System.nanoTime() - t0) / 1000000;
    }

    static String hex(byte[] b) {
        final StringBuilder s = new StringBuilder();
        for (byte x : b) s.append(String.format("%02x", x & 0xff));
        return s.toString();
    }

    static byte[] readAll(InputStream in) throws IOException {
        final ByteArrayOutputStream b = new ByteArrayOutputStream();
        final byte[] buf = new byte[1 << 16];
        for (int n; (n = in.read(buf)) > 0; ) b.write(buf, 0, n);
        return b.toByteArray();
    }
}
