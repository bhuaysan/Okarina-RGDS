"""The player's settings: one schema for the CLI, the window (slice 3) and settings.properties.

The keys and ranges are the app's (app/src/dev/okarina/app/Settings.java, which refuses a file
with any other key or a value out of range); the defaults are ROADMAP D46/D47's: 2x, 4:3 (lever 24), aim by motion on, counter hidden,
the device's language.
Debug and pacing values (interval, skip, place, profile, ...) are not offered (docs/builder.md).

Two of the app's values are no setting (owner 2026-12-05, docs/builder.md): the 1:1 HUD comes with
4:3 and cannot be had without it, so one switch writes lever 24 (8 + 16) or 0; sound is always on.
"""
from __future__ import annotations

from dataclasses import dataclass

# Resolution choice -> the app's `native` value (Main.java: 2 twice the 3DS size, 1 the panels' own
# size, 0 the 3DS size).
RESOLUTIONS = {"2x": 2, "native": 1, "1x": 0}
# The lever bits the builder writes (Main.java, runtime/hle/ipc.h kLever*): 8 the top on the whole
# panel (the RG DS's 4:3), 16 the top's 2D draws at 1:1 (only meaningful with 8). Always both or none.
LEVER_PANEL = 8
LEVER_HUD = 16
LEVER_4_3 = LEVER_PANEL | LEVER_HUD
GYRO_INVERT = {"none": 0, "yaw": 1, "pitch": 2, "both": 3}
GYROSENS_MIN, GYROSENS_MAX = 1, 1000
# The game's language -> the app's `lang` value (Settings.java): 0 the device's, 1-5 cfg:u's byte
# (runtime/guest/title.cpp). A language the player's version does not have gives English; the
# in-game menu can change it (app/jni/menu.h).
LANGUAGES = {"device": 0, "en": 1, "fr": 2, "de": 3, "it": 4, "es": 5}

# The order the file is written in; the same keys Settings.java knows, no other.
KEYS = ("native", "lever", "audio", "gyro", "gyrosens", "gyroinvert", "counter", "lang")


class SettingsError(ValueError):
    """A combination or value the app would refuse or that makes no sense."""


@dataclass(frozen=True)
class Settings:
    resolution: str = "2x"
    aspect_4_3: bool = True
    gyro: bool = True
    gyro_sens: int = 100
    gyro_invert: str = "none"
    counter: bool = False
    language: str = "device"

    def validate(self) -> None:
        if self.resolution not in RESOLUTIONS:
            raise SettingsError(f"resolution must be one of {', '.join(RESOLUTIONS)}, not {self.resolution!r}")
        if not (GYROSENS_MIN <= self.gyro_sens <= GYROSENS_MAX):
            raise SettingsError(f"gyro sensitivity must be {GYROSENS_MIN}-{GYROSENS_MAX} %, not {self.gyro_sens}")
        if self.gyro_invert not in GYRO_INVERT:
            raise SettingsError(f"gyro invert must be one of {', '.join(GYRO_INVERT)}, not {self.gyro_invert!r}")
        if self.language not in LANGUAGES:
            raise SettingsError(f"language must be one of {', '.join(LANGUAGES)}, not {self.language!r}")

    def values(self) -> dict[str, int]:
        """The app's key -> value, in KEYS order."""
        self.validate()
        v = {
            "native": RESOLUTIONS[self.resolution],
            "lever": LEVER_4_3 if self.aspect_4_3 else 0,
            "audio": 1,
            "gyro": int(self.gyro),
            "gyrosens": self.gyro_sens,
            "gyroinvert": GYRO_INVERT[self.gyro_invert],
            "counter": int(self.counter),
            "lang": LANGUAGES[self.language],
        }
        assert tuple(v) == KEYS
        return v

    def properties(self) -> bytes:
        """settings.properties as the app reads it (java.util.Properties: key=value lines, ASCII)."""
        lines = ["# Okarina RGDS settings, written by oot3d-builder"]
        lines += [f"{k}={val}" for k, val in self.values().items()]
        return ("\n".join(lines) + "\n").encode("ascii")
