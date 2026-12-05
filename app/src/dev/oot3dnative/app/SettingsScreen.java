// The settings screen on the device (ROADMAP item 144 slice 4, owner 2026-12-05): the shell's own
// settings, written to files/settings.properties, which Main.java reads where the APK carries no
// assets/settings.properties. Reached from the app list ("OoT3D-Native Settings", a second launcher
// entry in the template) and from the import's last screen. Changes take effect at the game's next
// start. In an APK the PC builder made, the builder's file decides: the screen shows its values
// and says so, and changes nothing (owner's choice).
// Touch and gamepad: each setting is one button that steps through its values (the d-pad moves the
// focus, A presses it), the sensitivity a bar (d-pad left/right); B or Back leaves.
package dev.oot3dnative.app;

import android.app.Activity;
import android.graphics.Color;
import android.os.Bundle;
import android.util.Log;
import android.view.KeyEvent;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.TextView;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.Locale;
import java.util.Properties;

public final class SettingsScreen extends Activity {
    private static final String TAG = "OOT3D";
    // The shell's settings file in files/ (Main.settingsFile reads it).
    static final String FILE = "settings.properties";

    private final boolean de = GameImport.german(Locale.getDefault());
    private boolean readOnly;  // the APK carries the builder's assets/settings.properties
    private int resolution, sensitivity, invert;
    private boolean aspect, gyro, counter;
    private Button resolutionButton, aspectButton, gyroButton, invertButton, counterButton;
    private TextView sensLabel, status;
    private SeekBar sens;
    private LinearLayout gyroSub;
    private Button first;

    private boolean builderFile() throws IOException {
        for (String f : getAssets().list("")) if (f.equals(FILE)) return true;
        return false;
    }

    // The values the screen starts from: the builder's file in a built APK, else the shell's own
    // file, else Settings' defaults. A file Settings refuses shows the defaults and says why.
    private String load() {
        Properties p = null;
        String why = null;
        try {
            readOnly = builderFile();
            if (readOnly) {
                p = new Properties();
                try (InputStream in = getAssets().open(FILE)) {
                    p.load(in);
                }
            } else {
                final File f = new File(getFilesDir(), FILE);
                if (f.isFile()) {
                    p = new Properties();
                    try (InputStream in = new FileInputStream(f)) {
                        p.load(in);
                    }
                }
            }
        } catch (IOException x) {
            why = x.getMessage();
            p = null;
        }
        Settings s;
        try {
            s = Settings.resolve(null, p);
        } catch (Settings.Refused r) {
            why = r.getMessage();
            try {
                s = Settings.resolve(null, null);
            } catch (Settings.Refused never) {
                throw new IllegalStateException(never);
            }
        }
        resolution = s.resolution();
        aspect = s.aspect();
        gyro = s.get("gyro") != 0;
        // Read only, the builder's value as the game uses it (its CLI allows 1-1000); editable,
        // on the screen's scale.
        sensitivity = readOnly ? s.get("gyrosens") : s.sensitivity();
        invert = s.get("gyroinvert") & 3;
        counter = s.get("counter") != 0;
        Log.i(TAG, "settings screen: " + (readOnly ? "the builder's file, read only" : "the shell's file")
                   + "; " + s.describe());
        return why;
    }

    // The whole file through settings.properties.tmp, synced, renamed (never half written).
    private void save() {
        if (readOnly) return;
        final String text = Settings.fileText(resolution, aspect, gyro, sensitivity, invert, counter);
        final File tmp = new File(getFilesDir(), FILE + ".tmp");
        try {
            try (FileOutputStream out = new FileOutputStream(tmp)) {
                out.write(text.getBytes(StandardCharsets.UTF_8));
                out.getFD().sync();
            }
            if (!tmp.renameTo(new File(getFilesDir(), FILE))) {
                throw new IOException("cannot rename " + tmp.getName());
            }
            Log.i(TAG, "settings screen: saved " + text.replace('\n', ' ').trim());
            status.setText(SettingsText.get("next_start", de));
        } catch (IOException x) {
            Log.e(TAG, "settings screen: not saved: " + x.getMessage());
            status.setText(SettingsText.get("not_saved", de) + x.getMessage());
        }
    }

    private String onOff(boolean v) {
        return SettingsText.get(v ? "on" : "off", de);
    }

    private void show() {
        resolutionButton.setText(SettingsText.get("resolution", de) + ": "
                                 + SettingsText.resolutionLabel(resolution));
        aspectButton.setText(SettingsText.get("aspect", de) + ": " + onOff(aspect));
        gyroButton.setText(SettingsText.get("gyro", de) + ": " + onOff(gyro));
        sensLabel.setText(SettingsText.get("sens", de) + ": " + sensitivity + " %");
        invertButton.setText(SettingsText.get("invert", de) + ": "
                             + SettingsText.invertLabel(invert, de));
        counterButton.setText(SettingsText.get("counter", de) + ": " + onOff(counter));
        gyroSub.setVisibility(gyro ? View.VISIBLE : View.GONE);
        final int bar = Math.max(Settings.SENS_MIN, Math.min(Settings.SENS_MAX, sensitivity));
        sens.setProgress((bar - Settings.SENS_MIN) / Settings.SENS_STEP);
    }

