// Built without Gradle (app/build.sh). One activity on display 0 and a Presentation on
// the presentation display (display 2 on the RG DS, docs/spikes/S13-display2-surface-touch.md)
// each hold a SurfaceView; topOnPresentation() says which of them shows the 3DS top screen. Once
// both surfaces exist the native library (app/jni/app.cpp) takes them, starts the guest and
// renders its frames.
// Defaults from the APK (item 138, docs/builder.md): assets/settings.properties, when
// present, gives the defaults of the extras native, lever, audio, gyro, gyrosens, gyroinvert,
// counter and lang below (Settings.java: extra > file > the constant named here; a bad value is refused by
// name, the run does not start). With assets/game/code.elf and assets/game/romfs.bin, and no
// `image` extra, the game is the one the APK carries: code.elf is unpacked once into files/
// (game-code.elf) and the guest reads the RomFS in place from the installed APK, which must hold
// romfs.bin STORED. That run has no frame limit unless a `frames` extra gives one.
// The imported game (item 144, D51; docs/builder.md "The second way"): the template
// dev.okarina.game without assets/game/ plays from files/game/ (romfs.bin, code.elf and the
// stamp GameImport.stampFor), which the import screen on the lower panel makes from the player's
// ROM in Okarina-RGDS/ (app/jni/import.cpp). The order: extras (image, romfs) > assets/game/ >
// files/game/ > the import screen. The developer build dev.okarina.app never imports.
// The shaders (item 141 slice 2): before the first run of a packaged or imported game in
// an activity, the program list made from its RomFS is linked into files/shader-cache on four
// threads behind a screen in the import's look (app/jni/shaders.cpp; Shaders.java); a stamp there
// (the build, GL_RENDERER, GL_VERSION) makes later starts skip it without a screen.
// The shell's settings (item 144 slice 4): without assets/settings.properties the defaults come
// from files/settings.properties, which SettingsScreen.java writes. With it, the screen writes the
// player's changes to files/settings-override.properties, over the builder's values (item 155).
// Intent extras (am start ... --ei <name> <value>):
//   frames   the guest's --frames (default 600; 0 or less: no limit, the default of a packaged game)
//   interval the EGL swap interval, 1 vsync, 0 uncapped (default 1)
//   warmup   seconds before the measurement starts (default 0)
//   measure  seconds measured, then the guest is asked to stop; 0 measures nothing (default 0)
//   wait     the boundary's wait timeout in ms (default 1000 since round 107, WAIT_MS; S11's 100)
//   depthcheck 1: before the guest starts, check the renderer's depth/stencil read-back on all
//            2^24 depths on this GPU and log the result (round 079, ledger A167; default 0)
//   profile  1: log the measured frames' time per stage (round 081, app/jni/app.cpp), and since
//            round 111 the intervals over one refresh by cause and the sound over the window;
//            2: the same with glFinish before each read-back and before the swaps (default 0)
//   audio    1: play the guest's audio through an AAudio stream, which then paces the guest
//            (round 104, app/jni/audio.cpp); 0: no sound, the guest unpaced as before (default 1)
//   audiohw  audio ring target in 4.9 ms blocks, 1-32 (RG DS Vulkan at 60 FPS: 16, otherwise 8)
//   quiet    ms the app waits for the guest's next frame before it ends the run and the guest
//            (round 105; 0 never; default 5000)
//   counter  1: R3's counter of new pictures a second (round 150, app/jni/counter.h) is shown from
//            the start, also in a measured run (--ei measure, --ei profile, --es input), where R3
//            otherwise cannot show it - for the counter's own cost row in docs/architecture/09-performance.md; any other
//            value: hidden at the start, as always (the owner's H12; default 0)
//   skip     which replayed frames are not presented (round 115, app/jni/app.cpp skip_present):
//            0 newest (round 111: not while a newer one is ready), 4 only a frame whose screens
//            changed since the last present (and not while two newer ones are ready); round 130
//            removed rules 1-3 (default SKIP)
//   place    round 155: where the render thread and the guest run for the whole run (app.cpp
//            run_nice, run_cores), bits: 0 the nice value they inherit (-10; a wake raises it
//            for 3 s) and any core; 1 nice -16, the sink's AudioTrack thread's value; 2 the render
//            thread alone on core 3, the guest on cores 0-2; 3 both (default PLACE)
//   lever    the guest's experimental levers (D39, item 118), one bit each, passed on as
//            the guest's --lever <mask> (runtime/hle/ipc.h kLever*); 0 passes nothing. A mask given
//            is the whole mask and replaces the default (D46, D47): the default is 24 = 8
//            (the top on the whole panel, item 111 (b)) + 16 (bit 4, the renderer's: the top's 2D
//            draws back to 1:1, only with bit 8); --ei lever 8 is the stretched HUD, --ei lever 0
//            the letterboxed top (default 24)
//   vulkan   0 GLES, 1 Vulkan with preparation, 2 Vulkan without preparation.
//            Packaged and imported USA Rev 1 games use Vulkan at 2x and DDS 3x.
//   native   1: the screens rendered at the panels' own size, 640x384 and 640x480, and presented
//            1:1 (item 109, runtime/pica/replay/targets.h); 2: each at twice its 3DS size,
//            800x480 and 640x480, the top box-filtered to its 640x384 place (item 111, D45,
//            app/jni/blit.h); any other value, 0 included: 1x (default 2, D46: 2x with the
//            top on the whole panel; on the RG DDS 1 with lever 0, exactly 3x; --ei native 0
//            --ei lever 0 is the picture before it)
//   gyro     item 128: 1 aims by motion, the gyroscope's turn given to the game
//            (app/jni/motion.cpp); 0 off, the angles stay 0 (default 1)
//   gyrosens the turn given per turn of the device in percent, 1-1000; out of range: off for the
//            run, by name (default 100, as the device turns)
//   gyroinvert bit 0 turns yaw, bit 1 pitch the other way (default 0)
//   stop_frame item 126: the guest's --stop-at-frame: at that frame the guest stops as at
//            a request the port has not implemented ("guest: STOP forced at frame N (test)"), to
//            try the end screen and the end log in Okarina-RGDS/logs; in every build; 0 or less
//            passes nothing (default 0)
//   pica_stop_frame item 158: the renderer's test hook: the first draw at or after that
//            frame stops as one the renderer cannot draw - in a release build (the player's mode)
//            it is left out, told once and the game plays on; in the developer build the run ends
//            with "pica: STOP DRAWELEMENTS (0x22F) forced by the test hook ..."; 0 or less: none
// and (am start ... --es <name> <value>; round 079), each a plain file or directory name in the
// app's private files directory, never a path (AGENTS.md section 1, Device; app/push-game.sh puts
// the files there):
//   image    the program the guest runs, e.g. code.elf (default: the synthetic program
//            f_boundary_draw from the native-library directory, round 078's run)
//   romfs    the guest's --romfs, <name>:<offset>:<size>, e.g. oot3d.cci:0x2fd800:0x1c00c3f0
//            (default: none)
//   save     the guest's --save-dir (default save); a new name gives a run without save files.
//            A packaged game without this extra keeps its saves in shared storage instead,
//            Okarina-RGDS/saves (item 140; sharedSaves() below)
//   input    the guest's --input-script, e.g. walk.input (round 094; default: none, the buttons
//            are the player's). With a script the guest takes no input from the app.
//   fault    a start-up failure to force on the device (round 105): session (no replay
//            session) or spawn (posix_spawn fails); the run ends by name (default: none)
//   language item 145: the guest's --language, the language the game is asked for when
//            it has it (runtime/guest/title.h), e.g. de (default: settings' lang, 1-5 one
//            the builder chose, 0 the system's, Locale.getDefault().getLanguage()). The in-game
//            menu's choice (app/jni/menu.h, files/settings.txt) wins over both (app.cpp)
//   state    item 131 (D43): the run starts from the savestate states/<state> (L3+R3
//            saves into states/quick; docs/savestate.md, "In the app"), with the save as it is
//            in `save` (default: none, the run starts from the beginning). A packaged game with
//            its saves in shared storage keeps its states there too, Okarina-RGDS/states
//            (item 140)
package dev.okarina.app;

import android.app.Activity;
import android.app.Presentation;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.AssetFileDescriptor;
import android.net.Uri;
import android.os.Environment;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;
import android.hardware.display.DisplayManager;
import android.media.AudioManager;
import android.graphics.Color;
import android.widget.ImageView;
import android.view.Gravity;
import android.text.style.TypefaceSpan;
import android.text.style.RelativeSizeSpan;
import android.text.style.ForegroundColorSpan;
import android.text.SpannableStringBuilder;
import android.graphics.drawable.GradientDrawable;
import android.os.Build;
import android.os.BatteryManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.os.PowerManager;
import android.util.Log;
import android.view.Display;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.Window;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import android.view.WindowManager;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Properties;
import java.util.concurrent.atomic.AtomicLong;
import java.util.zip.CRC32;

public final class Main extends Activity {
    private static final String TAG = "OOT3D";

    // Which display shows which 3DS screen, the one place it is decided (round 079). On the RG DS
    // display 0 is the LOWER panel and display 2 the UPPER one: the owner saw round 079's app (top
    // screen on display 0) show the 3DS top screen on the lower panel (2026-11-26, ledger A168,
    // A103 invalidated). So the 3DS top screen goes to the presentation display (2) and the bottom
    // screen, the one with touch on a 3DS, to the activity's display (0).
    // The RG DDS has it the other way round, and its panels tell: display 0 is 1200x720 (5:3, three
    // times the 3DS top screen), display 2 is 960x720 (4:3, three times the bottom one), read with
    // dumpsys display on 2026-12-16. So the top screen goes to the activity's display when that one
    // is the longer shape, and to the presentation otherwise (the RG DS: both 640x480).
    private static boolean topOnPresentation(Display activity, Display other) {
        final Display.Mode a = activity.getMode(), p = other.getMode();
        // A mode is the panel's own, upright on the RG DDS (720x1200): long side against short side.
        final long al = Math.max(a.getPhysicalWidth(), a.getPhysicalHeight());
        final long as = Math.min(a.getPhysicalWidth(), a.getPhysicalHeight());
        final long pl = Math.max(p.getPhysicalWidth(), p.getPhysicalHeight());
        final long ps = Math.min(p.getPhysicalWidth(), p.getPhysicalHeight());
        return al * ps <= pl * as;
    }

