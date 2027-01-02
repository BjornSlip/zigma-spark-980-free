"""Issue #85: offline-only state-machine model. No real robot adapter."""
from __future__ import annotations

import base64
import hashlib
import json
import sqlite3
import tempfile
import uuid
from contextlib import contextmanager
from pathlib import Path

PHASES = ("quiesced", "mcu_held", "ipc_cleared", "map_installed",
          "mcu_released", "native_started", "free_started", "verified")
PARTS = {"native_map", "native_index", "rooms", "room_names", "walls",
         "no_go", "room_settings", "clean_order"}
# Synthetic IDs only. Native slot and logical floor identity are independent.
PROCESSES = ("navigation", "app", "core", "observer", "agent")


class Refused(Exception):
    pass


class SimulatedCrash(Exception):
    pass


def canonical(obj):
    return json.dumps(obj, sort_keys=True, separators=(",", ":"), allow_nan=False)


def digest(obj):
    return hashlib.sha256(canonical(obj).encode()).hexdigest()


def bundle(logical, slot, map_bytes, index_bytes, **metadata):
    """Opaque binary parts + explicit metadata, bound to logical map and slot."""
    parts = {k: {"logical": logical, "slot": slot, "value": v}
             for k, v in metadata.items()}
    for k, raw in (("native_map", map_bytes), ("native_index", index_bytes)):
        parts[k] = {"logical": logical, "slot": slot,
                    "value": base64.b64encode(raw).decode("ascii")}
    result = {"logical": logical, "slot": slot, "parts": parts}
    validate(result)
    return result


def validate(b):
    if not isinstance(b, dict) or set(b) != {"logical", "slot", "parts"}:
        raise Refused("invalid bundle")
    if not all(isinstance(b[k], str) and b[k] for k in ("logical", "slot")):
        raise Refused("missing identity")
    parts = b["parts"]
    if not isinstance(parts, dict) or set(parts) != PARTS:
        raise Refused("incomplete bundle; empty is distinct from missing")
    for p in parts.values():
        if not isinstance(p, dict) or set(p) != {"logical", "slot", "value"}:
            raise Refused("malformed part")
        if (p["logical"], p["slot"]) != (b["logical"], b["slot"]):
            raise Refused("mixed map identities")
        if p["value"] is None:
            raise Refused("unknown part")
    for name in ("native_map", "native_index"):
        try:
            if not base64.b64decode(parts[name]["value"], validate=True):
                raise ValueError()
        except (ValueError, TypeError) as exc:
            raise Refused("invalid binary part") from exc
    for name, kind in (("rooms", list), ("room_names", dict), ("walls", list),
                       ("no_go", list), ("room_settings", dict), ("clean_order", list)):
        if not isinstance(parts[name]["value"], kind):
            raise Refused("invalid metadata type")
    try:
        canonical(b)
    except (ValueError, TypeError) as exc:
        raise Refused("invalid metadata encoding") from exc


