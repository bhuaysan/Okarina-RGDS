// Which screen the builder shows and what it does next (ROADMAP item 155 step 4, D58), without
// android.*, so tests/builder-apk/FlowTest.java runs it on the host. The activity
// (builder-apk/app/src/dev/okarina/app/BuilderScreen.java) feeds it what is true on the device
// (Env, on every return to the screen), the player's presses and the engine's reports (Engine.Ev
// by name), and carries out the Action each call returns.
//
// The order: all files access (the dump lives in Okarina-RGDS/, spike S27) -> the shared folder
// usable (item 160: the old name OoT3D-Native/ renamed once; both there or a failed rename: FOLDER,
// refused by name until the player has sorted it out) -> a dump (none: where
// it goes; several: pick one) -> ready (the dump, the settings, Build) -> before the build: free
// space, then "install unknown apps" (S36: a session committed without the grant fails, so it is
// asked first and the build continues by itself when the player comes back with it) -> building
// (check, build, write) -> Android's Install dialog on a first install (none on an update) -> done.
// A dump the check refuses, a failed build, a cancelled dialog and a game signed with another key
// (REINSTALL_NEEDED: uninstall, then install, saves kept) each have their own screen.
package dev.okarina.builder;

import java.util.ArrayList;
import java.util.List;

public final class Flow {
    public enum Screen {
        STORAGE,             // all files access is off: why, and the switch
        FOLDER,              // the shared folder cannot be used (both names there, a failed rename)
        NO_DUMP,             // no .cci/.3ds in Okarina-RGDS/
        PICK,                // several: which one
        READY,               // the dump, Settings, Build (or Rebuild with these settings)
        NO_SPACE,            // less free space than a build needs
        INSTALL_PERMISSION,  // "install unknown apps" is off: why, and the switch
        BUILDING,            // check, build and write, with progress
        WAITING,             // Android's own dialog is up (Install)
        UNINSTALLING,        // Android's uninstall dialog for the reinstall
        REFUSED,             // the dump failed its check (kind)
        REINSTALL,           // the installed game has another signer
        CANCELLED,           // a dialog was cancelled: nothing changed
        FAILED,              // the build or install failed (detail)
        DONE                 // installed
    }

    public enum Action {
        NONE, OPEN_STORAGE_SETTINGS, OPEN_INSTALL_SETTINGS, START_BUILD, START_REINSTALL
    }

    /** What is true on the device when the screen is shown again. */
    public static final class Env {
        public final boolean storage, canInstall, gameInstalled;
        public final List<String> dumps;  // the dumps in Okarina-RGDS/, sorted (GameImport.roms)
        public final long freeBytes;
        // SharedFolder.refusal's words when the folder cannot be used (FOLDER), else null.
        public final String folderRefusal;

        public Env(boolean storage, List<String> dumps, boolean canInstall, long freeBytes, boolean gameInstalled) {
            this(storage, dumps, canInstall, freeBytes, gameInstalled, null);
        }

        public Env(boolean storage, List<String> dumps, boolean canInstall, long freeBytes, boolean gameInstalled,
                   String folderRefusal) {
            this.folderRefusal = folderRefusal;
            this.storage = storage;
            this.dumps = dumps == null ? new ArrayList<>() : dumps;
            this.canInstall = canInstall;
            this.freeBytes = freeBytes;
            this.gameInstalled = gameInstalled;
        }
    }

    // ASSUMPTION: a build needs about 1.4 GiB free on the data partition: spike S36 measured a
    // peak of ~1.35 GiB during an update (the staged 474 MB APK, the installed copy, dex and
    // libraries); flips if a device build or update fails for space with more than this free.
    public static final long NEED_BYTES = 1400L << 20;

    private Screen screen = Screen.STORAGE;
    private Env env = new Env(false, null, false, 0, false);
    private String dump;              // the chosen dump's file name
    private String kind = "", detail = "";
    private boolean reinstall;        // the build the permission screens hold is a reinstall
    private boolean held;             // a build waits on NO_SPACE / INSTALL_PERMISSION

    public Screen screen() {
        return screen;
    }

    public String dump() {
        return dump;
    }

    /** The refusal's kind (REFUSED) or the failure's reason (FAILED); FOLDER: "folder". */
    public String kind() {
        return kind;
    }

    public String detail() {
        return detail;
    }

    public long freeBytes() {
        return env.freeBytes;
    }

    /** READY's button: an installed game is rebuilt with these settings (an update), else built. */
    public boolean rebuild() {
        return env.gameInstalled;
    }

    /**
     * Whether the "game settings" button is offered: the game is installed (READY) or has just been
     * installed (DONE). Not on the screens that refuse or work, and never when it is not installed,
     * where there is no screen to open.
     */
    public boolean gameSettings() {
        return screen == Screen.DONE || (screen == Screen.READY && env.gameInstalled);
    }

    public boolean busy() {
        return screen == Screen.BUILDING || screen == Screen.WAITING || screen == Screen.UNINSTALLING;
    }

    /** The screen is shown (again): first start, back from a switch, a dialog or the game. */
    public Action refresh(Env e) {
        env = e;
        if (busy()) return Action.NONE;  // the engine reports what happens next
        if (held) return preflight(reinstall);  // back from a switch: the held build goes on
        if (!e.storage) {
            screen = Screen.STORAGE;
            return Action.NONE;
        }
        switch (screen) {
            case STORAGE: case FOLDER: case NO_DUMP: case PICK: case READY:
                return choose();
            default:
                // A result stays until the player leaves it (Try again, Search again, Done).
                if (e.folderRefusal != null || dump != null && !e.dumps.contains(dump)) return choose();
                return Action.NONE;
        }
    }