    // Round 107: the boundary's wait timeout by default, ms (the "wait" extra). S11's 100 ms is
    // shorter than waits that are no stall: on the RG DS the first frame's wait (the guest's
    // start, 200-262 ms) and the app's slowest title frames (a shader compile: frame work up to
    // 142 ms, while the guest waits on the full frame queue) timed out in every title run
    // ("timeouts guest 0-1 app 2"), so a timeout said nothing was wrong. At 1000 ms a timeout
    // means one side gave no sign for a second. The cost: the guest notices a dead app, and the
    // app a guest that exits without a word, up to a second later (each named when it happens);
    // a quiet guest is still ended by its own limit (quiet), checked once per timeout.
    private static final int WAIT_MS = 1000;

    // Round 115: the skip rule by default (the "skip" extra; app/jni/app.cpp skip_present): 4,
    // only a frame whose screens changed is presented. Measured on the RG DS title
    // (docs/architecture/07-audio.md): it keeps the sound in real time (204.43 audio frames/s, 0.06 %
    // silence) and shows 89 % of the new pictures exactly two refreshes after the one before,
    // against 83 % (rule 1) and 67 % (rule 0, round 111's).
    private static final int SKIP = 4;
    // Round 155: the threads' placement unless --ei place says otherwise (app.cpp Place): both
    // levers. Measured on the RG DS (docs/architecture/09-performance.md round 155): late pictures -48 % over the sword
    // route and the village walk; either lever alone did not meet the round's keep rule.
    private static final int PLACE = 3;

    static {
        System.loadLibrary("oot3d");
    }

    // Round 107: start() returns the run's number (0: none), and the calls below take it, so an
    // activity that a newer one has replaced acts on nothing (app/jni/app.cpp).
    private static native long start(Surface top, Surface bottom, int topDisplay,
                                     int bottomDisplay, String files, String libs,
                                     int frames, int interval, int warmup, int measure, int wait,
                                     int depthcheck, int profile, int audio, int audioHw,
                                     String image, String romfs, String save, String input,
                                     String fault, int quiet, int skip, int counter,
                                     int place, int lever, int nativeRes, String state,
                                     int gyro, int gyroSens, int gyroInvert,
                                     String apkRomfs, String sourceDir, String sharedSave,
                                     String gameRomfs, String language, int vulkan, int stopFrame,
                                     int picaStopFrame);
    // item 144 (app/jni/import.cpp): the import into files/game/, blocking (run on a
    // thread of its own); "<kind>\n<romfs size>\n<detail>" (GameImport.parse). importStop(id)
    // stops import `id` and any earlier one; the progress is the running import's bytes hashed.
    private static native String importGame(String rom, String outDir, String dataDir, long id);
    private static native long importDone();
    private static native long importTotal();
    private static native void importStop(long id);
    private static final AtomicLong IMPORT_IDS = new AtomicLong();
    // item 141 slice 2 (app/jni/shaders.cpp, shader_prep.h): the program list linked into
    // the shader cache before the run of a packaged or imported game, blocking (run on a thread
    // of its own); "<result>\n<why>" (Shaders.parse). The progress is the running prepare's phase
    // (Shaders.IDLE..DONE) and its programs done of all; shaderStop(id) stops prepare `id` and
    // any earlier one before its next link.
    private static native String shaderPrepare(String files, String romfs, String code,
                                               String pack, long id);
    private static native long vulkanProgress();
    private static native int shaderPhase();
    private static native int shaderDone();
    private static native int shaderTotal();
    private static native void shaderStop(long id);
    private static final AtomicLong SHADER_IDS = new AtomicLong();
    // Round 105: whether the run is still going on; and the activity's end, which ends a run
    // that still goes on and releases what the run left (app/jni/app.cpp). Round 107: pause()
    // when the activity leaves the screen (it returns once the render thread no longer touches
    // either surface), resume() when it is back with both.
    private static native boolean running(long run);
    private static native void pause(long run);
    private static native void resume(long run, Surface top, Surface bottom);
    private static native String stop(long run);
    // Round 118: how the run ended, a line for the player; null while it goes on.
    private static native String ended(long run);
    // Whether it ended by the in-game menu's "Quit game": the app closes then.
    private static native boolean playerQuit(long run);
    // Item 131: the newest line about a savestate ("saved: ...", "load refused: ..."), once;
    // null when there is no new one. Shown over the lower panel for NOTE_MS.
    private static native String note(long run);
    // The in-game menu (app_android.cpp): the battery in percent for its status line.
    private static native void menuStatus(int battery);
    // The lower screen's Display.getRotation() (app/jni/motion_core.h, to_screen), before start():
    // the sensors' axes do not turn with the picture.
    private static native void motionRotation(int rotation);
    private static final int NOTE_MS = 3000;
    // Round 138 (item 74): a system event for the game, written into the boundary's
    // app_event word (runtime/shared/boundary.h, "System events"; app/jni/input.cpp): HOME (1) or
    // SLEEP (2), boundary::kEventHome and kEventSleep.
    private static native void system(int event);
    private static final int EVENT_HOME = 1, EVENT_SLEEP = 2;

    private static String text(Intent i, String name, String otherwise) {
        final String v = i.getStringExtra(name);
        return v != null ? v : otherwise;
    }

    // item 138: the game the APK carries. The name of the unpacked code.elf in files/ (a
    // plain name, app.cpp plain_name) and its stamp.
    private static final String PACKED_IMAGE = "game-code.elf";
    private static final String PACKED_STAMP = "game-code.elf.stamp";

    private boolean hasAsset(String dir, String name) throws IOException {
        for (String f : getAssets().list(dir)) if (f.equals(name)) return true;
        return false;
    }

    // assets/settings.properties (built: a built APK, the builder's choice), else
    // files/settings.properties (the shell: the settings screen's, item 144 slice 4), else
    // null.
    private Properties settingsFile(boolean built) throws IOException {
        final Properties p = new Properties();
        if (built) {
            try (InputStream in = getAssets().open(SettingsScreen.FILE)) {
                p.load(in);
            }
            return p;
        }
        // Only the shell: the developer build's runs take their values from extras and constants.
        final File own = new File(getFilesDir(), SettingsScreen.FILE);
        if ((launcher == null && !IMPORT_PACKAGE.equals(getPackageName())) || !own.isFile()) return null;
        try (InputStream in = new FileInputStream(own)) {
            p.load(in);
        }
        return p;
    }

    // The settings of this start (Settings.forStart): the extras, and in a built APK the player's
    // overrides over the builder's file (item 155 step 5, D58). Any package that carries
    // assets/settings.properties reads its overrides, so dev.okarina.s36game (the builder's
    // development package) behaves as dev.okarina.game. A refused override file does not stop
    // the start (Settings.forStart says why not); one line here names it.
    private Settings settings(Intent i) throws IOException, Settings.Refused {
        // The standalone app ignores the old settings screen, including files left by updates.
        if (launcher != null) {
            return Settings.launcher(Launcher.displaySettings(
                    new File(runtimeFiles(), "settings.txt").getPath(), Settings.rgDds(panelSize)));
        }
        final boolean built = hasAsset("", SettingsScreen.FILE);
        final Properties file = settingsFile(built);
        final File own = new File(getFilesDir(), Settings.OVERRIDE_FILE);
        final StringBuilder refused = new StringBuilder();
        InputStream in = null;
        if (built && own.isFile()) {
            try {
                in = new FileInputStream(own);
            } catch (IOException x) {
                refused.append(Settings.OVERRIDE_FILE + ": cannot be opened: " + x.getMessage());
            }
        }
        try {
            final Settings s = Settings.forStart(extrasOf(i), built, file, in, refused);
            if (refused.length() > 0) {
                Log.e(TAG, "settings: override refused: " + refused + "; the builder's values are used, "
                           + Settings.OVERRIDE_FILE + " is kept");
            }
            return s;
        } finally {
            if (in != null) in.close();
        }
    }

    private static long[] sizeAndCrc(File f) throws IOException {
        final CRC32 crc = new CRC32();
        long size = 0;
        final byte[] buf = new byte[1 << 16];
        try (InputStream in = new FileInputStream(f)) {
            for (int n; (n = in.read(buf)) > 0; size += n) crc.update(buf, 0, n);
        }
        return new long[] {size, crc.getValue()};
    }

    private static String readStamp(File f) {
        try (InputStream in = new FileInputStream(f)) {
            final byte[] buf = new byte[256];
            final int n = in.read(buf);
            return n > 0 ? new String(buf, 0, n, StandardCharsets.UTF_8) : null;
        } catch (IOException x) {
            return null;
        }
    }

    // code.elf from the APK into files/PACKED_IMAGE, once: it is unpacked again when the package
    // was updated (a new APK) or the file on disk is not the one the stamp describes.
    private void unpackCode() throws IOException, PackageManager.NameNotFoundException {
        final File dir = getFilesDir();
        final File elf = new File(dir, PACKED_IMAGE), stamp = new File(dir, PACKED_STAMP);
        final long updated = getPackageManager().getPackageInfo(getPackageName(), 0).lastUpdateTime;
        if (elf.isFile()) {
            final long[] have = sizeAndCrc(elf);
            if (Settings.unpackedCurrent(readStamp(stamp), updated, have[0], have[1])) {
                Log.i(TAG, "game: " + PACKED_IMAGE + " is current (" + have[0] + " bytes)");
                return;
            }
        }
        final File tmp = new File(dir, PACKED_IMAGE + ".tmp");
        stamp.delete();
        try (InputStream in = getAssets().open("game/code.elf");
             OutputStream out = new FileOutputStream(tmp)) {
            final byte[] buf = new byte[1 << 16];
            for (int n; (n = in.read(buf)) > 0; ) out.write(buf, 0, n);
        }
        if (!tmp.renameTo(elf)) throw new IOException("cannot rename " + tmp + " to " + elf);
        final long[] now = sizeAndCrc(elf);
        try (OutputStream out = new FileOutputStream(stamp)) {
            out.write(Settings.stampFor(updated, now[0], now[1]).getBytes(StandardCharsets.UTF_8));
        }
        Log.i(TAG, "game: " + PACKED_IMAGE + " unpacked (" + now[0] + " bytes)");
    }

