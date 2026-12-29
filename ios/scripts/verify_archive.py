"""Check the Xcode device archive before opening it in Organizer."""

from pathlib import Path
import plistlib
import re
import sys

from package_simulator import verify_resources


def verify_archive(archive, cache):
    settings = dict(re.findall(r"^BATTEUR_IOS_(\w+):STRING=(.*)$", cache.read_text(), re.M))
    products = archive / "Products"
    app = products / "Applications/Batteur.app"
    if list(products.iterdir()) != [app.parent] or list(app.parent.iterdir()) != [app]:
        raise ValueError("Only Batteur.app should be installed in the archive")
    metadata = plistlib.loads((archive / "Info.plist").read_bytes())
    if metadata.get("ApplicationProperties", {}).get("ApplicationPath") != "Applications/Batteur.app":
        raise ValueError("Xcode did not produce an iOS application archive")
    info = plistlib.loads((app / "Info.plist").read_bytes())
    expected = {
        "DTPlatformName": "iphoneos",
        "CFBundleIdentifier": settings["BUNDLE_ID"],
        "CFBundleShortVersionString": settings["VERSION"],
        "CFBundleVersion": settings["BUILD"],
    }
    for key, value in expected.items():
        if info.get(key) != value:
            raise ValueError(f"Expected {key} {value}, got {info.get(key)!r}")
    if sorted(info["UIDeviceFamily"]) != [1, 2]:
        raise ValueError("Expected a universal iPhone and iPad build")
    if info["CFBundleIcons"]["CFBundlePrimaryIcon"]["CFBundleIconName"] != "AppIcon":
        raise ValueError("Missing compiled app icon")
    if not (app / "Batteur").stat().st_mode & 0o100:
        raise ValueError("Missing executable")
    verify_resources(lambda path: (app / path).read_bytes(), archive.name)
    print(f"Verified {settings['BUNDLE_ID']} {settings['VERSION']} ({settings['BUILD']})")


if __name__ == "__main__":
    try:
        verify_archive(Path(sys.argv[1]), Path(sys.argv[2]))
    except (OSError, KeyError, ValueError) as error:
        sys.exit(f"::error::{error}")
