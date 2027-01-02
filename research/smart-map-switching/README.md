# Issue #85 — Non-native smart map switching: offline research prototype

**Not installable. No device adapter, firmware modifications, IPC commands,
GPIO access, processes, network access, installer, web route or release changes.**
This is an executable model of the proposed transaction, not working robot
map switching. The native master-restore implementation remains untouched.

Tracks [upstream issue #85](https://github.com/bultza/zigma-spark-980-free/issues/85).
Public research files contain synthetic data only: no private floor maps, robot
logs, credentials, local network details or firmware binaries.

## Run locally

Python 3.10+ and its standard library; from this directory:

    python -m unittest -v
    python simulator.py

The demo creates its own temporary SQLite database, prints a read-only plan,
and performs an in-model downstairs → upstairs → downstairs round trip.
It prints the edited exclusion zone that survives the round trip. It deletes
the temporary model database on exit. The tests also use temporary databases.

## Findings from read-only robot diagnostics

- Existing native startup order is S50app (wifi_app_server_grit) followed by
  S51hoslam (demo_rplidar). Native recovery already starts missing processes
  in this order. The stock shutdown scripts include forceful termination;
  neither their data durability nor motion safety has been verified.
- Vendor hold/reset helpers exist, but the electric pin semantics, ordering,
  power/register side effects, and MCU synchronization must be verified for
  the exact firmware/board pair before any live reset. No reset was performed.
- SysV message queues, shared memory and semaphores exist; a snapshot does
  not prove exclusive ownership or safe removal. Never clear all IPC objects.
- The local-mode coordinator can perform native and web recovery on five-second
  checks (when supervision is enabled); child health is checked outside those
  backend calls as well. A deliberate restart must be coordinated with both
  paths, not just masked by an IPC lock.
- Existing transition.flock serializes individual backend actions. A
  switch transaction needs a coherent lease across all phases. Reuse
  lock-aware internal functions; do not invoke a backend that reacquires
  the same non-reentrant lock while holding it.
- On the tested storage layout, the two master-map paths are bind mounts
  of the same persisted directory; they are not independent backups.
- Previous offline room research confirmed native room geometry in an
  original map copy. Runtime room/wall snapshots are separately tagged
  with native map IDs. A byte-identical native map does not prove that the
  current zone metadata is identical. Their persistence still needs testing.
- The native map index is an opaque catalog, not established to be a
  per-floor file. The model's bundle index part represents captured catalog
  data; it does not prescribe replacing the whole native catalog per floor.

## Model design

A logical map identity is distinct from a native slot. Each immutable
bundle contains opaque native map/index bytes and explicit model parts
for rooms, names, walls, no-go zones, settings and order. Each part is
bound to the logical identity and slot. A complete canonical bundle is
SHA-256 hashed, including metadata, not just the native file. Empty
metadata is distinct from missing data. Model metadata types are checked;
geometric validity and native coordinate/serialization contracts are not.

The model stores a master pointer and latest-verified pointer for each
logical map. The outgoing edited state is pinned before any simulated
side effect. Identical bundles are deduplicated by digest. No timestamp
selects a restore source, and no pruning is implemented. An invalid
latest pointer requires explicit consent to fall back to a verified
master; master copies are not mutated. A production retention design
must also protect journal and restore-source references.

Preflight requires an enabled experimental flag, idle/healthy modeled
robot and matching observed active identity. The durable journal is
committed before any simulated side effects. Pending requests and
supervisor repairs are represented as blocked flags. Each modeled phase
is an atomic SQLite update; the commit publishes the latest associations
only after verification. A separate recovery operation rolls back to
the pinned outgoing state. Missing/corrupt rollback data leaves the
journal and request blocking intact. The current model rolls back in
one SQLite transaction; this does NOT demonstrate crash-safe hardware
rollback, which requires its own idempotent substeps and verification.

The phase names are conceptual checkpoints, **not an approved native
hardware sequence**. In particular the modeled quiesce/hold sequence
does not determine the correct Bultza-proposed navigation-stop,
MCU-hold and remaining-process-stop order. That order is an open
hardware validation gate. The "observed" digest is a synthetic
oracle; in a live integration it must be calculated from fresh independent
telemetry, expected map identity, native acknowledgements and read-back.
The modeled network is never stopped.

## Test evidence

21 unittest cases passed locally on synthetic fixtures, including:
- complete round trip preserving changed no-go zones, names, walls, settings;
- immutable master and persistence across reopen;
- crash injection at nine durable checkpoints (prepared + eight phases);
- re-opening the state database and explicit rollback after interruption;
- atomic update abort, stale ownership, concurrent request/edit refusal;
- missing/mixed map part, empty exclusion list, corrupt latest/master;
- explicit visible fallback, deduplication, same native slot across logical maps;
- verification mismatch, commit recheck and corrupt rollback data fail closed;
- experimental feature disabled, unhealthy/busy robot, network unavailable.
The test cases do not execute device processes or evaluate real switch latency.

## Before a live adapter is considered

1. Identify exact firmware/board support, prove idle/docked/no-error
   preflight and independent fresh motion-inhibit/restart readiness.
2. Agree on a maintenance lease with the existing supervisor. Coordinate
   agent/core pruning, cron/Telegram/API requests and the network; lease
   expiry or coordinator death must enter recovery, not blindly resume.
3. Identify all participating native IPC objects and prove ownership,
   quiescence and generation changes; no generic cleanup.
4. Determine native catalog format and how room names, room policy,
   exclusions, active slot and current coordinate frame persist; build a
   fresh correlated snapshot/readback adapter, not a reconstruction from
   stale runtime cache. Define durable space limits and atomic staging on
   the actual flash filesystem.
5. Establish safe firmware-specific MCU hold/release and process order.
   The existing helpers and init scripts are evidence, not a validated
   switch procedure. Preserve safety functions and SSH/Wi-Fi.
6. Implement durable phase-level recovery, protected backup references,
   identity-checked process management, bounded timeouts and independent
   readback. Test all faults with mocks before requesting an idle device test.
7. Only then consider an experimental UI/API integration and a separately
   approved device test. This branch is research, not a release candidate.

Native master restore remains a separate explicit operation. No production
code has been modified and no live device action is included in this model.
