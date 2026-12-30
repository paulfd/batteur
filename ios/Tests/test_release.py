import io
import json
import plistlib
import struct
import subprocess
import sys
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

IOS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(IOS / "scripts"))
from verify_archive import verify_archive


class ReleaseResources(unittest.TestCase):
    def test_icon(self):
        icons = IOS / "App/Assets.xcassets/AppIcon.appiconset"
        entry, = json.loads((icons / "Contents.json").read_text())["images"]
        self.assertEqual((entry["platform"], entry["idiom"], entry["size"]),
                         ("ios", "universal", "1024x1024"))
        png = (icons / entry["filename"]).read_bytes()
        self.assertEqual(png[:8], b"\x89PNG\r\n\x1a\n")
        self.assertEqual(struct.unpack_from(">IIBB", png, 16), (1024, 1024, 8, 2))  # RGB
        self.assertNotIn(b"tRNS", png)

    def test_manifest(self):
        manifest = plistlib.loads((IOS / "App/PrivacyInfo.xcprivacy").read_bytes())
        self.assertIs(manifest["NSPrivacyTracking"], False)
        self.assertEqual(manifest["NSPrivacyTrackingDomains"], [])
        self.assertEqual(manifest["NSPrivacyCollectedDataTypes"], [])
        reasons = {item["NSPrivacyAccessedAPIType"]: item["NSPrivacyAccessedAPITypeReasons"]
                   for item in manifest["NSPrivacyAccessedAPITypes"]}
        self.assertEqual(reasons, {
            "NSPrivacyAccessedAPICategoryUserDefaults": ["CA92.1"],
            "NSPrivacyAccessedAPICategorySystemBootTime": ["35F9.1"],
            "NSPrivacyAccessedAPICategoryFileTimestamp": ["C617.1"],
        })

    @patch("verify_archive.subprocess.run")
    def test_archive(self, run):
        with TemporaryDirectory() as folder, redirect_stdout(io.StringIO()):
            root = Path(folder)
            cache = root / "CMakeCache.txt"
            cache.write_text("BATTEUR_IOS_BUNDLE_ID:STRING=cc.ferrand.batteur.ios\n"
                             "BATTEUR_IOS_VERSION:STRING=1.0\nBATTEUR_IOS_BUILD:STRING=2\n")
            archive = root / "Batteur.xcarchive"
            app = archive / "Products/Applications/Batteur.app"
            app.mkdir(parents=True)
            (archive / "Info.plist").write_bytes(plistlib.dumps({
                "ApplicationProperties": {"ApplicationPath": "Applications/Batteur.app"}
            }))
            info = {
                "DTPlatformName": "iphoneos", "CFBundleIdentifier": "cc.ferrand.batteur.ios",
                "CFBundleVersion": "2", "CFBundleShortVersionString": "1.0",
                "UIDeviceFamily": [1, 2],
                "CFBundleIcons": {"CFBundlePrimaryIcon": {"CFBundleIconName": "AppIcon"}},
            }
            (app / "Info.plist").write_bytes(plistlib.dumps(info))
            executable = app / "Batteur"
            executable.write_bytes(b"executable")
            executable.chmod(0o755)
            for name in ("InstrumentSans-Regular.ttf", "InstrumentSans-SemiBold.ttf",
                         "OFL-instrument-sans.txt", "Batteur.txt", "sfizz.txt", "Assets.car"):
                (app / name).write_text(name)
            (app / "ThirdParty.txt").write_text("sfizz / st_audiofile")
            (app / "kits").symlink_to(IOS.parent / "web/site/kits", target_is_directory=True)
            (app / "PrivacyInfo.xcprivacy").symlink_to(IOS / "App/PrivacyInfo.xcprivacy")
            symbols = archive / "dSYMs/Batteur.app.dSYM/Contents/Resources/DWARF/Batteur"
            arm = "UUID: 00000000-0000-0000-0000-000000000001 (arm64)"
            other = "UUID: 00000000-0000-0000-0000-000000000002 (arm64e)"
            outputs = {executable: arm, symbols: arm}

            def dwarfdump(args, **kwargs):
                self.assertEqual(args[:3], ["xcrun", "dwarfdump", "--uuid"])
                path = Path(args[3])
                return subprocess.CompletedProcess(args, 0, outputs[path] + " " + str(path))

            run.side_effect = dwarfdump
            with self.assertRaisesRegex(ValueError, "Missing.*Batteur.app.dSYM"):
                verify_archive(archive, cache)
            symbols.parent.mkdir(parents=True)
            symbols.touch()
            with self.assertRaisesRegex(ValueError, "empty.*Batteur.app.dSYM"):
                verify_archive(archive, cache)
            symbols.write_bytes(b"symbols")
            verify_archive(archive, cache)
            outputs[symbols] = ""
            with self.assertRaisesRegex(ValueError, "No UUIDs"):
                verify_archive(archive, cache)
            outputs[symbols] = arm.replace("001", "003")
            with self.assertRaisesRegex(ValueError, "UUID mismatch"):
                verify_archive(archive, cache)
            outputs[symbols] = arm
            outputs[executable] = arm + "\n" + other
            with self.assertRaisesRegex(ValueError, "UUID mismatch"):
                verify_archive(archive, cache)
            outputs[symbols] = other + "\n" + arm
            verify_archive(archive, cache)

            info["CFBundleVersion"] = "1"
            (app / "Info.plist").write_bytes(plistlib.dumps(info))
            with self.assertRaisesRegex(ValueError, "CFBundleVersion"):
                verify_archive(archive, cache)
            (archive / "Products/usr").mkdir()
            with self.assertRaisesRegex(ValueError, "Only Batteur.app"):
                verify_archive(archive, cache)
