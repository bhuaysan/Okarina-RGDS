// The builder's work behind both of its faces: the screens
// (dev.okarina.app.BuilderScreen) and the adb driver (Drive) make the same BuildRequest and
// hand it here. One build at a time in the process; it builds the game from the player's dump with
// the core and streams it straight into a PackageInstaller session (spike S36: no intermediate
// file), and answers the installer's status intents, which come back to the activity that started
// the build (singleTop) and are passed to status().
// Every state goes to logcat as "builder: <STATE> ..." (tag OoT3DBuilder), to the builder's
// preferences (the last one) and to the attached Sink:
//   KEY made|reused sha256=<certificate fingerprint>
//   DECISION install|update|reinstall-needed game=<package>
//   NEEDS-STORAGE              the dump cannot be read without all files access: its switch is opened
//   NO-SPACE free=<bytes> need=<bytes>   less free space than a build needs (Flow.NEED_BYTES)
//   NEEDS-INSTALL-PERMISSION   "install unknown apps" is off: the system's switch is opened, and
//                              nothing is written - S36: a session committed without the grant
//                              ends "User rejected permissions" even after the switch is turned on
//   REINSTALL-NEEDED en=... de=...   (cmd build) the installed game has another signer; dump checked
//   UNINSTALLING               (cmd reinstall) replacement staged, Android asks
//   CHECKING rom=<path>        the dump's check runs (Dump)
//   CHECKED romfs=<offset>:<size> icon=dump|placeholder ms=<ms>
//   REFUSED <kind> <detail>    the dump failed its check (romcore's kind); nothing was built
//   BUILDING / SESSION written=<bytes> ms=<ms>
//   WAITING-FOR-USER install|uninstall ...   Android's dialog is up
//   INSTALLED <package> versionCode=<n> firstInstall=<ms> lastUpdate=<ms>
//   CANCELLED <what>           the player cancelled Android's install or uninstall dialog
//   FAILED <reason>            IGNORED <why>
package dev.okarina.builder.app;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.content.IntentSender;
import android.content.SharedPreferences;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.net.Uri;
import android.os.Environment;
import android.provider.Settings;
import android.util.Log;

import dev.okarina.builder.BuildRequest;
import dev.okarina.builder.BuilderText;
import dev.okarina.builder.Dump;
import dev.okarina.builder.Flow;
import dev.okarina.builder.GameApk;
import dev.okarina.builder.GameTarget;
import dev.okarina.builder.InstallDecision;
import dev.okarina.builder.Installer;
import dev.okarina.builder.PlayerKey;
import dev.okarina.builder.V2Signer;

import java.io.BufferedOutputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FilterOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.Paths;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.util.Arrays;

public final class Engine {
    static final String TAG = "OoT3DBuilder";
    static final String PREFS = "builder";
    static final String LAST_REQUEST = "lastRequest", LAST_STATE = "lastState";
    static final String ACTION_INSTALLED = "dev.okarina.builder.INSTALL_STATUS";
    static final String ACTION_UNINSTALLED = "dev.okarina.builder.UNINSTALL_STATUS";

    /** A state; its log word is the name with '-' for '_'. Flow.report takes the name. */
    public enum Ev {
        KEY, DECISION, NEEDS_STORAGE, NO_SPACE, NEEDS_INSTALL_PERMISSION, REINSTALL_NEEDED, UNINSTALLING,
        CHECKING, CHECKED, REFUSED, BUILDING, SESSION, WAITING_FOR_USER, INSTALLED, CANCELLED, FAILED, IGNORED
    }

    /** Who shows the states (called on any thread). */
    public interface Sink {
        void state(Ev ev, String rest);
    }

    private Engine() {}

    // One build at a time in this process; a reinstall's staged APK waits here across the uninstall.
    static final Object LOCK = new Object();
    static boolean busy;
    static Installer.Pending afterUninstall;
    static boolean awaitingDeleteDialog;
    private static Sink sink;
    // The last state, for a screen attached after it was sent.
    private static Ev lastEv;
    private static String lastRest = "";

