# Zigma Free source and build

The robot programs are in [robot/src/](robot/src/). The browser interface is in [web/](web/) and uses plain HTML, CSS, and JavaScript. The shell scripts that run on the robot are in [installer/robot/](../installer/robot/).

These sources build the current development version. 

## Supervisor decision history

The robot keeps exceptional supervisor and service decisions in
`/root/zigma-free/data/supervisor-decisions.log`. The previous file is
`supervisor-decisions.log.1`; each is limited to 32 KiB (64 KiB total, plus an
empty lock file). They survive agent restarts and robot reboots. Read the older
file first when following a sequence across rotation.

Entries include UTC time, boot ID and uptime, source, event and reason, affected
PID/start identity when available, repair outcome, TERM/KILL escalation, and
available/free memory and target RSS in KiB (`-1` means unavailable). Process
creation is recorded when spawned, not as proof of healthy startup. Normal
successful checks do not write entries; a successful web check after failures
records recovery. Process start/stop, coordinator exits, state transitions,
native/child/vendor recovery requests and trial watchdog expiry are also logged.
Only fixed diagnostic fields are recorded, not credentials or process arguments.

The journal is best effort: an unavailable filesystem or a busy journal lock
does not delay or prevent recovery. It is not a Telegram delivery ledger and
does not reconstruct decisions made before installing this version. Existing
per-process RAM logs remain in use.

## Web responsiveness under cleaning load

The supervisor distinguishes a missing process from a slow HTTP response. A dead
or invalid service is recovered without the HTTP grace period. A live agent gets
60 seconds of continuously failing web checks, reset by a successful check or a
new process identity. HTTP-triggered restarts are separated by at least 120 seconds;
the decision history records elapsed failures and deferred restarts. These limits
do not disable recovery of a dead process.

Native executable hashes are reused from private RAM only while PID/start identity
and dereferenced file metadata still match. Reviewed firmware hash gates remain
enforced. Changed files/processes invalidate the cache.

During cleaning, automatic web polling waits at least three seconds between status
rounds and spaces map requests by at least five seconds. Slow responses and failures
increase the delay up to 15 seconds; healthy responses restore the normal cadence.
Actions still request an immediate refresh. Map failures preserve the last displayed
map and do not mark a successfully read robot status disconnected; authentication
errors remain errors. Commands retain their existing current-state/frame checks.
Status is rendered as soon as it arrives, independently of the single in-flight map
or detailed-preview request. Live `/api/map` requests allow 20 seconds, including body download,
against the worker's 15-second limit; status retains its 6.5-second request deadline.
Results from an earlier access key, map operation or changed map ID are ignored.

The observer caches the validated lossless grid's JSON representation instead of
allocating a JSON node per cell for each path update. It still processes the complete
recorded path and emits the same JSON array format. Map HTTP preparation uses one
child at a time, capped at 32 MiB address space, three CPU seconds and 15 wall-clock
seconds. The parent keeps serving status/control while it works, then adopts the
serialized response/ETag cache. The temporary spool is unlinked, so hard restarts
cannot leave map cache files accumulating in RAM. Map reset/manual control cancels
the worker; parent death kills it. Unavailable worker capacity returns a transient
map response rather than queueing unbounded work.
The parent collects a completed valid result before checking the request deadline,
so a delayed parent tick does not discard an already finished map. Map reset/manual
control and changed-operation guards still take precedence over adopting that result.

Requests taking at least 500 ms are recorded in RAM beside the observer status:
`/tmp/zigma-free/observation/http-slow.log` and `.1`, limited to 16 KiB each.
Records contain only a fixed route category, wall time, process CPU time and peak
RSS; no URL parameters, access keys or request bodies. These timings identify slow
handlers without treating a timeout as proof of a crash. CPU time from a map worker
is recorded separately from the parent's dispatch time.

Please consider that this part of the development has been 100% vibecoding with the help of ChatGPT :-D.

## Install the build tools

On an x86-64 Debian or Ubuntu build computer, run this from the repository root:

```sh
sh src/install-build-deps.sh
```

The script installs Make, the host build tools, Python 3, curl, CA certificates, and archive utilities. On another x86-64 Linux distribution, install the equivalent packages.

### Optional development tools

