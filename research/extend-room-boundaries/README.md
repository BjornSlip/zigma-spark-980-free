# Zigma Free — Native room boundaries research prototype

**Offline only. Not a robot update, firmware patch, or installable Zigma Free feature.**

## Findings

Firmware variant: issue04-russian-original (Spark 980).
SHA-256 of analyzed app server: 8084000b686d071f8f0590448087ff88d71deee3e55e772c86d41f27d704516c.
SHA-256 of analyzed navigation binary: 1b2751efd2a4d5afc208fce099401d90c581f0cec41cfe440e9a39d519ece664.

Static analysis of the binaries and a real, previously saved local map copy
cross-validate the following native room record layout:

| Byte offset | Meaning |
| --- | --- |
| 0 | uint32 LE room ID (empirically confirmed in saved map) |
| 4–119 | Existing metadata; not reconstructed or written by prototype |
| 120 | uint32 LE number of vertices |
| 124–379 | Up to 32 pairs of float32 LE x/y coordinates, interleaved |

The export path in the app server scales native x by 10/resolution and
native y by -10/resolution before integer conversion. Stored native geometry
must not be reconstructed from quantized JSON when an exact native copy is
available. The locator allows one display unit of rounding error when matching.
The navigation receiver for existing save_zone_info reads an array of 380-byte
records and has branches that consume the supplied vertex count and coordinates.
The normal app-server JSON save handler does not parse replacement vertex arrays.
The direct native update path still requires validation of IPC synchronization,
operation mode, response semantics, map identity, persistence and safe rollback.
No runtime behavior of that path was tested.

### Real backup validation

A local saved map contains one contiguous vector matching the reference
record-spatial.json: seven records (2660 bytes); Room 7 has 20 vertices. The
array offset is dependent on map contents, not a universal format constant.
The prototype locates the array by matching all reference records. A small artificial
change to one vertex in memory preserved all other bytes outside that vertex
and all other room records. The input file SHA-256 remained unchanged.

The actual map, JSON snapshot and firmware binaries are deliberately not
included in this branch.

## Running tests (Windows PowerShell)

From the repository root, navigate to this research directory:

    cd research/extend-room-boundaries

Then run:

    py -m unittest -v

Python 3.10+ and standard library only. 26 synthetic tests run; three private
fixture tests are skipped unless the directory is explicitly supplied.

Optional: use a local folder containing the ORIGINAL copied MAP_31 and matching
record-spatial.json, raster.json and map.json from the user's previous diagnostic capture; no robot access
is needed.

    $env:ZIGMA_OFFLINE_FIXTURES = "C:\path\to\offline-fixtures"
    py -m unittest -v
    Remove-Item Env:ZIGMA_OFFLINE_FIXTURES

The geometry code creates altered immutable record arrays in memory. Phase 3 also stores modeled state in local SQLite databases. It does not
write a patched MAP file, send an IPC/API request, or connect to a network.

## Limitations / required next phase

- This demonstrates data layout and isolated byte-level changes, not physical
  room cleaning or firmware acceptance.
- Geometry checks reject duplicate vertices, self-intersections, degeneracy,
  reversed winding and excess vertices. Phase 2 additionally checks added
  geometry against the raster, other rooms and exclusion zones. Live coordinate
  frame consistency, minimum navigable width and robot planner safety are not yet checked. Do not use any output as a native
  command payload. Stale unused vertex slots are preserved, not certified.
- Native room records in the saved map are not the only geometry copies in that
  map. The prototype deliberately does not alter the container, checksum or any
  derived geometry. Do not patch MAP_31 manually.
- The next research step is to verify the existing native save path's exact
  synchronization and response requirements; then define a guarded edit
  operation, map-aware validation, offline replay tests and rollback. A real
  device test requires explicit permission and verified restorable backups.
- No repository branch or PR was created and no robot changed.

## Phase 2 — map-aware extension guard and static protocol investigation

