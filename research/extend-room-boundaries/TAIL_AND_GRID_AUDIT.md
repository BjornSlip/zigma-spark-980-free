# Issue #84 — saved exclusions, topology and occupancy

Follow-up to `CONTAINER_AUDIT.md`. The previous 39-test audit identified four
room copies and left two length-prefixed post-room blocks opaque. This research
uses the two private Issue04 `relo` v7 backups to partially decode both blocks
and recheck proposed boundaries using only the original saved map. It is not
a firmware patch, a map writer or a claim of native acceptance.

## Exclusions (first post-room block)

The observed payload is a 20-byte header: binary32 resolution, uint32 wall
count, uint32 quadrilateral count and two unknown zero uint32 fields. A wall
record is a uint32 mode followed by two float32 x/y pairs (20 bytes); a quad
is a mode followed by four pairs (36 bytes). The observed mode is 3; historical
JSON confirms the matching quad entries have both clean and mop disabled.
Other modes or nonzero unknown header fields are refused, not inferred.

MAP_31 has 1 wall and 3 quads (148-byte payload), MAP_32 has 0 walls and 1 quad
(56-byte payload). Native coordinates convert from the exported zone frame
by multiplying x by resolution and y by negative resolution. Comparison with
the historical MAP_31 room/zone snapshot matches the wall and 2 of 3 quads;
the third historical quad differs. Therefore an old runtime snapshot is not
a reliable source of exclusions for an otherwise byte-identical saved map.
This corrects a limitation in the earlier historical-geometry guard: the new
checks use the saved exclusions directly, not the differing snapshot.

## Probable topology (second post-room block)

Both payloads contain 6164 bytes: a uint32 node count, a 4112-byte packed
lower-triangle adjacency bitset (including diagonal positions), and 256 reserved
float32 x/y pairs (2048 bytes). The observed bit index is `i*(i+1)/2+j` for
`i >= j`, with least-significant bit first within each byte. Both payloads decode
to connected trees, no self-loops or unused set bits, with finite unique active
nodes and zero inactive coordinate slots. Alternative tested triangle and bit
orders do not give connected trees with the correct edge counts in both maps.
MAP_31 has 49 nodes / 48 edges and MAP_32 has 51 nodes / 50 edges.

The exact navigation binary (Issue04 SHA-256 already documented) contains
`TopoGraph::LoadTopo`, `TopoGraph::SaveTopo`, `bitset::test`, `bitset::set` and
`RoomTopology.cpp` diagnostics, consistent with the inferred graph. This is
supporting string evidence, not disassembly proof of the serialization rules.
Only the observed tree layout is accepted by the audit. It is not established
that other valid maps cannot have a graph with cycles or different padding.

## Same-file occupancy guard

The existing read-only `zigma_maps.c` preview decodes the GRID v2 LZ4 raster
as 16-bit correspondence costs. Our bounded Python decoder independently
extracts all 128,000 cells on each map. It uses the preview coordinate frame
(origin max_y / resolution, max_x / resolution) and a deliberately restrictive
heuristic: only value 32767 is considered candidate-free; any other nonzero
value is blocked, zero is unknown. This does not certify the firmware's
actual traversability thresholds, robot clearance or the planner.

Both previously accepted test candidates were checked again against the
**same file's** native occupancy, rooms, exclusions and probable graph. For
MAP_31 Room 7, a 5 cm extension (~0.126 m²) and 60 cm extension (~1.515 m²)
past the same historical boundary pass the restrictive static checks; 70 cm
is rejected. Neither accepted trial adds a topology node to the room nor
intersects an existing graph edge with the added region. The same results
hold on the historical raster with the saved exclusions substituted for the
older zone snapshot. No revised map file is created; all originals retain
identical SHA-256 hashes. The 60 cm trial is not a recommendation to deploy.

## Tests and unresolved contracts

The suite is now 58 cases (52 synthetic, 6 private fixture cases). All passed
with private fixtures available; with no fixtures, 52 pass and 6 skip. The two
new audit modules use the standard library only. Run `python -m unittest -v`
from `research/extend-room-boundaries` and optionally set
`ZIGMA_OFFLINE_FIXTURES` to the original private capture directory.

The third no-go-zone disagreement is a real correction to our prior historical
validation basis, not evidence that the file is corrupt. Room prefixes before
the vertex count show only small integer values and zero padding in these two
captures, but their semantics are not certified. Nor do we yet know the exact
native checksum/derived metadata contract, graph regeneration semantics or
whether a changed map survives restart/cleaning. Firmware strings include
`map extra parse,crc err` and `GetMapExtra`; strings alone do not prove which
file or serialized layer is checksummed. Do not install a modified map, write
RAM, or reset the MCU based on this evidence. A tested recovery plan and
native acceptance are still required. No private coordinates, fixture bytes,
firmware binaries or data from the robot are included in these commits.