class Simulator:
    """SQLite stores ONLY synthetic fixture state. Each checkpoint is atomic.

    No subprocess, network, GPIO, IPC, /proc, /root or device access exists.
    Reopening a database models a new coordinator after a crash.
    """
    def __init__(self, path):
        self.db = sqlite3.connect(path, isolation_level=None, timeout=2)
        self.db.execute("PRAGMA synchronous=FULL")
        self.db.execute("CREATE TABLE IF NOT EXISTS model (id INTEGER PRIMARY KEY CHECK(id=1), body TEXT NOT NULL)")

    def close(self):
        self.db.close()

    def read(self):
        row = self.db.execute("SELECT body FROM model WHERE id=1").fetchone()
        if row is None:
            raise Refused("not initialized")
        return json.loads(row[0])

    @contextmanager
    def write(self):
        self.db.execute("BEGIN IMMEDIATE")
        try:
            s = self.read()
            yield s
            self.db.execute("UPDATE model SET body=? WHERE id=1", (canonical(s),))
            self.db.execute("COMMIT")
        except BaseException:
            self.db.execute("ROLLBACK")
            raise

    @staticmethod
    def put(s, b):
        validate(b)
        key = digest(b)
        s["bundles"][key] = json.loads(canonical(b))
        return key

    @staticmethod
    def get(s, key, logical=None):
        b = s["bundles"].get(key)
        if b is None or digest(b) != key:
            raise Refused("bundle missing or checksum mismatch")
        validate(b)
        if logical is not None and b["logical"] != logical:
            raise Refused("wrong logical map")
        return b

    def initialize(self, masters, active):
        s = {"bundles": {}, "maps": {}, "journal": None, "events": [],
             "experimental": True, "idle": True, "healthy": True,
             "state": "local", "requests_blocked": False, "supervisor_paused": False,
             "mcu_held": False, "ipc_generation": 0, "network": True,
             "processes": {p: True for p in PROCESSES}}
        for b in masters:
            key = self.put(s, b)
            logical = b["logical"]
            if logical in s["maps"]:
                raise Refused("duplicate logical map")
            s["maps"][logical] = {"master": key, "latest": key}
        if active not in s["maps"]:
            raise Refused("unknown active map")
        s["active"] = s["maps"][active]["master"]
        s["observed"] = s["active"]
        self.db.execute("INSERT INTO model VALUES(1,?)", (canonical(s),))

    def edit_active(self, replacement):
        with self.write() as s:
            if (s["journal"] or s["requests_blocked"] or s["state"] != "local"
                    or not s["healthy"] or not s["network"] or not s["idle"]):
                raise Refused("transition pending or robot unavailable")
            current = self.get(s, s["active"])
            if (replacement["logical"], replacement["slot"]) != (current["logical"], current["slot"]):
                raise Refused("unexpected active map identity")
            s["active"] = s["observed"] = self.put(s, replacement)

    def plan(self, target, allow_master_fallback=False):
        return self._plan(self.read(), target, allow_master_fallback)

    def _plan(self, s, target, allow_fallback):
        if (s["journal"] or s["requests_blocked"] or s["supervisor_paused"] or s["state"] != "local"
                or not s["experimental"] or not s["idle"] or not s["healthy"]
                or not s["network"] or s["mcu_held"] or not all(s["processes"].values())):
            raise Refused("preflight failed; no transition permitted")
        source = self.get(s, s["active"])
        if s["observed"] != s["active"] or source["logical"] not in s["maps"]:
            raise Refused("active state not verified")
        if target == source["logical"] or target not in s["maps"]:
            raise Refused("target must be a different known logical map")
        entry = s["maps"][target]
        selected = entry["latest"]
        reason = None
        try:
            self.get(s, selected, target)
        except Refused:
            if not allow_fallback:
                raise Refused("latest state invalid; explicit master fallback required")
            selected = entry["master"]
            self.get(s, selected, target)
            reason = "latest invalid; using verified master"
        return {"source": s["active"], "source_logical": source["logical"],
                "target": selected, "target_logical": target, "fallback": reason,
                "phases": list(PHASES)}

    def begin(self, target, allow_master_fallback=False):
        with self.write() as s:
            plan = self._plan(s, target, allow_master_fallback)
            token = uuid.uuid4().hex
            # Durable journal BEFORE simulated effects. Outgoing digest is pinned.
            s["journal"] = {**plan, "token": token, "stage": "prepared"}
            s["requests_blocked"] = s["supervisor_paused"] = True
            s["state"] = "map_switch_preparing"
            s["events"].append("prepared")
        return token

    def advance(self, token, phase, corrupt_observation=False):
        with self.write() as s:
            j = s["journal"]
            if not j or j["token"] != token:
                raise Refused("lost transition ownership")
            self.get(s, j["source"], j["source_logical"])
            self.get(s, j["target"], j["target_logical"])
            expected = ("prepared", *PHASES)[PHASES.index(phase)]
            if j["stage"] != expected:
                raise Refused("out-of-order transition")
            s["state"] = "map_switch_in_progress"
            # Effects below are only model assignments, NOT real operation ordering.
            if phase == "quiesced":
                s["processes"] = {p: False for p in PROCESSES}
            elif phase == "mcu_held":
                s["mcu_held"] = True
            elif phase == "ipc_cleared":
                s["ipc_generation"] += 1
            elif phase == "map_installed":
                s["active"] = j["target"]
                s["observed"] = None
            elif phase == "mcu_released":
                s["mcu_held"] = False
            elif phase == "native_started":
                for p in ("app", "navigation"):
                    s["processes"][p] = True
            elif phase == "free_started":
                for p in ("core", "observer", "agent"):
                    s["processes"][p] = True
                s["observed"] = "wrong" if corrupt_observation else s["active"]
            elif phase == "verified":
                if (s["observed"] != j["target"] or s["active"] != j["target"]
                        or s["mcu_held"] or not all(s["processes"].values())
                        or not s["network"] or not s["healthy"]):
                    raise Refused("target verification failed")
                s["state"] = "map_switch_verifying"
            j["stage"] = phase
            s["events"].append(phase)

    def commit(self, token):
        with self.write() as s:
            j = s["journal"]
            if not j or j["token"] != token or j["stage"] != "verified":
                raise Refused("not verified")
            self.get(s, j["source"], j["source_logical"])
            self.get(s, j["target"], j["target_logical"])
            if (s["active"] != j["target"] or s["observed"] != j["target"]
                    or s["mcu_held"] or not s["network"] or not s["healthy"]
                    or not all(s["processes"].values())):
                raise Refused("state changed after verification")
            s["maps"][j["source_logical"]]["latest"] = j["source"]
            s["maps"][j["target_logical"]]["latest"] = j["target"]
            s["journal"] = None
            s["requests_blocked"] = s["supervisor_paused"] = False
            s["state"] = "local"
            s["events"].append("committed")
            return j["fallback"]

    def recover(self):
        """Explicit simulated rollback; fail closed if source cannot be verified."""
        with self.write() as s:
            j = s["journal"]
            if not j:
                return False
            s["state"] = "map_switch_recovery"
            try:
                self.get(s, j["source"], j["source_logical"])
            except Refused:
                s["events"].append("recovery_blocked")
                return False
            # This atomic simulated rollback is NOT a durable hardware rollback.
            s["active"] = s["observed"] = j["source"]
            s["processes"] = {p: True for p in PROCESSES}
            s["mcu_held"] = False
            s["journal"] = None
            ready = s["healthy"] and s["network"]
            s["requests_blocked"] = not ready
            s["supervisor_paused"] = False
            s["state"] = "local" if ready else "local_unavailable"
            s["events"].append("rolled_back")
            return True

    def switch(self, target, *, crash_after=None, corrupt_observation=False,
               allow_master_fallback=False):
        token = self.begin(target, allow_master_fallback)
        if crash_after == "prepared":
            raise SimulatedCrash("prepared")
        try:
            for phase in PHASES:
                self.advance(token, phase, corrupt_observation)
                if crash_after == phase:
                    raise SimulatedCrash(phase)
            return self.commit(token)
        except Refused:
            self.recover()
            raise


def example(logical, slot, zone="original"):
    return bundle(logical, slot, ("synthetic map "+logical).encode(),
                  ("synthetic index "+logical).encode(), rooms=[1],
                  room_names={"1": "Example room"}, walls=[[1, 2]],
                  no_go=[zone], room_settings={"1": {"mop": False}}, clean_order=[1])


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="zigma-offline-") as directory:
        sim = Simulator(Path(directory)/"model.sqlite")
        sim.initialize([example("downstairs", "31"), example("upstairs", "32")], "downstairs")
        sim.edit_active(example("downstairs", "31", "edited no-go"))
        print("DRY RUN (no state changes):", canonical(sim.plan("upstairs")))
        sim.switch("upstairs")
        sim.switch("downstairs")
        state = sim.read()
        print("ROUND TRIP:", sim.get(state, state["active"])["parts"]["no_go"]["value"])
        print("EVENTS:", ", ".join(state["events"]))
        sim.close()
