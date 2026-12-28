import json
from pathlib import Path
import runpy
import tempfile
import unittest

CONTRACT = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'computer/update_files.py'))


class UpdateFiles(unittest.TestCase):
    def test_generic_destinations_and_permissions(self):
        for logical, expected in [
                ('runtime/helpers/worker', '/root/zigma-free/helpers/worker'),
                ('web/images/new-picture.bin', '/root/zigma-free/src/images/new-picture.bin'),
                ('bin/new-tool', '/root/bin/new-tool'),
                ('system/root/etc/service/settings.conf', '/root/etc/service/settings.conf')]:
            self.assertEqual(CONTRACT['target_for'](logical), expected)

    def test_v121_installs_updater_two_using_legacy_compatible_files(self):
        files = [{'destination':'web/app.js','mode':'0644'},
                 {'destination':'runtime/free-zigma-agent-arm','mode':'0700'}]
        self.assertEqual(CONTRACT['release_requirement']('v1.2.1', files),
                         {'version':1,'first_release':'v1.2.0'})
        new = files + [{'destination':'web/lang-pl.json','mode':'0644'}]
        with self.assertRaisesRegex(ValueError, 'v1.2.2'):
            CONTRACT['release_requirement']('v1.2.1', new)
        self.assertEqual(CONTRACT['release_requirement']('v1.2.2', new),
                         {'version':2,'first_release':'v1.2.1'})

    def test_paths_and_device_state_are_not_package_resources(self):
        for name in ['web/../access.token', 'runtime/data/settings.json',
                     'runtime/vendor-init/S51hoslam', 'runtime/release.json',
                     'system/dev/mtd2', 'system/proc/sys/kernel/core_pattern',
                     'web//picture.png', 'web/./picture.png', 'bin/tool.zigma-upgrade-new']:
            with self.subTest(name=name), self.assertRaises(ValueError):
                CONTRACT['target_for'](name)

    def test_explicit_extra_files_and_alias_collisions(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root/'payload').write_bytes(b'\x00\xffnew executable')
            record = root/'update-files.json'
            row = {'source': 'payload', 'destination': 'bin/new-worker', 'mode': '0755'}
            record.write_text(json.dumps([row]))
            self.assertEqual(CONTRACT['package_entries'](root), [row])
            record.write_text(json.dumps([row, dict(row, destination='system/root/bin/new-worker')]))
            with self.assertRaises(ValueError):
                CONTRACT['package_entries'](root)

    def test_sources_cannot_follow_links(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root/'real').write_bytes(b'original')
            try:
                (root/'linked').symlink_to(root/'real')
            except OSError:
                self.skipTest('Host cannot create symlinks')
            (root/'update-files.json').write_text(json.dumps([
                {'source': 'linked', 'destination': 'runtime/new-file', 'mode': '0644'}]))
            with self.assertRaises(ValueError):
                CONTRACT['package_entries'](root)


if __name__ == '__main__':
    unittest.main()
