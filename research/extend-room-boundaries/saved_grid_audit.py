"""Conservative, read-only native GRID v2 audit for the observed relo v7 maps.

The preview format in zigma_maps.c exposes a 16-bit correspondence-cost raster
and origins. Treat only the maximal stored value (32767) as a candidate free
cell; all other values are blocked/unknown. This is a conservative research
heuristic, NOT a proven firmware planner occupancy or clearance contract.
"""
from dataclasses import replace
import math
import struct
from map_guard import Grid, assess_extension, point_in, wall_added
from native_rooms import replace_geometry
from tail_audit import inspect


def decompress_block(src, expected):
    """Strict bounded raw LZ4 decoding; no additional dependencies."""
    if not isinstance(src,bytes) or not 0<expected<=2_000_000:
        raise ValueError('unsupported LZ4 input')
    out=bytearray(); pos=0
    def length(n):
        nonlocal pos
        if n==15:
            while True:
                if pos>=len(src):raise ValueError('truncated LZ4 length')
                b=src[pos];pos+=1;n+=b
                if n>expected:raise ValueError('LZ4 length exceeds output')
                if b!=255:break
        return n
    while pos<len(src):
        token=src[pos];pos+=1
        n=length(token>>4)
        if pos+n>len(src) or len(out)+n>expected:
            raise ValueError('LZ4 literal exceeds bounds')
        out.extend(src[pos:pos+n]);pos+=n
        if pos==len(src):break
        if pos+2>len(src):raise ValueError('truncated LZ4 offset')
        offset=src[pos]|src[pos+1]<<8;pos+=2
        if offset==0 or offset>len(out):raise ValueError('invalid LZ4 offset')
        n=length(token&15)+4
        if len(out)+n>expected:raise ValueError('LZ4 match exceeds bounds')
        for _ in range(n):out.append(out[-offset])
    if len(out)!=expected:raise ValueError('LZ4 decoded size mismatch')
    return bytes(out)


def saved_grid(data,expected_id):
    a,ex,g=inspect(data,expected_id);start=a.grid_offset
    r,lim_x,lim_y=struct.unpack_from('<ddd',data,start+16)
    w,h=struct.unpack_from('<II',data,start+40)
    packed=struct.unpack_from('<I',data,start+80)[0]
    if not all(math.isfinite(v) for v in (r,lim_x,lim_y)):
        raise ValueError('nonfinite grid limits')
    # Match the saved preview coordinate frame: column origin is max_y/r,
    # row origin max_x/r; native display coordinates x/r and -y/r.
    raw=decompress_block(data[start+120:start+120+packed],2*w*h)
    costs=tuple(v[0] for v in struct.iter_unpack('<H',raw))
    if any(v>32767 for v in costs):raise ValueError('invalid correspondence cost')
    grid=Grid(w,h,(lim_y/r,lim_x/r),r,tuple(0 if v==32767 else 3 if v==0 else 1 for v in costs))
    grid=replace(grid,zones=tuple(grid.meters(p) for _,p in ex.zones),
                 walls=tuple(grid.meters(p) for _,p in ex.walls))
    return a,grid,g


def assess_saved(data,expected_id,room_id,candidate):
    """Use rooms, occupancy heuristic, exclusions and graph from one file."""
    a,grid,g=saved_grid(data,expected_id)
    original=next((r for r in a.rooms if r.id==room_id),None)
    if original is None:raise ValueError('room not found')
    updated=next(r for r in replace_geometry(a.rooms,room_id,candidate) if r.id==room_id)
    verdict=assess_extension(grid,a.rooms,room_id,updated.points)
    changed=sum(point_in(p,original.points)!=point_in(p,updated.points) for p in g.nodes)
    touched=sum(wall_added(g.nodes[i],g.nodes[j],original.points,updated.points) for i,j in g.edges)
    return {'saved_grid_guard':verdict,'changed_graph_node_memberships':changed,
            'edges_intersecting_added_region':touched,'native_acceptance_verified':False,
            'safe_to_install':False}
