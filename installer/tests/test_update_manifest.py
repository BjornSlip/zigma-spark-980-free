"""Check the update contract without requiring compiled ARM components."""
import json
from pathlib import Path
import runpy
import tempfile
import unittest


PACKAGE = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'src/package-release.py'))


class UpdateManifest(unittest.TestCase):
    def test_runtime_contract(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            sources = ['robot/build/' + name for name in (*PACKAGE['ARM_OUTPUTS'],
                       'zigma-curl-arm', 'telegram-ca.pem', 'telegram-licenses.txt')]
            sources += ['robot/src/' + name for name in (
                'zigma-mode', 'zigma-mode-backend', 'zigma-free-service', 'zigma-cron',
                'zigma-settings', 'zigma-time-sync', 'firmware-profile.sh')]
            sources += ['robot/activate.sh', 'web/src/app.js', 'web/src/lang-fr.json', 'web/src/lang-pl.json', 'web/src/images/new-file.bin', 'extra-files/helper', 'extra-files/config']
            for name in sources:
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(b'fixture')
            (root / 'computer').mkdir()
            (root / 'computer/known-firmware.json').write_text(json.dumps({
                'variants': {'base': {'component_profiles': [{'name': 'variant'}]}}}))
            (root/'update-files.json').write_text(json.dumps([
                {'source':'extra-files/helper','destination':'runtime/helpers/new-worker','mode':'0755'},
                {'source':'extra-files/config','destination':'system/root/etc/new-component.conf','mode':'0600'}]))
            PACKAGE['write_update_manifest'](root, 'v1.1-rc54')
            path = root / 'update-manifest.json'
            original = path.read_bytes()
            manifest = json.loads(original)
            self.assertEqual(manifest['version'], 'v1.1-rc54')
            self.assertEqual(manifest['updater_requirement'], {'version':2,'first_release':'v1.2.1'})
            self.assertEqual(manifest['compatible_profiles'], ['base', 'variant'])
            self.assertEqual(manifest['checksums'], 'SHA256SUMS')
            rows = {row['destination']: row for row in manifest['files']}
            self.assertEqual(len(rows), len(sources))
            self.assertEqual(rows['bin/zigmactl']['source'], 'robot/build/zigmactl')
            self.assertEqual(rows['bin/zigma-time-sync']['mode'], '0700')
            self.assertEqual(rows['web/app.js']['mode'], '0644')
            self.assertEqual(rows['web/lang-pl.json']['source'], 'web/src/lang-pl.json')
            self.assertEqual(rows['web/lang-fr.json']['source'], 'web/src/lang-fr.json')
            self.assertEqual(rows['web/images/new-file.bin']['mode'], '0644')
            self.assertEqual(rows['runtime/helpers/new-worker']['mode'], '0755')
            self.assertEqual(rows['system/root/etc/new-component.conf']['mode'], '0600')
            self.assertEqual(rows['runtime/zigma-curl-arm']['requires'], 'telegram')
            self.assertNotIn('requires', rows['runtime/zigma-core-arm'])
            self.assertEqual(manifest['remove'], [])
            PACKAGE['write_update_manifest'](root, 'v1.1-rc54')
            self.assertEqual(path.read_bytes(), original)
            (root / 'robot/build/zigma-core-arm').unlink()
            with self.assertRaisesRegex(ValueError, 'Missing regular update input'):
                PACKAGE['write_update_manifest'](root, 'v1.1-rc54')


if __name__ == '__main__':
    unittest.main()
