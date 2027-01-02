import json, os, pathlib, struct, unittest, hashlib
from container_audit import audit, simulate, STRIDES
from native_rooms import locate_records
from map_guard import Grid, assess_extension


def fixture():
    def p32(n): return struct.pack('<I',n)
    room_points=((0.,0.),(2.,0.),(2.,2.),(0.,2.))
    g=bytearray(121);g[:4]=b'GRID'
    for off,val in [(4,2),(8,len(g)),(40,2),(44,2),(76,4),(80,1),(84,0)]:
        struct.pack_into('<I',g,off,val)
    struct.pack_into('<d',g,16,.05)
    data=bytearray(b'relo'+p32(7)+p32(0)+p32(123)+p32(0)+p32(31))+g
    for s in STRIDES:
        raw=bytearray(s);raw[:4]=p32(7);raw[s-260:s-256]=p32(4)
        raw[s-256:s-224]=b''.join(struct.pack('<ff',*p) for p in room_points)
        header=p32(1)+b'\0'*12+p32(1)
        data+=p32(len(header)+s)+header+raw
    data+=p32(3)+b'abc'+p32(3)+b'def'
    struct.pack_into('<I',data,8,len(data))
    return bytes(data)

class AuditTests(unittest.TestCase):
    def test_four_copies(self):
        a=audit(fixture(),31)
        self.assertEqual([x.stride for x in a.blocks],list(STRIDES))
        self.assertEqual(a.rooms[0].id,7)
        self.assertEqual(a.tails[-1][1],len(fixture()))
    def test_refuse_wrong_id(self):
        with self.assertRaises(ValueError):audit(fixture(),32)
    def test_refuse_version(self):
        b=bytearray(fixture());b[4]=6
        with self.assertRaises(ValueError):audit(bytes(b),31)
    def test_refuse_single_copy_mismatch(self):
        b=bytearray(fixture());a=audit(bytes(b),31);b[a.blocks[0].offset+44]^=1
        with self.assertRaises(ValueError):audit(bytes(b),31)
    def test_refuse_truncated_tail(self):
        b=bytearray(fixture()[:-1]);struct.pack_into('<I',b,8,len(b))
        with self.assertRaises(ValueError):audit(bytes(b),31)
    def test_refuse_extra_tail(self):
        b=bytearray(fixture()+b'X');struct.pack_into('<I',b,8,len(b))
        with self.assertRaises(ValueError):audit(bytes(b),31)
    def test_simulation(self):
        b=fixture();v=simulate(b,31,7,((0.,0.),(3.,0.),(3.,2.),(0.,2.)))
        self.assertEqual(v['changed_bytes'],4*v['changed_bytes_per_copy'])
        self.assertFalse(v['safe_to_install']);self.assertFalse(v['firmware_acceptance_verified'])
        self.assertEqual(v['source_sha256'],hashlib.sha256(b).hexdigest())
    def test_refuse_count_change(self):
        with self.assertRaises(ValueError):simulate(fixture(),31,7,((0.,0.),(1.,0.),(2.,0.),(2.,2.),(0.,2.)))
    def test_refuse_no_change(self):
        b=fixture()
        with self.assertRaises(ValueError):simulate(b,31,7,audit(b,31).rooms[0].points)
    @unittest.skipUnless(os.environ.get('ZIGMA_OFFLINE_FIXTURES'),'Private fixtures not bundled')
    def test_real_both_maps_and_historical_candidate(self):
        p=pathlib.Path(os.environ['ZIGMA_OFFLINE_FIXTURES'])
        for i in (31,32):
            f=p/f'MAP_{i}';b=f.read_bytes();a=audit(b,i)
            self.assertEqual(len(a.rooms),7)
            self.assertEqual(len(a.blocks),4)
            if i==31:
                snap=json.loads((p/'record-spatial.json').read_text(encoding='utf-8-sig'))
                off,rooms=locate_records(b,snap)
                self.assertEqual(off,a.blocks[-1].offset+24)
                self.assertEqual(rooms,a.rooms)
                r=next(r for r in rooms if r.id==7)
                points=tuple((x,y+.05 if j in range(5) else y) for j,(x,y) in enumerate(r.points))
                guard=assess_extension(Grid.from_snapshot(snap),rooms,7,points)
                self.assertTrue(guard.permitted,guard.reasons)
                report=simulate(b,i,7,points)
                self.assertFalse(report['safe_to_install'])
                print('Historical 5cm trial:',report,'added m2',guard.added_m2)
            self.assertEqual(f.read_bytes(),b)

if __name__=='__main__':unittest.main(verbosity=2)
