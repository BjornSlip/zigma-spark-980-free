"""Offline POSIX handoff model. Only creates files in a TemporaryDirectory."""
import contextlib
import fcntl
import json
import os
from pathlib import Path
import tempfile
import uuid

from simulator import PHASES, Refused, SimulatedCrash, Simulator, example


class Fixture:
    """All state lives in a newly created, private temp directory.

    There is no option to specify a robot path or run real process commands.
    """
    def __init__(self):
        self.temp = tempfile.TemporaryDirectory(prefix="zigma-integration-")
        self.base = Path(self.temp.name)
        self.directory = self.base/"data"/"map-switch-gate"
        self.directory.mkdir(mode=0o700, parents=True)
        self.gate = self.directory/"gate.lock"
        self.owner = self.directory/"owner.lock"
        for p in (self.gate, self.owner):
            p.touch(mode=0o600)
        self.pending = self.directory/"pending.json"
        self.model = Simulator(self.base/"model.sqlite")
        self.model.initialize([example("down", "31"), example("up", "32")], "down")

    def close(self):
        self.model.close()
        self.temp.cleanup()

    @contextlib.contextmanager
    def lock(self, path, mode=fcntl.LOCK_EX):
        fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW)
        try:
            try:
                fcntl.flock(fd, mode | fcntl.LOCK_NB)
            except BlockingIOError as exc:
                raise Refused("maintenance lease busy") from exc
            yield
        finally:
            os.close(fd)

    def exists(self):
        return os.path.lexists(self.pending)

    def syncdir(self):
        fd = os.open(self.directory, os.O_DIRECTORY | os.O_RDONLY)
        try:
            os.fsync(fd)
        finally:
            os.close(fd)

    def publish(self, record):
        # Caller holds the ownership + exclusive gate lock.
        name = self.directory/("pending."+uuid.uuid4().hex)
        try:
            with name.open("x", encoding="utf-8") as file:
                file.write(json.dumps(record, sort_keys=True))
                file.flush()
                os.fsync(file.fileno())
            os.replace(name, self.pending)
            self.syncdir()
        finally:
            if name.exists():
                name.unlink()

    def read_pending(self):
        if self.pending.is_symlink() or not self.pending.is_file():
            raise Refused("unknown maintenance record")
        try:
            r = json.loads(self.pending.read_text())
        except (ValueError, OSError) as exc:
            raise Refused("unknown maintenance record") from exc
        if not isinstance(r, dict) or set(r) != {"owner", "model", "source", "target"}:
            raise Refused("invalid maintenance record")
        if not all(isinstance(r[k], str) and r[k] for k in ("owner", "source", "target")):
            raise Refused("invalid maintenance identity")
        if not isinstance(r["model"], str) or not r["model"]:
            raise Refused("incomplete handoff: manual review required")
        return r

    def clear_verified(self, r, desired):
        # Model telemetry is synthetic; a live verification adapter is absent.
        with self.lock(self.gate):
            if self.read_pending() != r:
                raise Refused("handoff identity changed")
            s = self.model.read()
            self.model.get(s, desired)
            if (s["journal"] or s["active"] != desired or s["observed"] != desired
                    or s["state"] != "local" or s["requests_blocked"]
                    or s["supervisor_paused"] or not s["healthy"]
                    or not s["network"] or s["mcu_held"]
                    or not all(s["processes"].values())):
                raise Refused("handoff cannot be released")
            self.pending.unlink()
            self.syncdir()

    def edit_active(self, replacement):
        # Mock the command entry gate. The production agent, cron, Telegram
        # and updater still need a separate native integration.
        with self.lock(self.gate, fcntl.LOCK_SH):
            if self.exists():
                raise Refused("map transition pending")
            self.model.edit_active(replacement)

    def switch(self, target, crash_after=None, corrupt_observation=False, allow_master_fallback=False):
        with self.lock(self.owner):
            # An in-flight normal supervisor loop has a shared lease. If
            # exclusive acquisition fails, do not publish or start anything.
            with self.lock(self.gate):
                if self.exists():
                    raise Refused("existing pending transaction")
                plan = self.model.plan(target, allow_master_fallback)
                r = {"owner": uuid.uuid4().hex, "model": None,
                     "source": plan["source"], "target": plan["target"]}
                self.publish(r)
                if crash_after == "gate-published":
                    raise SimulatedCrash("gate-published")
                token = self.model.begin(target, allow_master_fallback)
                if crash_after == "model-prepared":
                    raise SimulatedCrash("model-prepared")
                journal = self.model.read()["journal"]
                if (journal["source"], journal["target"]) != (r["source"], r["target"]):
                    raise Refused("plan changed during handoff")
                r["model"] = token
                self.publish(r)
            # Ordinary supervisor, backend and service all see pending even
            # though exclusive gate lock is released; owner stays exclusive.
            if crash_after == "prepared":
                raise SimulatedCrash("prepared")
            try:
                for phase in PHASES:
                    self.model.advance(token, phase, corrupt_observation)
                    if crash_after == phase:
                        raise SimulatedCrash(phase)
                fallback = self.model.commit(token)
            except Refused:
                self._recover_owned()
                raise
            if crash_after == "model-committed":
                raise SimulatedCrash("model-committed")
            self.clear_verified(r, r["target"])
            return fallback

    def _recover_owned(self):
        with self.lock(self.gate):
            r = self.read_pending()
            s = self.model.read()
            j = s["journal"]
            if not j:
                # The model may already have committed (or rolled back)
                # before the marker was removed. Refuse ambiguous handoffs.
                raise Refused("no matching model journal: manual review required")
            if (j["token"], j["source"], j["target"]) != (r["model"], r["source"], r["target"]):
                raise Refused("journal mismatch")
        if not self.model.recover():
            raise Refused("rollback not verified")
        self.clear_verified(r, r["source"])

    def recover(self):
        with self.lock(self.owner):
            self._recover_owned()
