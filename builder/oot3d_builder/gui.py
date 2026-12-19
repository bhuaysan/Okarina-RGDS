"""The window (docs/builder.md, slice 3): pick the ROM, choose the settings, build, install.

One screen after the reviewed mockup (2026-12-05): the ROM, the settings and the output on the
left, the state and the build's console on the right, the actions in the footer. The work runs in
worker threads (the check on pick, the build, adb); they talk to the window only through Qt
signals, which Qt queues into the window's thread. Every result carries the id of the job that
made it, so a result that arrives after a new ROM was picked is dropped.

The build gets a frozen Settings taken when Build is pressed, and the inputs are locked until it
ends; the console prints that snapshot, never the widgets. The key note is shown while the key
in the config directory is not backed up (keys.backed_up), not from window state, so it comes
back until the player exports the key or says they backed it up. Since ROADMAP item 140 the saves
live in Okarina-RGDS/saves on the device, which an uninstall keeps, so the note is a calm one: a
lost key costs an uninstall before the next install, not the saves.
"""
from __future__ import annotations

import html
import os
import shutil
import subprocess
import sys
import threading
from pathlib import Path

from PySide6.QtCore import QLocale, QObject, QRectF, QSize, Qt, QUrl, Signal
from PySide6.QtGui import QColor, QDesktopServices, QGuiApplication, QImage, QPainter, QPixmap
from PySide6.QtWidgets import (QAbstractButton, QApplication, QButtonGroup, QComboBox,
                               QFileDialog, QFrame, QHBoxLayout, QLabel, QPlainTextEdit,
                               QProgressBar, QPushButton, QSlider, QVBoxLayout, QWidget)

from . import apk, build, icon, keys, rom, sign
from .settings import LANGUAGES, Settings, SettingsError

GOLD, GOLD_LIGHT, TEXT, DIM, RED = "#C6A15B", "#E9D3A1", "#E8E4DA", "#9A968C", "#EFA28C"
# The mockup's stone (generated for this project, owner 2026-12-05), at the 1024 px it showed it at.
STONE = Path(__file__).with_name("stone.jpg")
SENS_MIN, SENS_MAX, SENS_STEP = 10, 300, 5  # the window's slider (owner 2026-12-05); CLI 1-1000

