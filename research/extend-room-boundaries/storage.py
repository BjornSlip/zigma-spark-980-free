"""Offline storage transaction reference. Only accepts the included simulator.

No robot adapter, network access, IPC or MAP-file writer exists in this module.
A journal on the local computer records intent before simulated dispatch. An
uncertain operation blocks further edits, including after process restart.
"""
from contextlib import contextmanager
from dataclasses import dataclass, replace, asdict
import hashlib
import json
import sqlite3
import time
import uuid
from native_rooms import Room, replace_geometry
from map_guard import Grid, assess_extension

SUPPORTED_PAIR = (
    "8084000b686d071f8f0590448087ff88d71deee3e55e772c86d41f27d704516c",
    "1b2751efd2a4d5afc208fce099401d90c581f0cec41cfe440e9a39d519ece664",
)
MAX_AGE = 10.0  # simulator policy, not validated native timing


def encode(obj):
    return json.dumps(obj, sort_keys=True, separators=(",", ":"), allow_nan=False).encode()


def sha(data):
    return hashlib.sha256(data).hexdigest()


@dataclass(frozen=True)
class Snapshot:
    map_id: str
    generation: str
    sequence: int
    observed_at: float
    idle: bool
    error_free: bool
    fresh: bool
    firmware: tuple
    grid: Grid
    rooms: tuple
    metadata: tuple = ()  # opaque application names/schedules for simulator

    def document(self):
        return {"map_id": self.map_id, "firmware": self.firmware,
                "generation": self.generation, "grid": asdict(self.grid),
                "rooms": [r.raw.hex() for r in self.rooms],
                "metadata": self.metadata}

    @property
    def binding(self):
        return sha(encode(self.document()))

    @property
    def content_digest(self):
        d = self.document()
        del d["generation"]
        return sha(encode(d))


def snapshot_from_document(d, *, sequence=0, observed_at=0., idle=True,
                           error_free=True, fresh=True):
    """Reconstruct the complete modeled map from a serialized local envelope."""
    def freeze(v):
        return tuple(freeze(x) for x in v) if isinstance(v,list) else v
    grid=Grid(**{k:freeze(v) for k,v in d["grid"].items()})
    return Snapshot(d["map_id"],d["generation"],sequence,observed_at,idle,
                    error_free,fresh,tuple(d["firmware"]),grid,
                    tuple(Room(bytes.fromhex(r)) for r in d["rooms"]),
                    freeze(d["metadata"]))


def eligible(s, now):
    return (s.firmware == SUPPORTED_PAIR and bool(s.map_id) and
            bool(s.generation) and s.fresh and s.idle and s.error_free and
            0 <= now-s.observed_at <= MAX_AGE)


@dataclass(frozen=True)
class Plan:
    operation_id: str
    binding: str
    room_id: int
    points: tuple
    added_m2: float


@dataclass(frozen=True)
class Reply:
    operation_id: str
    outcome: str  # acknowledged / rejected_before_dispatch / uncertain


@contextmanager
def immediate(db):
    db.execute("BEGIN IMMEDIATE")
    try:
        yield
    except BaseException:
        db.rollback()
        raise
    else:
        db.commit()


class Journal:
    def __init__(self, path):
        self.db = sqlite3.connect(path, isolation_level=None, timeout=5)
        self.db.execute("PRAGMA journal_mode=WAL")
        self.db.execute("PRAGMA synchronous=FULL")
        self.db.executescript("""
        CREATE TABLE IF NOT EXISTS operations (
          id TEXT PRIMARY KEY, phase TEXT NOT NULL, plan BLOB NOT NULL,
          backup_hash TEXT, expected_hash TEXT, detail TEXT NOT NULL
        );
        CREATE TABLE IF NOT EXISTS backups (
          hash TEXT PRIMARY KEY, payload BLOB NOT NULL
        );
        """)
        self.db.execute("PRAGMA foreign_keys=ON")

    def close(self):
        self.db.close()

    def phase(self, op):
        row = self.db.execute("SELECT phase,detail FROM operations WHERE id=?",(op,)).fetchone()
        if row is None:
            raise ValueError("Unknown operation")
        return row

    def finish(self, op, phase, detail):
        with immediate(self.db):
            row=self.db.execute("SELECT phase FROM operations WHERE id=?",(op,)).fetchone()
            if row is None or row[0]!="DISPATCHING":
                raise RuntimeError("Unexpected journal state")
            self.db.execute("UPDATE operations SET phase=?,detail=? WHERE id=?",(phase,detail,op))
        return phase

    def verified_backup(self, snapshot):
        """Exact, locally restorable simulation-state envelope, never a native MAP backup."""
        payload = encode(snapshot.document())
        key = sha(payload)
        self.db.execute("INSERT OR IGNORE INTO backups VALUES (?,?)",(key,payload))
        stored = self.db.execute("SELECT payload FROM backups WHERE hash=?",(key,)).fetchone()[0]
        if sha(stored)!=key or stored!=payload:
            raise ValueError("Backup integrity failure")
        # Deserialize every native record and verify map binding.
        d=json.loads(stored)
        reconstructed=snapshot_from_document(d)
        if reconstructed.binding!=snapshot.binding or reconstructed.rooms!=snapshot.rooms:
            raise ValueError("Backup reconstruction failure")
        return key

    def backup_count(self):
        return self.db.execute("SELECT count(*) FROM backups").fetchone()[0]


