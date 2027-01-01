import io
import json
import plistlib
import sys
from contextlib import redirect_stderr, redirect_stdout
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from simulator import MINI, choose_device, main, open_simulator, simulator_bundle


class SimulatorLaunch(unittest.TestCase):
    def test_open_selected_xcode_by_path(self):
        with TemporaryDirectory() as root:
            developer = Path(root) / "Xcode Beta.app/Contents/Developer"
            bundle = developer / "Applications/Simulator.app"
            bundle.mkdir(parents=True)
            with patch("simulator.subprocess.check_output", return_value=f"{developer}\n") as select, \
                    patch("simulator.subprocess.run") as run:
                run.return_value.returncode = 0
                open_simulator("mini")
                select.assert_called_once_with(["xcode-select", "-p"], text=True)
                run.assert_called_once_with(
                    ["open", str(bundle), "--args", "-CurrentDeviceUDID", "mini"])

    def test_xcode_27_opens_device_hub_at_selected_device(self):
        with TemporaryDirectory() as root:
            contents = Path(root) / "Xcode.app/Contents"
            hub = contents / "Applications/DeviceHub.app"
            hub.mkdir(parents=True)
            with patch("simulator.subprocess.check_output", return_value=str(contents / "Developer")), \
                    patch("simulator.subprocess.run") as run:
                run.return_value.returncode = 0
                open_simulator("mini")
                run.assert_called_once_with(
                    ["open", "-a", str(hub), "devices://device/open?id=mini"])

    def test_missing_window_only_warns(self):
        with patch("simulator.simulator_bundle", return_value=None), redirect_stderr(io.StringIO()) as warning:
            open_simulator("mini")
        self.assertIn("Batteur launched on mini", warning.getvalue())

    @unittest.skipUnless(sys.platform == "darwin", "requires Xcode")
    def test_selected_xcode_contains_device_window(self):
        self.assertTrue((simulator_bundle() / "Contents/Info.plist").is_file())


class SimulatorSelection(unittest.TestCase):
    def setUp(self):
        self.runtime = "com.apple.CoreSimulator.SimRuntime.iOS-18-5"
        self.devices = [
            dict(name="iPhone 16", udid="other", isAvailable=True, state="Booted"),
            dict(name="iPad Pro", udid="pad", isAvailable=True, state="Shutdown"),
        ]
        self.inventory = dict(
            runtimes=[dict(identifier=self.runtime, version="18.5", isAvailable=True)],
            devices={self.runtime: self.devices},
            devicetypes=[dict(identifier=MINI)],
        )
        self.create = Mock(return_value="created")
        folder = TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.app = Path(folder.name) / "Batteur.app"
        self.app.mkdir()
        (self.app / "Info.plist").write_bytes(plistlib.dumps({"CFBundleIdentifier": "test.dev.batteur"}))

    def test_launch_precedes_window(self):
        events = []

        def fake_simctl(command, *args, **kwargs):
            events.append(command)
            if command == "list":
                return json.dumps(self.inventory)

        with patch.object(sys, "argv", ["run.sh", "ipad", "--app", str(self.app)]), \
                patch("simulator.simctl", side_effect=fake_simctl), \
                patch("simulator.open_simulator", side_effect=lambda device: events.append(device)), \
                redirect_stdout(io.StringIO()):
            main()
        self.assertEqual(events[-4:], ["bootstatus", "install", "launch", "pad"])

    def test_existing_mini_wins_over_booted_phone(self):
        self.devices.append(dict(name="iPhone 13 mini", udid="mini", isAvailable=True, state="Shutdown"))
        self.assertEqual(choose_device("iphone", self.inventory, self.create), "mini")
        self.create.assert_not_called()

    def test_audio_midi_shortcut(self):
        self.devices.append(dict(name="iPhone 13 mini", udid="mini", isAvailable=True, state="Booted"))
        with patch.object(sys, "argv", ["run.sh", "iphone", "--app", str(self.app), "--audio-midi"]), \
                patch("simulator.simctl", return_value=json.dumps(self.inventory)) as simctl, \
                patch("simulator.open_simulator"), redirect_stdout(io.StringIO()):
            main()
        simctl.assert_called_with("launch", "--terminate-running-process", "mini",
                                  "test.dev.batteur", "showAudioMIDI")

    def test_landscape_ipad(self):
        self.devices.append(dict(name="iPad Air 11-inch (M3)", udid="air", isAvailable=True, state="Shutdown"))
        with patch.object(sys, "argv", ["run.sh", "ipad", "--app", str(self.app), "--landscape"]), \
                patch("simulator.simctl", return_value=json.dumps(self.inventory)) as simctl, \
                patch("simulator.open_simulator"), redirect_stdout(io.StringIO()):
            main()
        simctl.assert_called_with("launch", "--terminate-running-process", "air",
                                  "test.dev.batteur", "landscape")
        self.devices[1]["state"] = "Booted"
        self.assertEqual(choose_device("ipad", self.inventory, self.create), "pad")

    def test_screenshots_share_one_boot_and_install(self):
        self.devices.append(dict(name="iPhone 13 mini", udid="mini", isAvailable=True, state="Booted"))
        for family, device, flag, shutdown in (("iphone", "mini", "showAudioMIDI", 0),
                                                ("ipad", "pad", "landscape", 1)):
            with patch.object(sys, "argv", ["run.sh", family, "--app", str(self.app),
                                            "--screenshots", str(self.app.parent)]), \
                    patch("simulator.simctl", return_value=json.dumps(self.inventory)) as simctl, \
                    patch("simulator.time.sleep"), redirect_stdout(io.StringIO()):
                main()
            commands = [call.args[0] for call in simctl.call_args_list]
            for command in ("bootstatus", "install", "terminate"):
                self.assertEqual(commands.count(command), 1)
            self.assertEqual(commands.count("io"), 6 if family == "iphone" else 3)
            self.assertEqual(commands.count("shutdown"), shutdown)
            simctl.assert_any_call("launch", "--terminate-running-process", device, "test.dev.batteur", flag)
            simctl.assert_any_call("terminate", device, "test.dev.batteur")

    def test_create_mini(self):
        self.assertEqual(choose_device("iphone", self.inventory, self.create), "created")
        self.create.assert_called_once_with("iPhone 13 mini", MINI, self.runtime)

    def test_fallback_and_tablet(self):
        self.inventory["runtimes"][0]["supportedDeviceTypes"] = [dict(identifier="other")]
        with redirect_stderr(io.StringIO()) as warning:
            self.assertEqual(choose_device("iphone", self.inventory, self.create), "other")
        self.assertIn("iPhone 13 mini unavailable", warning.getvalue())
        self.assertEqual(choose_device("ipad", self.inventory, self.create), "pad")
        self.create.assert_not_called()

    def test_missing_runtime(self):
        self.inventory["runtimes"] = []
        with self.assertRaisesRegex(SystemExit, "downloadPlatform"):
            choose_device("iphone", self.inventory, self.create)
