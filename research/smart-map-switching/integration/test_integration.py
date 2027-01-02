"""No device operations. Execute gate hooks with stubbed source bodies."""
import fcntl
import os
from pathlib import Path
import subprocess
import sys
import time
import unittest

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
sys.path.insert(0, str(HERE.parent))
from simulator import PHASES, Refused, SimulatedCrash, example, digest
from coordinator import Fixture
from preview import GATE, SOURCES, patch, preview


@unittest.skipUnless(os.name == "posix", "Requires POSIX flock")
class Integration(unittest.TestCase):
    def setUp(self):
        self.f = Fixture()
        self.addCleanup(self.f.close)

    def shell(self, script):
        return subprocess.run(["sh", "-c", script], cwd=self.f.base,
                              capture_output=True, text=True, timeout=4)

    def hook(self, name):
        # Keep the actual inserted gate and entry call. Replace every
        # hardware-capable body with an echo, never execute a native script.
        original = (REPO/"installer/robot/src"/name).read_text()
        text = preview(name, original)
        if name == "zigma-mode":
            assert 'if ! map_gate_enter;then sleep 1 9>&- 4>&-;continue;fi' in text
            # One fake tick: marker suppresses BOTH backend and direct child.
            tick = text[text.index('while :;do\n if ! map_gate_enter;then'):]
            tick = tick[:tick.index(' if selected;then')]
            tick = tick.replace('sleep 1 9>&- 4>&-;continue', 'exit 75')
            return tick + ' echo backend; echo child; map_gate_leave; break\ndone\n'
        after = text[text.index(GATE)+len(GATE):]
        assert after.startswith("map_gate_enter || exit 75\n")
        return after.splitlines()[0] + "\necho allowed\n"

    def run_hook(self, name):
        return self.shell("base=$PWD\n"+GATE+self.hook(name))

    def test_patch_current_and_shell_syntax(self):
        self.assertEqual(patch(REPO),(HERE/"supervisor-preview.patch").read_text())
        for name in SOURCES:
            original = (REPO/"installer/robot/src"/name).read_text()
            generated = preview(name,original)
            result=subprocess.run(["sh","-n"],input=generated,text=True,capture_output=True)
            self.assertEqual(result.returncode,0,result.stderr)
        self.assertIn("watchdog",patch(REPO))
        self.assertIn("map_gate_leave",patch(REPO))

    def test_normal_all_routes_allowed(self):
        for name in SOURCES:
            result=self.run_hook(name)
            self.assertEqual(result.returncode,0,name)
            self.assertTrue(result.stdout.strip())

    def test_pending_blocks_all_routes_and_same_floor_edit(self):
        with self.assertRaises(SimulatedCrash):
            self.f.switch("up",crash_after="prepared")
        for name in SOURCES:
            result=self.run_hook(name)
            self.assertEqual(result.returncode,75,name)
            self.assertEqual(result.stdout,"")
        with self.assertRaises(Refused):
            self.f.edit_active(example("down","31","edit"))
        self.f.recover()
        for name in SOURCES:
            self.assertEqual(self.run_hook(name).returncode,0)

    def test_full_supervisor_pauses_then_resumes_with_stub_children(self):
        # The complete patched mode script executes against fixture paths.
        # Backend/network/core/service are dummy scripts; no native paths
        # are called, no native process is started or signalled.
        base=self.f.base
        runtime=base/"runtime"
        marker=base/"local-mode.lock"
        marker.touch()
        (base/"firmware-profile.sh").write_text(
            "firmware_wifi_libs=/tmp; firmware_wifi_bin=/tmp\n")
        def stub(name, body):
            p=base/name
            p.write_text("#!/bin/sh\n"+body)
            p.chmod(0o700)
        stub("zigma-mode-backend",'echo "$1" >>"'+str(base/"backend.calls")+'"\n')
        stub("zigma-free-service","exit 0\n")
        for name in ("zigma-network-arm","zigma-core-arm"):
            # No FD4 may leak into long-lived children.
            stub(name, 'if [ -e /proc/$$/fd/4 ];then echo leak;else echo clean;fi >>"'
                 +str(base/"child.calls")+'"\n')
        original=(REPO/"installer/robot/src/zigma-mode").read_text()
        # Abort if fixture ever leaves the supplied base/runtime/marker.
        mode=base/"mode"
        mode.write_text(preview("zigma-mode",original))
        with self.assertRaises(SimulatedCrash):
            self.f.switch("up",crash_after="prepared")
        job=subprocess.Popen(["sh",str(mode),"run","--base",str(base),
                              "--runtime",str(runtime),"--marker",str(marker),
                              "--supervise","0"],stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL)
        try:
            end=time.monotonic()+3
            while not (runtime/"coordinator.identity").exists():
                self.assertIsNone(job.poll())
                self.assertLess(time.monotonic(),end)
                time.sleep(.02)
            time.sleep(.15)
            self.assertFalse((base/"backend.calls").exists())
            self.assertFalse((base/"child.calls").exists())
            self.f.recover()
            end=time.monotonic()+4
            while not (base/"child.calls").exists():
                self.assertIsNone(job.poll())
                self.assertLess(time.monotonic(),end)
                time.sleep(.02)
            end=time.monotonic()+2
            while len((base/"child.calls").read_text().splitlines())<2:
                self.assertLess(time.monotonic(),end)
                time.sleep(.02)
            self.assertEqual((base/"child.calls").read_text().splitlines()[:2],["clean","clean"])
            self.assertIn("prepare-local",(base/"backend.calls").read_text())
        finally:
            job.terminate()
            try: job.wait(timeout=4)
            except subprocess.TimeoutExpired:
                job.kill();job.wait(timeout=2)

    def test_unprovisioned_or_replaced_lock_path_blocks(self):
        self.f.gate.unlink()
        self.assertEqual(self.run_hook("zigma-mode").returncode,75)
        self.f.gate.symlink_to(self.f.owner)
        self.assertEqual(self.run_hook("zigma-free-service").returncode,75)

    def test_gate_blocks_when_exclusive_held(self):
        with self.f.lock(self.f.gate):
            for name in SOURCES:
                self.assertEqual(self.run_hook(name).returncode,75)

    def test_inflight_shared_supervisor_blocks_begin(self):
        before=self.f.model.read()
        with self.f.lock(self.f.gate,fcntl.LOCK_SH):
            # Nested ordinary backend shared access works (no recursive
            # exclusive lock acquisition).
            self.assertEqual(self.run_hook("zigma-mode-backend").returncode,0)
            with self.assertRaises(Refused):
                self.f.switch("up")
        self.assertEqual(self.f.model.read(),before)
        self.assertFalse(self.f.exists())

    def test_concurrent_coordinator_is_refused(self):
        with self.f.lock(self.f.owner):
            with self.assertRaises(Refused): self.f.switch("up")
            with self.assertRaises(Refused): self.f.recover()
        self.assertFalse(self.f.exists())

    def test_full_roundtrip_gate_clears_and_metadata_restored(self):
        b=example("down","31","edited")
        b["parts"]["room_names"]["value"]["1"]="Kitchen"
        self.f.edit_active(b)
        self.f.switch("up"); self.f.switch("down")
        s=self.f.model.read()
        self.assertEqual(self.f.model.get(s,s["active"]),b)
        self.assertFalse(self.f.exists())
        self.assertTrue(s["network"])

    def test_each_bound_crash_recovers(self):
        for phase in ("prepared",*PHASES):
            with self.subTest(phase=phase):
                b=example("down","31",phase)
                self.f.edit_active(b)
                with self.assertRaises(SimulatedCrash):
                    self.f.switch("up",crash_after=phase)
                # New SQLite connection models coordinator restart.
                self.f.model.close()
                from simulator import Simulator
                self.f.model=Simulator(self.f.base/"model.sqlite")
                self.assertEqual(self.run_hook("zigma-mode").returncode,75)
                self.f.recover()
                self.assertFalse(self.f.exists())
                s=self.f.model.read()
                self.assertEqual(s["active"],digest(b))

    def test_unbound_crash_blocks_even_after_owner_releases(self):
        with self.assertRaises(SimulatedCrash):
            self.f.switch("up",crash_after="gate-published")
        self.assertTrue(self.f.exists())
        with self.assertRaises(Refused): self.f.recover()
        with self.assertRaises(Refused): self.f.edit_active(example("down","31","unsafe"))
        self.assertEqual(self.run_hook("zigma-mode-backend").returncode,75)

    def test_model_prepared_before_token_binding_blocks(self):
        with self.assertRaises(SimulatedCrash):
            self.f.switch("up",crash_after="model-prepared")
        self.assertTrue(self.f.exists())
        self.assertIsNotNone(self.f.model.read()["journal"])
        with self.assertRaises(Refused): self.f.recover()

    def test_committed_before_gate_removal_blocks(self):
        with self.assertRaises(SimulatedCrash):
            self.f.switch("up",crash_after="model-committed")
        self.assertTrue(self.f.exists())
        self.assertIsNone(self.f.model.read()["journal"])
        with self.assertRaises(Refused): self.f.recover()

    def test_corrupt_marker_and_symlink_fail_closed(self):
        self.f.pending.write_text("invalid")
        with self.assertRaises(Refused): self.f.recover()
        self.assertEqual(self.run_hook("zigma-free-service").returncode,75)
        self.f.pending.unlink()
        self.f.pending.symlink_to(self.f.base/"missing")
        self.assertEqual(self.run_hook("zigma-mode").returncode,75)

    def test_corrupt_rollback_remains_blocked(self):
        with self.assertRaises(SimulatedCrash):
            self.f.switch("up",crash_after="prepared")
        with self.f.model.write() as s: del s["bundles"][s["active"]]
        with self.assertRaises(Refused): self.f.recover()
        self.assertTrue(self.f.exists())
        self.assertEqual(self.run_hook("zigma-free-service").returncode,75)

    def test_verification_failure_returns_to_source(self):
        with self.assertRaises(Refused):
            self.f.switch("up",corrupt_observation=True)
        self.assertFalse(self.f.exists())
        self.assertEqual(self.f.model.read()["active"],digest(example("down","31")))


if __name__ == "__main__":
    unittest.main()