Contributors who change C code use **clang-format 23.1.5**, pinned in
`.clang-format-version` to match the initial reformat. To install it with the build tools, run:

```sh
sh src/install-build-deps.sh --dev
```

The development installer uses `python3-venv` and installs the pinned package into
`src/robot/build/clang-format-venv`, without changing system Python. With Python's
venv support already installed, run `sh src/install-clang-format.sh` without root.
Alternatively, `pipx install 'clang-format==23.1.5'` works. The local environment
takes priority over PATH; `CLANG_FORMAT=/path/to/clang-format` overrides it.
The hook and both Make targets reject a different version before modifying files.
Then format the code or check it before committing (from the repository root):

```sh
make -C src/robot format         # reformat C sources and headers in place
make -C src/robot format-check   # fail if any file needs formatting
```

To reformat staged C files automatically on every commit, enable the pre-commit hook once per clone:

```sh
make -C src/robot install-hooks  # sets core.hooksPath to .githooks
```

The hook formats the staged version of each file, so unstaged edits stay out of
the commit. It finishes all formatting successfully before updating Git's index.
A formatter failure leaves the index and working files unchanged. Fully staged
working files are updated to match; partially staged files are left untouched.
The hook uses Python 3 (already a build dependency), Git and the pinned formatter.
Use `git commit --no-verify` to skip it once. Run `make -C src/robot test-format-tools`
for the isolated formatting-tool regression tests.

The style is defined in `.clang-format` at the repository root. Vendored code under `src/robot/vendor/` and generated `*_generated.[ch]` files are not formatted.

The first build downloads the pinned Bootlin ARMv5 EABI musl SDK, verifies its SHA-256, and extracts it under `src/robot/build/toolchain/`. The SDK builds statically linked, 32-bit, soft-float ARM Linux executables. This toolchain is also used for the Telegram transport.

## Compile the robot programs

Build the main ARM binaries together:

```sh
make -C src/robot -j4
```

For an individual component, run `make -C src/robot TARGET` using a target from the table. Each target writes a file of the same name under `src/robot/build/musl/`.

| Target | What it builds |
| --- | --- |
| `free-zigma-agent-arm` | Web server, API, scheduler, Telegram integration, and integrated NOR reader. |
| `zigma-core-arm` | Local firmware IPC bridge and state cache. |
| `zigma-observe-arm` | Status, map, pose, and LiDAR observer. |
| `zigma-network-arm` | Wi-Fi manager and local pairing portal. |
| `zigmactl` | Command-line control utility for the robot. |
| `zigma-area-arm` | Rectangular cleaning helper. |
| `zigma-zones-arm` | No-go zone helper. |
| `zigma-maps-arm` | Saved-map management helper. |
| `zigma-options-arm` | Native settings helper. |
| `zigma-nor-backup-arm` | Optional standalone flash reader. The deployment uses the integrated reader in the agent. |

The version header is generated from `src/robot/versions.json`. The browser assets are copied directly into the deployment archive.

### DHCP hostname in local mode

Whenever `zigma-network-arm` starts its DHCP client, it sends the robot's name
from `/root/hostname`. If that file is missing or invalid, it tries the current
system hostname, then falls back to `ROBOT`. Names use the same single-label
rules as Settings and the boot script: 1–63 lowercase ASCII letters, digits or
hyphens, with no leading or trailing hyphen.

Changing the name in Settings does not interrupt an existing connection. The
DHCP name is read again the next time the client starts, including after a
robot reboot; a lease renewal by an already running client keeps its old name.
The router may retain a cached device label after receiving the new name.

## HTTP API reference

`src/web/openapi.json` is the source for the HTTP API reference served at `/api`.
Run `python3 src/web/generate-api-docs.py` after editing it. The generator writes
`src/web/api.html`; `python3 src/web/generate-api-docs.py --check` detects an
outdated page. The release packager also runs this check and refuses to package
stale documentation. `python3 -m unittest installer.tests.test_api_docs` compares
the documented paths and action names with the C handlers and validates the
request examples. A new endpoint or action must be added to the OpenAPI file.

For the experimental wake command, its recovery behavior and exit codes, see
[Wake implementation and limits](robot/WAKE.md).

## No-go zone adapter profiles

