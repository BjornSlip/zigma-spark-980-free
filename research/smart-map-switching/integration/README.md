# Phase 2 — Maintenance handoff integration (research preview)

This is **not an installer, release candidate, or deployable map switch**.
The original production sources are untouched. The patch in this directory
is a review/dry-run preview against the exact upstream file versions present
at the preceding research commit (6f71f03d315974ad55f599b6b26d38fdf83ca18d).
It must not be applied or installed on a robot. In particular it intentionally
requires a pre-provisioned fixture gate, so applying it alone would block
normal service startups even when the experimental feature is disabled.
There is no production gate initialization or maintenance activation route.

## Run on a Linux development machine

From the repository root:

    cd research/smart-map-switching
    python -m unittest -v
    python -m unittest discover -s integration -v

Python 3.10+, Linux/POSIX flock, shell and standard library only. The tests
create private, temporary fixtures. They do not connect to a robot, open
device files, reset hardware, manipulate native IPC, or start native binaries.
One test executes the full patched supervisor against stub children in a
temporary fixture and checks that the gate FD is not inherited. Other
routing tests execute extracted new entry hooks with synthetic body stubs.
The original supervisor test suite was also run unchanged as a baseline.

## Proposed handoff protocol

1. The ordinary supervisor holds a shared gate on each complete tick,
   covering backend calls **and direct child starts**. Standalone backend
   and service entry points use the same shared gate. Inherited gate FDs
   are closed in spawned native/Free Zigma children; the owning parent
   retains its lease. The trial/watchdog/cleanup paths are included in
   the proposed review patch.
2. The independent mock coordinator holds an exclusive owner lock and
   attempts the exclusive gate before publishing an atomic persistent
   pending record. If a normal tick is in flight, it refuses rather than
   starting concurrently.
3. The coordinator persists the marker before the model journal and
   binds the journal token before simulated actions. It releases the
   gate lock but holds the owner lock. The pending marker continues to
   reject ordinary readers, even if the owner process disappears.
4. The coordinator checks journal identity and advances the SQLite
   state machine with mock process, MCU, IPC and telemetry checkpoints.
   The marker remains set while verification and rollback are pending.
5. The marker may be removed only under the exclusive gate after
   checking a matching record, valid target/source bundle, complete
   observed identity and healthy modeled state. The original owner
   lock prevents a concurrent recovery worker.

A corrupt or unreadable marker blocks ordinary operation; its presence
is not evidence that recovery can safely run. The two durable stores
(marker and SQLite journal) are not one transaction. Explicit failure
injection leaves the gate blocked in three ambiguous windows:
marker published before model journal, journal prepared before token
binding, and model committed before marker removal. These cases
deliberately require manual review, not blind restart or marker deletion.
A live implementation must reconcile these states durably and define a
bounded, independently verified recovery procedure. No bypass is added.

## Source-specific audit

- `installer/robot/src/zigma-mode`: normal local iteration, child restart,
  watchdog and cleanup can modify state. Checking a marker only before
  native-health is insufficient. The preview places the shared gate
  over the full iteration.
- `zigma-mode-backend`: separate transition lock serializes backend
  calls, not the whole supervisor tick. It remains separate; the gate
  is acquired first. Shared nested calls do not reacquire an exclusive
  gate. A future maintenance worker must use explicit lock-aware internal
  methods, not invoke these blocked public routes or bypass the gate.
- `zigma-free-service`: start/stop/repair/boot/status are gated in the
  preview, but decision logging remains available. No change to native
  startup order or stop semantics is proposed yet.
- `src/robot/src/zigma_local_ipc.{h,c}`: attach checks existing IPC object
  shape, with read-only shared-memory attachment and a two-semaphore
  transfer protocol. The API explicitly does not create, reset or clear
  queues. Its receive path consumes messages; it is not a passive
  diagnostic tool. The current IPC contract is **not** proof that all
  native buffers can safely be flushed. Identify ownership and consumers
  per exact firmware first. No IPC clearing code was written.
- `src/robot/src/zigma_map_restore.h` and `zigma_map_library.h`: existing
  native restore checks identity, idle state and format; library locking,
  verification, fsync, backup retention and atomic rename should be
  reused rather than building a second live map library. Production
  locking order with this gate and pinning of restore/rollback references
  still require a design and tests.
- `firmware-profile.sh` selects installation Wi-Fi paths; it is not
  independent proof of MCU pin compatibility. The earlier read-only
  diagnostics and exact native binary pair are useful evidence for a
  firmware-specific review, not permission to drive the reset line.
  Native recovery starts application server before navigation; actual
  MCU synchronization, hardware power/register side effects and safe
  interruption handling remain unverified.

## Evidence and limits

21 existing simulator tests + 16 new integration tests passed. The
12 existing supervisor-decision tests also passed **on unmodified
production sources** as a baseline. The generated three-file preview
passed POSIX shell syntax checks and `git apply --check` against its base.
No release packaging or UI was performed.

The preview does not protect all real command sources yet: native
agent/API/cron/Telegram commands, updater/install flows, vendor mode
switches outside these paths, kernel reboot/mount recovery, and a
separate live maintenance adapter need additional coordination. A
normal supervisor tick may hold the shared lock during existing retry
delays; bounded acquisition and latency are open questions. Shared
flock support must be verified on device BusyBox. The fixture directory
is private; live path ownership, symlink resistance and flash durability
must be hardened beyond the preview. Gate flags are not physical motion
inhibition; a verified fresh idle/docked preflight and independent
safety mechanisms are mandatory.

No live MCU action, IPC cleanup, hardware timing measurement, real map
file staging or geometry validation is implemented. No physical rollback
or automatic reboot recovery is claimed. Next: review the patch with
the maintainer, establish native command and storage contracts, and
validate the firmware-specific handoff with an independently reviewed,
read-only diagnostic plan before any controlled live action.
