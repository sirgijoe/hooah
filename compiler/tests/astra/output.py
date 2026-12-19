"""Additional end-to-end coverage for agent output modes and safety boundaries."""
from agent import ROOT,GOOD,BAD,call,obj
from pathlib import Path
import tempfile,unittest,json

class Output(unittest.TestCase):
    def setUp(self):
        d=tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.src=Path(d.name)/'review.hua'

    def test_A01_results(self):
        self.assertEqual(obj('test',GOOD,'--json')['passed'],1)
        self.assertIn('H101',str(obj('test',BAD,'--json',rc=1)))

    def test_A02_fix(self):
        before=BAD.read_bytes()
        fixed=call('fix',BAD,'--stdout').stdout
        self.assertIn(b'each i from',fixed)
        self.assertEqual(before,BAD.read_bytes())
        self.src.write_bytes(fixed)
        call('check',self.src)

    def test_A05_methods(self):
        self.src.write_text('rule main(sys)\n    f = sys.files\n    _ = f.write("x","y")\nend\n')
        r=obj('permissions',self.src,'--json')
        self.assertIn('files.write',r['operations'])
        call('permissions',self.src,'--deny','files.write',rc=1)
        self.assertFalse(self.src.with_name('x').exists())

    def test_A06_policy(self):
        policy=self.src.with_suffix('.json')
        policy.write_text('{"allow":["clock"]}')
        self.assertIn(b'out',call('run',GOOD,'--policy',policy,rc=1).stderr)

    def test_A09_exempt(self):
        self.src.write_text('// Environment facade\n// exempt: requires live environment\nrule one() Int\n    1\nend\n')
        self.assertIn('requires live environment',str(obj('inspect',self.src,'--json')['exemptions']))

    def test_A10_label(self):
        self.src.write_text('// Sample\n>> true\nrule one() Int\n    1\nend\n')
        self.assertEqual(obj('inspect',self.src,'--json')['rules'][0]['exercises_rule'],False)

    def test_A13_json(self):
        p=call('run',GOOD,'--trace','--json')
        events=[json.loads(line) for line in p.stderr.splitlines()]
        self.assertEqual(events[0]['rule'],'entry.main')
        self.assertEqual(events[0]['line'],7)
        self.assertEqual(p.stdout,b'6\n')

    def test_A14_json(self):
        p=call('profile',GOOD,'--json')
        events=[json.loads(line) for line in p.stderr.splitlines()]
        self.assertEqual(sum(e['calls'] for e in events),2)

    def test_A15_fault_only(self):
        self.assertEqual(call('run',GOOD,'--trace','--failures').stderr,b'')

    def test_A22_prerequisite(self):
        self.src.write_text('use json\nrule main(sys)\n    sys.print(json.parse<Int>("3").or(0))\nend\n')
        self.assertIn(b'Propagate early',call('fm',self.src,'--dependencies','--brief').stdout)

    def test_A24_trailing(self):
        self.src.write_text('// Identity\nrule same(n Int) Int\n    n\nend\n\n>> same(3) == 3\n\nrule main(sys)\n    sys.print(1)\nend\n')
        r=obj('inspect',self.src,'--json')
        self.assertEqual(r['rules'][0]['examples'],['>> same(3) == 3'])
        self.assertEqual(r['rules'][1]['examples'],[])
        self.assertIn(b'>> same(3)',call('fm',self.src,'--level','examples').stdout)
        self.assertEqual(obj('affected',self.src,'same','--verify')['selected'],1)

    def test_A23_account(self):
        p=call('fm',GOOD,'--budget','300','--stats')
        r=json.loads(p.stderr)
        self.assertEqual(r['bytes'],len(p.stdout))
        self.assertGreater(r['omitted_lines'],0)

    def test_A39_release(self):
        self.assertTrue(obj('identity')['revision'].startswith('6d3b3bb') or len(obj('identity')['revision'])==40)

    def test_A46_hint(self):
        self.src.write_text('rule main(sys)\n    s = ""\n    each i from 0..2\n        s = s + "a"\n    end\nend\n')
        w=obj('lint',self.src,'--json')['warnings']
        self.assertEqual(next(e for e in w if e['code']=='P101')['replacement'],'        s += "a"')

    def test_A63_domains(self):
        r=obj('library')
        self.assertIn('bignum',r['domains']['decimal'])
        self.assertIn('matrices',r['unconfirmed'])

if __name__=='__main__':
    unittest.main(verbosity=2)
