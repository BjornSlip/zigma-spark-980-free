import os,json,pathlib,unittest,hashlib
from dataclasses import replace
from native_rooms import locate_records
from test_native_rooms import record
from map_guard import Grid,assess_extension,triangulate,overlap

# Positive x grid; native y is negated. Use 1m synthetic resolution.
def room(rid,p):
    return record(rid,tuple((x,-y) for x,y in p))
R=((2,2),(4,2),(4,4),(2,4))
E=((2,2),(5,2),(5,4),(2,4))

class GuardTests(unittest.TestCase):
    def setUp(self):
        self.grid=Grid(10,10,(0,0),1.,(0,)*100)
        self.rooms=(room(7,R),)
    def assess(self,p=E,grid=None,rooms=None):
        return assess_extension(grid or self.grid,rooms or self.rooms,7,tuple((x,-y) for x,y in p))
    def test_free_extension(self):
        v=self.assess()
        self.assertTrue(v.permitted)
        self.assertAlmostEqual(v.added_m2,2)
    def test_existing_obstacles_not_new(self):
        cells=list(self.grid.cells); cells[22]=1
        self.assertTrue(self.assess(grid=replace(self.grid,cells=tuple(cells))).permitted)
    def test_non_free_cells(self):
        for c in (1,2,3):
            cells=list(self.grid.cells); cells[24]=c
            self.assertIn(f"non_free_cell:{c}",self.assess(grid=replace(self.grid,cells=tuple(cells))).reasons)
    def test_overlap_even_subcell(self):
        other=room(8,((4.8,2.4),(5.4,2.4),(5.4,3.2),(4.8,3.2)))
        self.assertIn("room_overlap:8",self.assess(rooms=self.rooms+(other,)).reasons)
    def test_shared_boundary_allowed(self):
        other=room(8,((5,2),(6,2),(6,4),(5,4)))
        self.assertTrue(self.assess(rooms=self.rooms+(other,)).permitted)
    def test_no_go_partial(self):
        zone=((4.9,2.1),(5.3,2.1),(5.3,2.3),(4.9,2.3))
        self.assertIn("forbidden_zone:0",self.assess(grid=replace(self.grid,zones=(zone,))).reasons)
    def test_virtual_wall(self):
        for wall in (((4.5,1),(4.5,5)),((5,2.5),(5,3.5))):
            self.assertIn("virtual_wall:0",self.assess(grid=replace(self.grid,walls=(wall,))).reasons)
    def test_not_extension_and_outside(self):
        self.assertIn("not_an_extension",self.assess(((3,2),(5,2),(5,4),(3,4))).reasons)
        self.assertIn("outside_raster",self.assess(((2,2),(11,2),(11,4),(2,4))).reasons)
        self.assertIn("no_added_area",self.assess(R).reasons)
    def test_concave_overlap(self):
        p=((0,0),(3,0),(3,1),(1,1),(1,3),(0,3))
        q=((1,1),(3,1),(3,3),(1,3))
        self.assertAlmostEqual(overlap(triangulate(p),triangulate(p)),5)
        self.assertAlmostEqual(overlap(triangulate(p),triangulate(q)),0)
    @unittest.skipUnless(os.environ.get("ZIGMA_OFFLINE_FIXTURES"),"Private fixtures not bundled")
    def test_real_snapshot_and_raster(self):
        p=pathlib.Path(os.environ["ZIGMA_OFFLINE_FIXTURES"])
        load=lambda f:json.loads((p/f).read_text(encoding="utf-8-sig"))
        raw=(p/"MAP_31").read_bytes()
        snap=load("record-spatial.json")
        _,rooms=locate_records(raw,snap)
        grid=Grid.from_snapshot(snap)
        # Cross-check bit order via the separately captured later raster + API:
        # do not mix the later raster's geometry with the historical rooms.
        raster=load("raster.json"); merged={**snap,**raster}
        self.assertEqual(Grid.from_snapshot(merged).cells,tuple(load("map.json")["cells"]))
        r=next(r for r in rooms if r.id==7)
        self.assertIn("no_added_area",assess_extension(grid,rooms,7,r.points).reasons)
        # Observed historical Room 7 candidate: move a subset of its north
        # edge by 60cm (passes) versus 70cm (hits occupied/unknown cells).
        trial=lambda delta: tuple((x,y+delta if i in (0,1,2,3,4) else y)
                                  for i,(x,y) in enumerate(r.points))
        v=assess_extension(grid,rooms,7,trial(.6))
        self.assertTrue(v.permitted)
        self.assertAlmostEqual(v.added_m2,1.515,places=3)
        v=assess_extension(grid,rooms,7,trial(.7))
        self.assertFalse(v.permitted)
        self.assertIn("non_free_cell:1",v.reasons)
        self.assertIn("non_free_cell:3",v.reasons)
        # Large artificial extension must fail; no actual new room is installed.
        v=assess_extension(grid,rooms,7,tuple((-100 if x==min(x for x,y in r.points) else x,y) for x,y in r.points))
        self.assertFalse(v.permitted)
        self.assertEqual(hashlib.sha256(raw).digest(),hashlib.sha256((p/"MAP_31").read_bytes()).digest())

if __name__=="__main__": unittest.main(verbosity=2)
