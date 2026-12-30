"""Capture App Store PNGs on fresh simulators, leaving personal devices untouched."""

import argparse
import json
from pathlib import Path
import plistlib
import shutil
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import time

from package_simulator import simulator_app
from simulator import simctl

# Both generations in each group have the same native pixel dimensions.
MODELS = {
    "iPhone": (("iPhone 16 Pro", "iPhone 17 Pro"), (1206, 2622)),
    "iPhone-Pro-Max": (("iPhone 16 Pro Max", "iPhone 17 Pro Max"), (1320, 2868)),
    "iPad": (("iPad Pro 13-inch (M4)", "iPad Pro 13-inch (M5)"), (2064, 2752)),
}
# Consume each file as soon as the app writes it, including before a rotation.
SCREENS = ("03-Ready", "04-Beats", "05-Audio-MIDI", "01-Playing", "02-Pick-Part", "06-Landscape")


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


def install(family, device, app):
    if family != "iPad":
        simctl("install", device, str(app.resolve()))
        return
    # iPad multitasking can decline a programmatic orientation change. Opt out
    # only in this throwaway copy of the unsigned simulator bundle.
    with TemporaryDirectory() as directory:
        copy = shutil.copytree(app, Path(directory) / app.name)
        plist = copy / "Info.plist"
        info = plistlib.loads(plist.read_bytes())
        if info["DTPlatformName"] != "iphonesimulator":
            raise ValueError("Expected the unsigned simulator build")
        info["UIRequiresFullScreen"] = True
        plist.write_bytes(plistlib.dumps(info, fmt=plistlib.FMT_BINARY))
        simctl("install", device, str(copy))


def capture(family, app, destination):
    bundle_id = plistlib.loads((app / "Info.plist").read_bytes())["CFBundleIdentifier"]
    device = create_device(family, json.loads(simctl("list", "--json", capture=True)))
    try:
        print(f"::notice::Booting {family} for App Store screenshots", flush=True)
        simctl("bootstatus", device, "-b")
        install(family, device, app)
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
                if png.exists():
                    break
                if (folder / "capture-error.txt").exists():
                    raise ValueError((folder / "capture-error.txt").read_text())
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
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("--device", choices=MODELS, help="capture just this device size")
        args = parser.parse_args()
        app = simulator_app(Path("build"))
        for family in ([args.device] if args.device else ["iPhone", "iPad"]):
            capture(family, app, Path("build/AppStore") / family)
    except (KeyError, OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"::error::{error}")
