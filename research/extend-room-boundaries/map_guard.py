"""Offline-only, extension-first geometry checks. No transport or file writer."""
import base64
import math
from dataclasses import dataclass
from native_rooms import signed_area, cross, validate, replace_geometry, locate_records

# All geometry here is in grid-cell coordinates; this is a numerical research
# tolerance (square cells), not a physical clearance or navigation guarantee.
EPS = 1e-6


def edges(p):
    return zip(p, p[1:]+p[:1])


def triangulate(poly):
    """Ear clipping, simple polygons only, with collinear vertices removed."""
    p = list(poly)
    validate(tuple(p))
    if signed_area(tuple(p)) < 0:
        p.reverse()
    while len(p) > 3:
        for i in range(len(p)):
            if abs(cross(p[i-1],p[i],p[(i+1)%len(p)])) < 1e-10:
                p.pop(i)
                break
        else:
            break
    out = []
    while len(p) > 3:
        for i,b in enumerate(p):
            a,c = p[i-1],p[(i+1)%len(p)]
            if cross(a,b,c) <= 1e-10:
                continue
            if any(min(cross(a,b,q),cross(b,c,q),cross(c,a,q)) >= -1e-10
                   for j,q in enumerate(p) if j not in ((i-1)%len(p),i,(i+1)%len(p))):
                continue
            out.append((a,b,c))
            p.pop(i)
            break
        else:
            raise ValueError("Cannot triangulate geometry")
    out.append(tuple(p))
    return tuple(out)


def convex_intersection(subject, clip):
    """Clip a convex polygon by a CCW convex polygon."""
    p = list(subject)
    for a,b in edges(clip):
        if not p:
            break
        prev = p[-1]
        dp = cross(a,b,prev)
        result = []
        for cur in p:
            dc = cross(a,b,cur)
            if (dc >= 0) != (dp >= 0):
                t = dp/(dp-dc)
                result.append((prev[0]+t*(cur[0]-prev[0]),
                               prev[1]+t*(cur[1]-prev[1])))
            if dc >= 0:
                result.append(cur)
            prev,dp = cur,dc
        p = result
    return abs(signed_area(tuple(p))) if len(p)>=3 else 0.


def bounds(p):
    return min(x for x,y in p),min(y for x,y in p),max(x for x,y in p),max(y for x,y in p)


def intersects_box(a,b):
    return a[0]<b[2] and b[0]<a[2] and a[1]<b[3] and b[1]<a[3]


def overlap(a,b):
    return sum(convex_intersection(t,u) for t in a for u in b
               if intersects_box(bounds(t),bounds(u)))


def point_in(p, poly):
    # Inclusive, so an added boundary touching a virtual wall is refused.
    inside=False
    x,y=p
    for a,b in edges(poly):
        if (abs(cross(a,b,p)) <= 1e-8 and
            min(a[0],b[0])-1e-8<=x<=max(a[0],b[0])+1e-8 and
            min(a[1],b[1])-1e-8<=y<=max(a[1],b[1])+1e-8):
            return True
        if (a[1]>y)!=(b[1]>y) and x < a[0]+(b[0]-a[0])*(y-a[1])/(b[1]-a[1]):
            inside=not inside
    return inside


def wall_added(a,b,old,new):
    # Partition the segment at every intersection with polygon edges, then
    # examine all endpoints and interval midpoints. Handles collinear contact.
    dx,dy=b[0]-a[0],b[1]-a[1]
    d2=dx*dx+dy*dy
    if d2==0:
        raise ValueError("Degenerate virtual wall")
    ts=[0.,1.]
    for p,q in list(edges(old))+list(edges(new)):
        ex,ey=q[0]-p[0],q[1]-p[1]
        det=dx*ey-dy*ex
        ax,ay=p[0]-a[0],p[1]-a[1]
        if abs(det)>1e-12:
            t=(ax*ey-ay*ex)/det
            u=(ax*dy-ay*dx)/det
            if 0<=t<=1 and 0<=u<=1:
                ts.append(t)
        elif abs(ax*dy-ay*dx)<1e-8:
            for v in (p,q):
                ts.append(max(0.,min(1.,((v[0]-a[0])*dx+(v[1]-a[1])*dy)/d2)))
    ts=sorted(set(ts))
    for t in ts+[(s+t)/2 for s,t in zip(ts,ts[1:])]:
        p=(a[0]+t*dx,a[1]+t*dy)
        if point_in(p,new) and not point_in(p,old):
            return True
    return False


