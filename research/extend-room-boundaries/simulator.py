"""Local simulated app-coordinated storage; no native transport."""
from dataclasses import replace
from contextlib import closing
import threading
import time
import json
import sqlite3
import tempfile
from pathlib import Path
from storage import Reply, encode, snapshot_from_document

class SimulatedCrash(BaseException):
    pass

class FirmwareSimulator:
    def __init__(self, snapshot, fault=None, clock=time.time, state_path=None):
        self._temp=tempfile.TemporaryDirectory() if state_path is None else None
        self.state_path=Path(self._temp.name)/"firmware.db" if self._temp else Path(state_path)
        with closing(sqlite3.connect(self.state_path)) as db, db:
            db.execute("PRAGMA synchronous=FULL")
            db.execute("CREATE TABLE IF NOT EXISTS state (id INTEGER PRIMARY KEY, payload BLOB NOT NULL)")
            row=db.execute("SELECT payload FROM state WHERE id=1").fetchone()
            if row is None:
                db.execute("INSERT INTO state VALUES (1,?)",(encode(snapshot.document()),))
        self.state=snapshot if row is None else snapshot_from_document(json.loads(row[0]),observed_at=clock())
        self.fault=fault
        self.clock=clock
        self.lock=threading.RLock()
        self.attempts=0

    def close(self):
        if self._temp is not None:
            self._temp.cleanup()

    def read(self):
        if self.fault=="stale_readback" and self.attempts:
            return replace(self.state,fresh=False)
        return self.state

    def dispatch(self, op_id, expected_binding, rooms):
        # "attempts" counts calls, not successful writes.
        self.attempts+=1
        if expected_binding!=self.state.binding or self.fault=="reject":
            return Reply(op_id,"rejected_before_dispatch")
        if self.fault=="timeout_before":
            raise TimeoutError()
        if self.fault=="crash_before":
            raise SimulatedCrash()
        if self.fault=="ack_no_change":
            return Reply(op_id,"acknowledged")
        self.state=replace(self.state,rooms=rooms,sequence=self.state.sequence+1,
                           observed_at=self.clock())
        if self.fault=="wrong_map":
            self.state=replace(self.state,map_id="another-map")
        if self.fault=="wrong_generation":
            self.state=replace(self.state,generation="another-generation")
        if self.fault=="metadata_change":
            self.state=replace(self.state,metadata=("unexpected",))
        if self.fault=="other_room_change":
            self.state=replace(self.state,rooms=self.state.rooms[:-1])
        if self.fault!="persist_fail":
            with closing(sqlite3.connect(self.state_path)) as db, db:
                db.execute("PRAGMA synchronous=FULL")
                db.execute("UPDATE state SET payload=? WHERE id=1",(encode(self.state.document()),))
        if self.fault=="crash_after":
            raise SimulatedCrash()
        if self.fault=="timeout_after":
            raise TimeoutError()
        if self.fault=="wrong_id":
            return Reply("wrong-id","acknowledged")
        return Reply(op_id,"acknowledged")

    def stored_snapshot(self):
        # Independent connection to the simulated firmware database.
        with closing(sqlite3.connect(self.state_path)) as db, db:
            row=db.execute("SELECT payload FROM state WHERE id=1").fetchone()
        return snapshot_from_document(json.loads(row[0]),observed_at=self.clock())

    def persisted_digest(self):
        return self.stored_snapshot().content_digest

    def restart_simulated(self):
        with self.lock:
            self.state=replace(self.stored_snapshot(),generation="sim-restart",
                               sequence=0,observed_at=self.clock())
            return self.state
