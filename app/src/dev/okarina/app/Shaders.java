// The program list linked before play (ROADMAP item 141, slice 2): what its screen says and
// decides, without Android classes, so tests/app/ShadersTest.java runs it on the host. Main.java
// shows it in the import screen's look; app/jni/shaders.cpp links (shader_prep.h has the rules).
package dev.okarina.app;

final class Shaders {
    private Shaders() {
    }

    // shader_prep::Phase: the screen shows from LIST on; CHECK alone (a stamp that matches) shows
    // nothing.
    static final int IDLE = 0, CHECK = 1, LIST = 2, LINK = 3, DONE = 4;

    static boolean screen(int phase) {
        return phase == LIST || phase == LINK;
    }

    // shaders.cpp's result, "<result>\n<why>": {result, why}.
    static String[] parse(String result) {
        final String[] p = result == null ? new String[0] : result.split("\n", 2);
        return new String[] {p.length > 0 && !p[0].isEmpty() ? p[0] : "failed",
                             p.length > 1 ? p[1] : ""};
    }

    static String text(String key, boolean de) {
        switch (key) {
            case "title": return de ? "Spiel vorbereiten" : "Preparing the game";
            case "body":
                // The time: the RG DS made the 3188 programs of the USA Rev 1 list, 2124 of them
                // linked pairs, in 16.9 minutes on four threads (2026-12-15).
                return de ? "Die Shader werden einmal für dieses Gerät übersetzt, damit das Spiel "
                            + "später nicht ruckelt. Das dauert etwa 20 Minuten. Lass das Gerät "
                            + "so lange an; die nächsten Starts überspringen es."
                          : "The shaders are built once for this device, so that the game does "
                            + "not stutter later. This takes about 20 minutes. Keep the device "
                            + "on until then; later starts skip it.";
            case "list": return de ? "Lese die Materialien …" : "Reading the materials …";
            default: throw new IllegalArgumentException(key);
        }
    }

    // Progress by programs.
    static String progress(int done, int total, boolean de) {
        return de ? done + " von " + total + " Shadern" : done + " of " + total + " shaders";
    }

    // Per mille of the bar: 0 until the total is known.
    static int permille(int done, int total) {
        if (total <= 0 || done <= 0) return 0;
        return done >= total ? 1000 : (int) ((long) done * 1000 / total);
    }
}
