// Run with tests/app/device-touch.sh on the Android RG DS.
package dev.okarina.app;

import android.view.MotionEvent;

public final class TouchTest {
    private static native int setup(int row);
    private static native boolean check(int stage);

    private static void send(int action, int y) {
        MotionEvent e = MotionEvent.obtain(1, 2, action, 40, y, 0);
        if (!Input.TOUCH.onTouch(null, e)) throw new AssertionError("event refused");
        e.recycle();
    }

    public static void main(String[] args) {
        System.load(args[0]);
        for (int row = 0; row <= 4; ++row) {
            int y = setup(row);
            send(MotionEvent.ACTION_DOWN, y);
            if (!check(0)) throw new AssertionError("down " + row);
            send(MotionEvent.ACTION_CANCEL, y);
            if (!check(1)) throw new AssertionError("cancel " + row);
            send(MotionEvent.ACTION_MOVE, y);
            send(MotionEvent.ACTION_UP, y);
            if (!check(1)) throw new AssertionError("stale release " + row);
            send(MotionEvent.ACTION_DOWN, y);
            send(MotionEvent.ACTION_UP, y);
            if (!check(2)) throw new AssertionError("fresh tap " + row);
            System.out.println("PASS " + new String[]{"game", "save", "load", "quit", "counter"}[row]);
        }
    }
}
