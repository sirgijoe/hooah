"""Measure output volume on public examples. Bytes are not model tokenizer counts."""
import json,os,subprocess as sp,sys,tempfile
from pathlib import Path
from core import ROOT,HUA,digest

def measure():
    os.chdir(ROOT)
    os.environ['HUA_PLUGIN_ROOT']=str(ROOT/'plugins')
    def run(*args,rc=0):
        p=sp.run(['./hua',*args],capture_output=True,timeout=120)
        if p.returncode!=rc:
            raise ValueError((args,p.stderr[:320]))
        return p.stdout
    rows=[]
    for rel in ('01-filetool/filetool.hua','06-data-report/data_report.hua',
                '07-ai-agent/agent.hua','10-system-glue/backup.hua'):
        f=Path('examples/reference')/rel
        rows.append(dict(app=rel,source=f.stat().st_size,default_fm=len(run('fm',f)),
             signatures=len(run('fm',f,'--level','signatures')),
             examples=len(run('fm',f,'--level','examples')),
             bounded=len(run('fm',f,'--budget','2048','--dependencies'))))
    f=Path('compiler/tests/astra/program.hua')
    with tempfile.TemporaryDirectory() as d:
        out=Path(d)/'demo'
        sizes=[]
        for flags in ([],['--lean']):
            run('compile',f,'-o',out,*flags)
            assert sp.check_output([out])==b'6\n'
            sizes.append(out.stat().st_size)
        for patch in sorted(Path('patches/astra').glob('*.patch')):
            with patch.open('rb') as stream:
                sp.run(['patch','-s','-p1','-d',d],stdin=stream,check=True)
        for patch in sorted(Path('patches/astra').glob('*.patch'),reverse=True):
            with patch.open('rb') as stream:
                sp.run(['patch','-s','-R','-p1','-d',d],stdin=stream,check=True)
        assert not list(Path(d).rglob('*.py'))
    print(json.dumps(dict(compiler=digest(HUA),units='bytes',prompts=rows,
        binary=sizes[0],lean=sizes[1],patch_round_trip=True),indent=2))
if __name__=='__main__':
    measure()