    // item 140 (owner 2026-12-05, option B): a packaged game's saves live in a folder of
    // the shared storage, Okarina-RGDS/saves, which an uninstall keeps: a build signed with
    // another key (a lost key) installs only after an uninstall, and finds the saves again. On
    // API 30+ the app needs "all files access" (MANAGE_EXTERNAL_STORAGE), which the player grants
    // once in the system's settings; before 30, WRITE_EXTERNAL_STORAGE (the manifest's
    // requestLegacyExternalStorage keeps the plain paths on 29). The native side checks the path's
    // shape and that the folder is a real directory (app/jni/shared_save.h).
    static final String SHARED_SAVES = SharedFolder.NAME + "/saves";
    static final String SHARED_STATES = SharedFolder.NAME + "/states";
    private static final int ASK_STORAGE = 1;
    private boolean askedStorage;  // the settings screen was opened once by this activity

    private boolean hasStorage() {
        if (Build.VERSION.SDK_INT >= 30) return Environment.isExternalStorageManager();
        return checkSelfPermission(android.Manifest.permission.WRITE_EXTERNAL_STORAGE)
               == PackageManager.PERMISSION_GRANTED;
    }

    @SuppressWarnings("deprecation")
    private void askStorage() {
        askedStorage = true;
        if (Build.VERSION.SDK_INT >= 30) {
            try {
                startActivity(new Intent(
                        android.provider.Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName())));
            } catch (android.content.ActivityNotFoundException x) {
                startActivity(new Intent(
                        android.provider.Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            }
        } else {
            requestPermissions(new String[] {android.Manifest.permission.WRITE_EXTERNAL_STORAGE},
                               ASK_STORAGE);
        }
    }

    @Override
    public void onRequestPermissionsResult(int code, String[] names, int[] results) {
        if (code == ASK_STORAGE) update();  // before API 30: granted or not, update() decides
    }

    private File selectedRoot;

    @SuppressWarnings("deprecation")
    private File storageRoot() {
        return selectedRoot != null ? selectedRoot : Environment.getExternalStorageDirectory();
    }

    @SuppressWarnings("deprecation")
    private SharedFolder.Volumes volumes() {
        SharedFolder.Volumes result = new SharedFolder.Volumes(Environment.getExternalStorageDirectory());
        if (Build.VERSION.SDK_INT >= 30) {
            for (StorageVolume volume : getSystemService(StorageManager.class).getStorageVolumes()) {
                if (!volume.isPrimary() && volume.isRemovable()
                        && Environment.MEDIA_MOUNTED.equals(volume.getState()))
                    result.addCard(volume.getUuid(), volume.getDirectory());
            }
        }
        return result;
    }

    private File runtimeFiles() {
        return store == null ? getFilesDir() : store.files;
    }

    private GameStore selectedStore() throws IOException {
        String id = launcher.volumeId();
        if (id == null || SharedFolder.Volumes.INTERNAL.equals(id))
            return new GameStore(getFilesDir());
        // Only accept a single directory component supplied by Android.
        if (!id.matches("[A-Za-z0-9_-]+")) throw new IOException("Invalid volume ID");
        StorageManager manager = getSystemService(StorageManager.class);
        for (File dir : getExternalFilesDirs(null)) {
            if (dir == null) continue;
            StorageVolume volume = manager.getStorageVolume(dir);
            if (volume == null || !id.equals(volume.getUuid()) || volume.isPrimary()
                    || !Environment.MEDIA_MOUNTED.equals(volume.getState())) continue;
            File files = new File(getFilesDir(), "card-" + id);
            if (!files.isDirectory() && !files.mkdirs()) throw new IOException("Cannot create " + files);
            return new GameStore(files, dir);
        }
        throw new IOException("SD card app storage unavailable: " + id);
    }

    void chooseStorage() {
        chosen = false;
        importing = true;
        launcher.locations(volumes(), Settings.rgDds(panelSize));
    }

    // Migrate the old folder only on the selected volume, before creating anything.
    private boolean settleFolder() {
        final File root = storageRoot();
        final SharedFolder.Outcome o = SharedFolder.settle(root);
        Log.i(TAG, "folder: " + o + " (" + new File(root, SharedFolder.NAME) + ")");
        final String why = SharedFolder.refusal(o, root, de);
        if (why == null) return true;
        answeredStorage();  // the storage line's tap goes; the refusal takes its place
        refuse(why);
        return false;
    }

    private File sharedSaves() {
        return new File(storageRoot(), SHARED_SAVES);
    }

    // Item 140: the savestates beside the saves (app.cpp shared_states_path makes the same path).
    private File sharedStates() {
        return new File(storageRoot(), SHARED_STATES);
    }

    // What a packaged game kept in its private storage before item 140 moves over once: `from`
    // (files/save/savedata, files/states) is copied to `to` in the shared folder (`to`.tmp first,
    // each file synced, renamed in place when whole), then `keep` (files/save, files/states) is
    // renamed to <name>-moved and kept, never deleted. When `to` already holds something, nothing
    // is copied and the private files stay where they are (logged).
    private void moveOnce(File from, File to, File keep) throws IOException {
        if (!from.isDirectory()) return;
        final String[] in = from.list();
        if (in == null || in.length == 0) return;
        final String[] there = to.list();
        if (there != null && there.length > 0) {
            Log.i(TAG, "saves: " + keep + " is kept; " + to + " already holds files, they are used");
            return;
        }
        if (to.isDirectory() && !to.delete()) throw new IOException("cannot replace empty " + to);
        final File tmp = new File(to.getPath() + ".tmp");
        deleteTree(tmp);
        final long[] n = copyTree(from, tmp);
        if (!tmp.renameTo(to)) throw new IOException("cannot rename " + tmp + " to " + to);
        final File moved = new File(keep.getPath() + "-moved");
        if (!moved.exists() && keep.renameTo(moved)) {
            Log.i(TAG, "saves: moved " + n[0] + " files (" + n[1] + " bytes) from " + from + " to "
                       + to + "; the old ones kept as " + moved);
        } else {
            Log.i(TAG, "saves: copied " + n[0] + " files (" + n[1] + " bytes) from " + from + " to "
                       + to + "; " + keep + " stays (" + moved.getName()
                       + " exists or the rename failed)");
        }
    }

    // {files, bytes}; each file synced before the copy counts as whole.
    private static long[] copyTree(File from, File to) throws IOException {
        if (!to.mkdirs() && !to.isDirectory()) throw new IOException("cannot make " + to);
        final long[] n = {0, 0};
        final File[] list = from.listFiles();
        if (list == null) throw new IOException("cannot list " + from);
        for (File f : list) {
            final File t = new File(to, f.getName());
            if (f.isDirectory()) {
                final long[] m = copyTree(f, t);
                n[0] += m[0];
                n[1] += m[1];
                continue;
            }
            try (FileInputStream in = new FileInputStream(f);
                 FileOutputStream out = new FileOutputStream(t)) {
                final byte[] buf = new byte[1 << 16];
                for (int k; (k = in.read(buf)) > 0; ) {
                    out.write(buf, 0, k);
                    n[1] += k;
                }
                out.getFD().sync();
            }
            ++n[0];
        }
        return n;
    }

    private static void deleteTree(File f) {
        final File[] list = f.listFiles();
        if (list != null) for (File c : list) deleteTree(c);
        f.delete();
    }

    // "<sourceDir>:<offset>:<size>" for romfs.bin in the installed APK. openFd works only for an
    // asset stored uncompressed (docs/builder.md: the builder stores it, 4-byte aligned).
    private String packedRomfs() throws IOException {
        try (AssetFileDescriptor fd = getAssets().openFd("game/romfs.bin")) {
            return getApplicationInfo().sourceDir + ":" + fd.getStartOffset() + ":"
                   + fd.getDeclaredLength();
        } catch (FileNotFoundException x) {
            throw new IOException("game/romfs.bin is compressed in the APK; it must be STORED", x);
        }
    }

    // "<sourceDir>:<offset>:<size>" for the shader pack the builder may have put into the APK
    // (docs/builder.md, "The shader cache in the APK"), or "": without one the first start links
    // every program. A pack that cannot be read in place never stops the start.
    private String packedShaders() {
        try {
            if (!hasAsset("game", SHADER_PACK)) return "";
            try (AssetFileDescriptor fd = getAssets().openFd("game/" + SHADER_PACK)) {
                return getApplicationInfo().sourceDir + ":" + fd.getStartOffset() + ":"
                       + fd.getDeclaredLength();
            }
        } catch (IOException x) {
            Log.e(TAG, "shaders: " + SHADER_PACK + " is NOT used: " + x.getMessage());
            return "";
        }
    }
    private static final String SHADER_PACK = "shader-cache.pack";

    // The standalone launcher and the game template import files. The developer build uses extras.
    private Launcher launcher;
    private GameStore store;
    private boolean chosen;
    static final String IMPORT_PACKAGE = "dev.okarina.game";
    private static final String GAME_DIR = "game", GAME_STAMP = "stamp";

    private File gameDir() {
        return new File(runtimeFiles(), GAME_DIR);
    }

    // "<files>/game/romfs.bin:0:<size>" when files/game/ holds a whole import (its stamp matches
    // the files as they are), else null (app.cpp game_romfs_ok checks the same shape).
    private String importedRomfs() throws IOException {
        final File dir = gameDir(), romfs = new File(dir, "romfs.bin"), elf = new File(dir, "code.elf");
        if (!romfs.isFile() || !elf.isFile()) return null;
        final long[] e = sizeAndCrc(elf);
        final long size = GameImport.romfsIfCurrent(readStamp(new File(dir, GAME_STAMP)),
                                                    romfs.length(), e[0], e[1]);
        if (size <= 0) {
            Log.i(TAG, "import: files/game/ does not match its stamp; the import screen shows");
            return null;
        }
        Log.i(TAG, "import: files/game/ is current (romfs.bin " + size + " bytes)");
        return romfs.getPath() + ":0:" + size;
    }

    // The stamp after import_romfs has synced and renamed both files: through stamp.tmp, synced,
    // renamed; only then does the import count.
    private void writeStamp(File dir, String expectedSize) throws IOException {
        long size = new File(dir, "romfs.bin").length();
        if (size <= 0 || !Long.toString(size).equals(expectedSize))
            throw new IOException("Imported RomFS missing or incomplete");
        final File elf = new File(dir, "code.elf");
        final long[] e = sizeAndCrc(elf);
        final String text = GameImport.stampFor(size, e[0], e[1]);
        final File tmp = new File(dir, GAME_STAMP + ".tmp");
        try (FileOutputStream out = new FileOutputStream(tmp)) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
            out.getFD().sync();
        }
        if (!tmp.renameTo(new File(dir, GAME_STAMP))) throw new IOException("cannot rename " + tmp);
    }

