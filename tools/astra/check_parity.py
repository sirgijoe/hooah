"""Compare checker streams, generated C and exit status with the saved pre-edit compiler.
Pass an explicit baseline binary and existing manifest. No fixtures are executed here.
"""
from pathlib import Path
import os,sys,subprocess as sp,tempfile
from core import ROOT,HUA,digest

def probe(exe,path,out,env):
    p=sp.run([exe,'test',path,out],capture_output=True,timeout=90,env=env)
    result=(p.returncode,p.stdout,p.stderr,digest(out) if out.is_file() else None)
    out.unlink(missing_ok=True)
    return result

def compare(baseline):
    n=0
    failed=[]
    with tempfile.TemporaryDirectory() as d:
        for row in (ROOT/'compiler/tests/MANIFEST.txt').read_text().splitlines():
            if not row.startswith(('pass ','probe ','reject ','pass\t','probe\t','reject\t')):
                continue
            path=Path(row.split()[1])
            if any(part.lower().startswith(('sealed','heldout','held-out')) for part in path.parts):
                raise ValueError('restricted fixture')
            plugins=ROOT/'plugins' if str(path).startswith(('plugins/','examples/','compiler/tests/native_plugin/','compiler/tests/sqlite_plugin/','compiler/tests/rv_faults/native_')) else ROOT/path.parent/'shipped'
            if '/shipped/' in str(path):
                plugins=ROOT/str(path).split('/shipped/')[0]/'shipped'
            env=dict(os.environ,HUA_PLUGIN_ROOT=str(plugins))
            if probe(baseline,path,Path(d)/'same.c',env)!=probe(HUA,path,Path(d)/'same.c',env):
                failed.append(str(path))
            n+=1
    print(n,'entry points, compiler status/stdout/stderr/C differences:',failed)
    return int(bool(failed))
if __name__=='__main__':
    os.chdir(ROOT)
    sys.exit(compare(Path(sys.argv[1])))