T = {
    "en": {
        "app": "Okarina RGDS Builder",
        "rom": "ROM", "settings": "Settings", "save_to": "Save to",
        "choose_rom": "Choose ROM…", "or_drop": "or drop a .cci / .3ds file here",
        "change": "Change", "checking_rom": "Checking…",
        "rom_ok": "Rev 1 · decrypted", "rom_refused": "Refused",
        "resolution": "Resolution",
        "resolution_help": "RG DS 2x, RG DDS 3x. 3DS is the fastest.",
        "aspect": "4:3 aspect ratio", 
        "aspect_help": "RG DS only: fills the top screen. The RG DDS's is 5:3 and always full.",
        "gyro": "Aim by motion", "gyro_help": "Tilt the device to aim.",
        "sens": "Sensitivity", "invert": "Invert",
        "inv_none": "None", "inv_yaw": "Left / right", "inv_pitch": "Up / down", "inv_both": "Both",
        "counter": "Frame counter",
        "counter_help": "Show the frame counter from the start. R3 toggles it.",
        "language": "Game language",
        "language_help": "If your version has it, else English. The in-game menu can change it.",
        "lang_device": "Device", "lang_en": "English", "lang_fr": "French", "lang_de": "German",
        "lang_it": "Italian", "lang_es": "Spanish",
        "empty_title": "Choose your ROM",
        "empty_body": "A decrypted .cci or .3ds of Ocarina of Time 3D (US, Europe or Japan), dumped "
                      "from your own game card. A .cia or .cxi is not accepted.",
        "checking_title": "Checking your ROM",
        "checking_body": "This reads the whole file once and takes a few seconds.",
        "ready_title": "Ready", "ready_body": "Your ROM passed every check.",
        "ready_first_key": "This first build also makes your signing key.",
        "rejected_title": "This ROM can’t be used",
        "building_title": "Building",
        "cancelling": "Stopping after the current step…",
        "failed_title": "Build failed",
        "failed_nothing": "The APK was not written; an older file at that place is kept.",
        "failed_key": "Your new signing key was made and kept.",
        "failed_report": "If it happens again, copy the console into your report.",
        "done_title": "APK ready",
        "own_use": "This APK holds your game data: it is for your own use on your own device. "
                   "Do not share it.",
        "key_title": "Your signing key",
        "key_body": "A new build signed with this key installs as an update. Without it, uninstall "
                    "the old app first. Your saves are not lost either way: they stay in the "
                    "folder Okarina-RGDS/saves on the device.",
        "export_key": "Export key…", "backed_up": "I’ve backed it up",
        "key_saved": "Key saved to {path}.",
        "steps": ["Copy the APK to the device", "Open it in the file manager",
                  "If asked, allow installing from unknown sources", "Install and play"],
        "update_note": "A new build installs over the old one. On first start the game asks for "
                       "\u201cAll files access\u201d: your saves go to Okarina-RGDS/saves.",
        "console": "Console", "copy": "Copy", "waiting": "waiting for a ROM",
        "footer": "Uses your own ROM · the builder ships no game data",
        "build": "Build APK", "cancel": "Cancel", "try_again": "Try again",
        "build_again": "Build again", "show_folder": "Show in folder",
        "install_usb": "Install over USB",
        "usb_looking": "Looking for the device over USB…",
        "usb_none": "No RG DS or RG DDS found over USB. On it turn on USB debugging (Settings → "
                    "Developer options), connect it by cable, then press Install over USB again.",
        "usb_unauthorized": "The device did not allow this computer yet: unlock it, allow USB "
                            "debugging in the dialog, then press Install over USB again.",
        "usb_several": "More than one Android device is connected: leave only the handheld "
                       "connected, then press Install over USB again.",
        "usb_installing": "Installing on the device…",
        "usb_done": "Installed on the device. Start Okarina RGDS from its app list.",
        "usb_failed": "The install failed: see the console.",
        "pick_rom": "Choose your ROM", "pick_out": "Save the APK as",
        "pick_key": "Save a copy of your signing key",
        "roms": "3DS card images (*.cci *.3ds);;All files (*)", "apks": "APK (*.apk)",
        "pems": "Key file (*.pem)",
        "refuse": {
            "not_card": ("This is not a 3DS card image.",
                         "Choose a decrypted .cci or .3ds. A .cia or .cxi is not accepted."),
            "cut_short": ("The file is incomplete.",
                          "It ends too early. Copy it again, or dump your card again."),
            "no_game": ("The card image holds no game.", "Dump your card again."),
            "foreign": ("This is another game.",
                        "Only Ocarina of Time 3D from the US, Europe or Japan is supported."),
            "revision": ("This is another revision of the game.",
                         "Only Rev 1 is supported. Its card says Rev 1 or v1.1."),
            "encrypted": ("It is encrypted.",
                          "Dump your card again as a decrypted image, then choose the new file."),
            "verif": ("It is damaged or modified.",
                      "Its checksums do not match. Dump your card again."),
            "tool": ("The builder could not check it.",
                     "Its own tool failed: see the console."),
            "unreadable": ("The file cannot be read.", "See the console for why."),
        },
        "fail": {
            "template": "The builder's app template is missing or wrong.",
            "key": "Your signing key cannot be used.",
            "settings": "A setting is out of range.",
            "write": "The APK could not be written.",
            "tool": "The builder's own tool failed.",
            "other": "The build stopped with an error.",
        },
    },
    "de": {
        "app": "Okarina RGDS Builder",
        "rom": "ROM", "settings": "Einstellungen", "save_to": "Speichern unter",
        "choose_rom": "ROM wählen…", "or_drop": "oder eine .cci / .3ds hierher ziehen",
        "change": "Ändern", "checking_rom": "Wird geprüft…",
        "rom_ok": "Rev 1 · entschlüsselt", "rom_refused": "Abgelehnt",
        "resolution": "Auflösung",
        "resolution_help": "RG DS 2x, RG DDS 3x. 3DS am schnellsten.",
        "aspect": "Seitenverhältnis 4:3",
        "aspect_help": "Nur RG DS: füllt den oberen Bildschirm. Der des RG DDS ist 5:3 und immer voll.",
        "gyro": "Zielen per Bewegung", "gyro_help": "Zum Zielen das Gerät neigen.",
        "sens": "Empfindlichkeit", "invert": "Umkehren",
        "inv_none": "Nein", "inv_yaw": "Links / rechts", "inv_pitch": "Oben / unten",
        "inv_both": "Beides",
        "counter": "Bildzähler",
        "counter_help": "Den Bildzähler von Anfang an zeigen. R3 schaltet ihn um.",
        "language": "Sprache des Spiels",
        "language_help": "Wenn deine Version sie hat, sonst Englisch. Das Menü im Spiel kann sie ändern.",
        "lang_device": "Gerät", "lang_en": "Englisch", "lang_fr": "Französisch", "lang_de": "Deutsch",
        "lang_it": "Italienisch", "lang_es": "Spanisch",
        "empty_title": "Wähle dein ROM",
        "empty_body": "Eine entschlüsselte .cci oder .3ds von Ocarina of Time 3D (USA, Europa oder Japan), "
                      "von deiner eigenen Spielkarte. Eine .cia oder .cxi wird nicht genommen.",
        "checking_title": "Dein ROM wird geprüft",
        "checking_body": "Die Datei wird einmal ganz gelesen, das dauert ein paar Sekunden.",
        "ready_title": "Bereit", "ready_body": "Dein ROM hat jede Prüfung bestanden.",
        "ready_first_key": "Dieser erste Build erzeugt auch deinen Signaturschlüssel.",
        "rejected_title": "Dieses ROM ist nicht nutzbar",
        "building_title": "Wird gebaut",
        "cancelling": "Stoppt nach dem laufenden Schritt…",
        "failed_title": "Build fehlgeschlagen",
        "failed_nothing": "Die APK wurde nicht geschrieben; eine ältere Datei an der Stelle "
                          "bleibt erhalten.",
        "failed_key": "Dein neuer Signaturschlüssel wurde erzeugt und bleibt erhalten.",
        "failed_report": "Passiert es wieder, kopiere die Konsole in deine Meldung.",
        "done_title": "APK fertig",
        "own_use": "Diese APK enthält deine Spieldaten: Sie ist nur für dich auf deinem eigenen "
                   "Gerät. Gib sie nicht weiter.",
        "key_title": "Dein Signaturschlüssel",
        "key_body": "Ein neuer Build mit diesem Schlüssel installiert sich als Update. Ohne ihn "
                    "deinstalliere zuerst die alte App. Deine Spielstände gehen so oder so nicht "
                    "verloren: Sie bleiben im Ordner Okarina-RGDS/saves auf dem Gerät.",
        "export_key": "Schlüssel exportieren…", "backed_up": "Ich habe ihn gesichert",
        "key_saved": "Schlüssel gespeichert unter {path}.",
        "steps": ["Kopiere die APK auf das Gerät", "Öffne sie im Dateimanager",
                  "Erlaube, falls gefragt, Installationen aus unbekannten Quellen",
                  "Installieren und spielen"],
        "update_note": "Ein neuer Build installiert sich über den alten. Beim ersten Start fragt "
                       "das Spiel nach \u201eZugriff auf alle Dateien\u201c: Deine Spielstände "
                       "kommen nach Okarina-RGDS/saves.",
        "console": "Konsole", "copy": "Kopieren", "waiting": "warte auf ein ROM",
        "footer": "Nutzt dein eigenes ROM · der Builder enthält keine Spieldaten",
        "build": "APK bauen", "cancel": "Abbrechen", "try_again": "Nochmal versuchen",
        "build_again": "Neu bauen", "show_folder": "Im Ordner zeigen",
        "install_usb": "Über USB installieren",
        "usb_looking": "Suche das Gerät über USB…",
        "usb_none": "Kein RG DS oder RG DDS über USB gefunden. Schalte darauf USB-Debugging ein "
                    "(Einstellungen → Entwickleroptionen), verbinde es per Kabel und drücke "
                    "erneut „Über USB installieren“.",
        "usb_unauthorized": "Das Gerät hat diesen Computer noch nicht erlaubt: entsperre es, "
                            "erlaube USB-Debugging im Dialog und drücke erneut „Über USB "
                            "installieren“.",
        "usb_several": "Mehr als ein Android-Gerät ist verbunden: lass nur den Handheld verbunden "
                       "und drücke erneut „Über USB installieren“.",
        "usb_installing": "Wird auf dem Gerät installiert…",
        "usb_done": "Auf dem Gerät installiert. Starte Okarina RGDS aus der App-Liste.",
        "usb_failed": "Die Installation ist fehlgeschlagen: siehe Konsole.",
        "pick_rom": "Wähle dein ROM", "pick_out": "APK speichern als",
        "pick_key": "Kopie deines Signaturschlüssels speichern",
        "roms": "3DS-Kartenabbilder (*.cci *.3ds);;Alle Dateien (*)", "apks": "APK (*.apk)",
        "pems": "Schlüsseldatei (*.pem)",
        "refuse": {
            "not_card": ("Das ist kein 3DS-Kartenabbild.",
                         "Wähle eine entschlüsselte .cci oder .3ds. Eine .cia oder .cxi geht nicht."),
            "cut_short": ("Die Datei ist unvollständig.",
                          "Sie endet zu früh. Kopiere sie neu oder lies deine Karte neu aus."),
            "no_game": ("Das Kartenabbild enthält kein Spiel.", "Lies deine Karte neu aus."),
            "foreign": ("Das ist ein anderes Spiel.",
                        "Nur Ocarina of Time 3D aus den USA, Europa oder Japan wird unterstützt."),
            "revision": ("Das ist eine andere Revision des Spiels.",
                         "Nur Rev 1 wird unterstützt. Auf der Karte steht Rev 1 oder v1.1."),
            "encrypted": ("Es ist verschlüsselt.",
                          "Lies deine Karte entschlüsselt neu aus und wähle die neue Datei."),
            "verif": ("Es ist beschädigt oder verändert.",
                      "Die Prüfsummen stimmen nicht. Lies deine Karte neu aus."),
            "tool": ("Der Builder konnte es nicht prüfen.",
                     "Sein eigenes Werkzeug ist fehlgeschlagen: siehe Konsole."),
            "unreadable": ("Die Datei lässt sich nicht lesen.", "Den Grund zeigt die Konsole."),
        },
        "fail": {
            "template": "Die App-Vorlage des Builders fehlt oder ist falsch.",
            "key": "Dein Signaturschlüssel ist nicht nutzbar.",
            "settings": "Eine Einstellung liegt außerhalb des Bereichs.",
            "write": "Die APK konnte nicht geschrieben werden.",
            "tool": "Das eigene Werkzeug des Builders ist fehlgeschlagen.",
            "other": "Der Build ist mit einem Fehler stehen geblieben.",
        },
    },
}

