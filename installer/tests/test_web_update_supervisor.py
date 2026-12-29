"""Exercise the detached controller with synthetic services and transaction state."""
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

SOURCE = Path(__file__).resolve().parents[1] / 'robot/src/zigma-web-update'


class WebUpdateSupervisor(unittest.TestCase):
    def run_case(self, firmware=True, health=True, rollback=True, detected='fixture', allowed=('fixture',)):
        with tempfile.TemporaryDirectory(prefix='zigma-supervisor-') as directory:
            root = Path(directory)
            base = root / 'runtime'
            base.mkdir()
            def script(path, text):
                path.write_text('#!/bin/sh\n' + text)
                path.chmod(0o700)
            for name in ('zigma-free-service', 'zigma-core-arm', 'zigmactl'):
                script(base / name, 'exit 0\n')
            script(root / 'probe', 'test ! -f installed || test ! -f fail-health\n')
            detection = '' if detected is None else f"printf '%s\\n' {shlex.quote(detected)} > detected-profile\n"
            script(root / 'firmware-check.sh', detection + f'exit {0 if firmware else 1}\n')
            (root / 'allowed-profiles').write_text('\n'.join(allowed) + '\n')
            if not health:
                (root / 'fail-health').touch()
            script(root / 'transaction.sh', '''
case "$2" in
 run)
  touch installed
  echo ready > state
  n=0
  while test "$n" -lt 200; do
   if test -f rollback.now; then echo ROLLBACK > state; exit 1; fi
   if test -f done; then exit 0; fi
   sleep 0.01; n=$((n+1))
  done
  echo failed > state; exit 1;;
 accept) echo accepted > state; touch done;;
esac
'''.replace('ROLLBACK', 'rolled-back' if rollback else 'rollback-failed'))
            for name in ('0.data', '0.old.gz', '0.new.gz'):
                (root/name).write_bytes(b'working copy')
            source = SOURCE.read_text().replace('base=/root/zigma-free', 'base=' + str(base))
            source = source.replace('/root/bin/zigmactl', str(base / 'zigmactl'))
            source = source.replace('sleep 2', 'sleep 0.01').replace('"$n" -lt 235', '"$n" -lt 20')
            (root / 'supervisor.sh').write_text(source)
            result = subprocess.run(['sh', str(root / 'supervisor.sh'), str(root)], timeout=10)
            log = (root / 'installer.log').read_text()
            self.assertIn('Checking firmware', log)
            self.assertIn('Result:', log)
            for name in ('0.data', '0.old.gz', '0.new.gz', 'probe'):
                self.assertEqual((root/name).exists(), (root/'result').read_text().strip() == 'rollback-failed', name)
            return result.returncode, (root / 'result').read_text().strip(), log

    def test_success_keeps_log(self):
        code, result, log = self.run_case()
        self.assertEqual((code, result), (0, 'success'))
        self.assertIn('accepting transaction', log)

    def test_bad_firmware_keeps_log_without_installation(self):
        code, result, log = self.run_case(firmware=False)
        self.assertEqual((code, result), (1, 'incompatible'))
        self.assertNotIn('Starting verified transaction', log)

    def test_detected_profile_must_be_in_manifest(self):
        code, result, log = self.run_case(detected='different')
        self.assertEqual((code, result), (1, 'incompatible'))
        self.assertIn('not included in this package manifest', log)
        self.assertNotIn('Starting verified transaction', log)

    def test_profile_match_is_exact(self):
        code, result, log = self.run_case(allowed=('fixture-other',))
        self.assertEqual((code, result), (1, 'incompatible'))
        self.assertNotIn('Starting verified transaction', log)

    def test_missing_detection_is_refused(self):
        code, result, log = self.run_case(detected=None)
        self.assertEqual((code, result), (1, 'incompatible'))
        self.assertNotIn('Starting verified transaction', log)

    def test_failed_health_requests_rollback_and_keeps_log(self):
        code, result, log = self.run_case(health=False)
        self.assertEqual((code, result), (1, 'rolled-back'))
        self.assertIn('requesting rollback', log)

    def test_failed_rollback_is_reported_separately(self):
        code, result, _ = self.run_case(health=False, rollback=False)
        self.assertEqual((code, result), (1, 'rollback-failed'))


if __name__ == '__main__':
    unittest.main()
