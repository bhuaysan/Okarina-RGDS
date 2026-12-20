// The builder screens' state logic (Flow) and their words on the host:
// which screen follows which, the refusals (no storage, no dump, a refused dump, too little free
// space, no install permission, a failed build, a cancelled dialog, another signer), the held
// build that goes on when the player comes back with the permission, and the settings file as a
// request. Prints ok:/FAIL: lines, then "PASS flow".
package dev.okarina.builder;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

final class FlowTest {
    static boolean failed;

    static void check(boolean ok, String what) {
        System.out.println((ok ? "ok:   " : "FAIL: ") + what);
        failed |= !ok;
    }

    static final long ROOM = Flow.NEED_BYTES + 1;

    static Flow.Env env(boolean storage, List<String> dumps, boolean canInstall, long free, boolean installed) {
        return new Flow.Env(storage, dumps, canInstall, free, installed);
    }

    static final List<String> ONE = Arrays.asList("oot3d.cci");
    static final List<String> TWO = Arrays.asList("a.3ds", "b.cci");

    /** A flow on READY with one dump, space and the permission. */
    static Flow ready(boolean canInstall, long free) {
        final Flow f = new Flow();
        f.refresh(env(true, ONE, canInstall, free, false));
        return f;
    }

    public static void main(String[] args) throws Exception {
        // Where the screens start.
        Flow f = new Flow();
        check(f.refresh(env(false, ONE, true, ROOM, false)) == Flow.Action.NONE && f.screen() == Flow.Screen.STORAGE,
              "without all files access: the storage screen");
        check(f.openSwitch() == Flow.Action.OPEN_STORAGE_SETTINGS, "its button opens the all files access switch");
        f.refresh(env(true, List.of(), true, ROOM, false));
        check(f.screen() == Flow.Screen.NO_DUMP && f.dump() == null, "back with access, no dump: where it goes");
        f.refresh(env(true, ONE, true, ROOM, false));
        check(f.screen() == Flow.Screen.READY && "oot3d.cci".equals(f.dump()), "one dump: ready with it");
        check(!f.rebuild(), "no game installed: Build and install");
        f = new Flow();
        f.refresh(env(true, TWO, true, ROOM, false));
        check(f.screen() == Flow.Screen.PICK && f.dump() == null, "several dumps: pick one");
        f.pick("nope.cci");
        check(f.screen() == Flow.Screen.PICK, "a name not in the folder is no pick");
        f.pick("b.cci");
        check(f.screen() == Flow.Screen.READY && "b.cci".equals(f.dump()), "picked: ready with it");
        f.refresh(env(true, TWO, true, ROOM, true));
        check(f.screen() == Flow.Screen.READY && "b.cci".equals(f.dump()) && f.rebuild(),
              "back on ready with the game installed: the same dump, Rebuild with these settings");
        f.refresh(env(true, ONE, true, ROOM, true));
        check(f.screen() == Flow.Screen.READY && "oot3d.cci".equals(f.dump()), "the picked dump went: the one left");

        // The checks before a build.
        f = ready(true, Flow.NEED_BYTES - 1);
        check(f.build() == Flow.Action.NONE && f.screen() == Flow.Screen.NO_SPACE, "too little free space: nothing starts");
        check(f.refresh(env(true, ONE, true, Flow.NEED_BYTES - 1, false)) == Flow.Action.NONE
              && f.screen() == Flow.Screen.NO_SPACE, "still too little after a return: it stays");
        check(f.refresh(env(true, ONE, true, ROOM, false)) == Flow.Action.START_BUILD && f.screen() == Flow.Screen.BUILDING,
              "space freed, back on the screen: the held build starts");
        f = ready(true, Flow.NEED_BYTES - 1);
        f.build();
        f.back();
        check(f.screen() == Flow.Screen.READY && f.refresh(env(true, ONE, true, ROOM, false)) == Flow.Action.NONE
              && f.screen() == Flow.Screen.READY, "Back from too little space drops the held build");

        f = ready(false, ROOM);
        check(f.build() == Flow.Action.OPEN_INSTALL_SETTINGS && f.screen() == Flow.Screen.INSTALL_PERMISSION,
              "install unknown apps off: its screen, the switch opened once, nothing built");
        check(f.refresh(env(true, ONE, false, ROOM, false)) == Flow.Action.NONE && f.screen() == Flow.Screen.INSTALL_PERMISSION,
              "back without the permission: the screen stays and opens nothing by itself");
        check(f.openSwitch() == Flow.Action.OPEN_INSTALL_SETTINGS, "its button opens the switch again");
        check(f.refresh(env(true, ONE, true, ROOM, false)) == Flow.Action.START_BUILD && f.screen() == Flow.Screen.BUILDING,
              "back with the permission: the build goes on by itself");
        f = ready(true, ROOM);
        check(f.build() == Flow.Action.START_BUILD && f.screen() == Flow.Screen.BUILDING, "all there: Build starts the build");
        check(f.refresh(env(true, ONE, true, ROOM, false)) == Flow.Action.NONE && f.screen() == Flow.Screen.BUILDING
              && f.build() == Flow.Action.NONE, "while it builds a return or a press starts nothing more");
        f = ready(true, ROOM);
        f.build();
        f.refresh(env(true, List.of(), true, ROOM, false));
        check(f.screen() == Flow.Screen.BUILDING, "a dump gone while it builds: the engine's report decides, not the folder");

        // The engine's reports.
        f = ready(true, ROOM);
        f.build();
        for (String ev : new String[] {"KEY", "DECISION", "CHECKING", "CHECKED", "BUILDING", "SESSION"}) f.report(ev, "x");
        check(f.screen() == Flow.Screen.BUILDING, "key, decision, check, build, session: still building");
        f.report("WAITING_FOR_USER", "install");
        check(f.screen() == Flow.Screen.WAITING, "a first install: Android's Install dialog");
        f.report("INSTALLED", "dev.okarina.game versionCode=1");
        check(f.screen() == Flow.Screen.DONE && f.rebuild(), "installed: done, and a later build is a rebuild");
        check(f.gameSettings(), "Game settings is available immediately after the first install");
        f.refresh(env(true, ONE, true, ROOM, true));
        check(f.screen() == Flow.Screen.DONE, "back from the game: done stays");
        f.back();
        check(f.screen() == Flow.Screen.READY && f.rebuild(), "Back from done: ready, Rebuild with these settings");
        check(f.build() == Flow.Action.START_BUILD, "the rebuild starts like a build (an update: no dialog)");
        f.report("INSTALLED", "");
        check(f.screen() == Flow.Screen.DONE, "an update without a dialog: done");

        f = ready(true, ROOM);
        f.build();
        f.report("REFUSED", "encrypted the exheader hash does not match");
        check(f.screen() == Flow.Screen.REFUSED && f.kind().equals("encrypted")
              && f.detail().equals("the exheader hash does not match"), "a dump the check refuses: its kind and detail");
        f.refresh(env(true, ONE, true, ROOM, false));
        check(f.screen() == Flow.Screen.REFUSED, "the refusal stays on a return");
        check(f.build() == Flow.Action.NONE, "no build from the refusal");
        f.back();
        check(f.screen() == Flow.Screen.READY, "Search again: back to the folder's dumps");

        f = ready(true, ROOM);
        f.build();
        f.report("FAILED", "IOException: no space left");
        check(f.screen() == Flow.Screen.FAILED && f.detail().equals("IOException: no space left"), "a failed build: its reason");
        check(f.build() == Flow.Action.START_BUILD && f.screen() == Flow.Screen.BUILDING, "Try again builds again");
        f.report("WAITING_FOR_USER", "install");
        f.report("CANCELLED", "install status 3");
        check(f.screen() == Flow.Screen.CANCELLED, "Install dialog cancelled: its own screen");
        check(f.build() == Flow.Action.START_BUILD, "Try again after a cancel builds again");
        f.report("NO_SPACE", "free=1 need=2");
        check(f.screen() == Flow.Screen.NO_SPACE, "the engine finds too little space: the same screen");
        f.report("NEEDS_INSTALL_PERMISSION", "");
        check(f.screen() == Flow.Screen.INSTALL_PERMISSION
              && f.refresh(env(true, ONE, true, ROOM, false)) == Flow.Action.START_BUILD,
              "the engine finds the permission off: its screen, and the build goes on once it is on");

        // A refusal or a cancelled offer cannot authorize a reinstall.
        f = ready(true, ROOM);
        f.refresh(env(true, ONE, true, ROOM, true));
        f.build();
        f.report("CHECKING", "");
        f.report("REFUSED", "encrypted dump");
        check(f.reinstall() == Flow.Action.NONE, "a refused dump cannot start a reinstall");
        f.back();
        f.build();
        f.report("CHECKED", "");
        f.report("REINSTALL_NEEDED", "");
        check(f.back() == Flow.Action.NONE && f.screen() == Flow.Screen.READY && f.gameSettings()
              && f.reinstall() == Flow.Action.NONE, "Cancel keeps the installed game and drops the offer");

        // Another signer: the reinstall.
        f = ready(true, ROOM);
        f.build();
        f.report("REINSTALL_NEEDED", "en=... de=...");
        check(f.screen() == Flow.Screen.REINSTALL, "another signer: the reinstall screen");
        check(f.build() == Flow.Action.NONE, "Build there does nothing; Reinstall does");
        check(f.reinstall() == Flow.Action.START_REINSTALL && f.screen() == Flow.Screen.BUILDING, "Reinstall starts the reinstall");
        f.report("CHECKED", "");
        f.report("SESSION", "");
        f.report("UNINSTALLING", "dev.okarina.game");
        f.report("WAITING_FOR_USER", "uninstall");
        check(f.screen() == Flow.Screen.UNINSTALLING, "Android's uninstall dialog: the uninstall screen");
        f.report("WAITING_FOR_USER", "install");
        check(f.screen() == Flow.Screen.WAITING, "after the uninstall: the first install's dialog");
        f.report("INSTALLED", "");
        check(f.screen() == Flow.Screen.DONE, "reinstalled");
        f = ready(true, ROOM);
        f.build();
        f.report("REINSTALL_NEEDED", "");
        f.refresh(env(true, ONE, false, ROOM, true));
        check(f.screen() == Flow.Screen.REINSTALL, "the reinstall screen stays on a return");
        check(f.reinstall() == Flow.Action.OPEN_INSTALL_SETTINGS && f.refresh(env(true, ONE, true, ROOM, true))
              == Flow.Action.START_REINSTALL, "a reinstall held for the permission goes on as a reinstall");
        f.report("WAITING_FOR_USER", "uninstall (system dialog)");
        f.report("CANCELLED", "reinstall: still installed");
        check(f.screen() == Flow.Screen.CANCELLED, "the uninstall dialog cancelled: the cancel screen");
        f.back();
        check(f.screen() == Flow.Screen.READY, "Back from it: ready");

        // Item 160 (D61): the shared folder refused (both names there, a failed rename): FOLDER with
        // the refusal, no dump and no build until it is sorted out; then the dumps as before.
        final String why = "There are two folders for your files: /s/OoT3D-Native and /s/Okarina-RGDS.";
        f = new Flow();
        f.refresh(new Flow.Env(true, ONE, true, ROOM, false, why));
        check(f.screen() == Flow.Screen.FOLDER && f.detail().equals(why) && f.dump() == null,
              "a refused shared folder: the folder screen with its words, no dump");
        check(f.build() == Flow.Action.NONE && f.screen() == Flow.Screen.FOLDER, "no build from the folder screen");
        f.back();
        check(f.screen() == Flow.Screen.FOLDER, "Back stays on the folder screen while it is refused");
        f.refresh(env(true, ONE, true, ROOM, false));
        check(f.screen() == Flow.Screen.READY && "oot3d.cci".equals(f.dump()), "sorted out: Search again finds the dump");
        f.refresh(new Flow.Env(true, ONE, true, ROOM, false, why));
        check(f.screen() == Flow.Screen.FOLDER, "refused again on the way back to the screen: the folder screen");
        f = ready(true, ROOM);
        f.refresh(new Flow.Env(true, ONE, true, ROOM, false, why));
        check(f.screen() == Flow.Screen.FOLDER, "a refusal on READY: the folder screen");
        f = ready(true, ROOM);
        f.build();
        f.report("FAILED", "x");
        f.refresh(new Flow.Env(true, ONE, true, ROOM, false, why));
        check(f.screen() == Flow.Screen.FOLDER, "a refusal on a result screen: the folder screen");
        f = ready(false, ROOM);
        f.build();
        check(f.screen() == Flow.Screen.INSTALL_PERMISSION, "a build held for the install permission");
        check(f.refresh(new Flow.Env(true, ONE, true, ROOM, false, why)) == Flow.Action.NONE
              && f.screen() == Flow.Screen.FOLDER, "a held build does not start while the folder is refused");
        check(BuilderText.FOLDER.equals(dev.okarina.app.SharedFolder.NAME), "the builder names the shared folder");

        // The words: every key in English and German.
        for (String k : BuilderText.KEYS) {
            final String en = BuilderText.get(k, false), de = BuilderText.get(k, true);
            check(!en.isEmpty() && !de.isEmpty() && (k.equals("title") || !en.equals(de)), "words for " + k + " in both languages");
        }
        check(BuilderText.get("no_space", false).contains("1.4 GB") && BuilderText.get("no_space", true).contains("1,4 GB"),
              "the space needed in GB, the German with a decimal comma");
        check(BuilderText.reinstall(true).equals(InstallDecision.REINSTALL_DE)
              && BuilderText.reinstall(false).equals(InstallDecision.REINSTALL_EN), "the reinstall's words are InstallDecision's");

        // The game's own settings button (the owner's decision 2026-12-12: not a launcher entry).
        final Flow gs = new Flow();
        gs.refresh(env(true, List.of(), true, ROOM, true));
        check(gs.screen() == Flow.Screen.NO_DUMP && !gs.gameSettings(), "restore the dump to reach Game settings");
        gs.refresh(env(true, TWO, true, ROOM, true));
        check(gs.screen() == Flow.Screen.PICK && !gs.gameSettings(), "pick a dump before Game settings");
        gs.pick("b.cci");
        check(gs.screen() == Flow.Screen.READY && gs.gameSettings(), "game settings offered where the game is installed");
        final Flow gn = new Flow();
        gn.refresh(env(true, ONE, true, ROOM, false));
        check(gn.screen() == Flow.Screen.READY && !gn.gameSettings(), "game settings hidden where the game is not installed");
        final Flow gm = new Flow();
        gm.refresh(env(false, ONE, true, ROOM, true));
        check(gm.screen() != Flow.Screen.READY && !gm.gameSettings(), "game settings hidden on a screen that refuses");
        check(GameTarget.SETTINGS_CLASS.equals("dev.okarina.app.SettingsScreen")
              && GameTarget.gamePackage(false).equals("dev.okarina.game")
              && GameTarget.gamePackage(true).equals("dev.okarina.s36game"),
              "the component: the game's package (debug: s36game) and its SettingsScreen class");
        check(!BuilderText.get("game_settings", false).equals(BuilderText.get("settings", false))
              && !BuilderText.get("game_settings", true).equals(BuilderText.get("settings", true)),
              "game settings and build settings have different labels");

        // The settings screen's file as the request's settings.
        final String file = "# Okarina RGDS's settings, written by the settings screen on the device\n"
                + "native=1\nlever=0\naudio=1\ngyro=1\ngyrosens=150\ngyroinvert=2\ncounter=1\nlang=3\n";
        final String spec = BuildRequest.specFrom(file);
        check(spec.equals("native=1,lever=0,audio=1,gyro=1,gyrosens=150,gyroinvert=2,counter=1,lang=3"), "the file as a spec: " + spec);
        final Map<String, String> x = new HashMap<>();
        x.put("request", "5");
        x.put("cmd", "build");
        x.put("rom", "/x/oot3d.cci");
        x.put("settings", spec);
        final String props = new String(BuildRequest.parse(x::get).settings, StandardCharsets.US_ASCII);
        check(props.endsWith("native=1\nlever=0\naudio=1\ngyro=1\ngyrosens=150\ngyroinvert=2\ncounter=1\nlang=3\n"),
              "the screens' request carries the settings screen's values");

        if (failed) System.exit(1);
        System.out.println("PASS flow");
    }
}
