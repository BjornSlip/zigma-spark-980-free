import os,pathlib,unittest
from saved_grid_audit import decompress_block,saved_grid,assess_saved

class SavedGridTests(unittest.TestCase):
    def test_literal(self):self.assertEqual(decompress_block(b'\x30abc',3),b'abc')
    def test_overlapping_match(self):self.assertEqual(decompress_block(b'\x12a\x01\x00',7),b'a'*7)
    def test_extended_length(self):self.assertEqual(decompress_block(b'\xf0\x01'+b'a'*16,16),b'a'*16)
    def test_invalid_offset(self):
        with self.assertRaises(ValueError):decompress_block(b'\x12a\x00\x00',7)
    def test_truncated_literal(self):
        with self.assertRaises(ValueError):decompress_block(b'\x30ab',3)
    def test_overflow(self):
        with self.assertRaises(ValueError):decompress_block(b'\x12a\x01\x00',6)
    def test_wrong_output_length(self):
        with self.assertRaises(ValueError):decompress_block(b'\x30abc',4)
    @unittest.skipUnless(os.environ.get('ZIGMA_OFFLINE_FIXTURES'),'Private fixtures not bundled')
    def test_real_native_grids(self):
        p=pathlib.Path(os.environ['ZIGMA_OFFLINE_FIXTURES'])
        for mid in (31,32):
            f=p/f'MAP_{mid}';b=f.read_bytes();a,grid,g=saved_grid(b,mid)
            self.assertEqual((grid.width,grid.height,len(grid.cells)),(320,400,128000))
            self.assertEqual(set(grid.cells),{0,1,3})
            if mid==31:
                r=next(r for r in a.rooms if r.id==7)
                trial=lambda d:tuple((x,y+d if j<5 else y) for j,(x,y) in enumerate(r.points))
                for d in (.05,.6):
                    result=assess_saved(b,mid,7,trial(d));print('saved native raster trial',d,result)
                    self.assertTrue(result['saved_grid_guard'].permitted)
                    self.assertEqual(result['changed_graph_node_memberships'],0)
                    self.assertEqual(result['edges_intersecting_added_region'],0)
                    self.assertFalse(result['safe_to_install'])
                self.assertFalse(assess_saved(b,mid,7,trial(.7))['saved_grid_guard'].permitted)
            self.assertEqual(f.read_bytes(),b)

if __name__=='__main__':unittest.main(verbosity=2)