STYLE = f"""
QWidget#root {{ color: {TEXT}; font-size: 14px; }}
QFrame#header, QFrame#footer {{ background: rgba(0,0,0,115); }}
QFrame#header {{ border-bottom: 1px solid rgba(198,161,91,56); }}
QFrame#footer {{ border-top: 1px solid rgba(198,161,91,56); }}
QFrame#inputs {{ background: rgba(0,0,0,97); border-right: 1px solid rgba(198,161,91,31); }}
QFrame#card {{ border: 1px solid rgba(198,161,91,82); }}
QFrame#row {{ border-bottom: 1px solid rgba(232,228,218,18); }}
QFrame#sub {{ border-left: 1px solid rgba(198,161,91,90); }}
QLabel {{ color: {TEXT}; background: transparent; }}
QLabel#appTitle {{ font-size: 13px; font-weight: 600; }}
QLabel#section {{ color: {GOLD}; font-size: 11px; font-weight: 600; letter-spacing: 2px; }}
QLabel#help, QLabel#dim, QLabel#footNote {{ color: {DIM}; font-size: 12px; }}
QLabel#mono {{ font-family: monospace; font-size: 12px; }}
QLabel#title {{ font-size: 26px; font-weight: 600; }}
QLabel#pct {{ font-family: monospace; font-size: 26px; color: #D4B677; }}
QLabel#body {{ color: {DIM}; }}
QLabel#ownUse {{ color: {GOLD_LIGHT}; }}
QLabel#romIcon {{ border: 1px dashed rgba(198,161,91,115); border-radius: 4px; color: {DIM};
                  font-size: 9px; }}
QFrame#alert {{ border: 1px solid rgba(229,134,107,115); background: rgba(229,134,107,18); }}
QLabel#alertTitle {{ color: {RED}; font-weight: 600; }}
QLabel#alertBody {{ color: #CFCAC0; }}
QFrame#keyBox {{ border: 1px solid rgba(207,202,192,60); background: rgba(207,202,192,10); }}
QLabel#keyTitle {{ color: {TEXT}; font-size: 15px; font-weight: 600; }}
QLabel#keyBody {{ color: #CFCAC0; font-size: 13px; }}
QFrame#console {{ background: rgba(0,0,0,140); border: 1px solid rgba(232,228,218,20); }}
QPlainTextEdit {{ background: transparent; border: 0; color: #B9B4A8; font-family: monospace;
                  font-size: 11px; }}
QPushButton {{ font-size: 14px; height: 38px; padding: 0 18px; border-radius: 4px;
               border: 1px solid rgba(232,228,218,64); background: transparent; color: {TEXT}; }}
QPushButton:hover {{ border-color: {GOLD}; }}
QPushButton#primary {{ border: 0; background: {GOLD}; color: #0C0C0E; font-weight: 600; }}
QPushButton#primary:disabled {{ background: rgba(198,161,91,56); color: #8A867D; }}
QPushButton:disabled {{ color: #6A675F; border-color: rgba(232,228,218,30); }}
QPushButton#link {{ border: 0; height: 28px; padding: 0 4px; color: #D4B677; font-weight: 500; }}
QPushButton#link:disabled {{ color: #6A675F; }}
QPushButton#drop {{ height: 64px; border: 1px dashed rgba(198,161,91,140);
                    background: rgba(198,161,91,15); }}
QPushButton#seg {{ font-family: monospace; font-size: 12px; height: 26px; padding: 0 8px;
                   border-radius: 3px; border: 1px solid transparent; color: {DIM}; }}
QPushButton#seg:checked {{ border-color: {GOLD}; color: {GOLD_LIGHT}; }}
QPushButton#lang {{ font-size: 12px; height: 24px; padding: 0 8px; color: {DIM}; }}
QProgressBar {{ height: 3px; border: 0; background: rgba(232,228,218,26); }}
QProgressBar::chunk {{ background: {GOLD}; }}
QComboBox {{ font-size: 12px; height: 26px; padding: 0 6px; background: #141416; color: {TEXT};
             border: 1px solid rgba(232,228,218,51); border-radius: 3px; }}
QComboBox QAbstractItemView {{ background: #141416; color: {TEXT}; }}
QSlider::groove:horizontal {{ height: 3px; background: rgba(232,228,218,40); }}
QSlider::sub-page:horizontal {{ background: {GOLD}; }}
QSlider::handle:horizontal {{ background: {GOLD_LIGHT}; width: 12px; margin: -5px 0;
                              border-radius: 6px; }}
"""


class Switch(QAbstractButton):
    """An on/off switch drawn like the mockup's (a track and a knob); checkable, keyboard too."""

    def __init__(self, parent: QWidget | None = None):
        super().__init__(parent)
        self.setCheckable(True)
        self.setCursor(Qt.PointingHandCursor)
        self.setFocusPolicy(Qt.StrongFocus)

    def sizeHint(self) -> QSize:
        return QSize(34, 18)

    def paintEvent(self, _event) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        on, enabled = self.isChecked(), self.isEnabled()
        r = QRectF(1, 1, 32, 16)
        p.setPen(QColor(GOLD if on else "#5A5750"))
        p.setBrush(QColor(198, 161, 91, 46) if on else Qt.transparent)
        p.drawRoundedRect(r, 8, 8)
        knob = QColor("#D4B677" if on else "#8A867D")
        if not enabled:
            knob.setAlpha(110)
        p.setPen(Qt.NoPen)
        p.setBrush(knob)
        p.drawEllipse(QRectF(19 if on else 4, 4, 10, 10))
        if self.hasFocus():
            p.setPen(QColor(GOLD_LIGHT))
            p.setBrush(Qt.NoBrush)
            p.drawRoundedRect(QRectF(0.5, 0.5, 33, 17), 9, 9)