The new `map_guard.py` is an offline prototype, not an installer. It checks
**extensions only** (old polygon must be contained in proposed polygon). This
scope is deliberate: moving a shared border or reducing a room needs a later
multi-room transaction. It triangulates actual binary32 coordinates after
conversion to the raster frame, checks positive added intersection area with
other rooms, exclusion polygons and non-free map cells, and checks virtual
wall segments, including touching the new boundary. Existing overlaps and
obstacles are not removed or newly certified. Small numerical discrepancies
below 1e-6 square grid cells are ignored. The model checks only added geometry;
a static map cannot establish whether a robot can physically navigate it.

The record-spatial fixture contains its own historical raster and exclusion
data. The later raster.json decoding is independently cross-checked against
all 82,824 cells in map.json (2 bits per cell, MSB first; 0 free, 1 occupied,
3 unknown, 2 conservatively refused). The later raster is not used to approve
a candidate based on historical rooms. References:
- https://github.com/bultza/zigma-spark-980-free/blob/main/docs/notes/ROOM_SEGMENTATION.md
- https://github.com/bultza/zigma-spark-980-free/blob/main/src/robot/src/zigma_agent.c
- https://github.com/bultza/zigma-spark-980-free/blob/main/src/robot/src/zigma_rooms_api.h

### Concrete Room 7 result (historical capture)

For a made-up candidate moving five vertices along part of the northern
boundary, 0.60 m of displacement added 1.515 m², with no violations detected.
A 0.70 m displacement added 1.767 m² but crossed occupied/unknown raster cells
and was refused. This is a geometric test, not a recommended current boundary
or proof of real cleaning. The input map SHA-256 is unchanged. The private
fixture test asserts both outcomes. No candidate map file is emitted.

### Native protocol: static evidence and remaining blockers

The previous analysis is corroborated by the app binary:
- At 0x208ca, save_zone_info matches its JSON command; at 0x20938 the
  room count is compared to the existing cached count; IDs are matched in the
  loop beginning 0x209ac. The handler applies policy fields to cached records,
  not incoming replacement polygons.
- At 0x20c9a a 380-byte-per-room cached record array is copied; at 0x20cca
  the app calls its shared-memory transfer helper (0x1b408); at 0x20cd8,
  it queues the existing native save command 0x2e. The 8-byte control
  header includes a length and room count. The transfer helper bounds
  the shared region at 32 KiB and performs semaphore acquire/copy/release
  before the queue send. SysV IPC is verified by binary imports and calls.
- In the navigation binary the matching receive branch at 0x78770 derives
  count and flag, locks a shared region, copies records, unlocks, then calls
  0x123484 at 0x78864. Both candidate routines consume vertex count and
  coordinates (0x110124 and 0x122d98). The native save path has rejection
  branches and invokes disk-save/update routines on success. Static analysis
  cannot establish that the normal app state and response handling remain
  consistent if a second process injects a changed array.

Existing room edits rely on correlated app-layer request IDs, result codes
and a fresh room signature from the same receiver generation and map ID.
A direct writer that merely obtains the semaphore could race the original app
between shared-memory release and consumption. An external queue send would
also bypass the existing app request state. **No direct writer is included.**
Do not reuse the room-save command with a raw injected memory payload.

Required before implementing any live integration:
1. Establish an app-coordinated entry point for geometry changes. Do not rely
   on raw shared memory overwrites, map-file patching or stopping safety logic.
2. Bind edits to exact supported firmware, active map ID, fresh raster,
   room snapshot and exclusion revision. Recheck under the room edit lock.
3. Require a verified recoverable backup, idle/docked robot, explicit user
   confirmation; preserve original room IDs, policy bytes and other records.
4. Distinguish pre-dispatch rejection from uncertain dispatch. Do not retry
   automatically; require fresh correlated reply AND independent readback of
   all edited geometry and policies (and confirm persistence after restart).
5. Validate physical clearance, path connectivity, firmware-derived geometry,
   actual no-go/cliff behavior, and round-trip persistence on a safe test
   setup before enabling this in the normal UI.

Tests: `py -m unittest -v` (15 synthetic tests; two private fixture tests skip
by default). With original private captures MAP_31, record-spatial.json,
raster.json and map.json in the environment variable fixture directory,
17 tests pass. No dependencies beyond Python standard library.
No firmware, personal map files, robot commands, branch/PR or deployment are
included in this phase.

