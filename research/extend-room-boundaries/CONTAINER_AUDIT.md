# Issue #84 — offline relo v7 container audit

The existing immutable 380-byte room record model represents only one of four
room geometry arrays in the two observed Issue04 maps. This follow-up compares
all four arrays, not just an unconstrained byte search. It is not a map editor
or a firmware acceptance test.

## Observed layout

Both local MAP_31 and MAP_32 are `relo` version 7 with a length-checked GRID v2
block (320 x 400). The offsets differ with the grid and earlier sections.
In each capture, immediately after the GRID block there are four consecutive
little-endian length-prefixed room blocks with matching 20-byte headers. Each
header's last uint32 is the room count. All four blocks contain the same seven
room IDs, vertex counts, ordering and exact active float32 coordinate bytes.

| Record size | Vertex count offset | Coordinate offset | Block payload size (7 rooms) |
| --- | --- | --- | --- |
| 276 | 16 | 20 | 1952 |
| 300 | 40 | 44 | 2120 |
| 316 | 56 | 60 | 2232 |
| 380 | 120 | 124 | 2680 |

Every record reserves 256 bytes for up to 32 x/y pairs; the field meanings
before the vertex count remain only partly understood. Two additional
length-prefixed blocks account for all remaining bytes in each capture. They
are treated as opaque, not decoded or certified. This structure is evidence
from two samples, not a universal specification for all models or maps.

## Test results

- 9 synthetic test cases plus 1 private fixture case covering both native maps.
- Both real maps passed length, map ID and four-copy consistency checks.
- MAP_31's 380-byte records independently match the historical room snapshot.
- A deliberately small 5 cm historical Room 7 extension, changing five vertex
  y coordinates, passed the existing static occupancy/exclusion guard (about
  0.126 m² added). The in-memory simulation changed exactly 60 bytes (15 per
  copy) and left the total length, GRID, other room records, metadata and
  opaque tails byte-for-byte unchanged. No revised map file is emitted.
- The original private files remained byte-for-byte unchanged; no coordinates,
  native maps, snapshots or firmware binary are included in this branch.

Run from `research/extend-room-boundaries` with `python -m unittest -v`.
For private fixture validation, set `ZIGMA_OFFLINE_FIXTURES` to the directory
containing the two original MAP files and matching historical snapshots.

## Remaining blockers before a hardware test

This audit is a necessary check, not a sufficient guarantee. Matching the
four active geometry copies is not enough to prove the native loader accepts
an edit. Unknown room metadata may encode geometry-derived fields, and the
other blocks may require corresponding updates. The preview parser validates
structural lengths, but does not establish a native checksum/integrity
contract. The navigation firmware contains checksum-related diagnostics;
which, if any, apply to these blocks is still unverified. It would be premature
to infer that the map has no integrity checks from an empty header field.

Next: identify the native serialization/deserialization and integrity rules
for the four room structures and the two opaque blocks. Establish what fields
must be recalculated, whether changes are retained on startup and after cleaning,
and obtain a controlled recovery plan before any replacement on hardware.
No live process, MCU, map, zone or firmware changes have been performed.
