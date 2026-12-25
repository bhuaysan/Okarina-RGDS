// Okarina.apk. Both panels overlay the existing SurfaceViews, so the player
// keeps its surfaces while the import and graphics preparation are visible.
package dev.okarina.app;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.os.SystemClock;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;

import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

final class Launcher {
    static native int[] displaySettings(String path, boolean dds);
    private static native int flashDuration();
    private static native String identify(String path);
    private static native int paint(Bitmap target, boolean top, String label, int phase,
                                    int done, int total, long elapsed, int finish);

    private final Main app;
    private final SharedPreferences prefs;
    private final Panel[] panels = new Panel[2];
    private final List<File> files = new ArrayList<>();
    private final List<String> regions = new ArrayList<>();
    private final List<Integer> buttons = new ArrayList<>();
    private int language, selected;
    private String model, error = "", invalidName = "", actions = "";
    private boolean automatic;
    private Runnable accept;
    private int phase = -1, done, total;
    private long opened, finished = -1;
    private final Runnable play = () -> press(Input.A);

    Launcher(Main app) {
        this.app = app;
        prefs = app.getSharedPreferences("launcher", Context.MODE_PRIVATE);
        int index = java.util.Arrays.asList("en", "de", "fr", "es", "it")
                .indexOf(Locale.getDefault().getLanguage());
        language = prefs.getInt("language", Math.max(0, index));
    }

    private String words(String... choices) { return choices[language]; }

    private final class Panel extends View {
        final boolean top;
        Bitmap frame;
        String label = "";
        int row;
        int touched = -1;

        Panel(Context context, boolean top) {
            super(context);
            this.top = top;
            setVisibility(GONE);
            setClickable(true);
        }

        @Override protected void onDraw(Canvas canvas) {
            if (frame == null || frame.getWidth() != getWidth() || frame.getHeight() != getHeight()) {
                frame = Bitmap.createBitmap(getWidth(), getHeight(), Bitmap.Config.ARGB_8888);
                // The two displays can have different densities. Coordinates
                // for both drawing and touch are already in physical pixels.
                frame.setDensity(Bitmap.DENSITY_NONE);
            }
            long now = SystemClock.uptimeMillis();
            row = paint(frame, top, label, phase, done, total, now - opened,
                        finished < 0 ? -1 : (int)(now - finished));
            canvas.drawBitmap(frame, 0, 0, null);
            if (phase >= 0) postInvalidateDelayed(40);
        }

        @Override public boolean onTouchEvent(MotionEvent event) {
            if (top || row <= 0 || phase >= 0) return true;
            int y = (int) event.getY() - getHeight() / 16;
            int index = y < 0 ? -1 : y / row;
            if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
                pause();
                touched = index;
            }
            if (event.getActionMasked() == MotionEvent.ACTION_UP && index == touched
                    && index >= 0 && index < buttons.size()) press(buttons.get(index));
            return true;
        }