    // Back on the screen (another screen may have saved meanwhile, e.g. the app list's while the
    // import's was paused): the file is read again, so a press here never reverts newer settings.
    @Override
    protected void onResume() {
        super.onResume();
        if (sens == null) return;
        final String why = load();
        show();
        if (why != null) status.setText(why);
    }

    private TextView text(LinearLayout to, String s, float size, int color) {
        final TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(size);
        t.setTextColor(color);
        to.addView(t);
        return t;
    }

    private Button button(LinearLayout to, View.OnClickListener click) {
        final Button b = new Button(this);
        b.setAllCaps(false);
        b.setTextSize(17);
        b.setEnabled(!readOnly);
        b.setOnClickListener(v -> {
            click.onClick(v);
            show();
            save();
        });
        to.addView(b, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT,
                                                    LinearLayout.LayoutParams.WRAP_CONTENT));
        if (first == null && !readOnly) first = b;
        return b;
    }

    private void help(LinearLayout to, String key) {
        final TextView t = text(to, SettingsText.get(key, de), 14, 0xFFA8B0B8);
        t.setPadding(8, 0, 8, 12);
    }

    @Override
    @SuppressWarnings("deprecation")
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        final String why = load();
        final LinearLayout list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        list.setPadding(32, 20, 32, 20);
        text(list, SettingsText.get("title", de), 22, Color.WHITE);
        status = text(list, SettingsText.get(readOnly ? "builder" : "next_start", de), 15,
                      0xFFD0D4D8);
        status.setPadding(0, 8, 0, 16);
        if (why != null) status.setText(why + "\n" + status.getText());

        resolutionButton = button(list, v -> resolution = resolution == 2 ? 1 : resolution == 1 ? 0 : 2);
        help(list, "resolution_help");
        aspectButton = button(list, v -> aspect = !aspect);
        help(list, "aspect_help");
        gyroButton = button(list, v -> gyro = !gyro);
        help(list, "gyro_help");
        gyroSub = new LinearLayout(this);
        gyroSub.setOrientation(LinearLayout.VERTICAL);
        gyroSub.setPadding(32, 0, 0, 12);
        list.addView(gyroSub);
        sensLabel = text(gyroSub, "", 16, Color.WHITE);
        sens = new SeekBar(this);
        sens.setMax((Settings.SENS_MAX - Settings.SENS_MIN) / Settings.SENS_STEP);
        sens.setKeyProgressIncrement(1);  // one d-pad press, one step of 5 %
        sens.setEnabled(!readOnly);
        sens.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar b, int v, boolean user) {
                if (!user) return;
                sensitivity = Settings.SENS_MIN + v * Settings.SENS_STEP;
                show();
            }
            @Override public void onStartTrackingTouch(SeekBar b) { }
            @Override public void onStopTrackingTouch(SeekBar b) { save(); }
        });
        // The d-pad moves the bar a step at a time without a touch: save on each such step too.
        sens.setOnKeyListener((v, code, e) -> {
            if (e.getAction() == KeyEvent.ACTION_UP && (code == KeyEvent.KEYCODE_DPAD_LEFT
                                                        || code == KeyEvent.KEYCODE_DPAD_RIGHT)) {
                save();
            }
            return false;
        });
        gyroSub.addView(sens, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        invertButton = button(gyroSub, v -> invert = (invert + 1) & 3);
        counterButton = button(list, v -> counter = !counter);
        help(list, "counter_help");
        final Button done = new Button(this);
        done.setAllCaps(false);
        done.setTextSize(17);
        done.setText(SettingsText.get("done", de));
        done.setOnClickListener(v -> finish());
        list.addView(done);
        if (first == null) first = done;
        show();

        final ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(0xFF101418);
        scroll.addView(list);
        setContentView(scroll);
        first.requestFocus();
    }

    // A presses the focused button, or the first one while no button has the focus: a launch by
    // touch leaves touch mode on, which the gamepad's buttons do not end, and the focus then sits
    // on the ScrollView (RG DS, 2026-12-05: A did nothing). A on the bar does nothing. B leaves.
    @Override
    public boolean dispatchKeyEvent(KeyEvent e) {
        final int code = e.getKeyCode();
        if (code == KeyEvent.KEYCODE_BUTTON_A) {
            if (e.getAction() == KeyEvent.ACTION_UP) {
                final View f = getCurrentFocus();
                if (f instanceof Button) f.performClick();
                else if (!(f instanceof SeekBar)) first.performClick();
            }
            return true;
        }
        if (code == KeyEvent.KEYCODE_BUTTON_B) {
            if (e.getAction() == KeyEvent.ACTION_UP) finish();
            return true;
        }
        return super.dispatchKeyEvent(e);
    }
}
