// The app (round 078-c, PLAN.md §4.5; Java as spikes S8, S11 and S13 built it, not Kotlin: the
// APK is built without Gradle, docs/reviews/178). One activity on display 0 holds the top
// screen's SurfaceView; a Presentation on the presentation display (display 2 on the RG DS,
// docs/spikes/S13-display2-surface-touch.md) holds the bottom screen's. Once both surfaces exist
// the native library (app/jni/app.cpp) takes them, starts the guest and renders its frames.
// Intent extras (am start ... --ei <name> <value>):
//   frames   the guest's --frames (default 600)
//   interval the EGL swap interval, 1 vsync, 0 uncapped (default 1)
//   warmup   seconds before the measurement starts (default 0)
//   measure  seconds measured, then the guest is asked to stop; 0 measures nothing (default 0)
//   wait     the boundary's wait timeout in ms (default 100, S11's)
package dev.oot3dnative.app;

import android.app.Activity;
import android.app.Presentation;
import android.content.Context;
import android.content.Intent;
import android.hardware.display.DisplayManager;
import android.os.Bundle;
import android.util.Log;
import android.view.Display;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;

public final class Main extends Activity {
    private static final String TAG = "OOT3D";

    static {
        System.loadLibrary("oot3d");
    }

    private static native void start(Surface top, Surface bottom, String files, String libs,
                                     int frames, int interval, int warmup, int measure, int wait);

    private final Surface[] surface = new Surface[2];
    private Presentation presentation;
    private boolean started;

    private final class Holder implements SurfaceHolder.Callback {
        private final int screen;

        Holder(int screen) {
            this.screen = screen;
        }

        @Override public void surfaceCreated(SurfaceHolder h) { }

        @Override public void surfaceChanged(SurfaceHolder h, int format, int w, int hh) {
            Log.i(TAG, "surface " + screen + " " + w + "x" + hh);
            surface[screen] = h.getSurface();
            maybeStart();
        }

        @Override public void surfaceDestroyed(SurfaceHolder h) {
            Log.i(TAG, "surface " + screen + " destroyed");
        }
    }

    private void maybeStart() {
        if (started || surface[0] == null || surface[1] == null) return;
        started = true;
        Intent i = getIntent();
        start(surface[0], surface[1], getFilesDir().getPath(),
              getApplicationInfo().nativeLibraryDir, i.getIntExtra("frames", 600),
              i.getIntExtra("interval", 1), i.getIntExtra("warmup", 0),
              i.getIntExtra("measure", 0), i.getIntExtra("wait", 100));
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
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        fullscreen(getWindow());
        SurfaceView top = new SurfaceView(this);
        top.getHolder().addCallback(new Holder(0));
        setContentView(top);
        DisplayManager dm = (DisplayManager) getSystemService(Context.DISPLAY_SERVICE);
        Display[] ds = dm.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION);
        if (ds.length == 0) {
            Log.i(TAG, "FAIL no presentation display: the bottom screen has nowhere to go");
            return;
        }
        presentation = new Presentation(this, ds[0]);
        SurfaceView bottom = new SurfaceView(presentation.getContext());
        bottom.getHolder().addCallback(new Holder(1));
        presentation.setContentView(bottom);
        presentation.show();
        Log.i(TAG, "presentation on display " + ds[0].getDisplayId());
    }

    @Override
    protected void onDestroy() {
        if (presentation != null) presentation.dismiss();
        super.onDestroy();
    }
}
