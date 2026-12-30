import io
import plistlib
from tempfile import TemporaryDirectory
import struct
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from store_screenshots import MODELS, check_png, create_device, install


class StoreScreenshots(unittest.TestCase):
    def test_creates_a_fresh_pro_on_latest_installed_runtime(self):
        inventory = {
            "devicetypes": [{"name": "iPhone 16 Pro Max", "identifier": "max"},
                            {"name": "iPhone 16 Pro", "identifier": "pro"}],
            "runtimes": [
                {"identifier": "sim.iOS-18", "version": "18.5", "isAvailable": True},
                {"identifier": "sim.iOS-26", "version": "26.0", "isAvailable": True},
                {"identifier": "sim.iOS-27", "version": "27.0", "isAvailable": False},
            ],
        }
        with patch("store_screenshots.simctl", return_value="new-device\n") as simctl:
            self.assertEqual(create_device("iPhone", inventory), "new-device")
            simctl.assert_called_once_with("create", "Batteur iPhone 16 Pro", "pro", "sim.iOS-26", capture=True)
            with self.assertRaisesRegex(ValueError, "13-inch"):
                create_device("iPad", inventory)

    def test_full_screen_only_in_ipad_capture_copy(self):
        with TemporaryDirectory() as root:
            app = Path(root) / "Batteur.app"
            app.mkdir()
            info = {"DTPlatformName": "iphonesimulator"}
            (app / "Info.plist").write_bytes(plistlib.dumps(info))

            def check_copy(command, device, path):
                self.assertEqual((command, device), ("install", "new-device"))
                self.assertNotEqual(Path(path), app)
                self.assertTrue(plistlib.loads((Path(path) / "Info.plist").read_bytes())["UIRequiresFullScreen"])

            with patch("store_screenshots.simctl", side_effect=check_copy) as simctl:
                install("iPad", "new-device", app)
                simctl.assert_called_once()
            self.assertEqual(plistlib.loads((app / "Info.plist").read_bytes()), info)

    def test_required_screenshot_sizes(self):
        self.assertEqual(MODELS["iPhone"][1], (1206, 2622))
        self.assertEqual(MODELS["iPad"][1], (2064, 2752))

    def test_rejects_transparency_and_wrong_size(self):
        png = Path("test.png")
        for color, expected in [(2, (1206, 2622)), (2, (2622, 1206)), (2, (1320, 2868)), (6, (1206, 2622))]:
            header = b"\x89PNG\r\n\x1a\n\0\0\0\rIHDR" + struct.pack(">IIBB", 1206, 2622, 8, color)
            with patch.object(Path, "open", return_value=io.BytesIO(header)):
                if color == 2 and expected[0] == 1206:
                    check_png(png, expected)
                else:
                    with self.assertRaisesRegex(ValueError, "opaque RGB"):
                        check_png(png, expected)