    private Action choose() {
        held = false;
        if (env.folderRefusal != null) {
            screen = Screen.FOLDER;
            kind = "folder";
            detail = env.folderRefusal;
            return Action.NONE;
        }
        if (dump != null && env.dumps.contains(dump)) {
            screen = Screen.READY;
        } else if (env.dumps.isEmpty()) {
            dump = null;
            screen = Screen.NO_DUMP;
        } else if (env.dumps.size() == 1) {
            dump = env.dumps.get(0);
            screen = Screen.READY;
        } else {
            dump = null;
            screen = Screen.PICK;
        }
        return Action.NONE;
    }

    /** The player picked one of several dumps. */
    public Action pick(String name) {
        if (screen != Screen.PICK || !env.dumps.contains(name)) return Action.NONE;
        dump = name;
        screen = Screen.READY;
        return Action.NONE;
    }

    /** Build (READY), Try again (FAILED, CANCELLED, NO_SPACE): the checks before a build, then it. */
    public Action build() {
        switch (screen) {
            case READY: case FAILED: case CANCELLED: case NO_SPACE: case INSTALL_PERMISSION:
                if (dump == null) return choose();
                return preflight(screen == Screen.NO_SPACE || screen == Screen.INSTALL_PERMISSION ? reinstall : false);
            default:
                return Action.NONE;
        }
    }

    /** Reinstall (REINSTALL): uninstall the game signed with another key, then install. */
    public Action reinstall() {
        if (screen != Screen.REINSTALL || dump == null) return Action.NONE;
        return preflight(true);
    }

    /** Back to the dump and settings (Search again, Change settings, Cancel on a result). */
    public Action back() {
        if (busy() || screen == Screen.STORAGE) return Action.NONE;
        return choose();
    }

    /** Open the switch the screen explains (STORAGE, INSTALL_PERMISSION). */
    public Action openSwitch() {
        if (screen == Screen.STORAGE) return Action.OPEN_STORAGE_SETTINGS;
        if (screen == Screen.INSTALL_PERMISSION) return Action.OPEN_INSTALL_SETTINGS;
        return Action.NONE;
    }

    private Action preflight(boolean asReinstall) {
        reinstall = asReinstall;
        held = true;
        if (!env.storage) {
            screen = Screen.STORAGE;
            return Action.NONE;
        }
        if (env.folderRefusal != null || dump == null || !env.dumps.contains(dump)) {
            return choose();  // the folder is refused, or the dump went meanwhile
        }
        if (env.freeBytes < NEED_BYTES) {
            screen = Screen.NO_SPACE;
            return Action.NONE;
        }
        if (!env.canInstall) {
            final boolean first = screen != Screen.INSTALL_PERMISSION;
            screen = Screen.INSTALL_PERMISSION;
            return first ? Action.OPEN_INSTALL_SETTINGS : Action.NONE;
        }
        held = false;
        screen = Screen.BUILDING;
        kind = detail = "";
        return asReinstall ? Action.START_REINSTALL : Action.START_BUILD;
    }

    /**
     * The engine's report (Engine.Ev's name, the builder's log states): what the screen becomes.
     * line is the state's text after its name (the kind and detail of a refusal, a failure's reason).
     */
    public Action report(String ev, String line) {
        final String rest = line == null ? "" : line;
        held = false;  // only the three reports below hold the build for the player's return
        switch (ev) {
            case "KEY": case "DECISION": case "CHECKING": case "CHECKED": case "BUILDING": case "SESSION":
                screen = Screen.BUILDING;
                return Action.NONE;
            case "UNINSTALLING":
                screen = Screen.UNINSTALLING;
                return Action.NONE;
            case "WAITING_FOR_USER":  // "install", or "uninstall ..." during a reinstall
                screen = rest.startsWith("uninstall") ? Screen.UNINSTALLING : Screen.WAITING;
                return Action.NONE;
            case "INSTALLED":
                screen = Screen.DONE;
                env = new Env(env.storage, env.dumps, env.canInstall, env.freeBytes, true, env.folderRefusal);
                return Action.NONE;
            case "REFUSED": {
                final int sp = rest.indexOf(' ');
                kind = sp < 0 ? rest : rest.substring(0, sp);
                detail = sp < 0 ? "" : rest.substring(sp + 1);
                screen = Screen.REFUSED;
                return Action.NONE;
            }
            case "REINSTALL_NEEDED":
                screen = Screen.REINSTALL;
                return Action.NONE;
            case "NEEDS_STORAGE":
                held = true;
                screen = Screen.STORAGE;
                return Action.NONE;
            case "NEEDS_INSTALL_PERMISSION":
                held = true;
                screen = Screen.INSTALL_PERMISSION;
                return Action.NONE;  // the engine opened the switch itself
            case "NO_SPACE":
                held = true;
                screen = Screen.NO_SPACE;
                return Action.NONE;
            case "CANCELLED":
                screen = Screen.CANCELLED;
                return Action.NONE;
            case "FAILED":
                kind = "failed";
                detail = rest;
                screen = Screen.FAILED;
                return Action.NONE;
            default:  // IGNORED and anything else: the screen stays
                return Action.NONE;
        }
    }
}