    // The build's progress for the screens: its phase (Flow's words: checking, building, writing)
    // and how far, in per mille of the whole (check 0-500, the RomFS's CRC 500-600, the write
    // 600-1000: a rough split of the build, not measured per phase; display only).
    private static volatile String phase = "checking";
    private static volatile long written, size;

    public static void attach(Sink s) {
        synchronized (LOCK) {
            sink = s;
        }
    }

    public static void detach(Sink s) {
        synchronized (LOCK) {
            if (sink == s) sink = null;
        }
    }

    /** The last state sent (null before the first in this process) and its text. */
    public static Ev lastEv() {
        synchronized (LOCK) {
            return lastEv;
        }
    }

    public static String lastRest() {
        synchronized (LOCK) {
            return lastRest;
        }
    }

    public static boolean busy() {
        synchronized (LOCK) {
            return busy;
        }
    }

    public static String phase() {
        return phase;
    }

    public static int permille() {
        switch (phase) {
            case "checking": {
                final long t = Dump.total();
                return t <= 0 ? 0 : (int) (500 * Math.min(1.0, Dump.done() / (double) t));
            }
            case "building":
                return 500;
            default: {
                final long s = size;
                return s <= 0 ? 600 : 600 + (int) (400 * Math.min(1.0, written / (double) s));
            }
        }
    }

    static void state(Context c, Ev ev, String rest) {
        final String line = ev.name().replace('_', '-') + (rest.isEmpty() ? "" : " " + rest);
        Log.i(TAG, "builder: " + line);
        c.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putString(LAST_STATE, line).apply();
        final Sink s;
        synchronized (LOCK) {
            lastEv = ev;
            lastRest = rest;
            s = sink;
        }
        if (s != null) s.state(ev, rest);
    }

    /**
     * Takes request r for a build if its number is above the last one run (BuildRequest.fresh) and
     * no build runs; the number is stored synchronously before the work starts, so a crash or a
     * kill mid-build never lets the same request run again. Then the work starts on its thread.
     */
    public static boolean start(Activity a, BuildRequest r) {
        final SharedPreferences p = a.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        synchronized (LOCK) {
            final long last = p.getLong(LAST_REQUEST, 0);
            if (!BuildRequest.fresh(r.id, last)) {
                state(a, Ev.IGNORED, "request " + r.id + ": not above the last one run (" + last + ")");
                return false;
            }
            if (busy) {
                state(a, Ev.IGNORED, "request " + r.id + ": a build is running");
                return false;
            }
            if (!p.edit().putLong(LAST_REQUEST, r.id).commit()) {
                state(a, Ev.FAILED, "request " + r.id + ": its number could not be stored");
                return false;
            }
            busy = true;
        }
        work(a, () -> run(a, r));
        return true;
    }

    interface Job {
        void run() throws Exception;
    }

    private static void work(Activity a, Job job) {
        new Thread(() -> {
            try {
                job.run();
            } catch (Throwable t) {
                failed(a, t);
            }
        }, "builder").start();
    }

    private static void failed(Activity a, Throwable t) {
        Log.e(TAG, "builder: FAILED", t);
        state(a, Ev.FAILED, t.getClass().getSimpleName() + ": " + t.getMessage());
        done();
    }

    private static void done() {
        final Installer.Pending pending = takeSession();
        try {
            if (pending != null) pending.cancel();
        } finally {
            synchronized (LOCK) {
                busy = false;
            }
        }
    }

