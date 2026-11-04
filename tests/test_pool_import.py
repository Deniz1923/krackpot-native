import importlib.util
from pathlib import Path
import unittest
spec=importlib.util.spec_from_file_location('pool_import',Path(__file__).resolve().parents[1]/'tools/import_pool_ranges.py')
m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
class ImportTests(unittest.TestCase):
    def setUp(self):
        self.meta=dict(collectionName='puzzle71',startHex='400000000000000000',endHex='800000000000000000',
                       chunkSizeHex='100000000000',totalRangesDecimal='67108864',clearedCountDecimal='3')
        self.samples=[dict(rangeNumber='1',startHex='400000000000000000',endHex='400000100000000000')]
    def test_index_and_exclusive_end(self):
        text,stats=m.convert(self.meta,'1\n2\n67108864\n',self.samples)
        self.assertEqual(text,'400000000000000000 4000001fffffffffff\n7ffffff00000000000 7fffffffffffffffff\n')
        self.assertEqual(stats['excluded_keys'],3*(1<<44))
        self.assertTrue(stats['metadata_count_matches_export'])
    def test_masked_or_outside_ids_rejected(self):
        for ids in ['40X1234','0','67108865','1junk']:
            with self.subTest(ids=ids),self.assertRaises(ValueError):m.convert(self.meta,ids,self.samples)
    def test_wrong_end_convention_rejected(self):
        self.samples[0]['endHex']='4000000fffffffffff'
        with self.assertRaises(ValueError):m.convert(self.meta,'1',self.samples)
    def test_incomplete_count_is_explicit(self):
        _,stats=m.convert(self.meta,'1',self.samples)
        self.assertFalse(stats['metadata_count_matches_export'])
    def test_wrong_puzzle_rejected(self):
        self.meta['collectionName']='puzzle72'
        with self.assertRaises(ValueError):m.convert(self.meta,'1',self.samples)
if __name__=='__main__':unittest.main()
