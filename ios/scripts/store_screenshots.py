"""Capture App Store PNGs on fresh simulators, leaving personal devices untouched."""

import json
from pathlib import Path
import plistlib
import shutil
import struct
import subprocess
import sys
import time

from package_simulator import simulator_app
from simulator import simctl

# Both generations in each group have the same native pixel dimensions.
MODELS = {
    "iPhone": (("iPhone 16 Pro Max", "iPhone 17 Pro Max"), (1320, 2868)),
    "iPad": (("iPad Pro 13-inch (M4)", "iPad Pro 13-inch (M5)"), (2064, 2752)),
}
SCREENS = ("01-Playing", "02-Pick-Part", "03-Ready", "04-Beats", "05-Audio-MIDI", "06-Landscape")


def create_device(family, inventory):
    models, _ = MODELS[family]
    types = {item["name"]: item["identifier"] for item in inventory["devicetypes"]}
    runtimes = sorted((r for r in inventory["runtimes"] if r["isAvailable"] and ".iOS-" in r["identifier"]),
                      key=lambda r: tuple(map(int, r["version"].split("."))), reverse=True)
    for runtime in runtimes:
        for model in models:
            if model not in types:
                continue
            try:
                return simctl("create", "Batteur " + model, types[model], runtime["identifier"], capture=True).strip()
            except subprocess.CalledProcessError:
                continue
    raise ValueError(f"Install an iOS simulator runtime supporting {models[0]} or {models[1]}")


def check_png(path, expected):
    with path.open("rb") as image:
        header = image.read(26)
    if len(header) < 26 or header[:8] != b"\x89PNG\r\n\x1a\n" or header[12:16] != b"IHDR":
        raise ValueError(f"Invalid PNG: {path.name}")
    width, height, depth, color = struct.unpack_from(">IIBB", header, 16)
    if (width, height) != expected or (depth, color) != (8, 2):
        raise ValueError(f"{path.name}: expected opaque RGB at {expected}, got {width}x{height}, {depth} bit, type {color}")


def capture(family, app, destination):
    bundle_id = plistlib.loads((app / "Info.plist").read_bytes())["CFBundleIdentifier"]
    device = create_device(family, json.loads(simctl("list", "--json", capture=True)))
    try:
        print(f"::notice::Booting {family} for App Store screenshots", flush=True)
        simctl("bootstatus", device, "-b")
        simctl("install", device, str(app.resolve()))
        container = simctl("get_app_container", device, bundle_id, "data", capture=True).strip()
        folder = Path(container) / "tmp"
        simctl("launch", device, bundle_id, "captureStore")
        destination.mkdir(parents=True, exist_ok=True)
        size = MODELS[family][1]
        for name in SCREENS:
            if family == "iPad" and name == "04-Beats":
                continue  # Library is already on the stage.
            png = folder / (name + ".png")
            for _ in range(180):
                if (folder / "capture-error.txt").exists():
                    raise ValueError((folder / "capture-error.txt").read_text())
                if png.exists():
                    break
                time.sleep(0.5)
            else:
                raise ValueError(f"Timed out on {family} waiting for {name}")
            expected = size[::-1] if name.endswith("Landscape") else size
            check_png(png, expected)
            shutil.copyfile(png, destination / png.name)
            print(f"::notice::{family} {name} verified RGB {expected[0]}x{expected[1]}", flush=True)
    finally:
        # Only the throwaway UDID we created above is ever removed.
        simctl("delete", device)


if __name__ == "__main__":
    try:
        app = simulator_app(Path("build"))
        for family in MODELS:
            capture(family, app, Path("build/AppStore") / family)
    except (KeyError, OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"::error::{error}")
