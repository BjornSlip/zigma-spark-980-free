"""Read-only relo v7 geometry-copy audit for observed Issue04 maps.

No installable map output. Unknown metadata/checksums are NOT certified.
Only the observed layout is accepted; no format-general claim.
"""
from dataclasses import dataclass
import hashlib
import math
import struct
from native_rooms import Room, SIZE, replace_geometry

STRIDES = (276, 300, 316, 380)
GRID_HEADER = 120


def u32(data, offset):
    if offset < 0 or offset + 4 > len(data):
        raise ValueError('truncated integer')
    return struct.unpack_from('<I', data, offset)[0]


@dataclass(frozen=True)
class Block:
    offset: int
    end: int
    stride: int
    records: tuple
    # records: tuples of (id, number of points, exact active geometry bytes)


@dataclass(frozen=True)
class Audit:
    map_id: int
    grid_offset: int
    grid_end: int
    blocks: tuple
    tails: tuple
    rooms: tuple


def audit(data, expected_id):
    if not isinstance(data, bytes) or len(data) < 24:
        raise ValueError('immutable map bytes required')
    if (data[:4] != b'relo' or u32(data, 4) != 7 or
            u32(data, 8) != len(data) or u32(data, 20) != expected_id):
        raise ValueError('unsupported header or map identity')
    # The open-source preview reads GRID v2. Reject ambiguous markers rather
    # than guessing, including accidentally embedded markers in packed bytes.
    candidates = []
    p = data.find(b'GRID', 24)
    while p != -1:
        if p + GRID_HEADER <= len(data) and u32(data, p+4) == 2:
            w, h = u32(data, p+40), u32(data, p+44)
            n, packed, aux = (u32(data, p+i) for i in (8,80,84))
            res = struct.unpack_from('<d', data, p+16)[0]
            if (0 < w <= 2048 and 0 < h <= 2048 and w*h <= 1000000 and
                    u32(data,p+76) == w*h and packed > 0 and
                    GRID_HEADER+packed+aux == n and p+n <= len(data) and
                    math.isfinite(res) and 0 < res <= 1):
                candidates.append((p,p+n))
        p = data.find(b'GRID',p+1)
    if len(candidates) != 1:
        raise ValueError('missing or ambiguous GRID v2')
    grid, end = candidates[0]
    p = end
    blocks, rooms, headers = [], (), []
    for stride in STRIDES:
        n = u32(data,p)
        q = p+4+n
        if n < 20 or q > len(data) or (n-20)%stride:
            raise ValueError('bad room block length')
        count = u32(data,p+20)
        if count == 0 or count != (n-20)//stride:
            raise ValueError('bad room count')
        headers.append(data[p+4:p+24])
        records = []
        for i in range(count):
            off = p+24+i*stride
            rid, vertices = u32(data,off),u32(data,off+stride-260)
            if not 3 <= vertices <= 32:
                raise ValueError('bad vertex count')
            geometry = data[off+stride-256:off+stride-256+vertices*8]
            if not all(math.isfinite(v) for v in struct.unpack('<'+'f'*(vertices*2),geometry)):
                raise ValueError('nonfinite geometry')
            records.append((rid,vertices,geometry))
        if len({r[0] for r in records}) != count:
            raise ValueError('duplicate room ID')
        blocks.append(Block(p,q,stride,tuple(records)))
        if stride == SIZE:
            rooms = tuple(Room(data[p+24+i*stride:p+24+(i+1)*stride]) for i in range(count))
        p = q
    if any(b.records != blocks[0].records for b in blocks) or len(set(headers)) != 1:
        raise ValueError('room copies disagree')
    tails = []
    for _ in range(2):
        n = u32(data,p)
        q = p+4+n
        if n == 0 or q > len(data):
            raise ValueError('bad opaque tail block length')
        tails.append((p,q)); p = q
    if p != len(data):
        raise ValueError('unaccounted trailing bytes')
    return Audit(expected_id,grid,end,tuple(blocks),tuple(tails),rooms)


def simulate(data, expected_id, room_id, points):
    """Edit SAME-count points in four in-memory copies; return audit only.

    This is a byte-diff experiment, not firmware acceptance or map safety.
    Geometry clearance/overlap, derived fields and checksum contracts are
    still external blockers. Deliberately never returns the modified bytes.
    """
    before = audit(data,expected_id)
    match = [r for r in before.rooms if r.id == room_id]
    if len(match) != 1:
        raise ValueError('room not found')
    old = match[0]
    new = next(r for r in replace_geometry(before.rooms,room_id,points) if r.id == room_id)
    if old.count != new.count:
        raise ValueError('vertex-count changes unsupported')
    old_bytes = old.raw[124:124+old.count*8]
    new_bytes = new.raw[124:124+new.count*8]
    changed = {i for i,(a,b) in enumerate(zip(old_bytes,new_bytes)) if a!=b}
    if not changed:
        raise ValueError('no geometry change')
    simulated = bytearray(data)
    allowed = set()
    starts = []
    for block in before.blocks:
        i = next(i for i,r in enumerate(block.records) if r[0] == room_id)
        start = block.offset+24+i*block.stride+block.stride-256
        if data[start:start+len(old_bytes)] != old_bytes:
            raise ValueError('geometry drift')
        starts.append(start)
        simulated[start:start+len(new_bytes)] = new_bytes
        allowed.update(start+i for i in changed)
    after_bytes = bytes(simulated)
    after = audit(after_bytes,expected_id)
    diff = {i for i,(a,b) in enumerate(zip(data,after_bytes)) if a!=b}
    if diff != allowed or len(data) != len(after_bytes):
        raise ValueError('unexpected changes')
    if next(r for r in after.rooms if r.id==room_id).raw != new.raw:
        raise ValueError('roundtrip mismatch')
    return {'copy_count':len(starts),'changed_bytes':len(diff),'changed_bytes_per_copy':len(changed),
            'source_sha256':hashlib.sha256(data).hexdigest(),'length_unchanged':True,
            'opaque_tails_unchanged':True,'firmware_acceptance_verified':False,
            'safe_to_install':False}