`zigma-zones-arm` V1.3 verifies the executable identity and SHA-256 of the app-server queue receiver. The original `4cf07099…` profile retains its type 1 JSON command. The Puron `784fbcda…` profile accepts either the original `b10fc7b4…` or the known Puron `6b7b1109…` navigation receiver and sends classified quadrilaterals directly on the navigation queue: type 6 applies the complete set; one type 16 request reads the resulting configuration back through the native app-server. Unknown identities are rejected. Editing with Puron navigation is enabled at the owner's request for user validation; the physical edit/delete test so far used original navigation with the Puron app-server.

This avoids Puron's incompatible JSON parser and its truncated legacy zone-cache allocation. Coordinates, restrictions, backups, idle/error checks, unchanged-map checks and confirmation remain part of the existing web/API flow. No periodic map requests are enabled. `--dry-run` validates and prints the canonical input JSON without accessing IPC; it does not exercise a running firmware profile.

Run the offline command and observer regressions with:

```sh
make -C src/robot test-zone-commands test-puron-zones
```

## Build the Telegram HTTPS transport

```sh
make -C src/robot transport
```

This downloads the pinned curl and Mbed TLS source archives, checks their SHA-256 hashes, and cross-compiles a static `zigma-curl-arm`. It also downloads and verifies the CA bundle and matching Mozilla source, then collects the upstream licence notices. The inputs and results are cached under `src/robot/build/musl/transport/`. This step needs internet access on the build computer.

## Package a deployment

After building the main binaries and transport, run:

```sh
python3 src/package-release.py --label dev
```

The packager assembles the computer and robot scripts, compiled musl ARM binaries, browser assets, version catalog, and dependency notices. The archives include the [third-party notices](robot/vendor/notices/README.md), the upstream musl source archive, and the matching Mozilla CA source. It checks that the installer can build a full payload, then writes a ZIP and a TAR.GZ to `dist/`, each with a matching `.sha256` file. Use `--output-dir` for a different destination. Choose a new label if the output files already exist.

Extract the whole archive before running it. Open `install-from-windows.cmd` on Windows or run `sh install-from-linux.sh` on Linux from the top-level folder. The archive contains its own installation guide and file checksum manifest. For the installation flow and file layout, see [installer/BUILD.md](../installer/BUILD.md).

## Historical V1.0 packages

The historical V1.0 binaries were built against glibc. The build and packaging steps above produce new musl-based archives. Use a new release label for them.