        void show(String text) {
            label = text;
            setVisibility(VISIBLE);
            invalidate();
        }
    }

    View panel(Context context, int screen) {
        return panels[screen] = new Panel(context, screen == 0);
    }

    private void stopTimer() {
        panels[0].removeCallbacks(play);
        automatic = false;
    }

    void pause() {
        if (automatic) {
            stopTimer();
            menu();
        }
    }

    void hide() {
        stopTimer();
        for (Panel p : panels) {
            p.setVisibility(View.GONE);
            p.frame = null;
        }
        phase = -1;
        finished = -1;
    }

    private void button(int bit, String caption) {
        buttons.add(bit);
        actions += (actions.isEmpty() ? "" : "\n") + caption;
    }

    private void reset() {
        actions = "";
        buttons.clear();
        accept = null;
    }

    private void show(String message) {
        panels[0].show("OKARINA   /   " + model + "\n\n" + message);
        panels[1].show(actions);
    }

    void storage(boolean dds, Runnable request) {
        model = dds ? "RG DDS" : "RG DS";
        reset();
        button(Input.A, "A  " + words("Allow access", "Zugriff erlauben", "Autoriser", "Permitir", "Consenti"));
        button(Input.B, "B  " + words("Back", "Zurueck", "Retour", "Volver", "Indietro"));
        accept = request;
        show("Okarina-RGDS/\n\n" + words(
                "Allow All files access for your game and saves, then return to Okarina.",
                "Erlaube den Zugriff auf alle Dateien fuer Spiel und Spielstaende. Kehre dann zu Okarina zurueck.",
                "Autorisez l'acces a tous les fichiers pour le jeu et les sauvegardes, puis revenez ici.",
                "Permite el acceso a todos los archivos para el juego y las partidas. Vuelve a Okarina.",
                "Consenti accesso a tutti i file per il gioco e i salvataggi, poi torna a Okarina."));
    }

    boolean visible() {
        return panels[0] != null && panels[0].getVisibility() == View.VISIBLE;
    }

    void open(File folder, boolean installed, boolean dds) {
        model = dds ? "RG DDS" : "RG DS";
        reset();
        show(words("Checking game files", "Pruefe Spieldateien", "Verification des jeux",
                   "Verificando archivos", "Verifica file"));
        new Thread(() -> {
            List<File> found = new ArrayList<>();
            List<String> ids = new ArrayList<>();
            String refusal = "", invalid = "";
            if (installed) {
                found.add(null); // The private import works after removing the original ROM.
                ids.add(prefs.getString("region", ""));
            }
            if (!folder.isDirectory()) folder.mkdirs();
            for (String name : GameImport.roms(folder.list())) {
                File file = new File(folder, name);
                if (!file.isFile()) continue;
                String id = identify(file.getPath());
                if ("USA".equals(id) || "EUR".equals(id) || "JPN".equals(id)) {
                    if (installed && name.equals(prefs.getString("name", ""))
                            && id.equals(ids.get(0))) continue;
                    found.add(file);
                    ids.add(id);
                } else {
                    refusal = id;
                    invalid = name;
                }
            }
            final String last = refusal, fileName = invalid;
            app.runOnUiThread(() -> {
                if (app.isDestroyed() || app.isFinishing()) return;
                files.clear();
                regions.clear();
                files.addAll(found);
                regions.addAll(ids);
                selected = 0;
                invalidName = fileName;
                error = last;
                automatic = installed && app.isResumedForLauncher();
                menu();
                if (automatic) panels[0].postDelayed(play, 2000);
            });
        }, "launcher-scan").start();
    }

    private void menu() {
        reset();
        String title;
        if (files.isEmpty()) {
            title = words("No compatible game found", "Kein passendes Spiel gefunden",
                    "Aucun jeu compatible", "No hay juego compatible", "Nessun gioco compatibile")
                    + "\n\nOkarina-RGDS/\n"
                    + words("Use a decrypted .cci or .3ds", "Entschluesselte .cci oder .3ds",
                            "Fichier .cci ou .3ds dechiffre", "Archivo .cci o .3ds descifrado",
                            "File .cci o .3ds decifrato") + "\nUSA Rev 1 / EUR / JPN\n\n"
                    + (error.isEmpty() ? "" : invalidName + "\n" + issue(error));
            search();
        } else {
            File rom = files.get(selected);
            String name = rom == null ? prefs.getString("name", "") : rom.getName();
            title = "Ocarina of Time 3D  /  " + regions.get(selected) + "\n\n" + name;
            if (rom != null) {
                title += "\n\n" + words("The first start can take several minutes.",
                        "Der erste Start kann mehrere Minuten dauern.",
                        "Le premier lancement peut prendre plusieurs minutes.",
                        "El primer inicio puede tardar varios minutos.",
                        "Il primo avvio puo durare alcuni minuti.");
            } else if (automatic) {
                title += "\n\n" + words("Starting automatically...", "Automatischer Start...",
                        "Demarrage automatique...", "Inicio automatico...", "Avvio automatico...");
            }
            button(Input.A, "A  " + (rom == null ? words("Play", "Spielen", "Jouer", "Jugar", "Gioca")
                    : words("Install & Play", "Installieren + Spielen", "Installer et jouer",
                            "Instalar y jugar", "Installa e gioca")));
            accept = () -> app.launchChoice(rom);
            if (files.size() > 1)
                button(Input.R, "L/R  " + words("Game", "Spiel", "Jeu", "Juego", "Gioco")
                        + "  " + (selected + 1) + "/" + files.size());
        }
        button(Input.X, "X  " + words("Language", "Sprache", "Langue", "Idioma", "Lingua"));
        button(Input.B, "B  " + words("Back", "Zurueck", "Retour", "Volver", "Indietro"));
        if (automatic) button(Input.SELECT, "SELECT  " + words("Pause", "Pause", "Pause", "Pausa", "Pausa"));
        show(title);
    }

    private void search() {
        button(Input.A, "A  " + words("Search again", "Erneut suchen", "Rechercher", "Buscar", "Cerca"));
        accept = app::scanAgain;
    }

    boolean key(KeyEvent event) {
        int bit = Input.bit(event.getKeyCode());
        if (bit == 0) return false;
        if (event.getAction() == KeyEvent.ACTION_DOWN) pause();
        if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled()) press(bit);
        return true;
    }

    private void press(int bit) {
        stopTimer();
        if (bit == Input.L && buttons.contains(Input.R)) {
            selected = (selected + files.size() - 1) % files.size();
        } else if (!buttons.contains(bit)) {
            return;
        } else if (bit == Input.A) {
            accept.run();
            return;
        } else if (bit == Input.B) {
            if (accept == null) app.cancelImport();
            else app.finish();
            return;
        } else if (bit == Input.R) {
            selected = (selected + 1) % files.size();
        } else if (bit == Input.X) {
            language = (language + 1) % 5;
            prefs.edit().putInt("language", language).apply();
        }
        menu();
    }

    void imported(File rom) {
        prefs.edit().putString("name", rom.getName()).putString("region", regions.get(selected)).apply();
    }

    private String issue(String kind) {
        switch (kind) {
            case "foreign": return words("Another game", "Anderes Spiel", "Autre jeu", "Otro juego", "Altro gioco");
            case "revision": return words("Unsupported revision", "Unbekannte Spielversion",
                    "Version incompatible", "Version incompatible", "Versione non supportata");
            case "encrypted": return words("Encrypted file", "Datei verschluesselt",
                    "Fichier chiffre", "Archivo cifrado", "File cifrato");
            case "stopped": return words("Cancelled", "Abgebrochen", "Annule", "Cancelado", "Annullato");
            case "write": return words("Cannot save the game. Check available storage.",
                    "Speichern fehlgeschlagen. Pruefe den freien Speicher.",
                    "Ecriture impossible. Verifiez l'espace libre.",
                    "No se puede guardar. Comprueba el espacio libre.",
                    "Scrittura non riuscita. Controlla lo spazio libero.");
            default: return words("Check the game file and copy it again.",
                    "Pruefe die Spieldatei und kopiere sie erneut.",
                    "Verifiez le fichier et recopiez-le.", "Revisa el archivo y vuelve a copiarlo.",
                    "Controlla il file e copialo di nuovo.");
        }
    }

    void refusal(String kind, long free) {
        reset();
        search();
        button(Input.B, "B  " + words("Back", "Zurueck", "Retour", "Volver", "Indietro"));
        String message = issue(kind);
        if (free < GameImport.NEED_BYTES && "write".equals(kind))
            message += "\n\n" + free / 1000000 + " MB / " + GameImport.NEED_BYTES / 1000000 + " MB";
        show(message);
    }

    void progress(int percent) {
        reset();
        button(Input.B, "B  " + words("Cancel", "Abbrechen", "Annuler", "Cancelar", "Annulla"));
        int n = Math.min(20, percent / 5);
        show(words("Checking game", "Pruefe Spiel", "Verification du jeu", "Verificando juego",
                "Verifica gioco") + "\n\n[" + "####################".substring(0, n)
                + "--------------------".substring(n) + "] " + percent + "%");
    }

    void graphics(boolean dds, int stage, int current, int count) {
        if (phase < 0) {
            opened = SystemClock.uptimeMillis();
            reset();
        }
        phase = stage;
        done = current;
        total = count;
        panels[0].show("");
        panels[1].show(dds ? "RG DDS" : "RG DS");
    }

    void finishGraphics(Runnable next) {
        if (phase < 0) { next.run(); return; }
        finished = SystemClock.uptimeMillis();
        done = total = Math.max(1, total);
        panels[0].invalidate();
        panels[0].postDelayed(() -> {
            if (app.isDestroyed() || app.isFinishing()) return;
            hide();
            next.run();
        }, flashDuration());
    }
}
