"""End-to-end tests, including the public CLI, with no import of implementation code."""
import json, os, subprocess as sp, sys, tempfile, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent
GOOD, BAD = HERE/'program.hua', HERE/'invalid.hua'
CLI = ROOT/'hua'
BASE = [str(CLI)] if CLI.exists() else ['sh', str(ROOT/'hua.sh')]

def call(*args, data=b'', rc=0):
    p = sp.run([*BASE, *map(str,args)], input=data, capture_output=True, timeout=150)
    assert p.returncode == rc, (args, p.returncode, p.stdout[:400], p.stderr[:400])
    return p

def obj(*args, **kw):
    return json.loads(call(*args, **kw).stdout)

class Agent(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.d = Path(self.dir.name)
        self.src = self.d/'demo.hua'

    def source(self, s):
        self.src.write_text(s, encoding='utf8')
        return self.src

    def test_A01(self):
        r = obj('check', BAD, '--json', rc=1)
        e = r['diagnostics'][0]
        self.assertEqual((e['line'],e['rule'],e['code']), (2,'main','H101'))
        self.assertEqual(obj('check','--json',GOOD)['diagnostics'], [])

    def test_A02(self):
        e = obj('check','--json',BAD,rc=1)['diagnostics'][0]['edit']
        self.assertEqual((e['text'],e['start'],e['end']), ('from',11,13))
        self.assertTrue(e['checked'])

    def test_A03(self):
        self.assertIn('each x from',obj('check','--json','--explain',BAD,rc=1)['diagnostics'][0]['manual'])

    def test_A04(self):
        r = obj('repair',BAD,rc=1)
        self.assertIn('rule main',r['context'])
        self.assertLess(len(r['context']),500)

    def test_A05(self):
        self.source('rule main(sys)\n    // sys.net\n    sys.print("sys.files")\n    x = sys.clock\nend\n')
        r = obj('permissions',self.src,'--json')
        self.assertEqual(r['capabilities'], ['clock','out'])

    def test_A06(self):
        self.assertEqual(obj('permissions',GOOD,'--deny','out','--json',rc=1)['violations'],['out'])
        call('permissions',GOOD,'--allow','out')

    def test_A07(self):
        r = obj('inspect', GOOD,'--json')
        self.assertEqual(r['examples'],1)
        self.assertEqual(r['tests'],'not run')
        self.assertEqual(r['rules'][0]['name'],'twice')

    def test_A08(self):
        self.assertIn(b'Double an integer',call('doc', GOOD).stdout)

    def test_A09(self):
        self.source('// Half\n>> true\nrule half(n Int) Int\n    n\nend\n')
        self.assertIn('L102',str(obj('check','--strict-labels','--json',self.src,rc=1)))
        call('check',GOOD,'--strict-labels')

    def test_A10(self):
        self.source('// cost\nrule cost() Int fails Text\n    Pass(1)\nend\n')
        r = obj('inspect',self.src,'--json')
        self.assertEqual(r['examples'],0)
        self.assertIn('L103',str(r['warnings']))

    def test_A11(self):
        self.source('rule one(files fs.Read) Int\n    1\nend\n')
        self.assertIn('L104', str(obj('lint',self.src,'--json')))

    def test_A12(self):
        self.source('rule main(sys)\n    sys.print("x".trim())\nend\n')
        self.assertIn('H102',str(obj('check','--json',self.src,rc=1)))

    def test_A13(self):
        p = call('run','--trace',GOOD)
        self.assertEqual(p.stdout,b'6\n')
        self.assertIn(b'entry.twice (line 3)',p.stderr)
        self.assertNotIn(b'entry.main',call('run',GOOD,'--trace','--rule','twice').stderr)

    def test_A14(self):
        p = call('profile',GOOD)
        self.assertIn(b'allocations',p.stderr)
        self.assertIn(b'entry.twice',p.stderr)
        self.assertEqual(p.stdout,b'6\n')

    def test_A15(self):
        self.source('rule main(sys)\n    sys.print(5 div 0)\nend\n')
        p = call('run',self.src,'--stack',rc=1)
        self.assertIn(b'entry.main (line 1)',p.stderr)
        self.assertIn(b'R802',p.stderr)

    def test_A16(self):
        p = call('debug',GOOD,'--rule','twice',data=b'continue\n')
        self.assertIn(b'break entry.twice',p.stderr)

    def lsp(self,method,uri=GOOD,source=None,**params):
        ops = [('initialize',{}),('initialized',{}),('textDocument/didOpen',{'textDocument':dict(uri=uri.as_uri(),text=source or uri.read_text(),version=1,languageId='hooah')}),
            ('textDocument/'+method,dict(textDocument={'uri':uri.as_uri()},position={'line':7,'character':16},**params)),
            ('shutdown',{}),('exit',{})]
        data = b''
        for i,(m,p) in enumerate(ops):
            msg = dict(jsonrpc='2.0',method=m,params=p)
            if i in [0,3,4]: msg['id']=i
            body = json.dumps(msg).encode()
            data += b'Content-Length: %d\r\n\r\n'%len(body)+body
        out = call('lsp',data=data).stdout
        replies=[]
        while out:
            header,out = out.split(b'\r\n\r\n',1)
            size=int(header.split(b':')[1])
            replies.append(json.loads(out[:size]))
            out=out[size:]
        return next(m['result'] for m in replies if m.get('id')==3),replies

    def test_A17(self):
        _, replies = self.lsp('completion',source=BAD.read_text())
        d = next(m['params']['diagnostics'] for m in replies if m.get('method')=='textDocument/publishDiagnostics')
        self.assertEqual(d[0]['range']['start'], {'line':1,'character':11})
        self.assertIn('twice',GOOD.read_text())

    def test_A18(self):
        self.assertEqual(self.lsp('definition')[0]['range']['start']['line'],2)
        self.assertEqual(len(self.lsp('references')[0]),2)

    def test_A19(self):
        self.assertIn('twice',str(self.lsp('completion')[0]))

    def test_A20(self):
        edits = self.lsp('rename',newName='triple')[0]['changes'][GOOD.as_uri()]
        self.assertEqual(len(edits),2)
        self.assertEqual(edits[1]['newText'],'triple')

    def test_A21(self):
        self.assertIn('1 example',str(self.lsp('hover')[0]))

    def test_A22(self):
        (self.d/'helper.hua').write_text('rule size(x Text) Int\n    x.len\nend\n')
        self.source('use helper\nrule main(sys)\n    sys.print(helper.size("a"))\nend\n')
        self.assertIn(b'helper.size',call('fm',self.src,'--dependencies').stdout)

    def test_A23(self):
        p=call('fm',GOOD,'--budget','500')
        self.assertTrue(0 < len(p.stdout) <= 500)

    def test_A24(self):
        self.assertIn(b'>> (2)',call('fm',GOOD,'--level','examples').stdout)
        self.assertNotIn(b'>> (2)',call('fm',GOOD,'--level','signatures').stdout)

    def test_A25(self):
        self.assertIn(b'pop() -> T?',call('fm',GOOD,'--traps').stdout)

    def test_A46(self):
        self.source('rule main(sys)\n    s = ""\n    each i from 0..10\n        s = s + "x"\n    end\nend\n')
        self.assertIn('P101',str(obj('lint',self.src,'--json')))

if __name__=='__main__':
    unittest.main(verbosity=2)
