"""Read-only inspection of the observed Issue04 relo v7 tail blocks.

These are empirical layouts, NOT vendor contracts. No map writer, IPC or robot
access. Reject unknown variants instead of interpreting them optimistically.
"""
from dataclasses import dataclass, replace
import math
import struct
from container_audit import audit
from native_rooms import replace_geometry
from map_guard import Grid, assess_extension, point_in, wall_added

MAX_NODES = 256
TRI_BYTES = MAX_NODES*(MAX_NODES+1)//16  # 4112, including diagonal bits
GRAPH_SIZE = 4+TRI_BYTES+MAX_NODES*8


def points(raw, offset, n):
    p = tuple(struct.unpack_from('<ff', raw, offset+i*8) for i in range(n))
    if not all(math.isfinite(v) for q in p for v in q):
        raise ValueError('nonfinite coordinate')
    return p


@dataclass(frozen=True)
class Exclusions:
    resolution: float
    walls: tuple  # (raw mode, points)
    zones: tuple


@dataclass(frozen=True)
class Graph:
    nodes: tuple
    edges: tuple  # (larger index, smaller index)


def exclusions(raw):
    if len(raw)<20:
        raise ValueError('short exclusion header')
    res,nw,nz,u1,u2=struct.unpack_from('<fIIII',raw)
    if (not math.isfinite(res) or not 0<res<=1 or u1 or u2 or
            len(raw)!=20+20*nw+36*nz):
        raise ValueError('unsupported exclusion layout')
    p=20; runs=[]
    for count,n in ((nw,2),(nz,4)):
        entries=[]
        for _ in range(count):
            mode=struct.unpack_from('<I',raw,p)[0]
            # Mode 3 is observed for a wall and zones blocking both functions.
            # Other modes have not been established.
            if mode!=3:
                raise ValueError('unsupported exclusion mode')
            coords=points(raw,p+4,n)
            if len(set(coords))!=n:
                raise ValueError('degenerate exclusion')
            entries.append((mode,coords));p+=4+8*n
        runs.append(tuple(entries))
    return Exclusions(res,*runs)


def topology(raw):
    if len(raw)!=GRAPH_SIZE:
        raise ValueError('unsupported topology block size')
    n=struct.unpack_from('<I',raw)[0]
    if not 1<=n<=MAX_NODES:
        raise ValueError('unsupported topology node count')
    bits=raw[4:4+TRI_BYTES]
    def bit(i,j):
        k=i*(i+1)//2+j
        return (bits[k//8]>>(k%8))&1
    if any(bit(i,i) for i in range(n)):
        raise ValueError('self-loop in observed topology encoding')
    edges=tuple((i,j) for i in range(n) for j in range(i) if bit(i,j))
    if len(edges)!=sum(v.bit_count() for v in bits):
        raise ValueError('unexpected inactive bits')
    # Both samples encode connected trees; deliberately restrict this audit
    # to the observed topology. Do not claim other firmware cannot save cycles.
    if len(edges)!=n-1:
        raise ValueError('not an observed tree topology')
    adj=[set() for _ in range(n)]
    for i,j in edges:
        adj[i].add(j);adj[j].add(i)
    seen={0};todo=[0]
    while todo:
        for j in adj[todo.pop()]-seen:
            seen.add(j);todo.append(j)
    if len(seen)!=n:
        raise ValueError('disconnected topology')
    offset=4+TRI_BYTES
    nodes=points(raw,offset,n)
    if len(set(nodes))!=n or any(raw[offset+8*n:]):
        raise ValueError('duplicate nodes or nonzero inactive coordinates')
    return Graph(nodes,edges)


def inspect(data, expected_id):
    a=audit(data,expected_id)
    payload=lambda spans:data[spans[0]+4:spans[1]]
    e=exclusions(payload(a.tails[0]));g=topology(payload(a.tails[1]))
    grid_res=struct.unpack_from('<d',data,a.grid_offset+16)[0]
    if not math.isclose(e.resolution,grid_res,rel_tol=1e-6):
        raise ValueError('native exclusion and GRID resolutions disagree')
    return a,e,g


def compare_snapshot(ex,snapshot):
    """Report mismatches, never assume an older snapshot matches stored zones."""
    r=ex.resolution
    def to_native(xs,ys):
        if len(xs)!=len(ys):raise ValueError('snapshot coordinate mismatch')
        return tuple((float(x)*r,-float(y)*r) for x,y in zip(xs,ys))
    def equal(a,b):
        return len(a)==len(b) and all(math.isclose(x,y,abs_tol=1e-5,rel_tol=0)
                                     for p,q in zip(a,b) for x,y in zip(p,q))
    walls=to_native(snapshot['laser_wall_line_x'],snapshot['laser_wall_line_y'])
    if len(walls)%2:raise ValueError('odd snapshot wall endpoints')
    walls=tuple(zip(walls[::2],walls[1::2]));zones=snapshot['forbidden_zone_info']
    zpts=tuple(to_native(z['x'],z['y']) for z in zones)
    return {'walls_count_matches':len(walls)==len(ex.walls),
            'zones_count_matches':len(zpts)==len(ex.zones),
            'walls_matching':sum(equal(w,p) for w,(_,p) in zip(walls,ex.walls)),
            'zones_matching':sum(equal(z,p) and src.get('can_clean') is False and
                                 src.get('can_mop') is False
                                 for z,src,(_,p) in zip(zpts,zones,ex.zones))}


def assess_historical(data, expected_id, snapshot, room_id, candidate):
    """Historical raster + exact saved exclusions; still not runtime safety.

    Also report graph node-membership and added-region edge intersection.
    Unchanged graph geometry does not prove a native planner needs no rebuild.
    """
    from native_rooms import locate_records
    a,ex,g=inspect(data,expected_id)
    if str(snapshot.get('map_id'))!=str(expected_id):
        raise ValueError('snapshot map identity mismatch')
    _,rooms=locate_records(data,snapshot)
    if rooms!=a.rooms:raise ValueError('historical room mismatch')
    grid=Grid.from_snapshot(snapshot)
    if not math.isclose(grid.resolution,ex.resolution,rel_tol=1e-6):
        raise ValueError('historical raster resolution mismatch')
    original=next(r for r in rooms if r.id==room_id)
    updated=next(r for r in replace_geometry(rooms,room_id,candidate) if r.id==room_id)
    # Use saved map wall/zone bytes, not stale room/wall JSON.
    corrected=replace(grid,zones=tuple(grid.meters(p) for _,p in ex.zones),
                      walls=tuple(grid.meters(p) for _,p in ex.walls))
    verdict=assess_extension(corrected,rooms,room_id,updated.points)
    changed=sum(point_in(p,original.points)!=point_in(p,updated.points) for p in g.nodes)
    touched=sum(wall_added(g.nodes[i],g.nodes[j],original.points,updated.points) for i,j in g.edges)
    return {'historical_guard':verdict,'snapshot_comparison':compare_snapshot(ex,snapshot),
            'changed_graph_node_memberships':changed,'edges_intersecting_added_region':touched,
            'native_acceptance_verified':False,'safe_to_install':False}
