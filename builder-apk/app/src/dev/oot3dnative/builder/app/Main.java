// The builder's launcher entry. No screens yet (ROADMAP item 155 step 4 brings them): it shows the
// last state the driver (Drive) reported and takes no request - a launcher intent must never
// start a build (S36: Android re-delivers an activity's first intent after its process was killed).
package dev.oot3dnative.builder.app;

import android.app.Activity;
import android.widget.TextView;

public class Main extends Activity {
    @Override
    protected void onResume() {
        super.onResume();
        final TextView t = new TextView(this);
        t.setPadding(32, 32, 32, 32);
        t.setText("OoT3D-Native Builder (no screens yet)\n\n"
                + getSharedPreferences(Engine.PREFS, MODE_PRIVATE).getString(Engine.LAST_STATE, "idle"));
        setContentView(t);
    }
}
