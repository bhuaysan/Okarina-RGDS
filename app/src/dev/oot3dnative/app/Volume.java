// The volume keys, taken by the app. Passed to Android, each step of the music volume made
// SystemUI's volume panel animate its slider over the game; measured on the RG DS (docs/perf.md,
// profile volume-keys-30s; logs build/logs/r142): ten held presses (0.8 s, the key's own repeat)
// cost 178-488 underruns in their 30 s and the guest's audio fell to 179 a second; over a quiet
// phase, SystemUI took +10 s of CPU, system_server +8.4 s and the app's render thread +3.4 s.
// Fifty steps without the panel cost 38-71, fifty panels without a step 5-25, ten single steps
// without the panel 0. So the app sets STREAM_MUSIC itself, with no FLAG_SHOW_UI
// (Main.dispatchKeyEvent), and paces a held key's repeats: each step still costs the system a
// volume broadcast and AudioService's and audioserver's work.
// Pure Java, no Android types, so tests/app/VolumeTest.java runs it on the host JVM.
package dev.oot3dnative.app;

final class Volume {
    // android.view.KeyEvent.KEYCODE_VOLUME_UP and KEYCODE_VOLUME_DOWN (API level 1). The RG DS's
    // gpio-keys send only these two (getevent -pl: KEY_VOLUMEUP, KEY_VOLUMEDOWN); KEYCODE_VOLUME_MUTE
    // is left to Android.
    static final int KEY_UP = 24;
    static final int KEY_DOWN = 25;

    // android.view.KeyEvent.ACTION_DOWN (API level 1).
    static final int ACTION_DOWN = 0;

    // A held key steps at most once per this many ms. Android repeats a held key every 50 ms after
    // 400 ms (ViewConfiguration), 20 steps a second, the rate that cost the most above.
    // ASSUMPTION: 250 ms (4 steps a second, 15 steps of STREAM_MUSIC in ~4 s) keeps a held key's
    // cost near the single steps' one; flips if the measurement with held keys says otherwise.
    static final long REPEAT_MS = 250;

    // Far enough back that the first event, at any uptime, is more than REPEAT_MS after it.
    private long lastStep = Long.MIN_VALUE / 2;

    static boolean isVolumeKey(int keyCode) {
        return keyCode == KEY_UP || keyCode == KEY_DOWN;
    }

    // The step a key event asks for: +1 up, -1 down, 0 none (not a volume key, not ACTION_DOWN -
    // a release or ACTION_MULTIPLE - or a repeat sooner than REPEAT_MS after the last step). A
    // first press (repeat count 0) always steps; the time is the event's own
    // (KeyEvent.getEventTime, ms, monotonic).
    int step(int keyCode, int action, int repeatCount, long eventTimeMs) {
        if (!isVolumeKey(keyCode) || action != ACTION_DOWN) return 0;
        if (repeatCount > 0 && eventTimeMs - lastStep < REPEAT_MS) return 0;
        lastStep = eventTimeMs;
        return keyCode == KEY_UP ? 1 : -1;
    }

    // True when a step up left the volume where it was below its maximum: AudioService refused
    // it, e.g. at the safe headphone level (AudioService's safe media volume: with wired
    // headphones the RG DS reports SAFE_MEDIA_VOLUME_ACTIVE at index 10 of 15), which waits for the
    // player's confirmation in SystemUI's dialog - shown only for a call with FLAG_SHOW_UI. Then
    // Main asks once more with the panel, so the dialog can appear.
    static boolean refused(int step, int before, int after, int max) {
        return step > 0 && after == before && after < max;
    }

    // Whether a refused step asks again with the panel: once per press, held or not. A key's
    // repeats share its press's down time (KeyEvent.getDownTime), so a hold that reaches the safe
    // level on a repeat still asks once, and its later repeats (4 a second at REPEAT_MS) do not
    // draw the panel again; the next press asks again.
    static boolean askWithPanel(long downTime, long lastAskedDownTime) {
        return downTime != lastAskedDownTime;
    }
}
