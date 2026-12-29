"""Exercise bounded decision history and real repair branches without robots."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

SOURCE = Path(__file__).resolve().parents[1] / 'robot/src'


@unittest.skipUnless(os.name == 'posix' and Path('/proc/uptime').exists(),
                     'Requires Linux process metadata and shell tools')
class SupervisorDecisions(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='zigma-decisions-')
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.base = self.root / 'base'
        self.base.mkdir()
        self.runtime = self.root / 'runtime'
        self.runtime.mkdir()
        self.marker = self.base / 'local-mode.lock'
        self.marker.touch()
        self.service_text = (SOURCE / 'zigma-free-service').read_text().replace(
            'base=/root/zigma-free', 'base=' + str(self.base))
        self.helper = self.base / 'history-helper'
        self.script(self.helper, self.service_text)
        self.journal = self.base / 'data/supervisor-decisions.log'

    def script(self, path, text):
        path.write_text(text if text.startswith('#!') else '#!/bin/sh\n' + text)
        path.chmod(0o700)

    def log(self, *fields):
        return subprocess.run(['sh', str(self.helper), 'log-decision', *fields],
                              capture_output=True, timeout=3)

    def entries(self):
        return self.journal.read_text().splitlines() if self.journal.exists() else []

    def test_metadata_memory_and_single_line_records(self):
        self.assertEqual(self.log('source=test', 'event=repair_requested',
                                  f'pid={os.getpid()}').returncode, 0)
        line, = self.entries()
        self.assertRegex(line, r'^\d{4}-\d\d-\d\dT.*Z uptime_s=\d')
        self.assertIn('boot_id=', line)
        self.assertRegex(line, r'mem_available_kib=\d+')
        self.assertRegex(line, r'rss_kib=\d+')
        self.assertEqual(self.journal.stat().st_mode & 0o777, 0o600)
        self.log('event=bad\ninjected=true')
        self.assertEqual(len(self.entries()), 1)

    def test_rotation_retains_only_current_and_previous_with_hard_bound(self):
        self.log('event=first')
        previous = self.journal.with_suffix('.log.1')
        for generation in range(3):
            old = (f'generation={generation}\n' * 4000).encode()[:32760]
            self.journal.write_bytes(old)
            self.assertEqual(self.log('event=repair', 'detail=' + 'x' * 4000).returncode, 0)
            self.assertEqual(previous.read_bytes(), old)
            self.assertLessEqual(self.journal.stat().st_size, 32768)
            self.assertLessEqual(previous.stat().st_size, 32768)
        self.assertEqual(sorted(p.name for p in self.journal.parent.iterdir()),
                         ['supervisor-decisions.log', 'supervisor-decisions.log.1',
                          'supervisor-decisions.log.lock'])

    def test_logger_never_blocks_recovery_or_follows_symlinks(self):
        import fcntl
        self.log('event=first')
        lock = self.journal.with_suffix('.log.lock')
        with lock.open('w') as stream:
            fcntl.flock(stream, fcntl.LOCK_EX)
            self.assertEqual(self.log('event=locked').returncode, 0)
        self.assertEqual(len(self.entries()), 1)
        self.journal.unlink()
        target = self.root / 'untouched'
        target.write_text('original')
        self.journal.symlink_to(target)
        self.assertEqual(self.log('event=symlink').returncode, 0)
        self.assertEqual(target.read_text(), 'original')
        self.journal.unlink()
        self.journal.mkdir()
        self.assertEqual(self.log('event=unwritable').returncode, 0)

    def test_concurrent_writers_keep_complete_bounded_records(self):
        jobs = [subprocess.Popen(['sh', str(self.helper), 'log-decision',
                                 'event=concurrent', f'index={i}']) for i in range(20)]
        for job in jobs:
            self.assertEqual(job.wait(timeout=3), 0)
        self.assertTrue(self.entries())
        for line in self.entries():
            self.assertEqual(line.count('event=concurrent'), 1)
            self.assertRegex(line, r'process_state=unavailable$')
        self.assertLessEqual(self.journal.stat().st_size, 32768)

    def backend(self, web=False, observer=True, service=True, repair_code=0, now=100):
        self.script(self.base / 'zigma-free-service', f'''
if [ "$1" = log-decision ];then exec sh "{self.helper}" "$@";fi
if [ "$1" = status ];then exit {0 if service else 1};fi
printf '%s\\n' "$1" >>"{self.root / 'repairs'}"
exit {repair_code}
''')
        self.script(self.base / 'zigma-core-arm', f'''
case "$1" in --check-web) exit {0 if web else 1};;
 --check-health) exit {0 if observer else 1};;esac
exit 2
''')
        text = (SOURCE / 'zigma-mode-backend').read_text()
        text = text.replace("monotime() { awk '{printf \"%.0f\",$1}' /proc/uptime; }",
                            f'monotime() {{ echo {now}; }}')
        begin = text.index('native_health() {')
        end = text.index('stop_local_core() {', begin)
        text = text[:begin] + 'native_health() { return 0; }\n' + text[end:]
        backend = self.root / 'backend'
        self.script(backend, text)
        return subprocess.run(['sh', str(backend), 'web-repair', str(self.base),
                               str(self.runtime), str(self.marker)], timeout=4)

    def test_sustained_failure_records_reason_and_one_repair(self):
        for now in (100, 105, 159):
            self.assertEqual(self.backend(now=now).returncode, 0)
        self.assertFalse((self.root / 'repairs').exists())
        self.assertEqual(self.backend(now=160).returncode, 0)
        history = '\n'.join(self.entries())
        self.assertEqual(history.count('event=web_check_failed'), 4)
        self.assertIn('elapsed_s=60', history)
        self.assertIn('target=repair-web reason=web_unresponsive', history)
        self.assertIn('event=repair_result', history)
        self.assertIn('outcome=success', history)
        self.assertEqual((self.root / 'repairs').read_text(), 'repair-web\n')
        self.assertFalse((self.runtime / 'web.failures').exists())

    def test_http_restart_cooldown_does_not_delay_dead_service(self):
        self.backend(now=100);self.backend(now=160)
        self.backend(now=165);self.backend(now=225)
        history='\n'.join(self.entries())
        self.assertIn('event=restart_deferred reason=web_restart_cooldown',history)
        self.assertEqual((self.root/'repairs').read_text(),'repair-web\n')
        self.backend(service=False,now=226)
        self.assertEqual((self.root/'repairs').read_text(),'repair-web\nrepair\n')
        self.backend(now=280)
        self.assertEqual((self.root/'repairs').read_text(),'repair-web\nrepair\nrepair-web\n')

    def test_good_response_resets_elapsed_grace(self):
        self.backend(now=100);self.backend(now=159,web=True)
        self.backend(now=160);self.backend(now=219)
        self.assertFalse((self.root/'repairs').exists())
        self.backend(now=220)
        self.assertEqual((self.root/'repairs').read_text(),'repair-web\n')

    def test_healthy_checks_are_silent_and_recovery_clears_counter(self):
        self.backend(web=True)
        self.assertEqual(self.entries(), [])
        self.backend()
        self.backend(web=True)
        self.backend()
        self.assertIn('event=web_recovered consecutive_failures=1', '\n'.join(self.entries()))
        self.assertEqual((self.runtime / 'web.failures').read_text(), '1\n')
        self.assertFalse((self.root / 'repairs').exists())

    def test_observer_service_and_failed_repairs_are_distinguishable(self):
        self.backend(observer=False)
        self.backend(service=False, repair_code=7)
        history = '\n'.join(self.entries())
        self.assertIn('target=repair-observer reason=observer_health_failed', history)
        self.assertIn('target=repair reason=service_unhealthy', history)
        self.assertIn('outcome=failed exit_code=7', history)
        self.assertEqual((self.root / 'repairs').read_text(), 'repair-observer\nrepair\n')

    def test_graceful_stop_and_forced_kill_are_distinguishable(self):
        # Execute the production stop function with synthetic process/signal
        # adapters: exercise escalation without signalling any real process.
        begin = self.service_text.index('stop_one() {')
        end = self.service_text.index('stop_own()', begin)
        stop = self.service_text[begin:end]
        for forced in (False, True):
            script = f'''
set -eu
decision() {{ sh "{self.helper}" log-decision source=service "$@"; }}
alive() {{ pid=$$; [ "$stopped" = 0 ]; }}
ticks() {{ echo 123; }}
sleep() {{ :; }}
kill() {{ if [ "$1" = -KILL ] || [ "$forced" = 0 ];then stopped=1;fi; }}
stopped=0;forced={int(forced)}
{stop}
stop_one agent
'''
            subprocess.run(['sh', '-c', script], check=True, timeout=3)
        history = '\n'.join(self.entries())
        self.assertEqual(history.count('event=stop_requested'), 2)
        self.assertEqual(history.count('event=stop_escalated'), 1)
        self.assertEqual(history.count('event=process_stopped'), 2)
        self.assertIn('signal=KILL', history)

    def test_service_check_records_which_identity_failed(self):
        begin = self.service_text.index(' status)\n') + len(' status)\n')
        end = self.service_text.index('  ;;', begin)
        check = self.service_text[begin:end]
        (self.runtime / 'native.identity').write_text('same\n')
        for missing in ('agent', 'observe', 'native'):
            script = f'''
set -eu
ram={self.runtime}
decision() {{ sh "{self.helper}" log-decision source=service "$@"; }}
native_ids() {{ native_key=same; [ "$missing" != native ]; }}
alive() {{ [ "$1" != "$missing" ]; }}
missing={missing}
{check}
'''
            result = subprocess.run(['sh', '-c', script], timeout=3)
            self.assertEqual(result.returncode, 1)
        history = '\n'.join(self.entries())
        for missing in ('agent', 'observe', 'native'):
            self.assertIn(f'event=service_check_failed target={missing} reason=process_identity_unavailable', history)

    def test_logging_does_not_allow_signalling_a_reused_pid(self):
        begin = self.service_text.index('stop_one() {')
        end = self.service_text.index('stop_own()', begin)
        stop = self.service_text[begin:end]
        signals = self.root / 'signals'
        script = f'''
set -eu
decision() {{ changed=1; }}
alive() {{ pid=$$; return 0; }}
ticks() {{ if [ "$changed" = 1 ];then echo 999;else echo 123;fi; }}
kill() {{ echo unsafe >>"{signals}"; }}
changed=0
{stop}
stop_one agent
'''
        result = subprocess.run(['sh', '-c', script], timeout=3)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(signals.exists())


if __name__ == '__main__':
    unittest.main()
