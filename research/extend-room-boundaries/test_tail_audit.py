import json, os, pathlib, struct, unittest
from tail_audit import exclusions, topology, inspect, assess_historical, TRI_BYTES, GRAPH_SIZE, compare_snapshot


def ex_fixture():
    return struct.pack('<fIIII',.05,1,1,0,0)+struct.pack('<Iffff',3,1,2,3,4)+struct.pack('<Iffffffff',3,0,0,0,1,1,1,1,0)


def graph_fixture():
    b=bytearray(GRAPH_SIZE); struct.pack_into('<I',b,0,3)
    for i,j in ((1,0),(2,1)):
        k=i*(i+1)//2+j;b[4+k//8]|=1<<(k%8)
    struct.pack_into('<ffffff',b,4+TRI_BYTES,0,0,1,0,2,0)
    return bytes(b)

class TailTests(unittest.TestCase):
    def test_exclusions(self):
        ex=exclusions(ex_fixture());self.assertEqual((len(ex.walls),len(ex.zones)),(1,1))
        self.assertAlmostEqual(ex.resolution,.05)
    def test_unknown_exclusion_mode(self):
        b=bytearray(ex_fixture());b[20]=2
        with self.assertRaises(ValueError):exclusions(bytes(b))
    def test_exclusion_length(self):
        with self.assertRaises(ValueError):exclusions(ex_fixture()[:-1])
    def test_exclusion_unknown_header(self):
        b=bytearray(ex_fixture());b[12]=1
        with self.assertRaises(ValueError):exclusions(bytes(b))
    def test_graph(self):
        g=topology(graph_fixture());self.assertEqual(g.edges,((1,0),(2,1)))
        self.assertEqual(len(g.nodes),3)
    def test_inactive_bit(self):
        b=bytearray(graph_fixture());b[5]|=128
        with self.assertRaises(ValueError):topology(bytes(b))
    def test_self_loop(self):
        b=bytearray(graph_fixture());b[4]|=1
        with self.assertRaises(ValueError):topology(bytes(b))
    def test_disconnected(self):
        b=bytearray(graph_fixture());b[4]&=~16
        with self.assertRaises(ValueError):topology(bytes(b))
    def test_nonzero_inactive_coordinate(self):
        b=bytearray(graph_fixture());b[-1]=1
        with self.assertRaises(ValueError):topology(bytes(b))
    def test_snapshot_mismatch_visible(self):
        s={'laser_wall_line_x':[20,60],'laser_wall_line_y':[-40,-80],
           'forbidden_zone_info':[{'x':[0,0,20,20],'y':[0,-20,-20,0],'can_clean':False,'can_mop':False}]}
        e=exclusions(ex_fixture());self.assertEqual(compare_snapshot(e,s)['zones_matching'],1)
        s['forbidden_zone_info'][0]['x'][0]=2
        self.assertEqual(compare_snapshot(e,s)['zones_matching'],0)
    @unittest.skipUnless(os.environ.get('ZIGMA_OFFLINE_FIXTURES'),'Private fixtures not bundled')
    def test_both_real_tails_and_corrected_historical_guard(self):
        p=pathlib.Path(os.environ['ZIGMA_OFFLINE_FIXTURES'])
        for mid,zone_count,wall_count,nodes in ((31,3,1,49),(32,1,0,51)):
            f=p/f'MAP_{mid}';b=f.read_bytes();a,e,g=inspect(b,mid)
            self.assertEqual((len(e.zones),len(e.walls),len(g.nodes),len(g.edges)),(zone_count,wall_count,nodes,nodes-1))
            if mid==31:
                s=json.loads((p/'record-spatial.json').read_text(encoding='utf-8-sig'))
                r=next(r for r in a.rooms if r.id==7)
                trial=lambda delta:tuple((x,y+delta if j<5 else y) for j,(x,y) in enumerate(r.points))
                for delta in (.05,.6):
                    result=assess_historical(b,mid,s,7,trial(delta));print('corrected historical trial',delta,result)
                    self.assertTrue(result['historical_guard'].permitted)
                    self.assertEqual(result['snapshot_comparison']['zones_matching'],2)
                    self.assertEqual(result['changed_graph_node_memberships'],0)
                    self.assertEqual(result['edges_intersecting_added_region'],0)
                    self.assertFalse(result['safe_to_install'])
                oversize=assess_historical(b,mid,s,7,trial(.7))
                self.assertFalse(oversize['historical_guard'].permitted)
            self.assertEqual(f.read_bytes(),b)

if __name__=='__main__':unittest.main(verbosity=2)