## Phase 3 — offline transactional storage reference

**Scope:** functional local simulation, not a deployable integration with the
original firmware. `storage.py` rejects any backend other than the included
`FirmwareSimulator`. No IPC, REST calls, SSH or direct MAP edits are possible.

### Workflow

1. Read a fresh idle/error-free context for the exact Issue04 firmware hashes;
   bind the preview to a digest of map ID, receiver generation, raster, zones,
   virtual walls, native room records and modeled app metadata.
2. Validate the extension and preserve the original room ID and policy bytes.
   Require explicit confirmation for the particular preview operation ID.
3. Under the simulator's app lock, re-read and compare the entire context.
   Verify the candidate again. Create or reuse a SHA-256 verified backup of the
   complete **modeled** snapshot, read the bytes back, reconstruct the full
   modeled snapshot, verify the digest. The backup is NOT a native recoverable
   map backup, and the simulator has no knowledge of unknown native map fields.
4. Commit DISPATCHING to a local SQLite WAL journal (synchronous FULL) before
   making exactly one simulated dispatch. Never automatically repeat a call.
   An interrupted process or ambiguous response blocks new operations even after
   reopening the journal. Explicitly confirmed pre-dispatch rejection releases
   the block; context changes invalidate the preview.
5. Require a correlated success reply, a fresh readback with a higher sequence
   number, same map and generation, and exact matching of all modeled data.
6. Independently reload the local simulator's own SQLite firmware database
   and check its saved content digest. Report VERIFIED_SIM only after all
   checks pass. The simulator tests include reopening this database independently
   and restarting the modeled device; these are not a physical robot reboot.

### Operation states

| State | Meaning / retry policy |
|---|---|
| PREPARED | Preview only; can explicitly confirm |
| STALE | Context changed; must make a new preview |
| REJECTED | Confirmed no geometry change dispatched; fresh preview allowed |
| DISPATCHING | Durable intent recorded; if interrupted, no retry |
| UNCERTAIN | Delivery or readback not proven; no retry or further edits |
| VERIFIED_SIM | Simulated acknowledgement, readback and persistence match |
| BLOCKED_PENDING | Another in-flight/uncertain operation prevents dispatch |

Pending or uncertain states deliberately cannot be automatically cleared.
Operator reconciliation/rollback for the actual firmware requires a verified
native recovery method and independent readback. Do not delete the journal to
bypass this guard. This prototype does not implement physical rollback.

### Integration decision / blocker

The closed-source app-server save parser has a cached room array and doesn't
accept replacement vertices from JSON. A normal app-layer correlated response
does not by itself prove a direct shared-memory write is safe. The next step
requires establishing a reviewed **app-coordinated native geometry adapter**
(for example, a supported app-side entry point or validated in-process
extension). Do not implement a raw external transmitter; it would race the
app and bypass request tracking. The simulator models precisely the contract
such an adapter must satisfy, but does not implement the adapter itself.
The current in-process model lock is not evidence that real app concurrency is
controlled. Firmware timing, durable native map backup/restore, live clearance
and planner semantics are still unverified. A real integration belongs behind
the existing Zigma Free room-edit lock and capability gates; initially only the
exact Issue04 hashes should be considered.

### Tests

Run `py -m unittest -v` in this research directory (or `python3 -m unittest -v` on Linux/macOS).
There are 29 tests; 26 synthetic tests run without private captures and 3
fixture tests require the optional historical local files documented above.
The full suite passes with the previously supplied files. Tests include
freshness and map mismatch, duplicate confirmation, stale second preview,
invalid geometry, backup verification/deduplication/corruption, confirmed
rejection, acknowledgement mismatch, timeout before/after dispatch, crash
before/after simulated mutation, incorrect map/generation/metadata, unchanged
readback, lost persistence and reopening the simulated firmware database.
A complete simulated Room 7 save/restart uses the validated historical 60 cm
candidate and leaves the original MAP_31 byte-for-byte unchanged.

The two SQLite databases are created locally only during tests or explicit
simulator use. No private captures, journals or databases are shipped.
This research is isolated from shipped components; no firmware deployment or live robot test was performed.