    // Item 140's shared saves for a packaged or imported game: the folder made, the private
    // saves and states moved over once; its path for the native side.
    private String sharedSaveDir() throws IOException {
        final File shared = sharedSaves();
        if (!shared.mkdirs() && !shared.isDirectory()) {
            throw new IOException("the save folder " + shared + " cannot be made");
        }
        final File files = getFilesDir(), save = new File(files, "save");
        moveOnce(new File(save, "savedata"), new File(shared, "savedata"), save);
        final File states = new File(files, "states");
        moveOnce(states, sharedStates(), states);
        return shared.getPath();
    }

    private static Map<String, Object> extrasOf(Intent i) {
        final Map<String, Object> m = new HashMap<>();
        final Bundle b = i.getExtras();
        if (b != null) for (String k : b.keySet()) m.put(k, b.get(k));
        return m;
    }

    private final Surface[] surface = new Surface[2];  // [0] the 3DS top screen, [1] the bottom
    private final int[] displayId = new int[2];
    private Presentation presentation;
    private boolean started;
    private boolean refused;   // item 138: a start-up refusal was shown; the run never starts
    private long run;          // the native run this activity started (0: none)
    private boolean resumed;   // between onResume and onPause
    private boolean shown;     // the run has the two surfaces (not paused)
    // Round 118: the owner took a renderer's stop, whose screens stay frozen, for a hang. Once a
    // second the activity asks whether the run has ended; when it has, the line ended() gives is
    // shown over the lower panel (and logged), and the screens keep their last frame below it.
    private TextView endText;
    private TextView noteText;  // item 131: a savestate's line, for NOTE_MS
    private final Runnable hideNote = () -> noteText.setVisibility(View.GONE);
    private final Handler poll = new Handler(Looper.getMainLooper());
    private int statusTick;

