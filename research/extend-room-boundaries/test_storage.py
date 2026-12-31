import os,json,pathlib,tempfile,unittest
from dataclasses import replace
from native_rooms import locate_records
from map_guard import Grid
from test_map_guard import room,R,E
from storage import Journal,Storage,Snapshot,SUPPORTED_PAIR
from simulator import FirmwareSimulator,SimulatedCrash

NOW=1000.
CLOCK=lambda:NOW
def native(p): return tuple((x,-y) for x,y in p)

class StorageTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.path=pathlib.Path(self.temp.name)/"journal.db"
        self.j=Journal(self.path)
        self.state=Snapshot("31","gen1",1,NOW,True,True,True,SUPPORTED_PAIR,
            Grid(10,10,(0,0),1.,(0,)*100),
            (room(7,R),room(8,((6,6),(8,6),(8,8),(6,8)))),("room-names","schedules"))
        self.sim=FirmwareSimulator(self.state,clock=CLOCK)
        self.s=Storage(self.j,self.sim,clock=CLOCK)

    def tearDown(self):
        self.sim.close()
        self.j.close()
        self.temp.cleanup()

    def plan(self):
        return self.s.preview(7,native(E)).operation_id

    def confirm(self,op):
        return self.s.confirm(op,confirmation="EXTEND ROOM")

    def test_confirm_success_and_restart(self):
        op=self.plan()
        self.assertEqual(self.sim.attempts,0)
        self.assertEqual(self.confirm(op),"VERIFIED_SIM")
        self.assertEqual(self.j.backup_count(),1)
        self.assertEqual(self.sim.state.rooms[0].points,native(E))
        self.assertEqual(self.sim.state.rooms[1:],self.state.rooms[1:])
        self.assertEqual(self.sim.state.metadata,self.state.metadata)
        self.assertEqual(self.sim.restart_simulated().rooms[0].points,native(E))
        self.assertEqual(self.confirm(op),"VERIFIED_SIM")
        self.assertEqual(self.sim.attempts,1)

    def test_firmware_reopen_real_disk(self):
        path=pathlib.Path(self.temp.name)/"sim-firmware.db"
        sim=FirmwareSimulator(self.state,clock=CLOCK,state_path=path)
        s=Storage(self.j,sim,CLOCK)
        plan=s.preview(7,native(E))
        self.assertEqual(s.confirm(plan.operation_id,confirmation="EXTEND ROOM"),"VERIFIED_SIM")
        reopened=FirmwareSimulator(self.state,clock=CLOCK,state_path=path)
        self.assertEqual(reopened.state.rooms[0].points,native(E))
        self.assertEqual(reopened.state.metadata,self.state.metadata)
        self.assertEqual(reopened.state.rooms[1:],self.state.rooms[1:])

    def test_confirmation_required(self):
        op=self.plan()
        with self.assertRaises(ValueError): self.s.confirm(op,confirmation="yes")
        self.assertEqual(self.sim.attempts,0)

    def test_context_changed(self):
        for changed in [replace(self.state,map_id="32"),replace(self.state,generation="gen2"),
                        replace(self.state,metadata=("different",)),
                        replace(self.state,grid=replace(self.state.grid,walls=(((1,1),(2,2)),))),
                        replace(self.state,idle=False),replace(self.state,error_free=False),
                        replace(self.state,observed_at=NOW-20),replace(self.state,fresh=False),
                        replace(self.state,firmware=("wrong","pair"))]:
            self.sim.state=self.state
            op=self.plan()
            self.sim.state=changed
            self.assertEqual(self.confirm(op),"STALE")
        self.assertEqual(self.sim.attempts,0)
        self.assertEqual(self.j.backup_count(),0)

    def test_second_preview_stale_after_first_save(self):
        a,b=self.plan(),self.plan()
        self.assertEqual(self.confirm(a),"VERIFIED_SIM")
        self.assertEqual(self.confirm(b),"STALE")
        self.assertEqual(self.sim.attempts,1)
        self.assertEqual(self.j.backup_count(),1)

    def test_bad_geometry_refused(self):
        with self.assertRaises(ValueError): self.s.preview(7,native(((2,2),(11,2),(11,4),(2,4))))
        self.assertEqual(self.sim.attempts,0)

    def test_confirmed_rejection_allows_new_operation(self):
        self.sim.fault="reject"
        op=self.plan()
        self.assertEqual(self.confirm(op),"REJECTED")
        self.assertEqual(self.confirm(op),"REJECTED")
        self.assertEqual(self.sim.attempts,1)
        self.sim.fault=None
        self.assertEqual(self.confirm(self.plan()),"VERIFIED_SIM")
        self.assertEqual(self.j.backup_count(),1)  # identical backup deduplicated
        self.assertEqual(self.sim.attempts,2)

    def test_backup_corruption_blocks_before_dispatch(self):
        self.sim.fault="reject"
        self.assertEqual(self.confirm(self.plan()),"REJECTED")
        self.j.db.execute("UPDATE backups SET payload=?",(b"corrupt",))
        self.sim.fault=None
        self.assertEqual(self.confirm(self.plan()),"REJECTED")
        self.assertEqual(self.sim.attempts,1)

    def test_unconfirmed_scenarios(self):
        for fault in ("timeout_before","timeout_after","wrong_id","ack_no_change",
                      "wrong_map","wrong_generation","stale_readback","persist_fail",
                      "metadata_change","other_room_change"):
            with self.subTest(fault=fault),tempfile.TemporaryDirectory() as d:
                j=Journal(pathlib.Path(d)/"j.db")
                sim=FirmwareSimulator(self.state,fault,clock=CLOCK)
                store=Storage(j,sim,CLOCK)
                op=store.preview(7,native(E)).operation_id
                other=store.preview(7,native(E)).operation_id
                self.assertEqual(store.confirm(op,confirmation="EXTEND ROOM"),"UNCERTAIN")
                self.assertEqual(store.confirm(op,confirmation="EXTEND ROOM"),"UNCERTAIN")
                self.assertEqual(store.confirm(other,confirmation="EXTEND ROOM"),"BLOCKED_PENDING")
                self.assertEqual(sim.attempts,1)
                sim.close()
                j.close()

    def test_crash_reopen_never_redispatches(self):
        for fault in ("crash_before","crash_after"):
            with self.subTest(fault=fault),tempfile.TemporaryDirectory() as d:
                path=pathlib.Path(d)/"j.db"
                j=Journal(path)
                sim=FirmwareSimulator(self.state,fault,CLOCK)
                s=Storage(j,sim,CLOCK)
                op=s.preview(7,native(E)).operation_id
                other=s.preview(7,native(E)).operation_id
                with self.assertRaises(SimulatedCrash): s.confirm(op,confirmation="EXTEND ROOM")
                j.close()
                j=Journal(path);s=Storage(j,sim,CLOCK)
                self.assertEqual(s.confirm(op,confirmation="EXTEND ROOM"),"DISPATCHING")
                self.assertEqual(s.confirm(other,confirmation="EXTEND ROOM"),"BLOCKED_PENDING")
                self.assertEqual(sim.attempts,1)
                sim.close()
                j.close()

    def test_no_live_adapter(self):
        with self.assertRaises(TypeError): Storage(self.j,object(),CLOCK)

    @unittest.skipUnless(os.environ.get("ZIGMA_OFFLINE_FIXTURES"),"Private fixtures not bundled")
    def test_real_room7_simulated_transaction(self):
        p=pathlib.Path(os.environ["ZIGMA_OFFLINE_FIXTURES"])
        original=(p/"MAP_31").read_bytes()
        snap=json.loads((p/"record-spatial.json").read_text(encoding="utf-8-sig"))
        _,rooms=locate_records(original,snap)
        sf=replace(self.state,rooms=rooms,grid=Grid.from_snapshot(snap))
        sim=FirmwareSimulator(sf,clock=CLOCK)
        s=Storage(self.j,sim,CLOCK)
        r=next(r for r in rooms if r.id==7)
        candidate=tuple((x,y+.6 if i in (0,1,2,3,4) else y) for i,(x,y) in enumerate(r.points))
        plan=s.preview(7,candidate)
        self.assertAlmostEqual(plan.added_m2,1.515,places=3)
        self.assertEqual(s.confirm(plan.operation_id,confirmation="EXTEND ROOM"),"VERIFIED_SIM")
        self.assertEqual(sim.restart_simulated().rooms[2].points,plan.points)
        self.assertEqual((p/"MAP_31").read_bytes(),original)
        sim.close()

if __name__=="__main__": unittest.main(verbosity=2)
