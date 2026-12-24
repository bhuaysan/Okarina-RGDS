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

    // The accepted Rev 1 cards have distinct RomFS lengths (GameImport).
    // Android supplies decimal byte counts, developer runs also use hex.
    static boolean supportsVulkan(String spec, int resolution, boolean dds) {
        boolean usa = spec.endsWith(":469812208") || spec.endsWith(":0x1c00c3f0");
        return usa && (resolution == -1 || resolution == 2 || (dds && resolution == 1));
    }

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
            case "vulkan":
                return de ? "Beim ersten Start bereitet Vulkan die Grafik für dieses Gerät vor. "
                            + "Das kann einige Minuten dauern. Lass das Gerät eingeschaltet."
                          : "On first launch Vulkan prepares the graphics for this device. "
                            + "This can take several minutes. Keep the device on.";
            case "stages": return de ? "Shader übersetzen …" : "Compiling shaders …";
            case "pipelines": return de ? "Grafikpipelines erstellen …" : "Building graphics pipelines …";
            case "body":
                // The time: the USA Rev 1 list is 1080 programs. The RG DS took 18.1-18.6 s for
                // them on four threads, from empty caches (nine starts, 2026-12-16, the log's
                // "shaders: first start complete in").
                return de ? "Die Shader werden einmal für dieses Gerät übersetzt, damit das Spiel "
                            + "später nicht ruckelt. Das dauert etwa eine halbe Minute. Lass das "
                            + "Gerät so lange an; die nächsten Starts überspringen es."
                          : "The shaders are built once for this device, so that the game does "
                            + "not stutter later. This takes about half a minute. Keep the "
                            + "device on until then; later starts skip it.";
            case "packed":
                // An APK with a shader pack (app/jni/shader_pack.h): the RG DS took the 3188
                // programs of the longer list then from it in 5.4 s (2026-12-15). With a pack of
                // another driver or build the links are the ones of "body".
                return de ? "Die mitgelieferten Shader werden einmal auf das Gerät kopiert. Das "
                            + "dauert nur ein paar Sekunden. Passen sie nicht zu diesem Gerät, "
                            + "werden sie neu übersetzt: Das dauert etwa eine halbe Minute. Lass das "
                            + "Gerät so lange an."
                          : "The shaders that came with the game are copied to the device once. "
                            + "This takes a few seconds. If they do not fit this device, they are "
                            + "built again, which takes about half a minute. Keep the "
                            + "device on until then.";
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
