"""Offline timezone migration and exact vendor-script recognition."""
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import Mock, patch

HERE = Path(__file__).resolve().parents[1]/'computer'
sys.path.insert(0, str(HERE))
import upgrade


class TimezoneMigration(unittest.TestCase):
    def test_idempotent_and_preserves_calibrations_and_bytes(self):
        before = b'#!/bin/sh\nexport HOSLAM_LASER_ANGLE=-2.386655\n# no final newline'
        after = upgrade.navigation_timezone(before)
        self.assertEqual(upgrade.navigation_timezone(after), after)
        self.assertEqual(after.replace(upgrade.TIMEZONE_BLOCK, b''), before)
        self.assertEqual(after.count(upgrade.TIMEZONE_MARKER), 1)

    def test_malformed_duplicate_or_misplaced_preamble_refused(self):
        for data in (b'#!/bin/bash\ntrue\n', b'#!/bin/sh\n'+upgrade.TIMEZONE_MARKER+b'\nwrong\n',
                     b'#!/bin/sh\ntrue\n'+upgrade.TIMEZONE_BLOCK,
                     b'#!/bin/sh\n'+upgrade.TIMEZONE_BLOCK*2):
            with self.subTest(data=data), self.assertRaises(ValueError):
                upgrade.navigation_timezone(data)

    def test_payload_preserves_navigation_mode_and_expected_bytes(self):
        before = b'#!/bin/sh\nexport HOSLAM_GYRO_KGTG=1.001960\n'
        # Source path is explicitly supplied, so the test works without package symlinks.
        root = HERE.parent/'robot'
        with patch.object(upgrade, 'read_file', return_value=(before, '750')), patch.object(upgrade.installer, 'ROBOT', root):
            files, expected = upgrade.timezone_payload(Mock())
        self.assertEqual(files[upgrade.NAV_INIT], (upgrade.navigation_timezone(before), 0o750))
        self.assertEqual(expected, {upgrade.NAV_INIT: before})
        self.assertEqual(set(files), {upgrade.NAV_INIT, upgrade.TIMEZONE_INIT})
        self.assertEqual(files[upgrade.TIMEZONE_INIT][0], (root/'init/S04zigma-timezone').read_bytes())

    def test_firmware_gate_checks_startup_presence_without_identity(self):
        script = upgrade.firmware_gate()
        subprocess.run(['sh', '-n'], input=script, text=True, check=True)
        self.assertIn('for startup in /root/etc/init.d/S50app /root/etc/init.d/S51hoslam /root/etc/init.d/S60wifi', script)
        self.assertIn('Firmware INFO: $startup SHA256=', script)
        self.assertIn('/root/zigma-free/vendor-init/S70yg', script)
        self.assertIn('/root/zigma-free/vendor-init/S99daemon', script)
