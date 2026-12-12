// The builder's screens (ROADMAP item 155 step 4, D58): the launcher entry of the builder APK.
// Pick the dump in Okarina-RGDS/, the settings (the app's own SettingsScreen on the builder's
// files/settings.properties), build with progress, install; later "Rebuild with these settings"
// installs as an update. Which screen shows and what follows is Flow's (the core, tested on the
// host); the work is the Engine's, the same request the adb driver (Drive) makes.
// The look is the app's (Look, Ui; docs/builder.md "The look on the device"): this class lives in
// the app's package so the builder APK compiles those files as they are (builder-apk/build.sh).
// The card is the app's import screen's: a header, a title, a red box for a refusal, a sentence,
// the folder, the dumps as buttons, the progress, the buttons. Gamepad: the d-pad moves the focus
// (a ring), A presses it or the screen's first button, B goes back (or leaves on the first screens).
package dev.okarina.app;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ComponentName;
import android.content.Intent;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.util.Log;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import dev.okarina.builder.BuildRequest;
import dev.okarina.builder.BuilderText;
import dev.okarina.builder.Flow;
import dev.okarina.builder.GameTarget;
import dev.okarina.builder.app.Engine;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

public final class BuilderScreen extends Activity implements Engine.Sink {
    private static final String TAG = "OoT3DBuilder";
    // The process's one flow: it outlives a re-created activity, as the Engine's build does.
    private static final Flow FLOW = new Flow();

    private final boolean de = GameImport.german(Locale.getDefault());
    private final Handler ui = new Handler(Looper.getMainLooper());
    private TextView title, body, dumpLine, percent, phase, alertOne, alertTwo;
    private ImageView doneMark;
    private LinearLayout alertBox, folderChip, dumpList, progressBox, buttons;
    private ProgressBar bar;
    private ScrollView scroll;
    private Button first;  // what A presses while nothing has the focus

    private final Runnable poll = new Runnable() {
        @Override public void run() {
            if (FLOW.screen() != Flow.Screen.BUILDING) return;
            final int pm = Engine.permille();
            bar.setProgress(pm);
            percent.setText(pm / 10 + " %");
            phase.setText(BuilderText.get(Engine.phase(), de));
            ui.postDelayed(this, 200);
        }
    };

    @SuppressWarnings("deprecation")
    private static File folder() {
        return new File(Environment.getExternalStorageDirectory(), GameImport.FOLDER);
    }

    // What is true now; Flow decides from it. Item 160 (D61): with the storage access, the old
    // folder OoT3D-Native/ is renamed to Okarina-RGDS/ first (SharedFolder, the game app's rule
    // too: whichever starts first moves it); both there or a failed rename: FOLDER, no dumps.
    @SuppressWarnings("deprecation")
    private Flow.Env env() {
        final boolean storage = Environment.isExternalStorageManager();
        String refusal = null;
        if (storage) {
            final File root = Environment.getExternalStorageDirectory();
            final SharedFolder.Outcome o = SharedFolder.settle(root);
            refusal = SharedFolder.refusal(o, root, de);
            if (o == SharedFolder.Outcome.MOVED) Log.i(TAG, "builder: folder MOVED to " + folder());
            if (refusal != null) Log.e(TAG, "FAIL builder: folder " + o + ": " + refusal);
        }
        final List<String> dumps = GameImport.roms(storage && refusal == null ? folder().list() : null);
        return new Flow.Env(storage, dumps, getPackageManager().canRequestPackageInstalls(),
                getFilesDir().getUsableSpace(), Engine.gameInstalled(this), refusal);
    }

