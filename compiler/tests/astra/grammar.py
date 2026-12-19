"""Exercise each patch through its public switch. No global grammar is installed."""
from agent import call,ROOT
import tempfile, unittest, subprocess as sp
from pathlib import Path

class Trial(unittest.TestCase):
    def probe(self,feature,src,ok,command='test'):
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'example.hua'
            path.write_text(src)
            before=path.read_bytes()
            p=call('trial',feature,command,path,rc=0 if ok else 1)
            self.assertEqual(before,path.read_bytes())
            if ok and command=='test':
                self.assertIn(b'0 failed',p.stdout)
            return (p.stdout+p.stderr).decode()

    def test_A65(self):
        src='''>> half(-2) == Fail("half precondition")
>> half(8) == Pass(4)
rule half(n Int) Int fails Text
    requires n >= 0
    ensures result >= 0
    Pass(n div 2)
end
'''
        self.probe('contracts',src,True)
        self.assertIn('postcondition',self.probe('contracts',src.replace('Pass(n div 2)','Pass(-1)'),False))

    def test_A66(self):
        src='''type UserId Int
type Seconds Int
>> read_id(UserId(3)) == 3
rule read_id(who UserId) Int
    who.value
end
'''
        self.probe('domain',src,True)
        self.assertIn('UserId',self.probe('domain',src.replace('UserId(3)','Seconds(3)'),False))

    def test_A68(self):
        src='''property reflexive(n Int)
    n == n
end
'''
        self.assertIn('passed',self.probe('property',src,True,'test'))
        self.assertIn('regression',self.probe('property',src.replace('==','!='),False,'test'))

    def test_A69(self):
        src='''CAP = 8
static_assert CAP * 2 == 16
>> twice(4) == CAP
rule twice(n Int) Int
    n * 2
end
'''
        self.probe('static',src,True)
        self.assertIn('assertion',self.probe('static',src.replace('16','15'),False))
        self.assertIn('unsupported',self.probe('static',src.replace('16','foo()'),False))

    def test_A71(self):
        src='''rule same<T>(x T) T
    x
end
>> same<Int>(3) == 3
>> same<Text>("T") == "T"
'''
        self.probe('generic',src,True)
        self.assertIn('Int',self.probe('generic',src.replace('same<Int>(3)','same<Int>("no")'),False))

    def test_A72(self):
        src='''permissions
    allow out
end
rule main(sys)
    sys.print(1)
end
'''
        self.probe('policy',src,True,'check')
        self.assertIn('out',self.probe('policy',src.replace('allow','deny'),False,'check'))

if __name__=='__main__':
    unittest.main(verbosity=2)
