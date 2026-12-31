"""Offline-only research for Issue04. Does not write map files or access a robot."""
import math
import struct
from dataclasses import dataclass

SIZE = 380
COUNT_OFFSET = 120
POINTS_OFFSET = 124
MAX_POINTS = 32


@dataclass(frozen=True)
class Room:
    raw: bytes

    def __post_init__(self):
        if not isinstance(self.raw, bytes) or len(self.raw) != SIZE:
            raise ValueError("Expected one immutable 380-byte record")
        if not 3 <= self.count <= MAX_POINTS:
            raise ValueError("Unsupported vertex count")
        if not all(math.isfinite(v) for p in self.points for v in p):
            raise ValueError("Non-finite coordinates")

    @property
    def id(self):
        return struct.unpack_from("<I", self.raw, 0)[0]

    @property
    def count(self):
        return struct.unpack_from("<I", self.raw, COUNT_OFFSET)[0]

    @property
    def points(self):
        return tuple(struct.unpack_from("<ff", self.raw, POINTS_OFFSET + i * 8)
                     for i in range(self.count))


def signed_area(points):
    return sum(a[0]*b[1] - a[1]*b[0]
               for a, b in zip(points, points[1:] + points[:1])) / 2


def cross(a, b, c):
    return (b[0]-a[0])*(c[1]-a[1]) - (b[1]-a[1])*(c[0]-a[0])


def on_segment(a, b, p):
    return (cross(a, b, p) == 0 and
            min(a[0], b[0]) <= p[0] <= max(a[0], b[0]) and
            min(a[1], b[1]) <= p[1] <= max(a[1], b[1]))


def intersects(a, b, c, d):
    p, q, r, s = cross(a,b,c), cross(a,b,d), cross(c,d,a), cross(c,d,b)
    return ((p*q < 0 and r*s < 0) or on_segment(a,b,c) or
            on_segment(a,b,d) or on_segment(c,d,a) or on_segment(c,d,b))


def validate(points):
    if not 3 <= len(points) <= MAX_POINTS:
        raise ValueError("3–32 vertices required")
    if len(set(points)) != len(points):
        raise ValueError("Duplicate vertices")
    if abs(signed_area(points)) <= 1e-8:
        raise ValueError("Degenerate polygon")
    n = len(points)
    for i in range(n):
        a,b = points[i], points[(i+1)%n]
        # Adjacent edges may be collinear, but must not double back.
        prev = points[(i-1)%n]
        if on_segment(prev,a,b) or on_segment(a,b,prev):
            raise ValueError("Overlapping adjacent edges")
        for j in range(i+1,n):
            if j == i+1 or (i == 0 and j == n-1):
                continue
            if intersects(a,b,points[j],points[(j+1)%n]):
                raise ValueError("Self-intersecting polygon")


def replace_geometry(rooms, room_id, points):
    """Return a new tuple of records in memory; no IPC, file output, or map write."""
    if len({r.id for r in rooms}) != len(rooms):
        raise ValueError("Duplicate room IDs")
    matching = [r for r in rooms if r.id == room_id]
    if len(matching) != 1:
        raise ValueError("Room not found")
    original = matching[0]
    points = tuple(tuple(p) for p in points)
    if not 3 <= len(points) <= MAX_POINTS:
        raise ValueError("3–32 vertices required")
    try:
        # Validate exactly the geometry that is representable in binary32.
        points = tuple(struct.unpack("<ff", struct.pack("<ff", *p)) for p in points)
    except (OverflowError, struct.error, TypeError) as exc:
        raise ValueError("Invalid native coordinates") from exc
    if not all(math.isfinite(v) for p in points for v in p):
        raise ValueError("Non-finite coordinates")
    if points == original.points:
        return tuple(rooms)
    validate(points)
    if signed_area(points) * signed_area(original.points) <= 0:
        raise ValueError("Winding order changed")
    buf = bytearray(original.raw)
    struct.pack_into("<I", buf, COUNT_OFFSET, len(points))
    for i, p in enumerate(points):
        struct.pack_into("<ff", buf, POINTS_OFFSET + i*8, *p)
    edited = Room(bytes(buf))
    return tuple(edited if r.id == room_id else r for r in rooms)


def locate_records(map_bytes, snapshot):
    """Find exactly one matching contiguous record array in an OFFLINE map copy.

    Match every room (ID, count, order, coordinates); display conversion is
    quantized. No assumptions about the rest of the map container.
    """
    refs = snapshot["room_zone_info"]
    if not refs or len({r["room_id"] for r in refs}) != len(refs):
        raise ValueError("Missing or duplicate reference rooms")
    if any(not 3 <= len(r["room_point_x"]) <= MAX_POINTS or
           len(r["room_point_x"]) != len(r["room_point_y"]) for r in refs):
        raise ValueError("Unsupported reference geometry")
    res = float(snapshot["MapResolution"])
    if not math.isfinite(res) or res <= 0:
        raise ValueError("Invalid map resolution")
    scale = res / 10
    tolerance = scale + 1e-6
    first = struct.pack("<I", refs[0]["room_id"])
    matches = []
    pos = map_bytes.find(first)
    while pos != -1:
        if pos + len(refs)*SIZE <= len(map_bytes):
            try:
                rooms = []
                for i, ref in enumerate(refs):
                    start = pos + i*SIZE
                    r = Room(map_bytes[start:start+SIZE])
                    expected = tuple((x*scale, -y*scale) for x,y in zip(
                        ref["room_point_x"], ref["room_point_y"]))
                    if (r.id != ref["room_id"] or r.count != len(expected) or
                        any(abs(a-b)>tolerance for p,q in zip(r.points,expected)
                            for a,b in zip(p,q))):
                        break
                    rooms.append(r)
                else:
                    matches.append((pos, tuple(rooms)))
            except ValueError:
                pass
        pos = map_bytes.find(first, pos+1)
    if len(matches) != 1:
        raise ValueError(f"Expected one matching room array; found {len(matches)}")
    return matches[0]