    static boolean debuggable(Context c) {
        return (c.getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
    }

    /** The game package this builder builds (GameTarget, pinned by the builder's own flag). */
    public static String game(Context c) {
        return GameTarget.gamePackage(debuggable(c));
    }

    private static void run(Activity a, BuildRequest r) throws Exception {
        final String game = game(a);
        final PlayerKey key = PlayerKey.loadOrMake(new PlayerKey.FileStorage(a.getNoBackupFilesDir().toPath()),
                System.currentTimeMillis(), new SecureRandom());
        state(a, Ev.KEY, (key.made ? "made" : "reused") + " sha256=" + hex(MessageDigest.getInstance("SHA-256").digest(key.cert)));

        // Probe for the storage switch only. Installer validates the dump before either dialog.
        try (InputStream in = new FileInputStream(r.rom)) {
            in.read();
        } catch (IOException e) {
            if (!Environment.isExternalStorageManager()) {
                state(a, Ev.NEEDS_STORAGE, "the dump " + r.rom + " cannot be read without all files access;"
                        + " turn it on, then ask again");
                a.startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + a.getPackageName())));
                done();
                return;
            }
            throw e;
        }

        final byte[][] installed = signers(a, game);
        final InstallDecision.Action d = InstallDecision.decide(key.cert, installed);
        state(a, Ev.DECISION, d.name().toLowerCase().replace('_', '-') + " game=" + game);
        final long free = a.getFilesDir().getUsableSpace();
        if (free < Flow.NEED_BYTES) {
            state(a, Ev.NO_SPACE, "free=" + free + " need=" + Flow.NEED_BYTES);
            done();
            return;
        }
        if (!a.getPackageManager().canRequestPackageInstalls()) {
            state(a, Ev.NEEDS_INSTALL_PERMISSION, "allow \"install unknown apps\" for the builder, then ask again");
            a.startActivity(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + a.getPackageName())));
            done();
            return;
        }
        final long t0 = System.nanoTime();
        if (r.elf == null || d == InstallDecision.Action.REINSTALL_NEEDED) {
            phase = "checking";
            state(a, Ev.CHECKING, "rom=" + r.rom);
        }
        new Installer() {
            @Override
            protected void checked(Dump.Prepared p) {
                state(a, Ev.CHECKED, "romfs=" + p.result.romfsOffset + ":" + p.result.romfsSize + " icon="
                        + (p.iconPng != null ? "dump" : "placeholder") + " ms=" + ms(t0));
            }

            @Override
            protected void refused(Dump.Result result) {
                state(a, Ev.REFUSED, result.kind + " " + result.detail);
                done();
            }

            @Override
            protected void ask() {
                state(a, Ev.REINSTALL_NEEDED, "en=" + InstallDecision.REINSTALL_EN + " de=" + InstallDecision.REINSTALL_DE);
                done();
            }

            @Override
            protected Session stage(Dump.Prepared dump) throws Exception {
                return build(a, r, game, key, dump, t0);
            }

            @Override
            protected void uninstall(Pending session) throws Exception {
                if (!a.getPackageManager().canRequestPackageInstalls() ||
                        !Arrays.deepEquals(installed, signers(a, game))) {
                    throw new IOException("install permission or installed game changed; try again");
                }
                Engine.uninstall(a, game, session);
            }
        }.run(r, d, new File(a.getCacheDir(), "dump"));
    }

    private static Installer.Session build(Activity a, BuildRequest r, String game, PlayerKey key,
                                           Dump.Prepared p, long t0) throws Exception {
        written = 0;
        size = 0;
        final byte[] template;
        try (InputStream in = a.getAssets().open("template.apk")) {
            template = readAll(in);
        }
        final GameApk apk;
        final long crcMs, planMs;
        phase = "building";
        state(a, Ev.BUILDING, "game=" + game + " rom=" + r.rom);
        if (p != null) {
            final long c0 = System.nanoTime();
            apk = Dump.plan(template, game, r.settings, r.rom, p, new V2Signer(key.key, key.cert));
            crcMs = ms(c0);
            planMs = 0;
        } else {
            final byte[] elf = Files.readAllBytes(Paths.get(r.elf));
            final GameApk.Source romfs = new GameApk.FileRange(r.rom, r.romfsOffset, r.romfsSize);
            final long crc = GameApk.crc32(romfs);
            crcMs = ms(t0);
            apk = GameApk.plan(template, game, r.settings, elf, romfs, crc, null, new V2Signer(key.key, key.cert));
            planMs = ms(t0) - crcMs;
        }

        final PackageInstaller pi = a.getPackageManager().getPackageInstaller();
        final PackageInstaller.SessionParams sp = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
        sp.setAppPackageName(game);
        sp.setSize(apk.size());
        // An update by this builder (the update owner) goes through without a dialog; a first
        // install still asks once (S36, docs/reference/PackageInstaller.SessionParams - developer.android.com.txt).
        sp.setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_NOT_REQUIRED);
        final IntentSender receiver;
        final int id = pi.createSession(sp);
        try (PackageInstaller.Session s = pi.openSession(id)) {
            phase = "writing";
            size = apk.size();
            final long w0 = System.nanoTime();
            try (OutputStream o = s.openWrite("base.apk", 0, apk.size())) {
                final BufferedOutputStream b = new BufferedOutputStream(new FilterOutputStream(o) {
                    @Override
                    public void write(byte[] buf, int off, int len) throws IOException {
                        out.write(buf, off, len);
                        written += len;
                    }
                }, 1 << 20);
                apk.write(b);
                b.flush();
                s.fsync(o);
            }
            receiver = status(a, ACTION_INSTALLED, id).getIntentSender();
            state(a, Ev.SESSION, "written=" + apk.size() + " ms=" + ms(w0) + " (crc " + crcMs + " plan " + planMs
                    + ", build in all " + ms(t0) + ")");
        } catch (Throwable t) {
            pi.abandonSession(id);
            throw t;
        }

        return new Installer.Session() {
            @Override
            public void commit() throws IOException {
                try (PackageInstaller.Session s = pi.openSession(id)) {
                    s.commit(receiver);
                }
            }

            @Override
            public void abandon() {
                pi.abandonSession(id);
            }
        };
    }

    private static PendingIntent status(Activity a, String action, int code) {
        return PendingIntent.getActivity(a, code, new Intent(a, a.getClass()).setAction(action),
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_MUTABLE);
    }

    /** An installer status intent (the activity's onNewIntent); false if i is none. */
    public static boolean status(Activity a, Intent i) {
        final String action = i.getAction();
        if (ACTION_INSTALLED.equals(action)) {
            try {
                installStatus(a, i);
            } catch (RuntimeException e) {
                failed(a, e);
            }
            return true;
        }
        if (ACTION_UNINSTALLED.equals(action)) {
            synchronized (LOCK) {
                if (afterUninstall == null || awaitingDeleteDialog) return true;
            }
            try {
                uninstallStatus(a, i);
            } catch (RuntimeException e) {
                failed(a, e);
            }
            return true;
        }
        return false;
    }

    @SuppressWarnings("deprecation")  // getParcelableExtra(String, Class) is API 33, the same here
    private static void userAction(Activity a, Intent i, String what) {
        final Intent ui = i.getParcelableExtra(Intent.EXTRA_INTENT);
        state(a, Ev.WAITING_FOR_USER, what);
        if (ui == null) throw new IllegalStateException("missing " + what + " dialog");
        a.startActivity(ui);
    }

    private static void installStatus(Activity a, Intent i) {
        final int st = i.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
        if (st == PackageInstaller.STATUS_PENDING_USER_ACTION) {
            userAction(a, i, "install");
            return;
        }
        final String game = game(a);
        if (st == PackageInstaller.STATUS_SUCCESS) {
            try {
                final PackageInfo info = a.getPackageManager().getPackageInfo(game, 0);
                state(a, Ev.INSTALLED, game + " versionCode=" + info.getLongVersionCode() + " firstInstall="
                        + info.firstInstallTime + " lastUpdate=" + info.lastUpdateTime);
            } catch (PackageManager.NameNotFoundException e) {
                state(a, Ev.FAILED, "install reported success, but " + game + " is not installed");
            }
        } else if (st == PackageInstaller.STATUS_FAILURE_ABORTED) {
            // The player's Cancel on Android's Install dialog: STATUS_FAILURE_ABORTED, "The operation
            // failed because it was actively aborted" (docs/reference/PackageInstaller -
            // developer.android.com.txt); nothing was installed.
            state(a, Ev.CANCELLED, "install status " + st + ": " + i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE));
        } else {
            state(a, Ev.FAILED, "install status " + st + ": " + i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE));
        }
        done();
    }

    // ---- the reinstall: uninstall, then commit the staged session ----

    private static void uninstall(Activity a, String game, Installer.Pending session) {
        synchronized (LOCK) {
            afterUninstall = session;
        }
        state(a, Ev.UNINSTALLING, game + " (the saves in " + BuilderText.FOLDER + "/saves stay)");
        try {
            a.getPackageManager().getPackageInstaller().uninstall(game, status(a, ACTION_UNINSTALLED, 0).getIntentSender());
        } catch (SecurityException e) {
            // PackageInstaller.uninstall is for the installer of record; a reinstalled builder is
            // not (S36: the game's installer becomes null). The system's own dialog then.
            deleteDialog(a, game, "refused: " + e.getMessage());
        }
    }

    /** The second route: the system's uninstall dialog, which returns no result (resumed() checks). */
    private static void deleteDialog(Activity a, String game, String why) {
        Log.i(TAG, "builder: uninstall through the system's dialog (PackageInstaller.uninstall " + why + ")");
        synchronized (LOCK) {
            awaitingDeleteDialog = true;
        }
        a.startActivity(new Intent(Intent.ACTION_DELETE, Uri.parse("package:" + game)));
        state(a, Ev.WAITING_FOR_USER, "uninstall (system dialog)");
    }

    private static void uninstallStatus(Activity a, Intent i) {
        final int st = i.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
        if (st == PackageInstaller.STATUS_PENDING_USER_ACTION) {
            userAction(a, i, "uninstall");
            return;
        }
        if (st == PackageInstaller.STATUS_SUCCESS) {
            work(a, () -> continueAfterUninstall(a));
        } else if (st != PackageInstaller.STATUS_FAILURE_ABORTED) {
            // Not the player's "cancel": the other route may still work (installer of record).
            deleteDialog(a, game(a), "status " + st + ": " + i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE));
        } else {
            state(a, Ev.CANCELLED, "uninstall status " + st + ": " + i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE));
            done();
        }
    }

    /**
     * The activity is shown again (onResume): the system's uninstall dialog returns no result, so
     * once it is gone the game is either uninstalled (go on with the fresh install) or not (cancelled).
     */
    public static void resumed(Activity a) {
        final boolean waiting;
        synchronized (LOCK) {
            waiting = awaitingDeleteDialog;
            awaitingDeleteDialog = false;
        }
        if (waiting) work(a, () -> afterDeleteDialog(a));
    }

    private static void afterDeleteDialog(Activity a) throws Exception {
        final String game = game(a);
        // The uninstaller may still be busy for a moment after its dialog closed.
        for (int n = 0; n < 60 && signers(a, game) != null; n++) Thread.sleep(250);
        if (signers(a, game) != null) {
            state(a, Ev.CANCELLED, "reinstall: " + game + " is still installed (the uninstall was cancelled)");
            done();
            return;
        }
        continueAfterUninstall(a);
    }

    private static Installer.Pending takeSession() {
        synchronized (LOCK) {
            final Installer.Pending session = afterUninstall;
            afterUninstall = null;
            awaitingDeleteDialog = false;
            return session;
        }
    }

    private static void continueAfterUninstall(Activity a) throws Exception {
        if (gameInstalled(a)) throw new IOException("reinstall: game still installed");
        final Installer.Pending session = takeSession();
        if (session == null) throw new IOException("reinstall: the session was lost; ask again");
        session.install();
    }

    // ---- helpers ----

    /** Whether the game this builder builds is installed (any signer). */
    public static boolean gameInstalled(Context c) {
        return signers(c, game(c)) != null;
    }

    /** A number for the screens' next request: now, or above the last one run if the clock went back. */
    public static long nextRequestId(Context c) {
        return Math.max(System.currentTimeMillis(), c.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getLong(LAST_REQUEST, 0) + 1);
    }

    /** The installed game's signer certificates (DER), or null if it is not installed. */
    static byte[][] signers(Context c, String game) {
        try {
            final PackageInfo info = c.getPackageManager().getPackageInfo(game, PackageManager.GET_SIGNING_CERTIFICATES);
            if (info.signingInfo == null) return new byte[0][];
            final Signature[] s = info.signingInfo.getApkContentsSigners();
            final byte[][] der = new byte[s == null ? 0 : s.length][];
            for (int k = 0; k < der.length; k++) der[k] = s[k].toByteArray();
            return der;
        } catch (PackageManager.NameNotFoundException e) {
            return null;
        }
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
