"""The player's settings: one schema for the CLI, the window (slice 3) and settings.properties.

The keys and ranges are the app's (app/src/dev/oot3dnative/app/Settings.java, which refuses a file
with any other key or a value out of range); the defaults are ROADMAP D46/D47's: 2x, the top on the
whole panel with the HUD at 1:1 (lever 24 = 8 + 16), sound on, aim by motion on, counter hidden.
Debug and pacing values (interval, skip, place, profile, ...) are not offered (docs/builder.md).
"""
from __future__ import annotations

from dataclasses import dataclass

# Resolution choice -> the app's `native` value (Main.java: 2 twice the 3DS size, 1 the panels' own
# size, 0 the 3DS size).
RESOLUTIONS = {"2x": 2, "native": 1, "1x": 0}
# The lever bits the builder offers (Main.java, runtime/hle/ipc.h kLever*): 8 the top on the whole
# panel, 16 the top's 2D draws at 1:1 (only meaningful with 8).
LEVER_PANEL = 8
LEVER_HUD = 16
GYRO_INVERT = {"none": 0, "yaw": 1, "pitch": 2, "both": 3}
GYROSENS_MIN, GYROSENS_MAX = 1, 1000

# The order the file is written in; the same keys Settings.java knows, no other.
KEYS = ("native", "lever", "audio", "gyro", "gyrosens", "gyroinvert", "counter")


class SettingsError(ValueError):
    """A combination or value the app would refuse or that makes no sense."""


@dataclass(frozen=True)
class Settings:
    resolution: str = "2x"
    panel: bool = True
    hud: bool = True
    sound: bool = True
    gyro: bool = True
    gyro_sens: int = 100
    gyro_invert: str = "none"
    counter: bool = False

    def validate(self) -> None:
        if self.resolution not in RESOLUTIONS:
            raise SettingsError(f"resolution must be one of {', '.join(RESOLUTIONS)}, not {self.resolution!r}")
        if self.hud and not self.panel:
            raise SettingsError("the HUD at 1:1 needs the top picture on the whole panel (--panel)")
        if not (GYROSENS_MIN <= self.gyro_sens <= GYROSENS_MAX):
            raise SettingsError(f"gyro sensitivity must be {GYROSENS_MIN}-{GYROSENS_MAX} %, not {self.gyro_sens}")
        if self.gyro_invert not in GYRO_INVERT:
            raise SettingsError(f"gyro invert must be one of {', '.join(GYRO_INVERT)}, not {self.gyro_invert!r}")

    def values(self) -> dict[str, int]:
        """The app's key -> value, in KEYS order."""
        self.validate()
        lever = (LEVER_PANEL if self.panel else 0) | (LEVER_HUD if self.hud else 0)
        v = {
            "native": RESOLUTIONS[self.resolution],
            "lever": lever,
            "audio": int(self.sound),
            "gyro": int(self.gyro),
            "gyrosens": self.gyro_sens,
            "gyroinvert": GYRO_INVERT[self.gyro_invert],
            "counter": int(self.counter),
        }
        assert tuple(v) == KEYS
        return v

    def properties(self) -> bytes:
        """settings.properties as the app reads it (java.util.Properties: key=value lines, ASCII)."""
        lines = ["# OoT3D-Native settings, written by oot3d-builder"]
        lines += [f"{k}={val}" for k, val in self.values().items()]
        return ("\n".join(lines) + "\n").encode("ascii")
