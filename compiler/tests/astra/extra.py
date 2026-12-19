"""Tests for incremental, differential, distribution and measurement commands."""
from agent import GOOD, BAD, HERE, ROOT, call, obj
import json, unittest, tempfile, zipfile
from pathlib import Path

class Tools(unittest.TestCase):
    def setUp(self):
        work=tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.d=Path(work.name)
        self.src=self.d/'sample.hua'
        self.src.write_bytes(GOOD.read_bytes())

    def test_A28(self):
        r=obj('affected',GOOD,'twice','--verify')
        self.assertIn('main',r['affected'])
        self.assertEqual(r['selected'],1)
        self.assertTrue(r['passed'])

    def test_A30(self):
        out=self.d/'local'
        self.assertFalse(obj('compile',GOOD,'-o',out)['reused'])
        self.assertTrue(obj('compile',GOOD,'-o',out)['reused'])
        out.write_bytes(b'corrupt')
        self.assertFalse(obj('compile',GOOD,'-o',out)['reused'])

    def test_A31(self):
        out=self.d/'small'
        self.assertTrue(obj('compile',GOOD,'-o',out,'--lean')['lean'])
        self.assertTrue(out.is_file())

    def test_A32(self):
        r=obj('compare',GOOD)
        self.assertTrue(r['equal'])
        self.assertEqual(r['typed']['exit'],0)

    def test_A34(self):
        self.src.write_text('rule positive(n Int) Bool\n    n == n\nend\n')
        r=obj('property',self.src,'positive','--seed','42','--cases','10')
        self.assertEqual((r['passed'],r['cases']),(True,10))

    def test_A35(self):
        self.src.write_text('rule always(n Int) Bool\n    n < 2\nend\n')
        r=obj('property',self.src,'always','--seed','42','--cases','10',rc=1)
        self.assertEqual(r['regression'],'>> always(2)')
        self.assertIn('seed',r)

    def test_A36(self):
        self.assertIn(b'covered entry.twice',call('test',GOOD,'--coverage').stderr)

    def test_A37(self):
        r=obj('bench',GOOD,'--repeat','2')
        self.assertEqual(len(r['run_ns']),2)
        self.assertEqual(len(r['compiler']),64)

    def test_A38(self):
        p=self.d/'cost.jsonl'
        rows=[dict(language='hua',task='math',model='tiny',seed=1,attempt=i,
              context=4,generated=5,ms=8,review_ms=1,correct=i==2,accepted=True) for i in (1,2)]
        p.write_text(''.join(json.dumps(row)+'\n' for row in rows))
        r=obj('score',p)['groups'][0]
        self.assertEqual((r['tokens_per_solved'],r['silent'],r['repair_success']),(18,1,1))
        p.write_text(p.read_text()+json.dumps(rows[1]))
        call('score',p,rc=1)

    def test_A39(self):
        self.assertEqual(len(obj('identity')['compiler']),64)

    def test_A40(self):
        self.assertTrue(obj('parity')['matches_seed'])

    def test_A41(self):
        self.assertTrue(obj('repro',GOOD)['identical'])

    def test_A42(self):
        lock=self.d/'lock.json'
        obj('lock',self.src,'-o',lock)
        self.assertTrue(obj('lock',self.src,'-o',lock,'--verify')['matched'])
        self.src.write_bytes(self.src.read_bytes()+b'\n')
        self.assertFalse(obj('lock',self.src,'-o',lock,'--verify',rc=1)['matched'])

    def test_A43(self):
        pkg=self.d/'app.zip'
        obj('package',GOOD,'-o',pkg)
        with zipfile.ZipFile(pkg) as z:
            self.assertIn('manifest.json',z.namelist())
            self.assertEqual(len(json.loads(z.read('manifest.json'))['binary']),64)

    def test_A44(self):
        r=obj('compile',GOOD,'--cc','gcc','-o',self.d/'app')
        self.assertIn('linux',r['target'])

    def test_A57(self):
        self.src.write_text('rule main(sys)\n    x = 1\n    x /= 2\n    sys.print(x)\nend\n')
        self.assertIn('L106',str(obj('lint',self.src,'--json')))

    def test_A63(self):
        r=obj('library')
        self.assertIn('sqlite',r['plugins'])
        self.assertIn('math',r['topics'])

    def test_A64(self):
        r=obj('applications')
        self.assertTrue(any('06-data-report' in x for x in r['entries']))

if __name__=='__main__':
    unittest.main(verbosity=2)