@dataclass(frozen=True)
class Grid:
    width: int
    height: int
    origin: tuple
    resolution: float
    cells: tuple
    zones: tuple = ()
    walls: tuple = ()

    def __post_init__(self):
        if not (1<self.width<=4096 and 1<self.height<=4096 and
                len(self.cells)==self.width*self.height and
                len(self.origin)==2 and all(math.isfinite(v) for v in self.origin)
                and math.isfinite(self.resolution) and self.resolution>0):
            raise ValueError("Invalid raster")
        if any(c not in (0,1,2,3) for c in self.cells):
            raise ValueError("Unsupported raster cell")

    def meters(self, points):
        ox,oy=self.origin
        return tuple((ox+x/self.resolution,oy-y/self.resolution) for x,y in points)

    @classmethod
    def from_snapshot(cls,s):
        w,h=s["MapWidth"],s["MapHigh"]
        if not isinstance(w,int) or not isinstance(h,int) or not (1<w<=4096 and 1<h<=4096):
            raise ValueError("Invalid raster dimensions")
        raw=base64.b64decode(s["MapData"],validate=True)
        if len(raw)!=(w*h+3)//4:
            raise ValueError("Raster length mismatch")
        cells=tuple((b>>shift)&3 for b in raw for shift in (6,4,2,0))[:w*h]
        ox,oy=s["MapOrigin"]
        def grid_points(xs,ys):
            if len(xs)!=len(ys): raise ValueError("Coordinate count mismatch")
            pts=tuple((ox+x,oy+y) for x,y in zip(xs,ys))
            if not all(math.isfinite(v) for p in pts for v in p):
                raise ValueError("Non-finite exclusion geometry")
            return pts
        zones=tuple(grid_points(z["x"],z["y"]) for z in s["forbidden_zone_info"])
        wall=grid_points(s["laser_wall_line_x"],s["laser_wall_line_y"])
        if len(wall)%2: raise ValueError("Odd virtual wall endpoint count")
        return cls(w,h,(ox,oy),s["MapResolution"],cells,zones,tuple(zip(wall[::2],wall[1::2])))


@dataclass(frozen=True)
class Verdict:
    permitted: bool
    added_m2: float
    reasons: tuple


def assess_extension(grid, rooms, room_id, candidate):
    """Check added coverage only. Does not certify navigation or old geometry."""
    updated=replace_geometry(rooms,room_id,candidate) # exact native float32
    old=grid.meters(next(r.points for r in rooms if r.id==room_id))
    new=grid.meters(next(r.points for r in updated if r.id==room_id))
    ot,nt=triangulate(old),triangulate(new)
    oa,na=abs(signed_area(old)),abs(signed_area(new))
    added=max(0.,na-oa)
    reasons=[]
    if oa-overlap(ot,nt)>EPS:
        return Verdict(False,added*grid.resolution**2,("not_an_extension",))
    if added<=EPS:
        return Verdict(False,0.,("no_added_area",))
    x0,y0,x1,y1=bounds(new)
    if x0<0 or y0<0 or x1>grid.width or y1>grid.height:
        return Verdict(False,added*grid.resolution**2,("outside_raster",))
    for room in rooms:
        if room.id==room_id: continue
        rt=triangulate(grid.meters(room.points))
        if overlap(nt,rt)-overlap(ot,rt)>EPS:
            reasons.append(f"room_overlap:{room.id}")
    for i,zone in enumerate(grid.zones):
        zt=triangulate(zone)
        if overlap(nt,zt)-overlap(ot,zt)>EPS:
            reasons.append(f"forbidden_zone:{i}")
    for i,(a,b) in enumerate(grid.walls):
        if wall_added(a,b,old,new):
            reasons.append(f"virtual_wall:{i}")
    # Non-free cells (including unknown and unsupported cell 2) are refused
    # only if the mathematical area covered by the extension increases.
    ob=[(t,bounds(t)) for t in ot]
    nb=[(t,bounds(t)) for t in nt]
    blocked=set()
    for y in range(math.floor(y0),math.ceil(y1)):
        for x in range(math.floor(x0),math.ceil(x1)):
            cell=grid.cells[y*grid.width+x]
            if cell==0: continue
            box=(x,y,x+1,y+1)
            rect=((x,y),(x+1,y),(x+1,y+1),(x,y+1))
            amount=sum(convex_intersection(t,rect) for t,b in nb if intersects_box(b,box))
            if amount<=EPS: continue
            previous=sum(convex_intersection(t,rect) for t,b in ob if intersects_box(b,box))
            if amount-previous>EPS: blocked.add(cell)
    reasons.extend(f"non_free_cell:{c}" for c in sorted(blocked))
    return Verdict(not reasons,added*grid.resolution**2,tuple(reasons))


def check_snapshot(map_bytes,snapshot,room_id,candidate):
    """Bind the candidate to matching, same-capture native geometry and raster."""
    _,rooms=locate_records(map_bytes,snapshot)
    grid=Grid.from_snapshot(snapshot)
    return assess_extension(grid,rooms,room_id,candidate)
