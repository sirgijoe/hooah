"""Count UTF-8 steps with a temporary instrumented copy. The production C has no counter."""
from agent import ROOT,call,obj
from pathlib import Path
import subprocess as sp
import tempfile
import unittest
import os

class Runtime(unittest.TestCase):
    def test_A48(self):
        with tempfile.TemporaryDirectory() as folder:
            rt=ROOT/'compiler/runtime'
            s=(rt/'hua_rt.c').read_text()
            needle='static size_t utf8_step(const char* s, size_t i) {'
            self.assertIn(needle,s)
            s=s.replace(needle,'static long steps;\n'+needle+' ++steps;')
            s+=r'''
int main(void) {
    char data[4][257];
    for (int i=0; i<4; i++) {
        for (int j=0; j<128; j++) { data[i][2*j]=(char)0xc3; data[i][2*j+1]=(char)(0xa0+i); }
        data[i][256]=0;
    }
    for (int j=0; j<128; j++) for (int i=0; i<4; i++) {
        size_t bytes;
        if (text_info(data[i], &bytes)!=128 || bytes!=256 || text_offset(data[i],j)!=(size_t)2*j) return 3;
    }
    printf("%ld\n",steps);
    return 0;
}
'''
            f=Path(folder)/'cursor.c'
            f.write_text(s)
            exe=f.with_suffix('')
            sp.run(['cc','-std=gnu11','-I',rt,f,'-lm','-o',exe],check=True)
            steps=int(sp.check_output([exe]))
            print('UTF8 steps:',steps)
            self.assertLessEqual(steps,4*256)

    def test_A50(self):
        with tempfile.TemporaryDirectory() as folder:
            f=Path(folder)/'casecheck.hua'
            f.write_text('rule main(sys)\n    sys.print("ǆ".upper)\n    sys.print("ẞ".lower)\n    sys.print("ß".upper)\nend\n')
            exe=f.with_suffix('')
            obj('compile',f,'--unicode-case','-o',exe)
            self.assertEqual(sp.check_output([exe]).decode(),'Ǆ\nß\nß\n')

    def test_A61_A62(self):
        with tempfile.TemporaryDirectory() as folder:
            f=Path(folder)/'bundled.hua'
            f.write_text('''use bignum
use fs
>> bignum.dec_to_text(bignum.dec_mul(bignum.dec_parse("19.99").or(bignum.dec_from_int(0)), bignum.dec_from_int(3))) == "59.97"
>> read(fs.fake_read({"x": "one\\ntwo"})) == Pass("one")
rule read(files fs.Read) Text fails fs.Error
    id = files.open("x")?
    first = files.read_line(id)
    files.close(id)
    val = first?
    Pass(val.or(""))
end
''')
            p=sp.run([ROOT/'hua','test',f],capture_output=True,env=dict(os.environ,HUA_PLUGIN_ROOT=str(ROOT/'plugins')))
            self.assertEqual(p.returncode,0,p.stderr)

if __name__=='__main__':
    unittest.main(verbosity=2)
