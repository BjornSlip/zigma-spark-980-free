import os
import json
import hashlib
import pathlib
import struct
import unittest
from native_rooms import Room, locate_records, replace_geometry, SIZE

def record(rid, points):
    b = bytearray((i*19+3)%256 for i in range(SIZE))
    struct.pack_into("<I", b, 0, rid)
    struct.pack_into("<I", b, 120, len(points))
    for i,p in enumerate(points):
        struct.pack_into("<ff", b, 124+i*8, *p)
    return Room(bytes(b))

SQUARE = ((0.,0.),(2.,0.),(2.,2.),(0.,2.))
EXTENDED = ((-1.,0.),(2.,0.),(2.,2.),(-1.,2.))

class NativeTests(unittest.TestCase):
    def setUp(self):
        self.rooms = (record(7,SQUARE),record(8,((2.,0.),(4.,0.),(4.,2.),(2.,2.))))

    def test_roundtrip(self):
        self.assertEqual(replace_geometry(self.rooms,7,SQUARE),self.rooms)

    def test_edit_preserves_other_records_and_metadata(self):
        new = replace_geometry(self.rooms,7,EXTENDED)
        self.assertEqual(new[0].points,EXTENDED)
        self.assertEqual(new[0].raw[:120],self.rooms[0].raw[:120])
        self.assertEqual(new[0].raw[156:], self.rooms[0].raw[156:])
        self.assertEqual(new[1].raw,self.rooms[1].raw)
        self.assertEqual(self.rooms[0].points,SQUARE)

    def test_add_and_remove(self):
        polygon = ((0.,0.),(1.,0.),(2.,0.),(2.,2.),(0.,2.))
        new = replace_geometry(self.rooms,7,polygon)
        self.assertEqual(new[0].count,5)
        self.assertEqual(replace_geometry(new,7,SQUARE)[0].points,SQUARE)

    def test_reject_invalid_geometry(self):
        for points in [((0,0),(1,1)), ((0,0),(2,2),(0,2),(2,0),(3,0)),
                       ((0,0),(2,0),(1,0),(2,2),(0,2)),
                       ((0,0),(2,0),(2,2),(0,0)),
                       ((0,0),(float("nan"),0),(2,2)),
                       ((0,0),(1,0),(2,0)), tuple(reversed(SQUARE)),
                       tuple((i,i*i) for i in range(33))]:
            with self.subTest(points=points), self.assertRaises(ValueError):
                replace_geometry(self.rooms,7,points)

    def test_reject_missing_duplicate_or_malformed(self):
        with self.assertRaises(ValueError): replace_geometry(self.rooms,99,SQUARE)
        with self.assertRaises(ValueError): replace_geometry((self.rooms[0],)*2,7,SQUARE)
        with self.assertRaises(ValueError): Room(b"short")
        b = bytearray(self.rooms[0].raw)
        struct.pack_into("<I",b,120,33)
        with self.assertRaises(ValueError): Room(bytes(b))

    def test_locate_and_reject_ambiguous(self):
        snap = {"MapResolution":.05, "room_zone_info":[
            {"room_id":r.id,"room_point_x":[round(x*200) for x,y in r.points],
             "room_point_y":[round(-y*200) for x,y in r.points]} for r in self.rooms]}
        raw = b"".join(r.raw for r in self.rooms)
        self.assertEqual(locate_records(b"prefix"+raw+b"suffix",snap),(6,self.rooms))
        with self.assertRaises(ValueError): locate_records(raw+raw,snap)
        with self.assertRaises(ValueError): locate_records(raw[:-1],snap)

    @unittest.skipUnless(os.environ.get("ZIGMA_OFFLINE_FIXTURES"),"Private fixtures not bundled")
    def test_real_map_read_only(self):
        path = pathlib.Path(os.environ["ZIGMA_OFFLINE_FIXTURES"])
        source = path/"MAP_31"
        before = source.read_bytes()
        snap = json.loads((path/"record-spatial.json").read_text(encoding="utf-8-sig"))
        offset, rooms = locate_records(before,snap)
        self.assertGreaterEqual(offset,0)
        self.assertEqual([r.id for r in rooms],[r["room_id"] for r in snap["room_zone_info"]])
        room = rooms[2]
        self.assertEqual(room.count,20)
        self.assertEqual(replace_geometry(rooms,7,room.points),rooms)
        # A small artificial displacement of just one vertex: not a proposed
        # real boundary, and not passed to any firmware or saved as a map.
        points = list(room.points)
        x,y = points[0]
        points[0] = (x,y+.01)
        new = replace_geometry(rooms,7,points)
        self.assertEqual(new[2].raw[:124],room.raw[:124])
        self.assertEqual(new[2].raw[132:],room.raw[132:])
        self.assertEqual(new[:2]+new[3:],rooms[:2]+rooms[3:])
        self.assertEqual(hashlib.sha256(source.read_bytes()).digest(),
                         hashlib.sha256(before).digest())

if __name__ == "__main__":
    unittest.main(verbosity=2)
