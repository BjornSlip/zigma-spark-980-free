import copy
import tempfile
import unittest
from pathlib import Path
from simulator import Simulator, Refused, SimulatedCrash, PHASES, example, digest


class SwitchingTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name)/"model.sqlite"
        self.sim = Simulator(self.path)
        self.down = example("down", "31")
        self.up = example("up", "32")
        self.sim.initialize([self.down, self.up], "down")

    def tearDown(self):
        self.sim.close()
        self.tmp.cleanup()

    def reopen(self):
        self.sim.close()
        self.sim = Simulator(self.path)

    def test_roundtrip_all_parts_and_immutable_master(self):
        edited = example("down", "31", "new zone")
        edited["parts"]["room_names"]["value"]["1"] = "Kitchen"
        edited["parts"]["walls"]["value"] = [[3, 5]]
        edited["parts"]["room_settings"]["value"]["1"]["mop"] = True
        self.sim.edit_active(edited)
        self.sim.switch("up")
        self.reopen()
        self.sim.switch("down")
        s = self.sim.read()
        self.assertEqual(self.sim.get(s,s["active"]), edited)
        self.assertEqual(self.sim.get(s,s["maps"]["down"]["master"]), self.down)
        self.assertTrue(s["network"])

    def test_dry_run_unchanged(self):
        before = self.sim.read()
        self.assertEqual(self.sim.plan("up")["target"], digest(self.up))
        self.assertEqual(self.sim.read(), before)

    def test_aborted_atomic_update(self):
        before=self.sim.read()
        with self.assertRaises(RuntimeError):
            with self.sim.write() as s:
                s["active"]="not committed"
                raise RuntimeError("interrupted before commit")
        self.reopen()
        self.assertEqual(self.sim.read(),before)

    def test_same_map_refused(self):
        with self.assertRaises(Refused):
            self.sim.begin("down")

    def test_unknown_target(self):
        with self.assertRaises(Refused):
            self.sim.begin("unknown")

    def test_experimental_off(self):
        with self.sim.write() as s: s["experimental"] = False
        with self.assertRaises(Refused): self.sim.begin("up")

    def test_busy_or_unhealthy(self):
        for key in ("idle", "healthy", "network"):
            with self.sim.write() as s: s[key] = False
            with self.assertRaises(Refused): self.sim.begin("up")
            with self.sim.write() as s: s[key] = True

    def test_missing_part_rejected(self):
        b=copy.deepcopy(self.down)
        del b["parts"]["no_go"]
        with self.assertRaises(Refused): self.sim.edit_active(b)

    def test_empty_zone_is_valid(self):
        b=copy.deepcopy(self.down)
        b["parts"]["no_go"]["value"]=[]
        self.sim.edit_active(b)
        self.sim.switch("up"); self.sim.switch("down")
        s=self.sim.read()
        self.assertEqual(self.sim.get(s,s["active"]),b)

    def test_wrong_map_part_rejected(self):
        b=copy.deepcopy(self.down)
        b["parts"]["walls"]["logical"]="up"
        with self.assertRaises(Refused): self.sim.edit_active(b)

    def test_invalid_latest_requires_explicit_fallback(self):
        with self.sim.write() as s: s["maps"]["up"]["latest"]="missing"
        with self.assertRaises(Refused): self.sim.plan("up")
        self.assertIn("verified master", self.sim.switch("up",allow_master_fallback=True))

    def test_corrupt_master_blocks_fallback(self):
        with self.sim.write() as s:
            s["maps"]["up"]["latest"]="missing"
            s["bundles"][digest(self.up)]["parts"]["rooms"]["value"]=[]
        with self.assertRaises(Refused): self.sim.begin("up",True)

    def test_dedup_without_timestamp_selection(self):
        self.sim.switch("up"); self.sim.switch("down")
        self.assertEqual(len(self.sim.read()["bundles"]),2)

    def test_concurrent_switch_and_edit_refused(self):
        self.sim.begin("up")
        other=Simulator(self.path)
        try:
            with self.assertRaises(Refused): other.begin("up")
            with self.assertRaises(Refused): other.edit_active(self.down)
        finally: other.close()

    def test_wrong_token_and_wrong_phase(self):
        token=self.sim.begin("up")
        with self.assertRaises(Refused): self.sim.advance("wrong","quiesced")
        with self.assertRaises(Refused): self.sim.advance(token,"mcu_held")
        with self.assertRaises(Refused): self.sim.commit(token)

    def test_all_crash_checkpoints(self):
        for phase in ("prepared",*PHASES):
            with self.subTest(phase=phase):
                edited=example("down","31",phase)
                self.sim.edit_active(edited)
                with self.assertRaises(SimulatedCrash):
                    self.sim.switch("up",crash_after=phase)
                self.reopen()
                s=self.sim.read()
                self.assertTrue(s["requests_blocked"])
                self.assertTrue(s["supervisor_paused"])
                self.assertTrue(s["network"])
                self.assertTrue(self.sim.recover())
                s=self.sim.read()
                self.assertEqual(self.sim.get(s,s["active"]),edited)
                self.assertIsNone(s["journal"])
                self.assertFalse(s["requests_blocked"])
                self.assertEqual(s["maps"]["down"]["latest"],digest(self.down))
                self.assertFalse(self.sim.recover())

    def test_verification_failure_rollback(self):
        with self.assertRaises(Refused): self.sim.switch("up",corrupt_observation=True)
        s=self.sim.read()
        self.assertEqual(s["active"],digest(self.down))
        self.assertIn("rolled_back",s["events"])
        self.assertIsNone(s["journal"])

    def test_unrecoverable_source_stays_blocked(self):
        self.sim.begin("up")
        with self.sim.write() as s: del s["bundles"][digest(self.down)]
        self.assertFalse(self.sim.recover())
        s=self.sim.read()
        self.assertTrue(s["requests_blocked"])
        self.assertIsNotNone(s["journal"])
        self.assertEqual(s["state"],"map_switch_recovery")

    def test_commit_recheck(self):
        token=self.sim.begin("up")
        for p in PHASES: self.sim.advance(token,p)
        with self.sim.write() as s: s["observed"]="unexpected"
        with self.assertRaises(Refused): self.sim.commit(token)
        self.assertTrue(self.sim.recover())

    def test_two_logical_maps_same_native_slot(self):
        p=Path(self.tmp.name)/"same.sqlite"
        other=Simulator(p)
        try:
            a=example("a","31"); b=example("b","31")
            other.initialize([a,b],"a")
            other.switch("b")
            self.assertEqual(other.read()["active"],digest(b))
        finally: other.close()

    def test_unhealthy_recovery_does_not_claim_local(self):
        self.sim.begin("up")
        with self.sim.write() as s: s["healthy"]=False
        self.assertTrue(self.sim.recover())
        self.assertEqual(self.sim.read()["state"],"local_unavailable")
        self.assertTrue(self.sim.read()["requests_blocked"])
        with self.assertRaises(Refused): self.sim.edit_active(self.down)
        with self.assertRaises(Refused): self.sim.begin("up")


if __name__ == "__main__":
    unittest.main()
