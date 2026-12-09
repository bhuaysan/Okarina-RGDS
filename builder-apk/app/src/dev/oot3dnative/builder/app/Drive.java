// The builder driven without UI (ROADMAP item 155 step 3): one request (BuildRequest's extras)
// handed to the Engine, which the screens (step 4, dev.oot3dnative.app.BuilderScreen) use too.
// The states (Engine's list) go to logcat as "builder: <STATE> ..." (tag OoT3DBuilder) and to the
// text on screen. A request without elf and romfs makes the builder check the dump and make both
// itself, as the screens' request does.
//
// Only the adb shell may start this activity (the manifest guards it with android.permission.DUMP):
// a request names the code.elf the player's key signs into the game.
package dev.oot3dnative.builder.app;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.widget.TextView;

import dev.oot3dnative.builder.BuildRequest;

import java.io.IOException;

public class Drive extends Activity implements Engine.Sink {
    private TextView text;

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        text = new TextView(this);
        text.setPadding(32, 32, 32, 32);
        setContentView(text);
        show(getSharedPreferences(Engine.PREFS, MODE_PRIVATE).getString(Engine.LAST_STATE, "idle"));
        Engine.attach(this);
        // A re-created activity (its process was killed, e.g. by an app-op change) gets its first
        // intent again: it never runs it (S36); BuildRequest's number would refuse it anyway.
        if (saved == null) handle(getIntent());
        setIntent(new Intent());
    }

    @Override
    protected void onDestroy() {
        Engine.detach(this);
        super.onDestroy();
    }

    @Override
    protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        handle(i);
    }

    @Override
    protected void onResume() {
        super.onResume();
        Engine.attach(this);
        Engine.resumed(this);
    }

    private void handle(Intent i) {
        if (Engine.status(this, i)) return;
        final BuildRequest r;
        try {
            r = BuildRequest.parse(i::getStringExtra);
        } catch (IOException e) {
            Engine.state(this, Engine.Ev.FAILED, "request: " + e.getMessage());
            return;
        }
        if (r == null) return;  // nothing asked (the launcher's intent, a re-created activity's empty one)
        Engine.start(this, r);
    }

    @Override
    public void state(Engine.Ev ev, String rest) {
        show(ev.name().replace('_', '-') + (rest.isEmpty() ? "" : " " + rest));
    }

    private void show(String s) {
        runOnUiThread(() -> text.setText("OoT3D-Native Builder (adb driver)\n\n" + s));
    }
}