For existing installations, use `upgrade-from-windows.cmd` or `sh upgrade-from-linux.sh`. See the [upgrade guide](../installer/README.md#upgrade-an-existing-installation).

## Issue04 app-server runtime profile

The exact `8084000b…` app-server has a separate `zigma-issue04` profile in
`robot/src/zigma_app_profile.h`. The observer hashes the running executable
and selects status, initialization, volume and zone-cache addresses independently
of the navigation profile. Executable identity changes invalidate the hash cache.
Unknown app-server images do not fall through to the original Zigma addresses.

This variant uses the Zigma-family 100-byte status block and classified-zone
JSON route. Maps additionally verify the profile-specific getter fingerprint.
Saved-map restoration is enabled for this exact profile after a native round-trip
with the current map: success acknowledgment, fresh map publication and identical
restored bytes were verified. Switching to a different map and physical
relocalization have not been exercised. On Ciccia with
original navigation, manual deployment verified local IPC, status/settings,
saved-map listing and the existing navigation LiDAR reader. Physical commands,
zone edits and cold boot remain unvalidated. RC12 catalogs only the tested Ciccia adaptation with original navigation;
the original Issue04 navigation remains SSH-only.

Run `make -C src/robot test-app-profiles test-puron-settings test-puron-zones
test-zone-commands test-map-formats test-map-native test-navigation-profiles`
from the repository root (as one command) for the relevant offline checks.

### Issue04 original navigation reader

Observer V1.17 selects the passive navigation layout by the exact running executable hash. Russian navigation `1b2751ef…` uses singleton slot `0x4687a4`, object `0x47e440`, vtable `0x45f544`, and pose block `+0x112c`; Zigma/Puron retain `+0x1120`. Scan and map geometry offsets remain `+4` and `+0xe44`. The Russian layout is statically traced and covered by synthetic regression fixtures; runtime validation on that navigation build is pending. The subsequent Issue04 installer update enables this exact original pair with its RTL8723DS module and reviewed scripts, alongside the Ciccia hybrid. Zones V1.6 allows its reviewed type16/type17 configuration query. Physical validation of the original robot remains pending.


### RoboJet Issue08: reduced navigation and map position fallback

For the current feature inventory, see [RoboJet Issue08 support and limitations](../robot-variants/robojet-x-one-issue08.md).

Observer V1.18 recognizes navigation SHA-256
`f793e93abb85a1a7b1cbe8cec1f53b2c6d9aac7c21c8fb3b956f460fe693f88c`
as `robojet-issue08-map-only`. Its passive pose and LiDAR readers are disabled:
no `/proc/PID/mem` is opened by these readers for this profile. The profile has
no borrowed addresses. Existing Zigma, Puron and Issue04 RAM readers remain.

`zigmactl status --json` (V1.13) and the web coordinates/marker select a valid
navigation cache first, then a reported map position, a recent path estimate
(up to six seconds), or the last recorded path point. Both upstream sources
remain independent. A map point has no inferred heading or resolution;
`position.source`, `quality`, `age_s` and nullable `heading` describe the result.
`available: true` means a usable coordinate, not a current physical fix.
`fresh` remains false and the measurement timestamp remains unknown. Recorded
points can remain available while stationary or after updates stop, explicitly
labelled recorded; missing or invalid points return unavailable. Map identity,
geometry, bounds, reset and relocation checks prevent unrelated overlays.

Map fallback is for display/status only. Blocking `goto` refuses to dispatch
when the observer explicitly reports no navigation RAM support; recorded path
points are never substituted for arrival confirmation. Nonblocking command
semantics are unchanged.

The initial V1.18 change provided reduced **navigation** support only.
Subsequent app, map and installation support is described below; the linked
feature inventory records the current implementation. V1.13 avoids reusing the
V1.10–V1.12 identifiers reserved by the separate manual-drive branch.

Offline checks: `make -C src/robot test-navigation-profiles test-navigation`,
`python3 -m unittest installer.tests.test_ctl_status`, and
`node installer/tests/test_position_selection.js`.


### RoboJet Issue08 app cache adapter

Observer V1.19 recognizes app-server SHA-256
`8e323cfe110e4aa78d680b34c6c26a4276ada7869d58f49de64c0440fa551f6c`.
It reads exactly 92 bytes at 0x4395c, guarded by initialization at 0x43e08,
and volume at 0x43a7e. State, battery, error, continue-clean and obstacle
crossing use the statically verified offsets. Both reads must agree; receipt
is not physical freshness. Observer V1.22 enables area/time using the existing
JSON contract: `clean_area_m2 = vendor_clean_area_raw` and
`clean_time_s = vendor_clean_time_raw * 60`. Zero is a valid available value.
The binary publishes status offsets +0x24 and +0x28 unchanged as `CleanArea`
and `CleanTime`, respectively. This establishes field correspondence, not
independent proof of physical units. The RAM adapter reports
`statistics_units_source=robojet_json_contract_provisional`; raw counters remain available for validation.
The web UI displays area in m² (or ft² by preference) and time in minutes.
Independent core JSON telemetry retains its existing conversion.

The zone adapter snapshots both counted arrays: virtual walls
at pointer slot 0x43e24 with 16-byte records, and forbidden polygons at 0x43e28
with 32-byte records. Both entire snapshots and pointers must agree; malformed
counts, invalid coordinates, missing pointers and incomplete reads publish no
partial geometry. A zero count is an empty array; a null pointer is unavailable.
The output uses `kind: virtual_wall` (two points) or `forbidden_polygon`
(four points). Walls retain `read_only: true` and null restriction classes.
With observer V1.20, forbidden polygons expose both cleaning flags as false:
this legacy format has one exclusion type, not separate vacuum/mop classes.
Agent V1.30 and zones V1.7 support editing these polygons while preserving walls.

This integrates with the existing map-position fallback and map-only navigation
profile. RoboJet app-cache readings, map output and polygon configuration
readback are checked on Ciccia. Supported writes are limited to the reviewed
command adapters; the map decoder does not enable native map import. Existing firmware profiles and manual-drive branch are unchanged.

Validation: `make -C src/robot test-robojet test-app-profiles test-puron-settings
test-puron-zones test-map-formats test-navigation-profiles test-zone-commands`,
plus the production JS selector/wall-render tests. Fixtures are synthetic;
original firmware and disassembly remain private.


### RC15 installation trial

The source-only installer/service restrictions described above are superseded
by RC15 for the exact Ciccia kernel23 + RoboJet Issue08 component profile.
Full is enabled for the owner's installation trial, retaining the reduced
navigation limitations and the initial read-only geometry adapter. Subsequent
geometry editing and map support are documented in the current feature inventory. Physical compatibility is not
claimed by this opt-in release; see installer/BUILD.md.

### Saved-map decoder V1.13

`zigma-maps-arm` reads the RoboJet `relo` version 2 framing as well as the
existing version 6/7 `GRID` format. Version 2 uses length-prefixed zone config,
16-byte metadata, a Grid2D protobuf and relocation data. Its packed (or unpacked)
cell field contains two consecutive matrices: correspondence costs and auxiliary
bytes. The decoder validates the full-file checksum, section bounds, geometry,
varints, cell counts and value ranges before exposing a preview. Unknown fields
with supported protobuf wire types are skipped; TSDF and other framing variants
remain unsupported. Full-grid coordinates and the existing preview orientation
are retained.

Master copies preserve the original bytes and can be previewed. Maps V1.17 and
agent V1.35 enable native v2 restoration for the exact RoboJet pair, with current-ID
and idle checks, backups, checksum validation and native/map-publication
confirmation. A same-map restore with three no-go polygons was verified on Ciccia;
a cross-ID import also succeeded. The converted map retained its file and ID
after reboot but did not republish its live grid, so full reload remains unvalidated. See
[native import and validation](../robot-variants/robojet-x-one-issue08.md). No native IPC is
sent by catalog or preview operations. Synthetic regression tests: `make -C src/robot test-map-formats
test-map-native`. No private maps are included in the repository.

#### Pending map restoration guard

The agent hides map geometry while a native restore awaits confirmation. Previously, a persisted restore could keep hiding every map indefinitely, including a valid map loaded on a later boot after the native confirmation log had rotated.

Agent V1.39 can mark an old restore `superseded` when all of these hold:

- A map publication is timestamped at least 600 seconds after the restore request and is not in the future.
- Its nonzero ID matches the current native map identity.
- It is available and contains a complete raster with valid dimensions greater than 1 × 1.

Elapsed time alone does not release the guard. Missing, old, ID-zero, incomplete or identity-mismatched maps remain hidden. Clear operations retain their existing behavior.

The original restore metadata is retained, with the observed map ID and completion time. `superseded` is not a successful restore: the agent neither retries commands nor runs restore cleanup on this path. The web reports that distinction. Normal confirmation handling remains available for recent restores.

Validation: `make -C src/robot test-map-reset free-zigma-agent-arm`; `node --check src/web/app.js`. The regression covers stale/future publications, identity mismatch, zero ID, missing availability, malformed raster dimensions, clear operations and the terminal guard state. These checks do not test physical navigation.

### RoboJet geometry controls (agent V1.30, observer V1.20)

Area V1.2 uses the reviewed `PlanningRect` JSON protocol and checks the native
receiver image; RoboJet also requires its exact navigation image. Zones V1.7
converts full polygon snapshots into the legacy flat `forbidden_zone_x/y` arrays.
The native app performs Y inversion, sends 32-byte quads and requests a one-shot
configuration readback. The helper never sends classified 36-byte records to
RoboJet and refuses vacuum-only or mop-only restrictions. Wall keys are omitted
to preserve existing virtual walls; their edit/delete controls remain disabled.

Both tools work on the live map and on Detailed view when its saved map identity
and coordinate transform agree with the current map. Drawing uses live grid
coordinates, including when the detailed preview is downsampled. Frame changes,
reset and relocation block editing. RoboJet's idle Hibernating state is accepted
with confirmed local communication and no error. Other profiles retain their
existing state guards. Area dispatch can start motion; it is only sent after the
user chooses Clean this area. Zone changes retain backups, base-snapshot checks
and feedback confirmation. Up to twelve forbidden polygons are supported.

Installed on Ciccia with API/capability/frame checks and unchanged saved map.
No physical cleaning or zone changes were performed during deployment. Tests:
`make -C src/robot test-robojet test-zone-commands test-navigation test-map-formats`,
`node installer/tests/test_geometry_controls.js` and
`node installer/tests/test_position_selection.js`. RC15 release archives are unchanged.

RoboJet startup follow-up: zones V1.8 and service V1.10 request configuration
once per native process identity, including after cold boot. Observer V1.21
distinguishes unavailable zones from a confirmed empty list when deciding
whether to publish the cache. Null native pointers still mean unavailable;
they are never silently treated as an empty zone set.

### RoboJet native deletion/reset (Maps V1.18)

Both operations are enabled through the reviewed type-27 navigation message,
with exact paired hashes, queue ownership, ID/revision and backup checks. The app
has ClearMap but no del_local_map JSON handler. See [protocol review](../robot-variants/robojet-x-one-issue08.md).
Offline tests and ARM build cover this update; no robot deletion/reset was tested
and the update is included in the regenerated RC17 archives.

### Shared Zigma saved-map deletion (Maps V1.26)

Individual deletion now uses the checked navigation type-27 sender for both
original Zigma (`4cf07099` app / `b10fc7b4` navigation) and Issue04-family
(`8084000b` / `1b2751ef`) firmware. The original pair covers Ciccia, Ciccio,
Caccamora, Issue01b and Issue10; firmware 4.5.56 shares the Issue04 executable
pair. This extends isabekov's [PR #35](https://github.com/bultza/zigma-spark-980-free/pull/35),
which identified the Issue04 JSON-handler failure.

The shared builder places the ID after the length word, rejects zero and the
active ID, and retains revision, idle-state, backup and exact receiver checks.
The sender rechecks the queue receiver before sending. Zigma active-map clearing
and RoboJet's existing adapter are unchanged; Puron shares the same transport.
A successful send means queue delivery, not confirmed deletion.

The My robot page includes uptime, actual CPU usage, RAM usage and HDD/Flash usage. These Linux system metrics arrive with the existing authenticated status response and are cached for five seconds. RAM uses MemAvailable when supported, otherwise a marked estimate from free memory and reclaimable caches. Storage describes the filesystem containing the data directory, not the total flash capacity. Missing metrics show a dash; demo mode omits host metrics. The API documents raw byte values and the sample age.

The overview has four equal cards: cleaning area/time, battery/Wi-Fi, RAM/disk and CPU/uptime. Desktop shows four cards in one row; mobile shows two per row. Each card pairs equally weighted values. Hover, keyboard focus or tapping opens its detailed tooltip; Escape or an outside tap closes it. The CPU summary shows usage percent and uptime shows days/hours; tooltips include the CPU sampling interval, all three load averages, complete uptime, Wi-Fi dBm, freshness and memory/filesystem amounts.

Telegram reclaims its private orphaned RAM directories at startup. New directories hold an exclusive lock through the agent and HTTPS child, so an active send survives another process's cleanup. Recovery accepts only private same-owner directories and known regular files, never follows symlinks or removes unknown contents. Legacy directories are reclaimed only when no other installed agent/HTTPS client is alive. SIGKILL releases locks so the next start can reclaim abandoned images.

Managed upgrades release incoming data, compressed working/rollback copies and the probe after accepted completion, successful rollback or a failure before mutation. The detached transaction performs this independently of browser/SSH disconnection; the web controller also handles preflight rejection. Logs/results remain available, and failed/incomplete rollback keeps all recovery data. First-install staging already uses its exit cleanup; failed output delivery preserves the diagnostic log.

Battery, Wi-Fi, RAM, disk and CPU have thin percentage bars. Summary percentages are rounded; tooltips retain precision and detailed quantities. CPU usage is the aggregate /proc/stat delta excluding idle and I/O wait, without double-counting guest counters. Sampling uses the existing five-second status cache with no blocking delay or new HTTP request. The first sample, missing input, reset/wrap or reversed clock leaves usage unavailable until a valid pair exists; the load average never substitutes for usage. Bars are decorative, and unavailable samples show a dashed empty track. Cleaning area/time and uptime stay numeric because they have no fixed percentage maximum.
