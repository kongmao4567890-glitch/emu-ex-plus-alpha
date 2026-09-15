#!/usr/bin/env python3
import importlib.util, pathlib, unittest
ROOT=pathlib.Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('build', pathlib.Path(__file__).with_name('build.py'))
b=importlib.util.module_from_spec(spec);spec.loader.exec_module(b)
class DatabaseTests(unittest.TestCase):
 def test_fc_values_and_width(self):
  self.assertEqual(b.convert('FC','61D0-01-63'),[(0,'61D0:63')])
  self.assertEqual(b.convert('FC','0470-03-98967F'),[(0,'0470:7F'),(0,'0471:96'),(0,'0472:98')])
  for bad in ['61E0-01-FA4','FFFF-02-FFFF','0010-00-00']:
   with self.assertRaises(ValueError):b.convert('FC',bad)
 def test_platform_codes(self):
  self.assertEqual(b.convert('SS','360DA5A7-0003'),[(0,'060DA5A7 03')])
  self.assertEqual(b.convert('SS','160D994A-5000'),[(0,'060D994A 5000')])
  self.assertEqual(b.convert('MD','D7D8-98'),[(0,'FFD7D8:0098')])
  self.assertEqual(b.convert('GBA','82017668-0063'),[(0,'82017668 0063')])
  self.assertEqual(b.convert('SFC','7E049101'),[(0,'7E049101')])
  with self.assertRaises(ValueError):b.convert('GBA','91F9EDD8-5A9D9DE8')
  with self.assertRaises(ValueError):b.convert('SS','D60DA5A7-0003')
 def test_all_assets(self):
  games=options=0
  for platform,app in b.APPS.items():
   folder=ROOT/app/'res/android/assets/local-cheats'
   ids=set()
   for line in (folder/'index.tsv').read_text().splitlines():
    key,title,count,source=line.split('\t');self.assertNotIn(key,ids);ids.add(key)
    rows=(folder/(key+'.tsv')).read_text().splitlines();self.assertEqual(len(rows),int(count))
    self.assertTrue(rows);games+=1
    for row in rows:
     name,*codes=row.split('\t');self.assertTrue(name);self.assertTrue(codes);options+=1
     self.assertLessEqual(len(codes),256)
     if platform=='GBA':self.assertLessEqual(len(name.encode()),31)
     for c in codes:
      flag,code=c.split(':',1);self.assertIn(flag,['0','1']);self.assertTrue(code)
   self.assertEqual(set(p.stem for p in folder.glob('*.tsv'))-{'index'},ids)
  self.assertGreater(games,4000);self.assertGreater(options,100000)
  print(f'Validated {games} game records, {options} complete options')
 def test_legacy_assets(self):
  self.assertTrue((ROOT/'Snes9x/1.43/res/android/assets/local-cheats/index.tsv').is_file())
if __name__=='__main__':unittest.main()
