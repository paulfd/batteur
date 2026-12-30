"""Package the simulator product and check the kit data in both downloads."""

import os
import plistlib
from pathlib import Path
import re
import stat
import sys
from zipfile import ZIP_DEFLATED, ZipFile


def package(folder, destination):
    # Keeping the top-level folder preserves the app bundle and SFZ relative paths.
    with ZipFile(destination, "w", ZIP_DEFLATED) as archive:
        for path in sorted(folder.rglob("*")):
            if path.is_file():
                archive.write(path, path.relative_to(folder.parent))


def verify(destination, prefix):
    with ZipFile(destination) as archive:
        if prefix:
            info = plistlib.loads(archive.read(prefix + "Info.plist"))
            primary = info.get("CFBundleIcons", {}).get("CFBundlePrimaryIcon", {})
            if primary.get("CFBundleIconName") != "AppIcon":
                raise ValueError("Missing compiled Batteur app icon")
            executable = archive.getinfo(prefix + "Batteur")
            if not executable.external_attr >> 16 & stat.S_IXUSR:
                raise ValueError("Archived simulator executable lost its execute bit")
        verify_resources(lambda path: archive.read(prefix + path), destination.name, bool(prefix))


def verify_resources(read, product, app=True):
    if app:
        for resource in ("InstrumentSans-Regular.ttf", "InstrumentSans-SemiBold.ttf",
                         "OFL-instrument-sans.txt", "Batteur.txt", "sfizz.txt", "Assets.car"):
            if not read(resource):
                raise ValueError(f"Empty app resource: {resource}")
        notices = read("ThirdParty.txt").decode()
        if "Missing notice for" in notices or "sfizz / st_audiofile" not in notices:
            raise ValueError("Incomplete third-party notices")
        manifest = plistlib.loads(read("PrivacyInfo.xcprivacy"))
        source = Path(__file__).resolve().parents[1] / "App/PrivacyInfo.xcprivacy"
        if manifest != plistlib.loads(source.read_bytes()):
            raise ValueError("The bundled privacy manifest differs from the app source")
    kits = "kits/"
    for notice in ("LICENSE-AVL-Drumkits.txt", "README.md"):
        if not read(kits + notice):
            raise ValueError(f"Empty kit notice: {notice}")

    # These four Balanced instruments use one default_path per SFZ.
    for name in ("Black_Pearl", "Red_Zeppelin", "Blonde_Bop", "Buskman"):
        base = f"Tiny_{name}"
        sfz = read(kits + base + "_Balanced.sfz").decode()
        folder = re.search(r"default_path=(\S+)", sfz)
        samples = set(re.findall(r"sample=(.+?\.flac)", sfz))
        if not folder or folder[1] != base + "/" or not samples:
            raise ValueError(f"Invalid instrument or sample path for {base}")
        for sample in samples:
            path = kits + folder[1] + sample
            # Reading through EOF also checks the ZIP entry's CRC.
            if not read(path).startswith(b"fLaC"):
                raise ValueError(f"Invalid FLAC file: {path}")
        print(f"{product}: verified {base} and {len(samples)} samples")


def simulator_app(build):
    # A signed device build can coexist with the simulator product.
    apps = []
    for app in build.rglob("Batteur.app"):
        if not (app / "Batteur").is_file() or not os.access(app / "Batteur", os.X_OK):
            continue
        with (app / "Info.plist").open("rb") as info:
            if plistlib.load(info).get("DTPlatformName") == "iphonesimulator":
                apps.append(app)
    if not apps:
        sys.exit("No simulator product found. Run ./build.sh first.")
    return max(apps, key=lambda app: (app / "Batteur").stat().st_mtime)


def main():
    build = Path("build")
    app = simulator_app(build)
    for folder, filename, prefix in (
        (app, "Batteur-iOS-Simulator.zip", "Batteur.app/"),
        (app / "kits", "Batteur-Tiny-Kits.zip", ""),
    ):
        destination = build / filename
        package(folder, destination)
        verify(destination, prefix)


if __name__ == "__main__":
    try:
        main()
    except (KeyError, OSError, ValueError) as error:
        sys.exit(f"::error::{error}")