class Bridge(QObject):
    """The workers' way back into the window's thread (queued signals). The int is the job id."""
    log = Signal(int, str)
    progress = Signal(int, float)
    checked = Signal(int, object)        # icon PNG bytes or None
    refused = Signal(int, str, str)      # kind, message
    built = Signal(int, object)          # build.Result
    failed = Signal(int, str, str, str, bool)  # rom kind or "", class, message, key made now
    cancelled = Signal(int)
    usb = Signal(int, str, str)          # outcome (none, unauthorized, several, done, failed), text


def find_adb(given: Path | None = None) -> Path | None:
    """adb if this machine has it: given, on PATH, or in the Android SDK's usual places."""
    if given:
        return given if given.is_file() else None
    found = shutil.which("adb")
    if found:
        return Path(found)
    for base in (os.environ.get("ANDROID_SDK"), os.environ.get("ANDROID_HOME"),
                 os.environ.get("ANDROID_SDK_ROOT"), Path.home() / "Android" / "Sdk"):
        if base and (Path(base) / "platform-tools" / "adb").is_file():
            return Path(base) / "platform-tools" / "adb"
    return None


def failure_class(e: BaseException) -> str:
    if isinstance(e, rom.RomError):
        return "tool"
    if isinstance(e, keys.KeyFileError):
        return "key"
    if isinstance(e, SettingsError):
        return "settings"
    if isinstance(e, apk.ApkError) and "template" in str(e):
        return "template"
    if isinstance(e, OSError):
        return "write"
    return "other"