    private int batteryPercent() {
        final BatteryManager bm = getSystemService(BatteryManager.class);
        final int p = bm == null ? -1 : bm.getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY);
        return p >= 0 && p <= 100 ? p : -1;
    }

    private final Runnable check = new Runnable() {
        @Override public void run() {
            if (!started) return;
            final String why = running(run) ? null : ended(run);
            if (vulkan == 1) showVulkanProgress(why == null ? vulkanProgress() : -1);
            // The player's own end needs no line: the activity finishes (onDestroy: stop()) and its
            // task goes from the recents list, so Android shows its launcher again.
            if (why != null && playerQuit(run)) {
                Log.i(TAG, "the player quit the game: the app closes");
                finishAndRemoveTask();
                return;
            }
            if (statusTick++ % 40 == 0) menuStatus(batteryPercent());
            final String n = note(run);
            if (n != null) {
                noteText.setText(n);
                noteText.setVisibility(View.VISIBLE);
                poll.removeCallbacks(hideNote);
                poll.postDelayed(hideNote, NOTE_MS);
            }
            // After its end the run may start again from a state (SELECT+L3+R3, app.cpp
            // wait_for_load()): the end line goes, and the polling never stops.
            if (why == null) {
                if (shownEnd != null) {
                    Log.i(TAG, "shown: the end line is gone, a run from the state goes on");
                    endText.setVisibility(View.GONE);
                    shownEnd = null;
                }
            } else if (!why.equals(shownEnd)) {
                Log.i(TAG, "shown: " + why);
                endText.setText(why);
                endText.setVisibility(View.VISIBLE);
                shownEnd = why;
            }
            poll.postDelayed(this, 250);
        }
    };
    private String shownEnd;  // the end line shown (null: none)

    private final class Holder implements SurfaceHolder.Callback {
        private final int screen;

        Holder(int screen) {
            this.screen = screen;
        }

        @Override public void surfaceCreated(SurfaceHolder h) { }

        @Override public void surfaceChanged(SurfaceHolder h, int format, int w, int hh) {
            Log.i(TAG, "surface " + screen + " " + w + "x" + hh);
            surface[screen] = h.getSurface();
            panelSize[screen][0] = w;
            panelSize[screen][1] = hh;
            // The game draws 30 pictures a second. Android 16 on the RG DDS takes that for a reason
            // to compose at 30 Hz too: after some 14 s of the title the compositor's interval went
            // from 16.7 to 33.3 ms, and the app, which places each picture two intervals after the
            // last (app.cpp picture_refresh), showed 15 a second (2026-12-16). So both windows ask
            // for 60 Hz, what every panel here has.
            // The RG DS (Android 14, the one rate) is the same with and without it: the boss replay
            // three times each on 2026-12-16, 30.1 pictures a second and 98.9-99.4 % on time both.
            if (Build.VERSION.SDK_INT >= 30)
                surface[screen].setFrameRate(60f, Surface.FRAME_RATE_COMPATIBILITY_DEFAULT);
            update();
        }

        // SurfaceHolder.Callback: "If you have a rendering thread that directly accesses the
        // surface, you must ensure that thread is no longer touching the Surface before returning
        // from this function" (docs/reference/SurfaceHolder.Callback - Android Developers.txt):
        // update() pauses the run, and the native pause() returns only then.
        @Override public void surfaceDestroyed(SurfaceHolder h) {
            Log.i(TAG, "surface " + screen + " destroyed");
            surface[screen] = null;
            update();
        }
    }

    // Round 107: the run is shown while the activity is resumed and both surfaces exist; the
    // first time that holds it starts, after that it is paused and resumed (app/jni/app.cpp).
    // Leaving the app pauses the game rather than ending it (the integrator's decision for
    // round 107): HOME or the screen going off pauses it, coming back resumes it. On the RG DS
    // HOME destroys only the activity's surface (display 0); the presentation's stays.
    private void update() {
        final boolean want = resumed && surface[0] != null && surface[1] != null;
        if (!started) {
            if (!want || refused || importing || shaderId != 0) return;
            // Item 141: the run the links before play held back starts with what startRun had.
            if (pendingLaunch != null) {
                final Runnable r = pendingLaunch;
                pendingLaunch = null;
                r.run();
            } else {
                startRun();
            }
            return;
        }
        if (want == shown) return;
        shown = want;
        if (want) resume(run, surface[0], surface[1]);
        else pause(run);
    }

    @Override
    protected void onResume() {
        super.onResume();
        resumed = true;
        // The player may have copied the ROM in a file manager. Leave an
        // existing selection, an import in progress or its refusal alone.
        if (launcher != null && launcher.waitingForRom()) {
            scanAgain();
            return;
        }
        update();
    }

    // Round 138 (item 74): leaving the app is also told to the game, as the 3DS tells an
    // application: the screen going off (the power key, the shell closed) as SLEEP, everything
    // else (HOME, the recents list, another app on top) as HOME; the guest queues it with APT at
    // its next frame (runtime/hle/ipc_hid.cpp) and the game pauses and resumes itself as it does
    // on a 3DS. PowerManager.isInteractive(): "When this method returns false, the device is
    // dozing or asleep ... The main screen is usually turned off while in this state"
    // (docs/reference/PowerManager - Android Developers.txt); the activity lifecycle page names
    // "the device screen turning off" among what pauses an activity (docs/reference/The activity
    // lifecycle - Android Developers.txt). ASSUMPTION: when the power key turns the screen off,
    // isInteractive() is already false in onPause; flips if the RG DS logs "event HOME" for a
    // screen-off (the log line below names which was sent). An activity that is finishing (BACK)
    // ends the run instead, and sends nothing; so does recreate() or a configuration change
    // (round 141, item 99): isChangingConfigurations() is true for an activity being torn down to
    // be recreated (docs/reference/Activity.isChangingConfigurations - Android Developers.txt),
    // and the run ends with it. ASSUMPTION: it is already true in onPause of a recreate() on the
    // RG DS; flips if logcat shows "pause: event HOME" at a recreate.
    @Override
    protected void onPause() {
        if (started && !isFinishing() && !isChangingConfigurations()) {
            final PowerManager pm = (PowerManager) getSystemService(Context.POWER_SERVICE);
            final boolean asleep = pm != null && !pm.isInteractive();
            Log.i(TAG, "pause: event " + (asleep ? "SLEEP" : "HOME") + " for the game");
            system(asleep ? EVENT_SLEEP : EVENT_HOME);
        }
        if (launcher != null) launcher.pause();
        resumed = false;
        update();
        super.onPause();
    }

    // Item 140: the line while the run waits for the storage access, and the settings screen
    // opened once by itself; a tap on the line opens it again.
    private void waitForStorage(boolean rom) {
        Log.i(TAG, "saves: waiting for all files access (" + SHARED_SAVES + ")");
        if (launcher != null) {
            launcher.storage(Settings.rgDds(panelSize), this::askStorage);
            if (!askedStorage) askStorage();
            return;
        }
        endText.setText(rom ? GameImport.text("storage", de)
                : "Your saves go to the folder " + SHARED_SAVES + ", which stays when the "
                  + "app is removed. Allow \"All files access\" for this app, then come "
                  + "back. Tap here to open the setting.");
        endText.setVisibility(View.VISIBLE);
        endText.setOnClickListener(v -> askStorage());
        if (!askedStorage) askStorage();
    }

    // A start-up refusal named on the lower panel and in logcat; nothing is started.
    private void refuse(String why) {
        Log.e(TAG, "FAIL start-up: " + why);
        refused = true;
        endText.setText(why);
        endText.setVisibility(View.VISIBLE);
    }

    private void answeredStorage() {
        if (endText.getVisibility() == View.VISIBLE && shownEnd == null) {
            endText.setVisibility(View.GONE);  // the storage line, now answered
            endText.setOnClickListener(null);
            endText.setClickable(false);
        }
    }

    // --- item 144: the import screen on the lower panel (touch and gamepad) ------------
    // In the device screens' look (Look.java, Ui.java; docs/builder.md "The look on the device"):
    // the stone, a header, one card with the title, what the state shows and its buttons below.
    private LinearLayout importView;   // over the lower panel while no game is there
    private TextView importTitle, importBody, importCount, importPercent;
    private ImageView importDoneMark;  // the check beside the title once the game is imported
    private LinearLayout alertBox;     // a refusal's two lines
    private TextView alertOne, alertTwo, alertRom;
    private LinearLayout folderChip;   // where the ROM goes (no ROM found)
    private LinearLayout romList;      // the ROMs to pick from (several found)
    private LinearLayout progressBox;  // percent, MB and the bar while importing
    private ProgressBar importBar;
    private ScrollView importScroll;
    private LinearLayout importButtons;
    private boolean importing;        // the screen is up: update() starts no run
    private long importId;            // the running import's id (0: none)
    // The button A presses while nothing has the focus: a launch by touch leaves the window in
    // touch mode, and the gamepad's buttons do not leave it (only the d-pad does). None while an
    // import runs, so A never cancels it by accident.
    private Button importDefault;
    private final boolean de = GameImport.german(Locale.getDefault());
    private final Runnable importPoll = new Runnable() {
        @Override public void run() {
            if (importId == 0) return;
            final long total = importTotal(), done = importDone();
            if (total > 0) {
                final int permille = (int) (done * 1000 / total);
                if (launcher != null) {
                    launcher.progress(permille / 10);
                    poll.postDelayed(this, 200);
                    return;
                }
                importBar.setMax(1000);
                importBar.setProgress(permille);
                importPercent.setText(permille / 10 + " %");
                importCount.setText(GameImport.progress(done, total, de));
            }
            poll.postDelayed(this, 200);
        }
    };

    private File romFolder() {
        return new File(storageRoot(), GameImport.FOLDER);
    }

    private Button importButton(CharSequence label, boolean primary, LinearLayout to,
                                View.OnClickListener click) {
        final Button b = Ui.button(this, label, primary);
        b.setOnClickListener(click);
        to.addView(b, new LinearLayout.LayoutParams(Ui.MATCH, Ui.WRAP));
        return b;
    }

    private Button importButton(CharSequence label, boolean primary, View.OnClickListener click) {
        return importButton(label, primary, importButtons, click);
    }

    // A fresh state of the screen: its title and sentence, everything else hidden.
    private void importScreen(String title, String body) {
        importing = true;
        if (importView.getBackground() == null) importView.setBackground(Ui.stone(this));
        importView.setVisibility(View.VISIBLE);
        importTitle.setText(title);
        importBody.setText(body);
        importBody.setVisibility(body.isEmpty() ? View.GONE : View.VISIBLE);
        importDoneMark.setVisibility(View.GONE);
        alertBox.setVisibility(View.GONE);
        alertRom.setVisibility(View.GONE);
        folderChip.setVisibility(View.GONE);
        romList.removeAllViews();
        romList.setVisibility(View.GONE);
        progressBox.setVisibility(View.GONE);
        importButtons.removeAllViews();
        importScroll.scrollTo(0, 0);
        importDefault = null;
    }

    // Looks for ROMs in Okarina-RGDS/: none, one (imported at once) or several (the player picks).
    private void showImport() {
        final File folder = romFolder();
        if (!folder.isDirectory() && !folder.mkdirs()) {
            Log.i(TAG, "import: " + folder + " cannot be made");
        }
        final List<String> roms = GameImport.roms(folder.list());
        Log.i(TAG, "import: " + roms.size() + " ROM(s) in " + folder);
        if (roms.size() == 1) {
            startImport(new File(folder, roms.get(0)));
            return;
        }
        importScreen(GameImport.text("title", de),
                     GameImport.text(roms.isEmpty() ? "none" : "choose", de));
        Button first = null;
        if (roms.isEmpty()) folderChip.setVisibility(View.VISIBLE);
        else romList.setVisibility(View.VISIBLE);
        for (String n : roms) {
            final File f = new File(folder, n);
            // The name in mono, its size dimmer beside it.
            final SpannableStringBuilder s = new SpannableStringBuilder(n);
            s.setSpan(new TypefaceSpan("monospace"), 0, n.length(), 0);
            final int at = s.length();
            s.append("   ").append(String.valueOf(f.length() / 1000000)).append(" MB");
            s.setSpan(new ForegroundColorSpan(Look.DIM), at, s.length(), 0);
            s.setSpan(new RelativeSizeSpan(0.85f), at, s.length(), 0);
            final Button b = importButton(s, false, romList, v -> startImport(f));
            b.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
            if (first == null) first = b;
        }
        final Button again = importButton(GameImport.text("search", de), roms.isEmpty(),
                                          v -> showImport());
        importDefault = first != null ? first : again;
        importDefault.requestFocus();
    }

    boolean isResumedForLauncher() { return resumed; }

    void scanAgain() {
        importing = false;
        launcher.hide();
        update();
    }

    void cancelImport() {
        if (importId != 0) importStop(importId);
    }

    void launchChoice(File rom) {
        if (rom != null) {
            startImport(rom);
        } else {
            chosen = true;
            scanAgain();
        }
    }

    private GameStore.Original importSource;

    boolean removeOriginal(GameStore.Original original) {
        try {
            // Check the installed files again after the confirmation screen.
            // A card may have been removed while the player was deciding.
            return hasStorage() && storageRoot().equals(volumes().resolve(launcher.volumeId()))
                    && importedRomfs() != null && original.deleteIfUnchanged();
        } catch (IOException | SecurityException x) {
            Log.w(TAG, "Cannot remove original ROM", x);
            return false;
        }
    }

    private void startImport(File rom) {
        if (launcher != null) launcher.progress(0);
        else importScreen(GameImport.text("title", de), GameImport.importing(rom.getName(), de));
        final File dir = launcher != null ? store.staging : gameDir();
        File importData = dir;
        new File(dir, GAME_STAMP).delete();  // the files below do not count until it is back
        if (!dir.isDirectory() && !dir.mkdirs()) {
            importFinished(rom, "write\n0\ncannot make " + dir);
            return;
        }
        // Without its stamp nothing here counts; a killed import's leftovers must not count
        // against the free space either (import_romfs would delete them anyway).
        for (String n : new String[] {"romfs.bin", "romfs.bin.part", "code.elf", "code.elf.part"}) {
            new File(dir, n).delete();
        }
        try {
            if (store != null) importData = store.prepareData();
        } catch (IOException x) {
            Log.e(TAG, "Cannot stage game data", x);
            importFinished(rom, "write\n0\n" + x.getMessage());
            return;
        }
        boolean onCard = !importData.equals(dir);
        if (!GameImport.hasRoom(onCard, dir.getUsableSpace(), onCard ? importData.getUsableSpace() : 0)) {
            importFinished(rom, "write\n0\ninsufficient installation space");
            return;
        }
        if (launcher == null) {
            progressBox.setVisibility(View.VISIBLE);
            importBar.setMax(1000);
            importBar.setProgress(0);
            importPercent.setText("0 %");  // until the total is known (the headers), not an empty line
            importCount.setText(GameImport.text("headers", de));
            importButton(GameImport.text("cancel", de), false, v -> importStop(importId)).requestFocus();
        }
        importSource = launcher == null ? null : GameStore.Original.capture(rom);
        final long id = IMPORT_IDS.incrementAndGet();
        importId = id;
        poll.postDelayed(importPoll, 200);
        final String out = dir.getPath(), data = importData.getPath();
        new Thread(() -> {
            final String result = importGame(rom.getPath(), out, data, id);
            runOnUiThread(() -> {
                if (!isDestroyed() && importId == id) importFinished(rom, result);
            });
        }, "import").start();
    }

    private void importFinished(File rom, String result) {
        importId = 0;
        GameStore.Original source = importSource;
        importSource = null;
        poll.removeCallbacks(importPoll);
        final String[] r = GameImport.parse(result);
        if (r[0].equals("ok")) {
            try {
                writeStamp(launcher == null ? gameDir() : store.staging, r[1]);
                if (launcher != null) store.publish();
            } catch (IOException x) {
                Log.e(TAG, "import: the stamp cannot be written: " + x.getMessage());
                r[0] = "write";
                r[2] = x.getMessage();
            }
        }
        if (!r[0].equals("ok")) {
            Log.i(TAG, "import: refused " + rom.getName() + ": " + r[0] + " " + r[2]);
            if (launcher != null) {
                launcher.refusal(r[0], storageRoot());
                return;
            }
            final String[] words = GameImport.refusal(r[0], r[2], de);
            importScreen(GameImport.refusalTitle(r[0], de), "");
            alertBox.setVisibility(View.VISIBLE);
            alertOne.setText(words[0]);
            alertTwo.setText(words[1]);
            alertTwo.setVisibility(words[1].isEmpty() ? View.GONE : View.VISIBLE);
            alertRom.setText(rom.getName());
            alertRom.setVisibility(View.VISIBLE);
            importDefault = importButton(GameImport.text("search", de), true, v -> showImport());
            importDefault.requestFocus();
            return;
        }
        Log.i(TAG, "import: done, " + rom.getName() + " may be deleted");
        if (launcher != null) {
            launcher.imported(rom);
            if (source == null) launchChoice(null);
            else launcher.afterInstall(source, false);
            return;
        }
        importScreen(GameImport.text("title", de), GameImport.done(rom.getName(), de));
        importDoneMark.setVisibility(View.VISIBLE);
        importDefault = importButton(GameImport.text("play", de), true, v -> {
            importing = false;
            importView.setVisibility(View.GONE);
            update();
        });
        // Item 144 slice 4: the settings before the first start (also in the app list later).
        importButton(SettingsText.get("title", de), false,
                     v -> startActivity(new Intent(this, SettingsScreen.class)));
        importDefault.requestFocus();
    }

    // The screen's views, once (onCreate). Sizes are the approved mockup's (dp; Look.java).
    private View makeImportView() {
        importView = new LinearLayout(this);
        importView.setOrientation(LinearLayout.VERTICAL);
        // The stone (about 4 MB decoded) is set in importScreen, the first time the screen shows:
        // a start with its game never decodes it.
        importView.setClickable(true);
        // Clickable makes a view focusable on API 26+ (FOCUSABLE_AUTO): the d-pad then moved the
        // focus onto the background instead of the buttons (RG DS, 2026-12-05).
        importView.setFocusable(false);
        importView.setVisibility(View.GONE);
        importView.addView(Ui.header(this, "Okarina RGDS", Look.HEADER_SP),
                           new LinearLayout.LayoutParams(Ui.MATCH, Ui.dp(this, Look.HEADER_H)));
        importView.addView(Ui.line(this, Look.HEADER_LINE),
                           new LinearLayout.LayoutParams(Ui.MATCH, Ui.dp(this, 1)));

        // The card: its text 24 dp in, the buttons' bodies too (their ring's room is the rest).
        final int ring = Ui.ringInset(this), gap = Ui.dp(this, 14);
        final LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setBackground(Ui.rect(this, Look.CARD, 0, 1, Look.ACCENT_EDGE));
        card.setPadding(Ui.dp(this, 24) - ring, Ui.dp(this, 20) - ring, Ui.dp(this, 24) - ring,
                        Ui.dp(this, 20) - ring);
        final LinearLayout.LayoutParams cardLp = new LinearLayout.LayoutParams(Ui.MATCH, 0, 1f);
        cardLp.setMargins(Ui.dp(this, 16), Ui.dp(this, 16), Ui.dp(this, 16), Ui.dp(this, 16));
        importView.addView(card, cardLp);

        final LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(ring, ring, ring, 0);
        // The ROMs' buttons reach into this padding with their ring: a view group clips its
        // children to its padding by default, which cut the ring's sides (RG DS, 2026-12-05).
        content.setClipToPadding(false);
        importScroll = new ScrollView(this);
        importScroll.setFocusable(false);
        importScroll.addView(content);
        card.addView(importScroll, new LinearLayout.LayoutParams(Ui.MATCH, 0, 1f));

        final LinearLayout titleRow = new LinearLayout(this);
        titleRow.setOrientation(LinearLayout.HORIZONTAL);
        titleRow.setGravity(Gravity.CENTER_VERTICAL);
        importDoneMark = new ImageView(this);
        importDoneMark.setImageDrawable(new Ui.Glyph(this, Ui.Glyph.CHECK));
        final LinearLayout.LayoutParams markLp = new LinearLayout.LayoutParams(Ui.WRAP, Ui.WRAP);
        markLp.rightMargin = Ui.dp(this, 12);
        titleRow.addView(importDoneMark, markLp);
        importTitle = Ui.text(this, "", Look.TITLE_SP, Look.TEXT, Ui.SANS_BOLD);
        titleRow.addView(importTitle, new LinearLayout.LayoutParams(0, Ui.WRAP, 1f));
        content.addView(titleRow);

        alertBox = new LinearLayout(this);
        alertBox.setOrientation(LinearLayout.VERTICAL);
        alertBox.setBackground(Ui.rect(this, Look.RED_FILL, 0, 1, Look.RED_BORDER));
        alertBox.setPadding(Ui.dp(this, 16), Ui.dp(this, 12), Ui.dp(this, 16), Ui.dp(this, 12));
        alertOne = Ui.text(this, "", 17, Look.RED, Ui.SANS_BOLD);
        alertTwo = Ui.text(this, "", 15, Look.BODY, Ui.SANS);
        alertTwo.setLineSpacing(0, 1.25f);
        alertBox.addView(alertOne);
        alertBox.addView(alertTwo, Ui.lp(Ui.MATCH, Ui.WRAP, Ui.dp(this, 6)));
        content.addView(alertBox, Ui.lp(Ui.MATCH, Ui.WRAP, gap));
        alertRom = Ui.text(this, "", 14, Look.DIM, Ui.MONO);
        content.addView(alertRom, Ui.lp(Ui.MATCH, Ui.WRAP, gap));

        importBody = Ui.text(this, "", Look.BODY_SP, Look.BODY, Ui.SANS);
        importBody.setLineSpacing(0, 1.3f);
        content.addView(importBody, Ui.lp(Ui.MATCH, Ui.WRAP, gap));

        folderChip = new LinearLayout(this);
        folderChip.setOrientation(LinearLayout.HORIZONTAL);
        folderChip.setGravity(Gravity.CENTER_VERTICAL);
        final GradientDrawable dashed = Ui.rect(this, Look.ACCENT_CHIP, 0, 0, 0);
        dashed.setStroke(Ui.dp(this, 1), Look.alpha(Look.ACCENT, 0.55), Ui.dp(this, 4), Ui.dp(this, 3));
        folderChip.setBackground(dashed);
        folderChip.setPadding(Ui.dp(this, 16), Ui.dp(this, 14), Ui.dp(this, 16), Ui.dp(this, 14));
        final ImageView folderIcon = new ImageView(this);
        folderIcon.setImageDrawable(new Ui.Glyph(this, Ui.Glyph.FOLDER));
        folderChip.addView(folderIcon);
        final TextView folderName = Ui.text(this, GameImport.FOLDER + "/", 17, Look.TEXT, Ui.MONO);
        final LinearLayout.LayoutParams nameLp = new LinearLayout.LayoutParams(0, Ui.WRAP, 1f);
        nameLp.leftMargin = Ui.dp(this, 12);
        folderChip.addView(folderName, nameLp);
        folderChip.addView(Ui.text(this, ".cci · .3ds", 14, Look.DIM, Ui.MONO));
        content.addView(folderChip, Ui.lp(Ui.MATCH, Ui.WRAP, gap));

        // The ROMs: buttons, their ring's room outside the text's column.
        romList = new LinearLayout(this);
        romList.setOrientation(LinearLayout.VERTICAL);
        final LinearLayout.LayoutParams romLp = Ui.lp(Ui.MATCH, Ui.WRAP, gap - ring);
        romLp.leftMargin = romLp.rightMargin = -ring;
        content.addView(romList, romLp);

        progressBox = new LinearLayout(this);
        progressBox.setOrientation(LinearLayout.VERTICAL);
        final LinearLayout numbers = new LinearLayout(this);
        numbers.setOrientation(LinearLayout.HORIZONTAL);
        numbers.setBaselineAligned(true);
        importPercent = Ui.text(this, "", Look.PERCENT_SP, Look.ACCENT_DARK, Ui.MONO);
        numbers.addView(importPercent, new LinearLayout.LayoutParams(0, Ui.WRAP, 1f));
        importCount = Ui.text(this, "", 15, Look.DIM, Ui.MONO);
        numbers.addView(importCount);
        progressBox.addView(numbers);
        importBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        importBar.setProgressDrawable(Ui.barDrawable(this));
        importBar.setIndeterminate(false);
        if (Build.VERSION.SDK_INT >= 29) {
            importBar.setMinHeight(Ui.dp(this, 4));
            importBar.setMaxHeight(Ui.dp(this, 4));
        }
        progressBox.addView(importBar, Ui.lp(Ui.MATCH, Ui.dp(this, 4), Ui.dp(this, 10)));
        content.addView(progressBox, Ui.lp(Ui.MATCH, Ui.WRAP, Ui.dp(this, 20)));

        importButtons = new LinearLayout(this);
        importButtons.setOrientation(LinearLayout.VERTICAL);
        card.addView(importButtons, new LinearLayout.LayoutParams(Ui.MATCH, Ui.WRAP));
        return importView;
    }

    // Vulkan prepares the pipelines on the render thread before guest startup.
    // Reuse the import card and poll the native counters with the run status.
    private final int[][] panelSize = new int[2][2];
    private int vulkan;
    private boolean preparingVulkan;

    private void showVulkanProgress(long progress) {
        int count = (int) (progress >>> 32);
        int current = (int) (progress & 0x7fffffffL);
        boolean pipelines = (progress & 0x80000000L) != 0;
        if (launcher != null) {
            if (progress >= 0) {
                preparingVulkan = importing = true;
                launcher.graphics(Settings.rgDds(panelSize), count == 0 ? 0 : pipelines ? 2 : 1,
                                  current, count);
            } else if (preparingVulkan) {
                preparingVulkan = false;
                launcher.finishGraphics(() -> importing = false);
            }
            return;
        }
        int step = progress < 0 ? -1 : count == 0 ? 0
                : (pipelines ? 1000 : 0) + (int)(1000L * current / count);
        if (step < 0) {
            if (preparingVulkan) {
                importing = preparingVulkan = false;
                importView.setVisibility(View.GONE);
            }
            return;
        }
        if (!preparingVulkan) {
            preparingVulkan = true;
            importScreen(Shaders.text("title", de), Shaders.text("vulkan", de));
            progressBox.setVisibility(View.VISIBLE);
            importBar.setMax(2000);
        }
        importBar.setProgress(step);
        importPercent.setText(step / 20 + " %");
        importCount.setText(Shaders.text(step == 0 ? "list" :
                step < 1000 ? "stages" : "pipelines", de));
    }

    // GLES links its program list before the first run. A matching stamp
    // skips the progress screen. Leaving the Activity stops a pending link.
    private boolean shadersChecked;   // this activity has prepared (whatever the result)
    private long shaderId;            // the running prepare's id (0: none)
    private String shaderPack = "";   // the running prepare's pack (packedShaders)
    private Runnable pendingLaunch;   // the run to start once the surfaces are there
    private final Runnable shaderPoll = new Runnable() {
        @Override public void run() {
            if (shaderId == 0) return;
            final int phase = shaderPhase();
            if (launcher != null && Shaders.screen(phase)) {
                importing = true;
                launcher.graphics(Settings.rgDds(panelSize), phase == Shaders.LINK ? 3 : 0,
                        shaderDone(), shaderTotal());
            } else if (Shaders.screen(phase)) {
                if (!importing) {
                    importScreen(Shaders.text("title", de), Shaders.text(
                            shaderPack.isEmpty() ? "body" : "packed", de));
                    progressBox.setVisibility(View.VISIBLE);
                    importBar.setMax(1000);
                }
                final int done = shaderDone(), total = shaderTotal();
                final int permille = phase == Shaders.LINK ? Shaders.permille(done, total) : 0;
                importBar.setProgress(permille);
                importPercent.setText(permille / 10 + " %");
                importCount.setText(phase == Shaders.LINK && total > 0
                        ? Shaders.progress(done, total, de) : Shaders.text("list", de));
            }
            poll.postDelayed(this, 200);
        }
    };

    private void prepareShaders(String spec, String elf, Runnable then) {
        final long id = SHADER_IDS.incrementAndGet();
        shaderId = id;
        shaderPack = packedShaders();
        final String files = runtimeFiles().getPath(), pack = shaderPack;
        final long t0 = android.os.SystemClock.elapsedRealtime();
        Log.i(TAG, "shaders: prepare " + id);
        poll.postDelayed(shaderPoll, 100);
        new Thread(() -> {
            final String result = shaderPrepare(files, spec, elf, pack, id);
            runOnUiThread(() -> {
                if (isDestroyed() || shaderId != id) return;
                shaderId = 0;
                shadersChecked = true;
                poll.removeCallbacks(shaderPoll);
                final String[] r = Shaders.parse(result);
                final boolean shown = importing;
                Log.i(TAG, "shaders: " + r[0] + (r[1].isEmpty() ? "" : " (" + r[1] + ")")
                           + (shown ? ", the screen was shown" : ", no screen") + "; "
                           + (android.os.SystemClock.elapsedRealtime() - t0)
                           + " ms to the run's start");
                if (shown && launcher != null) {
                    launcher.finishGraphics(() -> {
                        importing = false;
                        pendingLaunch = then;
                        update();
                    });
                    return;
                }
                if (shown) {
                    importing = false;
                    importView.setVisibility(View.GONE);
                }
                pendingLaunch = then;
                update();
            });
        }, "shaders").start();
    }

    private void startRun() {
        final Intent i = getIntent();
        final Settings cfg;
        String image = text(i, "image", ""), romfs = text(i, "romfs", ""), apkRomfs = "";
        String sharedSave = "", gameRomfs = "";
        boolean packaged = false;
        try {
            if (image.isEmpty() && hasAsset("game", "code.elf") && hasAsset("game", "romfs.bin")) {
                // Item 140: the saves in shared storage need its access first. Without it the run
                // waits (it never starts with the saves elsewhere): the settings screen opens
                // once, then a tap on the line opens it again; coming back starts the run.
                if (romfs.isEmpty() && !i.hasExtra("save")) {
                    if (!hasStorage()) {
                        waitForStorage(false);
                        return;
                    }
                    if (!settleFolder()) return;
                    sharedSave = sharedSaveDir();
                }
                unpackCode();
                image = PACKED_IMAGE;
                if (romfs.isEmpty()) apkRomfs = packedRomfs();
                packaged = true;
            } else if (image.isEmpty() && romfs.isEmpty()
                       && (launcher != null || IMPORT_PACKAGE.equals(getPackageName()))) {
                // Item 144: the ROM is read from Okarina-RGDS/ and the saves go there, so the
                // storage access comes first here too (item 140's wait).
                if (!hasStorage()) {
                    waitForStorage(true);
                    return;
                }
                if (launcher != null) {
                    if (launcher.visible()) launcher.hide();
                    SharedFolder.Volumes available = volumes();
                    selectedRoot = available.resolve(launcher.volumeId());
                    if (selectedRoot == null) {
                        answeredStorage();
                        chosen = false;
                        importing = true;
                        launcher.locations(available, Settings.rgDds(panelSize));
                        return;
                    }
                }
                if (!settleFolder()) return;
                if (launcher != null) {
                    try {
                        store = selectedStore();
                        store.recover();
                    } catch (IOException x) {
                        Log.e(TAG, "Installation storage unavailable", x);
                        chosen = false;
                        importing = true;
                        launcher.storageError(Settings.rgDds(panelSize), x.getMessage());
                        return;
                    }
                }
                gameRomfs = importedRomfs();
                if (launcher != null && (!chosen || gameRomfs == null)) {
                    answeredStorage();
                    importing = true;
                    launcher.open(romFolder(), gameRomfs != null, Settings.rgDds(panelSize));
                    return;
                }
                if (gameRomfs == null) {
                    answeredStorage();
                    showImport();
                    return;
                }
                if (!i.hasExtra("save")) sharedSave = sharedSaveDir();
                packaged = true;
            }
            cfg = settings(i);
        } catch (Settings.Refused | IOException | PackageManager.NameNotFoundException x) {
            refuse(x.getMessage());
            return;
        }
        answeredStorage();
        // The live material catalogue describes USA Rev 1. Keep the existing
        // GLES preparation for other regions, 1x and the DS panel-size mode.
        String spec = !apkRomfs.isEmpty() ? apkRomfs : !gameRomfs.isEmpty() ? gameRomfs : romfs;
        int choice = i.getIntExtra("vulkan", packaged ? -1 : 0);
        boolean supported = Shaders.supportsVulkan(spec, cfg.forStart("native"),
                                                    Settings.rgDds(panelSize));
        if (choice < -1 || choice > 2 || (choice > 0 && !supported)) {
            refuse("Vulkan requires USA Rev 1 and 2x or RG DDS 3x resolution");
            return;
        }
        vulkan = choice == -1 ? (supported ? 1 : 0) : choice;
        // Item 141: a packaged or imported game links its program list before its first run in
        // this activity (shaders.cpp: nothing when the stamp matches); the run starts after.
        // A developer's run of an image and a RomFS in files/ (extras image and romfs) links the
        // list too when asked with --ei shaders 1: the first start, measured without a package.
        final boolean devList = i.getIntExtra("shaders", 0) == 1 && !image.isEmpty()
                && !romfs.isEmpty() && apkRomfs.isEmpty() && gameRomfs.isEmpty();
        final String gameSpec = !apkRomfs.isEmpty() ? apkRomfs
                : devList ? new File(getFilesDir(), romfs).getPath() : gameRomfs;
        if (vulkan == 0 && !shadersChecked && !gameSpec.isEmpty()) {
            final String fImage = image, fRomfs = romfs, fApk = apkRomfs, fShared = sharedSave;
            final String fGame = gameRomfs;
            final boolean fPackaged = packaged;
            // Item 141 slice 3: the code's materials from the code.elf the run will take (the
            // packaged one unpacked into files/, or the imported one).
            final String elf = !apkRomfs.isEmpty()
                    ? new File(getFilesDir(), PACKED_IMAGE).getPath()
                    : devList ? new File(getFilesDir(), image).getPath()
                    : new File(gameDir(), "code.elf").getPath();
            prepareShaders(gameSpec, elf,
                           () -> launch(i, cfg, fImage, fRomfs, fApk, fShared, fGame, fPackaged));
            return;
        }
        launch(i, cfg, image, romfs, apkRomfs, sharedSave, gameRomfs, packaged);
    }

    private void launch(Intent i, Settings cfg, String image, String romfs, String apkRomfs,
                        String sharedSave, String gameRomfs, boolean packaged) {
        // A player's run has no frame limit (frames 0, app.cpp play()); an extra still gives one.
        final int frames = i.hasExtra("frames") ? i.getIntExtra("frames", 600)
                                                : (packaged ? 0 : 600);
        Log.i(TAG, cfg.describe() + "; romfs " + (!apkRomfs.isEmpty() ? "apk" : !gameRomfs.isEmpty()
                ? "imported" : !romfs.isEmpty() ? "files" : "none") + "; image "
                + (!gameRomfs.isEmpty() ? "imported" : packaged ? "apk" : image.isEmpty()
                ? "synthetic" : "files") + "; frames " + (frames > 0 ? frames : "no limit"));
        started = true;
        shown = true;
        final Display lower = getSystemService(DisplayManager.class).getDisplay(displayId[1]);
        motionRotation(lower != null ? lower.getRotation() : 0);
        run = start(surface[0], surface[1], displayId[0], displayId[1], runtimeFiles().getPath(),
              getApplicationInfo().nativeLibraryDir, frames,
              i.getIntExtra("interval", 1), i.getIntExtra("warmup", 0),
              i.getIntExtra("measure", 0), i.getIntExtra("wait", WAIT_MS),
              i.getIntExtra("depthcheck", 0), i.getIntExtra("profile", 0),
              cfg.get("audio"), i.getIntExtra("audiohw", -1),
              image,
              romfs, text(i, "save", "save"), text(i, "input", ""),
              text(i, "fault", ""), i.getIntExtra("quiet", 5000), i.getIntExtra("skip", SKIP),
              cfg.get("counter"), i.getIntExtra("place", PLACE),
              cfg.forStart("lever"), cfg.forStart("native"), text(i, "state", ""),
              cfg.get("gyro"), cfg.get("gyrosens"), cfg.get("gyroinvert"), apkRomfs,
              getApplicationInfo().sourceDir, sharedSave, gameRomfs,
              text(i, "language", Settings.languageCode(cfg.get("lang"),
                                                        Locale.getDefault().getLanguage())),
              vulkan, i.getIntExtra("stop_frame", 0), i.getIntExtra("pica_stop_frame", 0));
        poll.postDelayed(check, launcher != null && vulkan == 1 ? 100 : 1000);
    }

    @SuppressWarnings("deprecation")
    private static void fullscreen(Window w) {
        w.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN
                   | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        w.getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }

    @Override
    @SuppressWarnings("deprecation")
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        fullscreen(getWindow());
        final DisplayManager dm = (DisplayManager) getSystemService(Context.DISPLAY_SERVICE);
        final Display[] ds = dm.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION);
        final boolean topOnPresentation = ds.length == 0
                || topOnPresentation(getWindowManager().getDefaultDisplay(), ds[0]);
        final int onActivity = topOnPresentation ? 1 : 0, onPresentation = 1 - onActivity;
        SurfaceView own = new SurfaceView(this);
        own.getHolder().addCallback(new Holder(onActivity));
        // Round 118: the line of how the run ended, over the picture, hidden until then.
        endText = new TextView(this);
        endText.setTextColor(Color.WHITE);
        endText.setBackgroundColor(0xC0000000);
        endText.setTextSize(16);
        endText.setPadding(16, 16, 16, 16);
        endText.setVisibility(View.GONE);
        noteText = new TextView(this);
        noteText.setTextColor(Color.WHITE);
        noteText.setBackgroundColor(0xC0000000);
        noteText.setTextSize(16);
        noteText.setPadding(16, 16, 16, 16);
        noteText.setVisibility(View.GONE);
        FrameLayout layout = new FrameLayout(this);
        layout.addView(own);
        layout.addView(noteText, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.WRAP_CONTENT, android.view.Gravity.TOP));
        layout.addView(endText, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.WRAP_CONTENT, android.view.Gravity.BOTTOM));
        if (getPackageName().equals("dev.okarina.launcher")) {
            launcher = new Launcher(this);
            layout.addView(launcher.panel(this, onActivity));
        } else {
            layout.addView(makeImportView(), new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        }
        setContentView(layout);
        if (onActivity == 1) own.setOnTouchListener(Input.TOUCH);  // round 082: the bottom screen's touches
        if (Build.VERSION.SDK_INT >= 33) {
            final OnBackInvokedCallback cb = this::back;
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                    OnBackInvokedDispatcher.PRIORITY_DEFAULT, cb);
        }
        displayId[onActivity] = getWindowManager().getDefaultDisplay().getDisplayId();  // API 26
        if (ds.length == 0) {
            Log.i(TAG, "FAIL no presentation display: one screen has nowhere to go");
            return;
        }
        // The RG DS's system moves the key focus to the other display at every press of the key
        // with Anbernic's mark (system_server's "KEYCODE_F10: switchFocusedScreen" in logcat,
        // 2026-12-14), also when the app consumes the key. So the presentation takes the focus
        // too and hands its keys and joystick events to the activity: the buttons arrive
        // whichever display has the focus.
        presentation = new Presentation(this, ds[0]) {
            @Override
            public boolean dispatchKeyEvent(KeyEvent key) {
                return Main.this.dispatchKeyEvent(key);
            }

            @Override
            public boolean dispatchGenericMotionEvent(MotionEvent motion) {
                return Main.this.dispatchGenericMotionEvent(motion);
            }
        };
        SurfaceView other = new SurfaceView(presentation.getContext());
        other.getHolder().addCallback(new Holder(onPresentation));
        if (onPresentation == 1) other.setOnTouchListener(Input.TOUCH);
        if (launcher == null) {
            presentation.setContentView(other);
        } else {
            FrameLayout second = new FrameLayout(presentation.getContext());
            second.addView(other);
            second.addView(launcher.panel(presentation.getContext(), onPresentation));
            presentation.setContentView(second);
        }
        presentation.show();
        displayId[onPresentation] = ds[0].getDisplayId();
        Log.i(TAG, "presentation on display " + ds[0].getDisplayId() + "; top screen on display "
                   + displayId[0] + ", bottom screen on display " + displayId[1]);
    }

    // Round 143 (owner, 2026-11-29): the RG DS's one Back/Home key ended the run (Android took it
    // as BACK and finished the activity, so the game could not be resumed). Decision: BACK during
    // a run is HOME - the task moves to the back (moveTaskToBack), onPause sends HOME to the game
    // as for any other leaving, and the app comes back through the recents list or am start into
    // the paused run. The run ends by the menu's "Quit game" (the app closes: check), by the
    // recents list's swipe (onDestroy: stop(), END ok) or when it has ended already (BACK then
    // finishes as usual). API 33+ delivers BACK to an
    // OnBackInvokedCallback registered on the activity's dispatcher, and only when the manifest
    // opts in (android:enableOnBackInvokedCallback="true"; false makes the system ignore it,
    // docs/reference/Predictive back - Android Developers.txt); before 33 onBackPressed gets it.
    private void back() {
        if (started && running(run)) {
            Log.i(TAG, "back: the run goes on, the task moves to the back (as HOME)");
            moveTaskToBack(true);
        } else {
            Log.i(TAG, "back: no run, the activity finishes");
            finish();
        }
    }

    @Override
    @SuppressWarnings("deprecation")
    public void onBackPressed() {
        back();
    }

    // Round 082: the RG DS's buttons and d-pad go to the guest (Input.java); others to Android.
    // Round 143: every other key is logged once (which code does the RG DS's Back/Home key send?).
    // The volume keys are the app's: STREAM_MUSIC is stepped with flags 0 (no FLAG_SHOW_UI), so
    // SystemUI's panel does not draw over the game (Volume.java has the measurement). Their press
    // and release are both consumed, so the pair stays together; key chords with them
    // (screenshot, accessibility) are taken by the system before the app sees the keys.
    @Override
    public boolean dispatchKeyEvent(KeyEvent e) {
        if (Input.bit(e.getKeyCode()) == 0 && e.getAction() == KeyEvent.ACTION_DOWN
                && e.getRepeatCount() == 0) {
            Log.i(TAG, "key: " + KeyEvent.keyCodeToString(e.getKeyCode()) + " down, device "
                       + e.getDeviceId());
        }
        if (Volume.isVolumeKey(e.getKeyCode())) {
            final int s = volume.step(e.getKeyCode(), e.getAction(), e.getRepeatCount(),
                                      e.getEventTime());
            if (s != 0) stepVolume(s, e.getDownTime());
            return true;
        }
        if (launcher != null && launcher.visible()) return launcher.key(e) || super.dispatchKeyEvent(e);
        if (importing) return importKey(e) || super.dispatchKeyEvent(e);
        return Input.key(e) || super.dispatchKeyEvent(e);
    }

    // Item 144: on the import screen the gamepad moves the focus (the d-pad, as Android does) and
    // A presses the focused button; the game's buttons reach no guest (none runs yet).
    private boolean importKey(KeyEvent e) {
        if (e.getKeyCode() != KeyEvent.KEYCODE_BUTTON_A) return false;
        if (e.getAction() == KeyEvent.ACTION_UP) {
            final View f = getCurrentFocus();
            // Only a button: a focused container (a ScrollView, a clickable background) ignores
            // the click, and A then did nothing (RG DS, 2026-12-05).
            if (f instanceof Button) f.performClick();
            else if (importDefault != null) importDefault.performClick();
        }
        return true;
    }

    private final Volume volume = new Volume();
    // AudioManager's calls are binder calls of 40-90 ms each on the RG DS (key line to volume
    // line in build/logs/r142/devfix1.txt); off the UI thread, they do not hold back the game's
    // buttons (Input.key), which arrive on the UI thread.
    private HandlerThread volumeThread;
    private Handler volumeHandler;
    // The down time of the press whose refused step last asked with the panel; read and written on
    // the volume thread only.
    private long lastAskedDown = Long.MIN_VALUE;

    private void stepVolume(int s, long downTime) {
        final AudioManager am = getSystemService(AudioManager.class);
        if (am == null) return;
        if (volumeHandler == null) {
            volumeThread = new HandlerThread("volume");
            volumeThread.start();
            volumeHandler = new Handler(volumeThread.getLooper());
        }
        volumeHandler.post(() -> {
            final int m = AudioManager.STREAM_MUSIC;
            final int before = am.getStreamVolume(m);
            am.adjustStreamVolume(m, s > 0 ? AudioManager.ADJUST_RAISE : AudioManager.ADJUST_LOWER,
                                  0);
            final int after = am.getStreamVolume(m);
            final int max = am.getStreamMaxVolume(m);
            if (Volume.refused(s, before, after, max)) {
                if (Volume.askWithPanel(downTime, lastAskedDown)) {
                    lastAskedDown = downTime;
                    Log.i(TAG, "volume: music " + after + "/" + max
                               + " up refused (safe level?), asked again with the panel");
                    am.adjustStreamVolume(m, AudioManager.ADJUST_RAISE, AudioManager.FLAG_SHOW_UI);
                    return;
                }
                Log.i(TAG, "volume: music " + after + "/" + max
                           + " up refused (safe level?), this press asked already");
                return;
            }
            Log.i(TAG, "volume: music " + after + "/" + max + " (" + (s > 0 ? "up" : "down")
                       + ", no panel)");
        });
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent e) {
        return Input.motion(e) || super.dispatchGenericMotionEvent(e);
    }

    // Item 146: once the window has lost the focus (a system panel, another activity, HOME) its
    // key-up events go elsewhere, so the game's held buttons are released here
    // (docs/reference/Activity.onWindowFocusChanged - Android Developers.txt: the callback fires
    // when the window "gains or loses focus", independently of onPause).
    @Override
    public void onWindowFocusChanged(boolean has) {
        super.onWindowFocusChanged(has);
        if (!has) Input.focusLost();
    }

    // Round 105 (owner, 2026-11-27: am start while the activity outlived its guest started no
    // new guest). The activity is singleTop (AndroidManifest.xml), so an am start of it while it
    // is on top arrives here - also while it is in the background, before onResume. After the run
    // has ended, the activity starts again with the new intent: recreate() ends this instance
    // (onDestroy: stop()) and makes a new one, which takes getIntent() - the new one. Round 107,
    // decided: while a run goes on the intent is ignored, its extras too, and the log says so:
    // bringing the app back (am start, the recents list) resumes the paused game rather than
    // ending it; a fresh run with other extras is BACK (which ends the run) and then am start.
    @Override
    protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        if (started && running(run)) {
            Log.i(TAG, "new intent while the run goes on: ignored (the run resumes when shown)");
            return;
        }
        Log.i(TAG, "new intent after the run: the activity starts again with it");
        setIntent(i);
        recreate();
    }

    @Override
    protected void onDestroy() {
        poll.removeCallbacks(check);
        poll.removeCallbacks(hideNote);
        poll.removeCallbacks(importPoll);
        poll.removeCallbacks(shaderPoll);
        if (importId != 0) importStop(importId);  // the import leaves nothing (import_romfs)
        if (shaderId != 0) shaderStop(shaderId);  // item 141: no stamp, the next start goes on
        if (started) {
            String warning = stop(run);
            if (warning != null)
                android.widget.Toast.makeText(getApplicationContext(), warning,
                        android.widget.Toast.LENGTH_LONG).show();
        }
        if (presentation != null && launcher != null) launcher.hide();
        if (presentation != null) presentation.dismiss();
        if (volumeThread != null) volumeThread.quitSafely();
        super.onDestroy();
    }
}
