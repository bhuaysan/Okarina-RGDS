// The builder screens' flow (Flow, ROADMAP item 155 step 4) where a held build meets a device that
// changed while the player was away: a held build goes on only when every check before a build
// passes again (all files access, the dump, free space, install unknown apps), and while a build
// or Android's dialog runs no return, press or report starts a second one.
// Prints ok:/FAIL: lines, then "PASS flow-edge".
package dev.oot3dnative.builder;

import java.util.Arrays;
import java.util.List;

final class FlowEdgeTest {
    static boolean failed;

    static void check(boolean ok, String what) {
        System.out.println((ok ? "ok:   " : "FAIL: ") + what);
        failed |= !ok;
    }

    static final long ROOM = Flow.NEED_BYTES + 1, LOW = Flow.NEED_BYTES - 1;
    static final List<String> ONE = Arrays.asList("oot3d.cci");

    static Flow.Env env(boolean storage, List<String> dumps, boolean canInstall, long free) {
        return new Flow.Env(storage, dumps, canInstall, free, false);
    }

    static boolean starts(Flow.Action a) {
        return a == Flow.Action.START_BUILD || a == Flow.Action.START_REINSTALL;
    }

    /** A flow whose build is held on NO_SPACE (too little space) or INSTALL_PERMISSION. */
    static Flow held(boolean forSpace) {
        final Flow f = new Flow();
        f.refresh(env(true, ONE, forSpace, forSpace ? LOW : ROOM));
        f.build();
        return f;
    }

    public static void main(String[] args) {
        Flow f = held(true);
        check(f.screen() == Flow.Screen.NO_SPACE, "setup: held on too little space");
        Flow.Action a = f.refresh(env(false, ONE, true, ROOM));
        check(!starts(a) && f.screen() == Flow.Screen.STORAGE, "held, back with space but all files access gone: no build, the storage screen");
        check(starts(f.refresh(env(true, ONE, true, ROOM))), "then back with access: the held build goes on");

        f = held(false);
        check(f.screen() == Flow.Screen.INSTALL_PERMISSION, "setup: held on install unknown apps");
        a = f.refresh(env(true, ONE, true, LOW));
        check(!starts(a) && f.screen() == Flow.Screen.NO_SPACE, "held, back with the permission but the space gone: no build, too little space");

        f = held(true);
        a = f.refresh(env(true, List.of(), true, ROOM));
        check(!starts(a) && f.screen() == Flow.Screen.NO_DUMP, "held, back with space but the dump gone: no build");
        check(!starts(f.refresh(env(true, ONE, true, ROOM))), "the dump back again: the dropped build stays dropped");

        f = held(true);
        f.report("NEEDS_STORAGE", "");
        check(f.screen() == Flow.Screen.STORAGE && !starts(f.refresh(env(false, ONE, true, ROOM))),
              "the engine finds no all files access: the storage screen, nothing starts without it");
        check(starts(f.refresh(env(true, ONE, true, ROOM))), "back with it: the build goes on");

        // While the engine works, nothing starts a second build.
        f = new Flow();
        f.refresh(env(true, ONE, true, ROOM));
        check(starts(f.build()), "setup: building");
        for (String ev : new String[] {"BUILDING", "WAITING_FOR_USER", "UNINSTALLING"}) {
            f.report(ev, ev.equals("WAITING_FOR_USER") ? "install" : "x");
            boolean none = true;
            for (int i = 0; i < 3; i++) none &= !starts(f.refresh(env(true, ONE, true, ROOM)));
            none &= !starts(f.build()) && !starts(f.reinstall()) && f.back() == Flow.Action.NONE;
            none &= !starts(f.refresh(env(false, List.of(), false, 0)));
            check(none && f.busy(), "on " + f.screen() + ": returns, Build, Reinstall and Back start nothing, it stays busy");
        }
        f.report("INSTALLED", "");
        check(!starts(f.refresh(env(true, ONE, true, ROOM))) && f.screen() == Flow.Screen.DONE, "installed: a return starts nothing");

        if (failed) System.exit(1);
        System.out.println("PASS flow-edge");
    }
}