class Window(QWidget):
    def __init__(self, template: Path, romtool: Path, key_dir: Path | None = None,
                 adb: Path | None = None, lang: str | None = None):
        super().__init__()
        self.template, self.romtool, self.key_dir, self.adb = template, romtool, key_dir, adb
        self.lang = lang or ("de" if QLocale.system().language() == QLocale.German else "en")
        self.state = "empty"
        self.rom_path: Path | None = None
        self.rom_icon: QPixmap | None = None
        self.refusal = ("", "")          # kind, message
        self.failure = ("", "", False)   # failure class, message, key made by this build
        self.out_path = Path.home() / "okarina-rgds.apk"
        self.result: build.Result | None = None
        self.pct = 0
        self.job = 0
        self.cancel = threading.Event()
        self.close_after = False
        self.usb_state = ("", "")        # outcome, text
        self.key_note = ""
        self.bridge = Bridge()
        self.bridge.log.connect(self._on_log)
        self.bridge.progress.connect(self._on_progress)
        self.bridge.checked.connect(self._on_checked)
        self.bridge.refused.connect(self._on_refused)
        self.bridge.built.connect(self._on_built)
        self.bridge.failed.connect(self._on_failed)
        self.bridge.cancelled.connect(self._on_cancelled)
        self.bridge.usb.connect(self._on_usb)
        self.setObjectName("root")
        self.stone = QPixmap(str(STONE))  # the background, painted under the panels
        self.setStyleSheet(STYLE)
        self.setAcceptDrops(True)
        self.setMinimumSize(1000, 680)
        self._build_ui()
        self.render()

    def paintEvent(self, _event) -> None:
        # The stone at 1:1, repeated past 1024 px as the mockup's CSS background did; a plain
        # dark fill if the picture is missing, so the window still opens.
        p = QPainter(self)
        if self.stone.isNull():
            p.fillRect(self.rect(), QColor("#0C0C0E"))
        else:
            p.drawTiledPixmap(self.rect(), self.stone)

    # --- texts -----------------------------------------------------------------------------
    def t(self, key: str):
        return T[self.lang][key]

    # --- layout ----------------------------------------------------------------------------
    def _label(self, name: str, wrap: bool = False) -> QLabel:
        lb = QLabel()
        lb.setObjectName(name)
        lb.setWordWrap(wrap)
        return lb

    def _button(self, name: str, slot) -> QPushButton:
        b = QPushButton()
        b.setObjectName(name)
        b.setCursor(Qt.PointingHandCursor)
        b.clicked.connect(slot)
        return b

    def _setting_row(self, control: QWidget) -> tuple[QFrame, QLabel, QLabel, QVBoxLayout]:
        row = QFrame()
        row.setObjectName("row")
        v = QVBoxLayout(row)
        v.setContentsMargins(0, 9, 0, 9)
        h = QHBoxLayout()
        text = QVBoxLayout()
        text.setSpacing(2)
        name, helpl = self._label(""), self._label("help", wrap=True)
        text.addWidget(name)
        text.addWidget(helpl)
        h.addLayout(text, 1)
        h.addWidget(control, 0, Qt.AlignVCenter)
        v.addLayout(h)
        return row, name, helpl, v

    def _build_ui(self) -> None:
        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(0)

        header = QFrame()
        header.setObjectName("header")
        header.setFixedHeight(40)
        hh = QHBoxLayout(header)
        hh.setContentsMargins(20, 0, 14, 0)
        self.app_title = self._label("appTitle")
        hh.addWidget(self.app_title)
        hh.addStretch(1)
        self.lang_btn = self._button("lang", self._toggle_lang)
        hh.addWidget(self.lang_btn)
        root.addWidget(header)

        body = QHBoxLayout()
        body.setSpacing(0)
        root.addLayout(body, 1)

        # Inputs: ROM, settings, output.
        self.inputs = QFrame()
        self.inputs.setObjectName("inputs")
        self.inputs.setFixedWidth(380)
        iv = QVBoxLayout(self.inputs)
        iv.setContentsMargins(22, 20, 22, 20)
        iv.setSpacing(18)

        rom_box = QVBoxLayout()
        rom_box.setSpacing(10)
        self.rom_head = self._label("section")
        rom_box.addWidget(self.rom_head)
        self.drop_btn = self._button("drop", self._pick_rom)
        rom_box.addWidget(self.drop_btn)
        self.rom_row = QWidget()
        rr = QHBoxLayout(self.rom_row)
        rr.setContentsMargins(0, 0, 0, 0)
        rr.setSpacing(12)
        self.rom_icon_label = self._label("romIcon")
        self.rom_icon_label.setFixedSize(40, 40)
        self.rom_icon_label.setAlignment(Qt.AlignCenter)
        rr.addWidget(self.rom_icon_label)
        rtext = QVBoxLayout()
        rtext.setSpacing(3)
        self.rom_name = self._label("mono")
        self.rom_status = self._label("help")
        rtext.addWidget(self.rom_name)
        rtext.addWidget(self.rom_status)
        rr.addLayout(rtext, 1)
        self.rom_change = self._button("link", self._pick_rom)
        rr.addWidget(self.rom_change)
        rom_box.addWidget(self.rom_row)
        iv.addLayout(rom_box)

        set_box = QVBoxLayout()
        set_box.setSpacing(0)
        self.set_head = self._label("section")
        set_box.addWidget(self.set_head)
        seg = QWidget()
        sh = QHBoxLayout(seg)
        sh.setContentsMargins(0, 0, 0, 0)
        sh.setSpacing(2)
        self.res_group = QButtonGroup(self)
        self.res_buttons: dict[str, QPushButton] = {}
        for key, label in (("2x", "2x/3x"), ("native", "Panel"), ("1x", "3DS")):
            b = QPushButton(label)
            b.setObjectName("seg")
            b.setCheckable(True)
            b.setCursor(Qt.PointingHandCursor)
            self.res_group.addButton(b)
            self.res_buttons[key] = b
            sh.addWidget(b)
        self.res_buttons["2x"].setChecked(True)
        row, self.res_name, self.res_help, _ = self._setting_row(seg)
        set_box.addWidget(row)

        self.aspect = Switch()
        self.aspect.setChecked(True)
        row, self.aspect_name, self.aspect_help, _ = self._setting_row(self.aspect)
        set_box.addWidget(row)

        self.gyro = Switch()
        self.gyro.setChecked(True)
        row, self.gyro_name, self.gyro_help, gv = self._setting_row(self.gyro)
        self.gyro_sub = QFrame()
        self.gyro_sub.setObjectName("sub")
        sv = QVBoxLayout(self.gyro_sub)
        sv.setContentsMargins(12, 4, 0, 2)
        sv.setSpacing(8)
        s1 = QHBoxLayout()
        self.sens_name = self._label("help")
        self.sens_name.setFixedWidth(96)
        self.sens = QSlider(Qt.Horizontal)
        self.sens.setRange(SENS_MIN, SENS_MAX)
        self.sens.setSingleStep(SENS_STEP)
        self.sens.setPageStep(25)
        self.sens.setValue(100)
        self.sens_value = self._label("mono")
        self.sens_value.setFixedWidth(44)
        self.sens_value.setAlignment(Qt.AlignRight | Qt.AlignVCenter)
        self.sens.valueChanged.connect(self._on_sens)
        s1.addWidget(self.sens_name)
        s1.addWidget(self.sens, 1)
        s1.addWidget(self.sens_value)
        s2 = QHBoxLayout()
        self.inv_name = self._label("help")
        self.inv_name.setFixedWidth(96)
        self.invert = QComboBox()
        for key in ("none", "yaw", "pitch", "both"):
            self.invert.addItem("", key)
        s2.addWidget(self.inv_name)
        s2.addWidget(self.invert, 1)
        sv.addLayout(s1)
        sv.addLayout(s2)
        gv.addWidget(self.gyro_sub)
        self.gyro.toggled.connect(self.gyro_sub.setVisible)
        set_box.addWidget(row)

        self.counter = Switch()
        row, self.counter_name, self.counter_help, _ = self._setting_row(self.counter)
        set_box.addWidget(row)

        self.language = QComboBox()
        for key in LANGUAGES:
            self.language.addItem("", key)
        row, self.lang_name, self.lang_help, _ = self._setting_row(self.language)
        set_box.addWidget(row)
        iv.addLayout(set_box)

        out_box = QVBoxLayout()
        out_box.setSpacing(8)
        self.out_head = self._label("section")
        out_box.addWidget(self.out_head)
        oh = QHBoxLayout()
        self.out_label = self._label("mono")
        self.out_change = self._button("link", self._pick_out)
        oh.addWidget(self.out_label, 1)
        oh.addWidget(self.out_change)
        out_box.addLayout(oh)
        iv.addLayout(out_box)
        iv.addStretch(1)
        body.addWidget(self.inputs)

        # Status: the card with the state, the key panel, the steps and the console.
        status = QWidget()
        sl = QVBoxLayout(status)
        sl.setContentsMargins(18, 18, 18, 18)
        card = QFrame()
        card.setObjectName("card")
        cv = QVBoxLayout(card)
        cv.setContentsMargins(28, 24, 28, 24)
        cv.setSpacing(8)
        th = QHBoxLayout()
        self.title = self._label("title")
        self.pct_label = self._label("pct")
        th.addWidget(self.title, 1)
        th.addWidget(self.pct_label)
        cv.addLayout(th)
        self.body_label = self._label("body", wrap=True)
        cv.addWidget(self.body_label)
        self.progress = QProgressBar()
        self.progress.setRange(0, 100)
        self.progress.setTextVisible(False)
        self.progress.setFixedHeight(3)
        cv.addWidget(self.progress)

        self.alert = QFrame()
        self.alert.setObjectName("alert")
        av = QVBoxLayout(self.alert)
        av.setContentsMargins(16, 12, 16, 12)
        self.alert_title = self._label("alertTitle", wrap=True)
        self.alert_body = self._label("alertBody", wrap=True)
        av.addWidget(self.alert_title)
        av.addWidget(self.alert_body)
        cv.addWidget(self.alert)

        self.key_box = QFrame()
        self.key_box.setObjectName("keyBox")
        kv = QVBoxLayout(self.key_box)
        kv.setContentsMargins(18, 14, 18, 14)
        self.key_title = self._label("keyTitle")
        self.key_body = self._label("keyBody", wrap=True)
        kh = QHBoxLayout()
        self.export_btn = self._button("primary", self._export_key)
        self.backed_btn = self._button("", self._mark_backed_up)
        kh.addWidget(self.export_btn)
        kh.addWidget(self.backed_btn)
        kh.addStretch(1)
        kv.addWidget(self.key_title)
        kv.addWidget(self.key_body)
        kv.addLayout(kh)
        cv.addWidget(self.key_box)

        self.done_info = self._label("body", wrap=True)
        self.done_info.setTextFormat(Qt.RichText)
        cv.addWidget(self.done_info)
        self.own_use = self._label("ownUse", wrap=True)
        cv.addWidget(self.own_use)
        self.usb_label = self._label("body", wrap=True)
        cv.addWidget(self.usb_label)

        console = QFrame()
        console.setObjectName("console")
        console.setMinimumHeight(110)
        cl = QVBoxLayout(console)
        cl.setContentsMargins(0, 0, 0, 0)
        cl.setSpacing(0)
        ch = QHBoxLayout()
        ch.setContentsMargins(12, 4, 8, 4)
        self.console_head = self._label("section")
        self.copy_btn = self._button("link", self._copy_console)
        ch.addWidget(self.console_head, 1)
        ch.addWidget(self.copy_btn)
        cl.addLayout(ch)
        self.console = QPlainTextEdit()
        self.console.setReadOnly(True)
        self.console.setAccessibleName("Console output")
        cl.addWidget(self.console, 1)
        cv.addWidget(console, 1)
        sl.addWidget(card)
        body.addWidget(status, 1)

        footer = QFrame()
        footer.setObjectName("footer")
        footer.setFixedHeight(64)
        fh = QHBoxLayout(footer)
        fh.setContentsMargins(20, 0, 20, 0)
        fh.setSpacing(12)
        self.foot_note = self._label("footNote", wrap=True)
        fh.addWidget(self.foot_note, 1)
        self.build_btn = self._button("primary", self._start_build)
        self.cancel_btn = self._button("", self._cancel)
        self.retry_btn = self._button("primary", self._start_build)
        self.again_btn = self._button("", self._again)
        self.folder_btn = self._button("", self._show_folder)
        self.usb_btn = self._button("primary", self._install_usb)
        for b in (self.build_btn, self.cancel_btn, self.retry_btn, self.again_btn,
                  self.folder_btn, self.usb_btn):
            fh.addWidget(b)
        root.addWidget(footer)
        self._console_line(self.t("waiting"), DIM)

    # --- rendering -------------------------------------------------------------------------
    def key_path(self) -> Path:
        return (self.key_dir or keys.config_dir()) / keys.KEY_FILE

    def show_key_box(self) -> bool:
        """While the key there now is not backed up; not before a build has made one, so the
        ready state after a cancelled first build shows it too."""
        return (self.state in ("ready", "done", "failed") and self.key_path().exists()
                and not keys.backed_up(self.key_dir))

    def render(self) -> None:
        t, st = self.t, self.state
        locked = st in ("checking", "building") or self.usb_state[0] == "busy"
        self.setWindowTitle(t("app"))
        self.app_title.setText(t("app"))
        self.lang_btn.setText("EN · DE")
        self.lang_btn.setAccessibleName("Language: English or German")
        self.rom_head.setText(t("rom").upper())
        self.set_head.setText(t("settings").upper())
        self.out_head.setText(t("save_to").upper())
        self.console_head.setText(t("console").upper())
        self.drop_btn.setText(f"{t('choose_rom')}\n{t('or_drop')}")
        self.rom_change.setText(t("change"))
        self.rom_change.setAccessibleName(t("pick_rom"))
        self.out_change.setText(t("change"))
        self.out_change.setAccessibleName(t("pick_out"))
        self.copy_btn.setText(t("copy"))
        for name, helpl, key in ((self.res_name, self.res_help, "resolution"),
                                 (self.aspect_name, self.aspect_help, "aspect"),
                                 (self.gyro_name, self.gyro_help, "gyro"),
                                 (self.counter_name, self.counter_help, "counter"),
                                 (self.lang_name, self.lang_help, "language")):
            name.setText(t(key))
            helpl.setText(t(key + "_help"))
        self.aspect.setAccessibleName(t("aspect"))
        self.gyro.setAccessibleName(t("gyro"))
        self.counter.setAccessibleName(t("counter"))
        self.language.setAccessibleName(t("language"))
        for i, key in enumerate(LANGUAGES):
            self.language.setItemText(i, t("lang_" + key))
        self.sens_name.setText(t("sens"))
        self.sens_value.setText(f"{self.sens.value()}%")
        self.inv_name.setText(t("invert"))
        for i, key in enumerate(("none", "yaw", "pitch", "both")):
            self.invert.setItemText(i, t("inv_" + key))
        self.gyro_sub.setVisible(self.gyro.isChecked())

        # ROM block.
        has_rom = self.rom_path is not None
        self.drop_btn.setVisible(not has_rom)
        self.rom_row.setVisible(has_rom)
        if has_rom:
            fm = self.rom_name.fontMetrics()
            self.rom_name.setText(fm.elidedText(self.rom_path.name, Qt.ElideMiddle, 210))
            self.rom_name.setToolTip(str(self.rom_path))
            if st == "checking":
                self.rom_status.setText(t("checking_rom"))
            elif st == "rejected":
                self.rom_status.setText(f"{t('rom_refused')}: {self._refusal_words()[0]}")
            else:
                self.rom_status.setText(t("rom_ok"))
            self.rom_status.setStyleSheet(f"color: {RED};" if st == "rejected" else "")
            if self.rom_icon is not None and st != "rejected":
                self.rom_icon_label.setPixmap(self.rom_icon)
            else:
                self.rom_icon_label.setPixmap(QPixmap())
                self.rom_icon_label.setText("✕" if st == "rejected" else "…" if st == "checking"
                                            else "")
        fm = self.out_label.fontMetrics()
        self.out_label.setText(fm.elidedText(self._display_path(self.out_path), Qt.ElideMiddle, 250))
        self.out_label.setToolTip(str(self.out_path))
        for w in (self.drop_btn, self.rom_change, self.out_change, self.aspect, self.gyro,
                  self.counter, self.sens, self.invert, self.language, *self.res_buttons.values()):
            w.setEnabled(not locked)

        # Status card.
        titles = {"empty": "empty_title", "checking": "checking_title", "ready": "ready_title",
                  "rejected": "rejected_title", "building": "building_title",
                  "failed": "failed_title", "done": "done_title"}
        self.title.setText(t(titles[st]))
        self.pct_label.setVisible(st == "building")
        self.pct_label.setText(f"{self.pct}%")
        self.progress.setVisible(st == "building")
        self.progress.setValue(self.pct)
        body = ""
        if st == "empty":
            body = t("empty_body")
        elif st == "checking":
            body = t("checking_body")
        elif st == "ready":
            body = t("ready_body")
            if not self.key_path().exists():
                body += " " + t("ready_first_key")
        elif st == "building" and self.cancel.is_set():
            body = t("cancelling")
        elif st == "done" and self.result is not None:
            body = self._display_path(self.result.out)
        self.body_label.setText(body)
        self.body_label.setVisible(bool(body))
        self.alert.setVisible(st in ("rejected", "failed"))
        if st == "rejected":
            head, text = self._refusal_words()
            self.alert_title.setText(head)
            self.alert_body.setText(text)
        elif st == "failed":
            cls, _msg, key_made = self.failure
            self.alert_title.setText(T[self.lang]["fail"].get(cls, t("fail")["other"]))
            parts = [t("failed_nothing")]
            if key_made:
                parts.append(t("failed_key"))
            parts.append(t("failed_report"))
            self.alert_body.setText(" ".join(parts))
        self.key_box.setVisible(self.show_key_box())
        self.key_title.setText(t("key_title"))
        self.key_body.setText(t("key_body") + (f"\n{self.key_note}" if self.key_note else ""))
        self.export_btn.setText(t("export_key"))
        self.backed_btn.setText(t("backed_up"))
        done = st == "done"
        self.done_info.setVisible(done)
        steps = "".join(f"<tr><td style='color:{GOLD}; font-family:monospace; padding-right:12px'>"
                        f"{i:02d}</td><td style='color:{TEXT}'>{html.escape(s)}</td></tr>"
                        for i, s in enumerate(t("steps"), 1))
        self.done_info.setText(f"<table cellspacing='0' cellpadding='3'>{steps}</table>"
                               f"<div style='color:{DIM}'>{html.escape(t('update_note'))}</div>")
        self.own_use.setVisible(done)
        self.own_use.setText(t("own_use"))
        self.usb_label.setVisible(done and bool(self.usb_state[1]))
        self.usb_label.setText(self.usb_state[1])

        # Footer.
        self.foot_note.setText(t("footer"))
        self.build_btn.setText(t("build"))
        self.cancel_btn.setText(t("cancel"))
        self.retry_btn.setText(t("try_again"))
        self.again_btn.setText(t("build_again"))
        self.folder_btn.setText(t("show_folder"))
        self.usb_btn.setText(t("install_usb"))
        self.build_btn.setVisible(st in ("empty", "checking", "ready", "rejected"))
        self.build_btn.setEnabled(st == "ready")
        self.cancel_btn.setVisible(st == "building")
        self.cancel_btn.setEnabled(not self.cancel.is_set())
        self.retry_btn.setVisible(st == "failed")
        for b in (self.again_btn, self.folder_btn):
            b.setVisible(done)
            b.setEnabled(not locked)
        self.usb_btn.setVisible(done and self.adb is not None)
        self.usb_btn.setEnabled(not locked)

    def _refusal_words(self) -> tuple[str, str]:
        kind = self.refusal[0]
        return T[self.lang]["refuse"].get(kind, T[self.lang]["refuse"]["tool"])

    @staticmethod
    def _display_path(p: Path) -> str:
        home = str(Path.home())
        s = str(p)
        return "~" + s[len(home):] if s == home or s.startswith(home + os.sep) else s

    def _console_line(self, text: str, color: str | None = None) -> None:
        esc = html.escape(text).replace("\n", "<br>")
        self.console.appendHtml(f"<span style='color:{color}'>{esc}</span>" if color else esc)

    # --- settings --------------------------------------------------------------------------
    def settings(self) -> Settings:
        res = next(k for k, b in self.res_buttons.items() if b.isChecked())
        return Settings(resolution=res, aspect_4_3=self.aspect.isChecked(),
                        gyro=self.gyro.isChecked(), gyro_sens=self.sens.value(),
                        gyro_invert=self.invert.currentData(), counter=self.counter.isChecked(),
                        language=self.language.currentData())

    def _on_sens(self, v: int) -> None:
        snapped = round(v / SENS_STEP) * SENS_STEP
        if snapped != v:
            self.sens.setValue(snapped)
            return
        self.sens_value.setText(f"{v}%")

    def _toggle_lang(self) -> None:
        self.lang = "de" if self.lang == "en" else "en"
        self.render()

    # --- the ROM ---------------------------------------------------------------------------
    def _pick_rom(self) -> None:
        start = str(self.rom_path.parent) if self.rom_path else str(Path.home())
        name, _ = QFileDialog.getOpenFileName(self, self.t("pick_rom"), start, self.t("roms"))
        if name:
            self.set_rom(Path(name))

    def dragEnterEvent(self, e) -> None:
        if (self.state not in ("checking", "building") and self.usb_state[0] != "busy"
                and e.mimeData().hasUrls()
                and any(u.isLocalFile() for u in e.mimeData().urls())):
            e.acceptProposedAction()

    def dropEvent(self, e) -> None:
        for u in e.mimeData().urls():
            if u.isLocalFile():
                self.set_rom(Path(u.toLocalFile()))
                return

    def set_rom(self, path: Path) -> None:
        """A new ROM: checked in a worker (romtool verif reads the whole file). Not while a job
        runs: a running install's outcome would be dropped with its job id."""
        if self.state in ("checking", "building") or self.usb_state[0] == "busy":
            return
        self.job += 1
        job = self.job
        self.rom_path, self.rom_icon, self.result = path, None, None
        self.refusal, self.usb_state, self.key_note = ("", ""), ("", ""), ""
        self.state = "checking"
        self.console.clear()
        self._console_line(f"checking {path.name}")
        self.render()

        def work() -> None:
            try:
                rom.verify(path, self.romtool)
                png = None
                try:
                    smdh = rom.read_exefs_file(path, "icon")
                    if smdh is not None:
                        png = icon.png(icon.decode_large(smdh))
                except (icon.IconError, rom.RomError):
                    pass  # no icon is no refusal: the build keeps the template's placeholder
                self.bridge.checked.emit(job, png)
            except rom.RomError as e:
                self.bridge.refused.emit(job, e.kind, str(e))
            except OSError as e:
                self.bridge.refused.emit(job, "unreadable", f"{path}: {e.strerror or e}")
        threading.Thread(target=work, daemon=True, name="check").start()

    def _on_checked(self, job: int, png) -> None:
        if job != self.job:
            return
        self.state = "ready"
        if png:
            img = QImage.fromData(png)
            self.rom_icon = QPixmap.fromImage(img.scaled(40, 40, Qt.KeepAspectRatio,
                                                         Qt.SmoothTransformation))
        self._console_line("Rev 1, decrypted, romtool verif: ok")
        self.render()

    def _on_refused(self, job: int, kind: str, message: str) -> None:
        if job != self.job:
            return
        self.state, self.refusal = "rejected", (kind, message)
        self._console_line(f"oot3d-builder: {message}", RED)
        self.render()

    # --- the output ------------------------------------------------------------------------
    def _pick_out(self) -> None:
        name, _ = QFileDialog.getSaveFileName(self, self.t("pick_out"), str(self.out_path),
                                              self.t("apks"))
        if name:
            p = Path(name)
            self.out_path = p if p.suffix.lower() == ".apk" else p.with_name(p.name + ".apk")
            self.render()

    # --- the build -------------------------------------------------------------------------
    def _start_build(self) -> None:
        if self.state not in ("ready", "failed") or self.rom_path is None:
            return
        try:
            snap = self.settings()
            snap.validate()
        except SettingsError as e:
            self._fail_now("settings", str(e))
            return
        self.job += 1
        job = self.job
        rom_path, out, key_dir = self.rom_path, self.out_path, self.key_dir
        key_existed = self.key_path().exists()
        self.cancel.clear()
        self.state, self.pct, self.result, self.usb_state = "building", 0, None, ("", "")
        self.key_note = ""
        self.console.clear()
        self.render()

        def step(x: float) -> None:
            if self.cancel.is_set():
                raise build.Cancelled()
            self.bridge.progress.emit(job, x)

        def work() -> None:
            log = lambda m: self.bridge.log.emit(job, m)  # noqa: E731
            try:
                log(f"settings: {' '.join(f'{k}={v}' for k, v in snap.values().items())}")
                if not Path(self.template).is_file():
                    raise apk.ApkError(f"no app template at {self.template}")
                r = build.build(rom_path, out, self.template, self.romtool, snap, key_dir,
                                log=log, progress=step)
                log(f"signing key: {r.key_file}")
                log(f"BUILD: PASS {r.out} ({r.size} bytes)")
                self.bridge.built.emit(job, r)
            except build.Cancelled:
                key_file = (key_dir or keys.config_dir()) / keys.KEY_FILE
                if not key_existed and key_file.exists():
                    log(f"signing key (new, kept): {key_file}")
                log("cancelled: no APK was written")
                self.bridge.cancelled.emit(job)
            except (rom.RomError, apk.ApkError, sign.SignError, keys.KeyFileError,
                    SettingsError, OSError) as e:
                made = not key_existed and ((key_dir or keys.config_dir()) / keys.KEY_FILE).exists()
                if made:
                    log(f"signing key (new, kept): {(key_dir or keys.config_dir()) / keys.KEY_FILE}")
                log(f"oot3d-builder: {e}")
                log("BUILD: FAIL")
                kind = e.kind if isinstance(e, rom.RomError) and e.kind != "tool" else ""
                self.bridge.failed.emit(job, kind, failure_class(e), str(e), made)
            except Exception as e:  # noqa: BLE001 - a bug must end the build, not hang the window
                log(f"oot3d-builder: internal error: {e!r}")
                log("BUILD: FAIL")
                self.bridge.failed.emit(job, "", "other", repr(e), False)
        threading.Thread(target=work, daemon=True, name="build").start()

    def _fail_now(self, cls: str, message: str) -> None:
        self.state, self.failure = "failed", (cls, message, False)
        self._console_line(f"oot3d-builder: {message}", RED)
        self._console_line("BUILD: FAIL", RED)
        self.render()

    def _on_log(self, job: int, line: str) -> None:
        if job != self.job:
            return
        red = line.startswith("oot3d-builder:") or line == "BUILD: FAIL"
        gold = line.startswith("made a new signing key") or line.startswith("BUILD: PASS")
        self._console_line(line, RED if red else "#D4B677" if gold else None)

    def _on_progress(self, job: int, x: float) -> None:
        if job != self.job:
            return
        pct = max(0, min(100, int(x * 100)))
        if pct != self.pct:
            self.pct = pct
            self.pct_label.setText(f"{pct}%")
            self.progress.setValue(pct)

    def _end_job(self) -> None:
        if self.close_after:
            self.close()

    def _on_built(self, job: int, r) -> None:
        if job != self.job:
            return
        self.state, self.result, self.pct = "done", r, 100
        self.render()
        self._end_job()

    def _on_failed(self, job: int, kind: str, cls: str, message: str, made: bool) -> None:
        if job != self.job:
            return
        if kind:
            # The ROM was refused at the build (it changed since the pick): that is a refusal.
            self.state, self.refusal = "rejected", (kind, message)
        else:
            self.state, self.failure = "failed", (cls, message, made)
        self.render()
        self._end_job()

    def _on_cancelled(self, job: int) -> None:
        if job != self.job:
            return
        self.state, self.pct = "ready", 0
        self.render()
        self._end_job()

    def _cancel(self) -> None:
        if self.state == "building":
            self.cancel.set()
            self.render()

    def closeEvent(self, e) -> None:
        # A running build is stopped first (its temporary file removed), then the window closes.
        if self.state == "building":
            self.close_after = True
            self.cancel.set()
            self.render()
            e.ignore()
            return
        e.accept()

    def _again(self) -> None:
        self.state, self.result, self.usb_state, self.key_note = "ready", None, ("", ""), ""
        self.render()

    def _show_folder(self) -> None:
        if self.result:
            QDesktopServices.openUrl(QUrl.fromLocalFile(str(self.result.out.parent)))

    def _copy_console(self) -> None:
        QGuiApplication.clipboard().setText(self.console.toPlainText())

    # --- the key ---------------------------------------------------------------------------
    def _export_key(self) -> None:
        start = str(Path.home() / "oot3d-signing-key.pem")
        name, _ = QFileDialog.getSaveFileName(self, self.t("pick_key"), start, self.t("pems"),
                                              options=QFileDialog.DontConfirmOverwrite)
        if name:
            self.export_key_to(Path(name))

    def export_key_to(self, dest: Path) -> bool:
        try:
            keys.export(dest, self.key_dir)
        except (OSError, keys.KeyFileError) as e:
            self.key_note = str(e.strerror if isinstance(e, OSError) and e.strerror else e)
            if isinstance(e, FileExistsError):
                self.key_note = f"{dest}: a file is already there; choose another name."
            self._console_line(f"key export: {self.key_note}", RED)
            self.render()
            return False
        self._console_line(f"key exported to {dest}")
        self.key_note = ""
        self.render()
        return True

    def _mark_backed_up(self) -> None:
        try:
            keys.mark_backed_up(self.key_dir)
        except OSError as e:
            self._console_line(f"key: {e}", RED)
        self.render()

    # --- adb ---------------------------------------------------------------------------------
    def _install_usb(self) -> None:
        if self.adb is None or self.result is None or self.usb_state[0] == "busy":
            return
        adb, apk_path, job = self.adb, self.result.out, self.job
        self.usb_state = ("busy", self.t("usb_looking"))
        self.render()

        def run(*args: str, timeout: int) -> subprocess.CompletedProcess:
            return subprocess.run([str(adb), *args], capture_output=True, text=True,
                                  timeout=timeout)

        def work() -> None:
            try:
                out = run("devices", timeout=30).stdout.splitlines()
                rows = [ln.split() for ln in out[1:] if ln.strip() and "\t" in ln]
                ready = [r[0] for r in rows if len(r) > 1 and r[1] == "device"]
                if not ready:
                    self.bridge.usb.emit(job, "unauthorized" if rows else "none", "")
                    return
                if len(ready) > 1:
                    self.bridge.usb.emit(job, "several", " ".join(ready))
                    return
                self.bridge.usb.emit(job, "installing", ready[0])
                r = run("-s", ready[0], "install", "-r", str(apk_path), timeout=900)
                text = (r.stdout + r.stderr).strip()
                good = r.returncode == 0 and "Success" in r.stdout
                self.bridge.usb.emit(job, "done" if good else "failed", text)
            except (OSError, subprocess.TimeoutExpired) as e:
                self.bridge.usb.emit(job, "failed", str(e))
        threading.Thread(target=work, daemon=True, name="adb").start()

    def _on_usb(self, job: int, outcome: str, text: str) -> None:
        if job != self.job:
            return
        t = self.t
        if outcome == "installing":
            self._console_line(f"adb install -r on {text}")
            self.usb_state = ("busy", t("usb_installing"))
        else:
            if text:
                self._console_line(f"adb: {text}", RED if outcome == "failed" else None)
            words = {"none": "usb_none", "unauthorized": "usb_unauthorized",
                     "several": "usb_several", "done": "usb_done", "failed": "usb_failed"}
            self.usb_state = (outcome, t(words[outcome]))
        self.render()


def main(template: Path, romtool: Path, key_dir: Path | None = None, adb: Path | None = None,
         lang: str | None = None, rom_path: Path | None = None) -> int:
    app = QApplication.instance() or QApplication(sys.argv[:1])
    app.setApplicationName("Okarina RGDS Builder")
    w = Window(template, romtool, key_dir, find_adb(adb), lang)
    w.resize(1000, 680)
    w.show()
    if rom_path:
        w.set_rom(rom_path)
    return app.exec()
