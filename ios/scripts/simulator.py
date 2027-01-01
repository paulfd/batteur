"""Build and launch Batteur on a local iOS simulator."""

import argparse
import json
import plistlib
from pathlib import Path
import subprocess
import sys
import time

from package_simulator import simulator_app

MINI = "com.apple.CoreSimulator.SimDeviceType.iPhone-13-mini"


def simctl(*args, capture=False):
    return subprocess.run(["xcrun", "simctl", *args], check=True, text=True,
                          stdout=subprocess.PIPE if capture else None).stdout


def simulator_bundle():
    developer = Path(subprocess.check_output(["xcode-select", "-p"], text=True).strip())
    # Xcode 27 moved the simulator UI out of Contents/Developer.
    for bundle in (developer.parent / "Applications/DeviceHub.app",
                   developer / "Applications/Simulator.app"):
        if bundle.is_dir():
            return bundle
    return None


def open_simulator(device):
    bundle = simulator_bundle()
    if bundle is not None:
        if bundle.name == "DeviceHub.app":
            # Use the selected Xcode's handler even before Launch Services has
            # registered it as the default for devices:// links.
            command = ["open", "-a", str(bundle), f"devices://device/open?id={device}"]
        else:
            command = ["open", str(bundle), "--args", "-CurrentDeviceUDID", device]
        if subprocess.run(command).returncode == 0:
            return
    print(f"Batteur launched on {device}, but the window could not open. "
          "Select that device in Device Hub or Simulator.", file=sys.stderr)


def choose_device(family, inventory, create):
    runtimes = [r for r in inventory["runtimes"]
                if r.get("isAvailable") and ".iOS-" in r["identifier"]
                and int(r["version"].split(".")[0]) >= 17]
    runtimes.sort(key=lambda r: tuple(map(int, r["version"].split("."))), reverse=True)
    if not runtimes:
        sys.exit("Install an iOS 17+ runtime with xcodebuild -downloadPlatform iOS.")

    devices = [d for runtime in runtimes
               for d in inventory["devices"].get(runtime["identifier"], [])
               if d.get("isAvailable") and d["name"].lower().startswith(family)]
    if family == "iphone":
        for device in devices:
            if device.get("deviceTypeIdentifier") == MINI or device["name"] == "iPhone 13 mini":
                return device["udid"]
        # A runtime can support the mini even when Xcode created no instance.
        if any(t["identifier"] == MINI for t in inventory["devicetypes"]):
            for runtime in runtimes:
                supported = runtime.get("supportedDeviceTypes")
                if supported and not any((t if isinstance(t, str) else t["identifier"]) == MINI for t in supported):
                    continue
                try:
                    return create("iPhone 13 mini", MINI, runtime["identifier"])
                except subprocess.CalledProcessError:
                    continue
        print("iPhone 13 mini unavailable. Using an installed iPhone instead.", file=sys.stderr)
    if family == "ipad":
        # Prefer an 11-inch model when there is no active iPad.
        devices.sort(key=lambda d: "11-inch" not in d["name"])
    if not devices:
        sys.exit(f"No {family} simulator available. Check xcrun simctl list devices available.")
    return next((d["udid"] for d in devices if d["state"] == "Booted"), devices[0]["udid"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("family", choices=["iphone", "ipad"], nargs="?", default="iphone")
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--no-build", action="store_true", help="reuse the existing simulator build")
    source.add_argument("--app", type=Path, help="install a specific simulator .app bundle")
    parser.add_argument("--landscape", action="store_true", help="request landscape orientation at launch")
    parser.add_argument("--audio-midi", action="store_true", help="open the Audio & MIDI sheet on launch")
    capture = parser.add_mutually_exclusive_group()
    capture.add_argument("--screenshots", type=Path, help="capture the standard views in a directory")
    capture.add_argument("--screenshot", type=Path, help="capture a PNG instead of opening Simulator")
    args = parser.parse_args()
    inventory = json.loads(simctl("list", "--json", capture=True))
    device = choose_device(args.family, inventory,
                           lambda *params: simctl("create", *params, capture=True).strip())
    if not args.no_build and not args.app:
        subprocess.run(["./build.sh"], check=True)
    app = args.app or simulator_app(Path("build"))
    bundle_id = plistlib.loads((app / "Info.plist").read_bytes())["CFBundleIdentifier"]
    launched = json.loads(simctl("list", "devices", "available", "-j", capture=True))
    name = next(d["name"] for entries in launched["devices"].values()
                for d in entries if d["udid"] == device)
    if args.screenshots:
        args.screenshots.mkdir(parents=True, exist_ok=True)
        if args.family == "iphone":
            views = [("iPhone.png", []), ("iPhone-Audio-MIDI.png", ["showAudioMIDI"]),
                     ("iPhone-MIDI-Sliders.png", ["showMIDISliders"]),
                     ("iPhone-Landscape.png", ["landscape"]), ("iPhone-Feel.png", ["showFeel"]),
                     ("iPhone-Feel-Landscape.png", ["showFeel", "landscape"])]
        else:
            views = [("iPad.png", []), ("iPad-Landscape.png", ["landscape"]),
                     ("iPad-Feel.png", ["showFeel"])]
        views = [(args.screenshots / file, flags) for file, flags in views]
    else:
        flags = ["showAudioMIDI"] if args.audio_midi else []
        if args.landscape:
            flags.append("landscape")
        views = [(args.screenshot, flags)]

    capturing = bool(args.screenshots or args.screenshot)
    was_running = any(d["udid"] == device and d["state"] == "Booted"
                      for devices in inventory["devices"].values() for d in devices)
    prefix = "::notice::" if capturing else ""
    print(f"{prefix}Launching Batteur on {name}", flush=True)
    simctl("bootstatus", device, "-b")
    try:
        simctl("install", device, str(app.resolve()))
        for screenshot, flags in views:
            simctl("launch", "--terminate-running-process", device, bundle_id, *flags)
            if screenshot is None:
                open_simulator(device)
                return
            time.sleep(5)
            simctl("io", device, "screenshot", str(screenshot))
            print(f"::notice::Captured {screenshot.name}", flush=True)
        simctl("terminate", device, bundle_id)
    finally:
        if capturing and not was_running:
            simctl("shutdown", device)


if __name__ == "__main__":
    try:
        main()
    except (OSError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