class Storage:
    """Controller with explicit confirmation; live backend deliberately absent."""
    def __init__(self, journal, simulator, clock=time.time):
        from simulator import FirmwareSimulator
        if type(simulator) is not FirmwareSimulator:
            raise TypeError("Only the offline FirmwareSimulator is supported")
        self.journal=journal
        self.sim=simulator
        self.clock=clock

    def preview(self, room_id, points):
        with self.sim.lock:
            s=self.sim.read()
            if not eligible(s,self.clock()):
                raise ValueError("Unsupported, busy or stale context")
            points=tuple(tuple(p) for p in points)
            verdict=assess_extension(s.grid,s.rooms,room_id,points)
            if not verdict.permitted:
                raise ValueError("Geometry rejected: "+",".join(verdict.reasons))
            # Bind to the actual float32 points to be stored, not input doubles.
            updated=replace_geometry(s.rooms,room_id,points)
            canonical=next(r.points for r in updated if r.id==room_id)
            plan=Plan(uuid.uuid4().hex,s.binding,room_id,canonical,verdict.added_m2)
            with immediate(self.journal.db):
                self.journal.db.execute(
                    "INSERT INTO operations VALUES (?,'PREPARED',?,NULL,NULL,'')",
                    (plan.operation_id,encode(asdict(plan))))
            return plan

    def confirm(self, op_id, *, confirmation):
        if confirmation!="EXTEND ROOM":
            raise ValueError("Explicit confirmation required")
        j=self.journal
        with self.sim.lock:
            # Atomically claim this operation, verify fresh context, make the
            # backup and commit dispatch intent before the simulated send.
            with immediate(j.db):
                row=j.db.execute("SELECT phase,plan FROM operations WHERE id=?",(op_id,)).fetchone()
                if row is None:
                    raise ValueError("Unknown operation")
                phase,raw=row
                if phase!="PREPARED":
                    return phase  # repeated call never sends again
                if j.db.execute("SELECT 1 FROM operations WHERE phase IN ('DISPATCHING','UNCERTAIN') LIMIT 1").fetchone():
                    return "BLOCKED_PENDING"
                d=json.loads(raw)
                try:
                    current=self.sim.read()
                    if not eligible(current,self.clock()) or current.binding!=d["binding"]:
                        j.db.execute("UPDATE operations SET phase='STALE',detail='Context changed' WHERE id=?",(op_id,))
                        return "STALE"
                    points=tuple(tuple(p) for p in d["points"])
                    verdict=assess_extension(current.grid,current.rooms,d["room_id"],points)
                    if not verdict.permitted:
                        raise ValueError("Geometry no longer valid")
                    new=replace_geometry(current.rooms,d["room_id"],points)
                    expected=replace(current,rooms=new)
                    backup=j.verified_backup(current)
                    j.db.execute("UPDATE operations SET phase='DISPATCHING',backup_hash=?,expected_hash=? WHERE id=?",
                                 (backup,expected.content_digest,op_id))
                except Exception as e:
                    # No dispatch intent was committed; safe pre-dispatch failure.
                    j.db.execute("UPDATE operations SET phase='REJECTED',detail=? WHERE id=?",
                                 (type(e).__name__+": "+str(e),op_id))
                    return "REJECTED"
            # From here, ambiguity must block other edits; never retry the save.
            try:
                reply=self.sim.dispatch(op_id,current.binding,new)
                if reply.operation_id!=op_id:
                    return j.finish(op_id,"UNCERTAIN","Uncorrelated acknowledgement")
                if reply.outcome=="rejected_before_dispatch":
                    return j.finish(op_id,"REJECTED","Confirmed pre-dispatch rejection")
                if reply.outcome!="acknowledged":
                    return j.finish(op_id,"UNCERTAIN","Delivery not confirmed")
                actual=self.sim.read()
                if (not eligible(actual,self.clock()) or actual.generation!=current.generation
                    or actual.sequence<=current.sequence or actual.binding!=expected.binding):
                    return j.finish(op_id,"UNCERTAIN","Fresh same-map full readback mismatch")
                # Simulator can independently reload from its persisted state.
                # This is NOT a native persistence or reboot verification.
                if self.sim.persisted_digest()!=expected.content_digest:
                    return j.finish(op_id,"UNCERTAIN","Persisted simulation state mismatch")
                return j.finish(op_id,"VERIFIED_SIM","Matched correlated reply, readback and simulated persistence")
            except Exception as e:
                return j.finish(op_id,"UNCERTAIN","Failure after intent: "+type(e).__name__)