    @Override
    @SuppressWarnings("deprecation")
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        setContentView(build());
        Engine.attach(this);
        // A status intent that (re)started this activity.
        if (state == null) Engine.status(this, getIntent());
        setIntent(new Intent());
    }

    @Override
    protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        Engine.status(this, i);
    }

    @Override
    protected void onResume() {
        super.onResume();
        Engine.attach(this);
        Engine.resumed(this);
        // A state sent while no screen was attached (the activity was re-created mid-build).
        final Engine.Ev last = Engine.lastEv();
        if (Engine.busy() && !FLOW.busy() && last != null) FLOW.report(last.name(), Engine.lastRest());
        act(FLOW.refresh(env()));
        render();
    }

    @Override
    protected void onPause() {
        ui.removeCallbacks(poll);
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        Engine.detach(this);
        super.onDestroy();
    }

    @Override
    public void state(Engine.Ev ev, String rest) {
        ui.post(() -> {
            act(FLOW.report(ev.name(), rest));
            render();
        });
    }

    // Carries out what Flow asked for.
    private void act(Flow.Action a) {
        switch (a) {
            case OPEN_STORAGE_SETTINGS:
                startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName())));
                break;
            case OPEN_INSTALL_SETTINGS:
                startActivity(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                        Uri.parse("package:" + getPackageName())));
                break;
            case START_BUILD:
            case START_REINSTALL:
                startBuild(a == Flow.Action.START_REINSTALL);
                break;
            default:
                break;
        }
    }

    // The request the driver would get: the dump, the settings screen's file, no elf (the builder
    // reads the dump itself).
    private void startBuild(boolean reinstall) {
        final Map<String, String> x = new HashMap<>();
        x.put("request", Long.toString(Engine.nextRequestId(this)));
        x.put("cmd", reinstall ? "reinstall" : "build");
        x.put("rom", new File(folder(), FLOW.dump()).getPath());
        final File f = new File(getFilesDir(), SettingsScreen.FILE);
        try {
            if (f.isFile()) x.put("settings", BuildRequest.specFrom(new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8)));
            final BuildRequest r = BuildRequest.parse(x::get);
            if (!Engine.start(this, r)) FLOW.report("FAILED", Engine.lastRest());
        } catch (IOException e) {
            Log.e(TAG, "builder: the request was refused: " + e.getMessage());
            FLOW.report("FAILED", e.getMessage());
        }
    }

    // ---- the views ----

    private View build() {
        final LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackground(Ui.stone(this));
        root.addView(Ui.header(this, BuilderText.get("title", de), Look.HEADER_SP),
                     new LinearLayout.LayoutParams(Ui.MATCH, Ui.dp(this, Look.HEADER_H)));
        root.addView(Ui.line(this, Look.HEADER_LINE), new LinearLayout.LayoutParams(Ui.MATCH, Ui.dp(this, 1)));

        final int ring = Ui.ringInset(this), gap = Ui.dp(this, 14);
        final LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setBackground(Ui.rect(this, Look.CARD, 0, 1, Look.ACCENT_EDGE));
        card.setPadding(Ui.dp(this, 24) - ring, Ui.dp(this, 20) - ring, Ui.dp(this, 24) - ring, Ui.dp(this, 20) - ring);
        final LinearLayout.LayoutParams cardLp = new LinearLayout.LayoutParams(Ui.MATCH, 0, 1f);
        cardLp.setMargins(Ui.dp(this, 16), Ui.dp(this, 16), Ui.dp(this, 16), Ui.dp(this, 16));
        root.addView(card, cardLp);

        final LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(ring, ring, ring, 0);
        content.setClipToPadding(false);
        scroll = new ScrollView(this);
        scroll.setFocusable(false);
        scroll.addView(content);
        card.addView(scroll, new LinearLayout.LayoutParams(Ui.MATCH, 0, 1f));

        final LinearLayout titleRow = new LinearLayout(this);
        titleRow.setOrientation(LinearLayout.HORIZONTAL);
        titleRow.setGravity(Gravity.CENTER_VERTICAL);
        doneMark = new ImageView(this);
        doneMark.setImageDrawable(new Ui.Glyph(this, Ui.Glyph.CHECK));
        final LinearLayout.LayoutParams markLp = new LinearLayout.LayoutParams(Ui.WRAP, Ui.WRAP);
        markLp.rightMargin = Ui.dp(this, 12);
        titleRow.addView(doneMark, markLp);
        title = Ui.text(this, "", Look.TITLE_SP, Look.TEXT, Ui.SANS_BOLD);
        titleRow.addView(title, new LinearLayout.LayoutParams(0, Ui.WRAP, 1f));
        content.addView(titleRow);

        alertBox = new LinearLayout(this);
        alertBox.setOrientation(LinearLayout.VERTICAL);
        alertBox.setBackground(Ui.rect(this, Look.RED_FILL, 0, 1, Look.RED_BORDER));
        alertBox.setPadding(Ui.dp(this, 16), Ui.dp(this, 12), Ui.dp(this, 16), Ui.dp(this, 12));
        alertOne = Ui.text(this, "", 17, Look.RED, Ui.SANS_BOLD);
        alertTwo = Ui.text(this, "", 15, Look.BODY, Ui.SANS);
        alertTwo.setLineSpacing(0, 1.25f);
        alertBox.addView(alertOne);
        alertBox.addView(alertTwo, Ui.lp(Ui.MATCH, Ui.WRAP, Ui.dp(this, 6)));
        content.addView(alertBox, Ui.lp(Ui.MATCH, Ui.WRAP, gap));

        dumpLine = Ui.text(this, "", 14, Look.DIM, Ui.MONO);
        content.addView(dumpLine, Ui.lp(Ui.MATCH, Ui.WRAP, gap));

        body = Ui.text(this, "", Look.BODY_SP, Look.BODY, Ui.SANS);
        body.setLineSpacing(0, 1.3f);
        content.addView(body, Ui.lp(Ui.MATCH, Ui.WRAP, gap));

        folderChip = new LinearLayout(this);
        folderChip.setOrientation(LinearLayout.HORIZONTAL);
        folderChip.setGravity(Gravity.CENTER_VERTICAL);
        final GradientDrawable dashed = Ui.rect(this, Look.ACCENT_CHIP, 0, 0, 0);
        dashed.setStroke(Ui.dp(this, 1), Look.alpha(Look.ACCENT, 0.55), Ui.dp(this, 4), Ui.dp(this, 3));
        folderChip.setBackground(dashed);
        folderChip.setPadding(Ui.dp(this, 16), Ui.dp(this, 14), Ui.dp(this, 16), Ui.dp(this, 14));
        final ImageView folderIcon = new ImageView(this);
        folderIcon.setImageDrawable(new Ui.Glyph(this, Ui.Glyph.FOLDER));
        folderChip.addView(folderIcon);
        final TextView folderName = Ui.text(this, GameImport.FOLDER + "/", 17, Look.TEXT, Ui.MONO);
        final LinearLayout.LayoutParams nameLp = new LinearLayout.LayoutParams(0, Ui.WRAP, 1f);
        nameLp.leftMargin = Ui.dp(this, 12);
        folderChip.addView(folderName, nameLp);
        folderChip.addView(Ui.text(this, ".cci · .3ds", 14, Look.DIM, Ui.MONO));
        content.addView(folderChip, Ui.lp(Ui.MATCH, Ui.WRAP, gap));

        dumpList = new LinearLayout(this);
        dumpList.setOrientation(LinearLayout.VERTICAL);
        final LinearLayout.LayoutParams listLp = Ui.lp(Ui.MATCH, Ui.WRAP, gap - ring);
        listLp.leftMargin = listLp.rightMargin = -ring;
        content.addView(dumpList, listLp);

        progressBox = new LinearLayout(this);
        progressBox.setOrientation(LinearLayout.VERTICAL);
        final LinearLayout numbers = new LinearLayout(this);
        numbers.setOrientation(LinearLayout.HORIZONTAL);
        numbers.setBaselineAligned(true);
        percent = Ui.text(this, "", Look.PERCENT_SP, Look.ACCENT_DARK, Ui.MONO);
        numbers.addView(percent, new LinearLayout.LayoutParams(0, Ui.WRAP, 1f));
        phase = Ui.text(this, "", 15, Look.DIM, Ui.SANS);
        numbers.addView(phase);
        progressBox.addView(numbers);
        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bar.setProgressDrawable(Ui.barDrawable(this));
        bar.setIndeterminate(false);
        bar.setMax(1000);
        if (Build.VERSION.SDK_INT >= 29) {
            bar.setMinHeight(Ui.dp(this, 4));
            bar.setMaxHeight(Ui.dp(this, 4));
        }
        progressBox.addView(bar, Ui.lp(Ui.MATCH, Ui.dp(this, 4), Ui.dp(this, 10)));
        content.addView(progressBox, Ui.lp(Ui.MATCH, Ui.WRAP, Ui.dp(this, 20)));

        buttons = new LinearLayout(this);
        buttons.setOrientation(LinearLayout.VERTICAL);
        card.addView(buttons, new LinearLayout.LayoutParams(Ui.MATCH, Ui.WRAP));
        return root;
    }

    private Button button(String label, boolean primary, LinearLayout to, View.OnClickListener click) {
        final Button b = Ui.button(this, label, primary);
        b.setOnClickListener(click);
        to.addView(b, new LinearLayout.LayoutParams(Ui.MATCH, Ui.WRAP));
        if (first == null) first = b;
        return b;
    }

    private Button button(String key, boolean primary, View.OnClickListener click) {
        return button(BuilderText.get(key, de), primary, buttons, click);
    }

    private void step(Flow.Action a) {
        act(a);
        render();
    }

    // The screen Flow names, from scratch: the title and sentence, the parts it has, its buttons.
    private void render() {
        final Flow.Screen s = FLOW.screen();
        title.setText(BuilderText.get("title", de));
        body.setText("");
        doneMark.setVisibility(View.GONE);
        alertBox.setVisibility(View.GONE);
        dumpLine.setVisibility(View.GONE);
        folderChip.setVisibility(View.GONE);
        dumpList.removeAllViews();
        dumpList.setVisibility(View.GONE);
        progressBox.setVisibility(View.GONE);
        buttons.removeAllViews();
        first = null;
        ui.removeCallbacks(poll);
        if (FLOW.dump() != null) {
            dumpLine.setText(GameImport.FOLDER + "/" + FLOW.dump());
            dumpLine.setVisibility(View.VISIBLE);
        }
        switch (s) {
            case STORAGE:
                dumpLine.setVisibility(View.GONE);
                body.setText(BuilderText.get("storage", de));
                button("storage_button", true, v -> step(FLOW.openSwitch()));
                break;
            case FOLDER:
                dumpLine.setVisibility(View.GONE);
                alertOne.setText(BuilderText.get("folder", de));
                alertTwo.setText(FLOW.detail());
                alertTwo.setVisibility(View.VISIBLE);
                alertBox.setVisibility(View.VISIBLE);
                button("search", true, v -> step(FLOW.refresh(env())));
                break;
            case NO_DUMP:
                body.setText(BuilderText.get("none", de));
                folderChip.setVisibility(View.VISIBLE);
                button("search", true, v -> step(FLOW.refresh(env())));
                break;
            case PICK:
                body.setText(BuilderText.get("choose", de));
                dumpList.setVisibility(View.VISIBLE);
                for (String name : env().dumps) button(name, false, dumpList, v -> step(FLOW.pick(name)));
                break;
            case READY:
                body.setText(BuilderText.get("ready", de)
                        + (FLOW.rebuild() ? "\n\n" + BuilderText.get("settings_line", de) : ""));
                button(FLOW.rebuild() ? "rebuild" : "build", true, v -> step(FLOW.build()));
                button("settings", false, v -> startActivity(new Intent(this, SettingsScreen.class)
                        .putExtra(SettingsScreen.EXTRA_FOR_BUILD, true)));
                if (FLOW.gameSettings()) button("game_settings", false, v -> openGameSettings());
                break;
            case NO_SPACE:
                body.setText(BuilderText.get("no_space", de));
                button("try_again", true, v -> step(FLOW.refresh(env())));
                button("back", false, v -> step(FLOW.back()));
                break;
            case INSTALL_PERMISSION:
                body.setText(BuilderText.get("install_permission", de));
                button("install_button", true, v -> step(FLOW.openSwitch()));
                button("back", false, v -> step(FLOW.back()));
                break;
            case BUILDING:
                progressBox.setVisibility(View.VISIBLE);
                ui.post(poll);
                break;
            case WAITING:
                body.setText(BuilderText.get("waiting", de));
                break;
            case UNINSTALLING:
                body.setText(BuilderText.get("uninstalling", de));
                break;
            case REFUSED: {
                title.setText(GameImport.refusalTitle(FLOW.kind(), de));
                final String[] lines = GameImport.refusal(FLOW.kind(), FLOW.detail(), de);
                alertOne.setText(lines[0]);
                alertTwo.setText(lines[1]);
                alertTwo.setVisibility(lines[1].isEmpty() ? View.GONE : View.VISIBLE);
                alertBox.setVisibility(View.VISIBLE);
                body.setText(BuilderText.get("refused_again", de));
                button("search", true, v -> step(FLOW.back()));
                break;
            }
            case REINSTALL:
                title.setText(BuilderText.get("reinstall_title", de));
                body.setText(BuilderText.reinstall(de));
                button("reinstall_button", true, v -> step(FLOW.reinstall()));
                button("cancel", false, v -> step(FLOW.back()));
                break;
            case CANCELLED:
                body.setText(BuilderText.get("cancelled", de));
                button("try_again", true, v -> step(FLOW.build()));
                button("back", false, v -> step(FLOW.back()));
                break;
            case FAILED:
                alertOne.setText(BuilderText.get("failed", de));
                alertTwo.setText(FLOW.detail());
                alertTwo.setVisibility(FLOW.detail().isEmpty() ? View.GONE : View.VISIBLE);
                alertBox.setVisibility(View.VISIBLE);
                button("try_again", true, v -> step(FLOW.build()));
                button("back", false, v -> step(FLOW.back()));
                break;
            case DONE:
                doneMark.setVisibility(View.VISIBLE);
                body.setText(BuilderText.get("done_install", de) + "\n\n" + BuilderText.get("done_keep", de));
                button("play", true, v -> play());
                if (FLOW.gameSettings()) button("game_settings", false, v -> openGameSettings());
                button("back", false, v -> step(FLOW.back()));
                break;
        }
        body.setVisibility(body.getText().length() == 0 ? View.GONE : View.VISIBLE);
        scroll.scrollTo(0, 0);
        if (first != null && !first.isInTouchMode()) first.requestFocus();
    }

    // The game's own settings screen, in the game's process and its own task (the game's manifest
    // exports it with taskAffinity :settings). Not installed or not startable: a plain message.
    private void openGameSettings() {
        final Intent i = new Intent().setComponent(new ComponentName(Engine.game(this), GameTarget.SETTINGS_CLASS))
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        try {
            startActivity(i);
        } catch (ActivityNotFoundException | SecurityException e) {
            Toast.makeText(this, BuilderText.get("game_settings_missing", de), Toast.LENGTH_LONG).show();
        }
    }

    private void play() {
        final Intent i = getPackageManager().getLaunchIntentForPackage(Engine.game(this));
        if (i != null) startActivity(i);
    }

    // The gamepad: A presses the focused button, or the screen's first while none has the focus (a
    // launch by touch leaves no focus, as in the app's import); B goes back, or leaves the builder
    // from a screen with nothing to go back to. The d-pad moves the focus as Android does.
    @Override
    public boolean dispatchKeyEvent(KeyEvent e) {
        final int code = e.getKeyCode();
        if (code == KeyEvent.KEYCODE_BUTTON_A) {
            if (e.getAction() == KeyEvent.ACTION_UP) {
                final View f = getCurrentFocus();
                if (f instanceof Button) f.performClick();
                else if (first != null) first.performClick();
            }
            return true;
        }
        if (code == KeyEvent.KEYCODE_BUTTON_B || code == KeyEvent.KEYCODE_BACK) {
            if (e.getAction() == KeyEvent.ACTION_UP && !FLOW.busy()) {
                switch (FLOW.screen()) {
                    case STORAGE: case NO_DUMP: case PICK: case READY:
                        finish();
                        break;
                    default:
                        step(FLOW.back());
                }
            }
            return true;
        }
        return super.dispatchKeyEvent(e);
    }
}
