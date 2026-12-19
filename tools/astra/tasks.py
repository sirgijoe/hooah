"""Offline measurements, builds, reproducible application identities and impact trials."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys
import tempfile
import time
import zipfile
from core import ROOT, FM, HUA, LEGACY, invoke, digest, labels, project, overlay, scrub, inspect, ID, imports

def emit(data,ok=True):
    print(json.dumps(data,sort_keys=True,ensure_ascii=False))
    return int(not ok)

def success(args,**kw):
    p=invoke(args,**kw)
    if p.returncode:
        raise ValueError((p.stderr or p.stdout).decode(errors='replace')[-1200:] or f'command exited {p.returncode}')
    return p.stdout.decode(errors='replace').strip()

def fingerprint(paths):
    return {str(p.relative_to(ROOT)):digest(p) for p in sorted(paths) if p.is_file()}

def identity():
    try:
        revision=success(['git','-C',ROOT,'rev-parse','HEAD'])
    except (OSError,ValueError):
        revision=None
    return dict(revision=revision,compiler=digest(HUA),seed=digest(ROOT/'compiler/bootstrap/hua.c'),manual=digest(FM),
                source=fingerprint((ROOT/'compiler/src').glob('*.hua')),
                runtime=fingerprint((ROOT/'compiler/runtime').glob('*.[ch]')))

def lock(path):
    path=path.resolve()
    roots=Path(os.getenv('HUA_PLUGIN_ROOT',ROOT/'plugins')).resolve()
    result={}
    plugins=[]
    for _,p,src in project(path):
        result[str(p.relative_to(path.parent))]=digest(p)
        for name in imports(src):
            if not p.with_name(name+'.hua').is_file():
                plugins.append(name)
    visited=set()
    while plugins:
        name=plugins.pop()
        if name in visited or not re.fullmatch(ID,name):
            continue
        visited.add(name)
        folder=roots/name
        manifest=folder/'plugin.json'
        if not manifest.is_file():
            continue
        meta=json.loads(manifest.read_text(encoding='utf8'))
        for f in ['plugin.json',*meta.get('files',{})]:
            entry=(folder/f).resolve()
            entry.relative_to(folder)
            result['plugin:'+name+'/'+f]=digest(entry)
        plugins.extend(dep.split()[0] for dep in meta.get('requires',[]))
    return dict(inputs=result,toolchain=identity())

def build(path,out,cc,lean=False,unicode_case=False):
    compiler=shutil.which(cc)
    if not compiler:
        raise ValueError('unavailable compiler '+cc)
    env=dict(os.environ,HUA_CC=compiler)
    if lean:
        # Different wrapper path keeps these runtime objects separate from ordinary builds.
        env.update(HUA_CC=str(ROOT/'tools/astra/lean-cc'),ASTRA_CC=compiler)
    if unicode_case:
        env.update(HUA_CC=str(ROOT/'tools/astra/case-cc'))
    success([*LEGACY,'build' ,path,'-o',out],env=env,timeout=240)
    return digest(out)

def compile_once(a):
    path=a.file.resolve()
    out=a.output.resolve()
    if out==path or out.suffix in ('.hua','.c','.h'):
        raise ValueError('choose a separate executable output')
    cache=out.with_name(out.name+'.hua.json')
    target=success([a.cc,'-dumpmachine'])
    if a.target and target!=a.target:
        raise ValueError('compiler targets '+target)
    if a.unicode_case and (a.lean or a.cc!='cc'):
        raise ValueError('use --unicode-case with the host compiler alone')
    if a.lean and a.cc!='cc':
        raise ValueError('lean currently uses host cc only')
    key=dict(unicode_case=a.unicode_case,lock=lock(path),compiler=success([a.cc,'--version']),target=target,
             cc=shutil.which(a.cc),lean=a.lean,typed=os.getenv('HUA_TYPED','1'),
             launcher=digest(ROOT/'hua.sh'),entry=path.name)
    if out.is_file() and cache.is_file():
        old=json.loads(cache.read_text())
        if old.get('key')==key and old.get('binary')==digest(out):
            return emit(dict(reused=True,binary=old['binary'],target=target,lean=a.lean))
    sha=build(path,out,a.cc,a.lean,a.unicode_case)
    cache.write_text(json.dumps(dict(key=key,binary=sha)),encoding='utf8')
    return emit(dict(reused=False,binary=sha,target=target,lean=a.lean))

def affected(path,symbol,verify):
    src=path.read_text(encoding='utf8')
    entries=list(labels(src))
    if symbol not in [r['name'] for r in entries]:
        raise ValueError('expected a rule defined by the entry module')
    lines=src.splitlines()
    hits={symbol}
    def referenced(text):
        return any(re.search(r'\b'+n+r'\b',text) for n in hits)
    while True:
        before=len(hits)
        for r in entries:
            if referenced('\n'.join(map(scrub,lines[r['line']:r['end']]))):
                hits.add(r['name'])
        if len(hits)==before:
            break
    selected=0
    full=bool(imports(src)) or src.count('>>')!=sum(len(r['examples']) for r in entries)
    for r in entries:
        for n in r['example_lines']:
            i=n-1
            if not lines[i].strip().startswith('>>'):
                continue
            if full or r['name'] in hits or referenced(scrub(lines[i])):
                selected+=1
            else:
                lines[i]=''
    result=dict(affected=sorted(hits),selected=selected,full=full)
    if verify:
        with overlay(path,'\n'.join(lines)+'\n') as tmp:
            p=invoke([*LEGACY,'test',path if full else tmp])
        result.update(passed=p.returncode==0,summary=(p.stdout+p.stderr).decode(errors='replace')[-600:])
    return emit(result,result.get('passed',True))

def compare(path):
    versions=[]
    for mode in ('0','1'):
        p=invoke([*LEGACY,'test',path],env=dict(os.environ,HUA_TYPED=mode))
        versions.append(dict(exit=p.returncode,stdout=hashlib.sha256(p.stdout).hexdigest(),
                             stderr=hashlib.sha256(p.stderr).hexdigest()))
    equal=versions[0]==versions[1]
    return emit(dict(equal=equal,boxed=versions[0],typed=versions[1]),equal and p.returncode==0)

def score(path):
    groups={}
    seen=set()
    for line in path.read_text(encoding='utf8').splitlines():
        row=json.loads(line)
        key=(row['language'],row['model'],row['seed'])
        trial=(*key,row['task'],row['attempt'])
        if trial in seen:
            raise ValueError('duplicate attempt')
        seen.add(trial)
        if not all(type(row[x]) is int and row[x]>=0 for x in ('context','generated','ms','review_ms','attempt')):
            raise ValueError('invalid counts')
        if not all(type(row[x]) is bool for x in ('accepted','correct')):
            raise ValueError('boolean outcomes required')
        groups.setdefault(key,{}).setdefault(row['task'],[]).append(row)
    results=[]
    for (language,model,seed),tasks in groups.items():
        rows=[r for case in tasks.values() for r in case]
        for case in tasks.values():
            case.sort(key=lambda r:r['attempt'])
            if [r['attempt'] for r in case]!=list(range(1,len(case)+1)) or any(r['correct'] for r in case[:-1]):
                raise ValueError('attempt order or duplicated success')
        cost=sum(r['context']+r['generated'] for r in rows)
        first=sum(case[0]['correct'] for case in tasks.values())
        solved=sum(case[-1]['correct'] for case in tasks.values())
        results.append(dict(language=language,model=model,seed=seed,tasks=len(tasks),
            attempts=len(rows),first_pass=first,solved=solved,repair_success=solved-first,
            tokens=cost,context=sum(r['context'] for r in rows),
            tokens_per_solved=cost/solved if solved else None,
            silent=sum(r['accepted'] and not r['correct'] for r in rows),
            ms=sum(r['ms'] for r in rows),review_ms=sum(r['review_ms'] for r in rows)))
    return emit(dict(groups=results))

def property_test(a):
    import random
    src=a.file.read_text(encoding='utf8')
    r=next((r for r in labels(src) if r['name']==a.symbol),None)
    if not r or r['result']!='Bool' or not 1<=a.cases<=1000:
        raise ValueError('use a Bool predicate and 1..1000 cases')
    types=[x.strip().split()[-1] for x in r['params'].split(',') if x.strip()]
    values={'Int':[0,1,-1,127,-128,2,2147483647,-2147483648,9223372036854775807,-9223372036854775808],
            'Text':['','a','é','中','💡','\\','\n','a b'],'Bool':[True,False],
            '[Int]':[[],[0],[1,-1],[1,1],[2,1,0]],'Float':[0.0,1.0,-1.0,0.5,-0.5,1.005]}
    if not types or set(types)-values.keys():
        raise ValueError('property supports Int, Float, Bool, Text and [Int]')
    rng=random.Random(a.seed)
    def value(t,i):
        if i<len(values[t]):
            return values[t][i]
        if t=='Int':
            return rng.randint(-100000,100000)
        if t=='Text':
            return ''.join(rng.choices('az 0é中',k=rng.randrange(20)))
        if t=='[Int]':
            return rng.choices(range(-10,11),k=rng.randrange(20))
        return rng.choice(values[t])
    def example(args):
        return '>> '+a.symbol+'('+', '.join(json.dumps(x,ensure_ascii=False) for x in args)+')'
    cases=[[value(t,i) for t in types] for i in range(a.cases)]
    def trial(rows):
        extra='\n'.join(map(example,rows))
        with overlay(a.file,src.rstrip()+'\n'+extra+'\n') as target:
            p=invoke([*LEGACY,'test',target])
        return p.returncode,(p.stdout+p.stderr).decode(errors='replace')
    code,log=trial([])
    if code:
        raise ValueError('existing examples must pass first: '+log[-500:])
    code,log=trial(cases)
    result=dict(seed=a.seed,cases=a.cases,passed=not code)
    if code:
        hit=re.search('FAIL '+re.escape(Path(a.file).name)+r': line (\d+)',log)
        if hit:
            index=int(hit[1])-len(src.rstrip().splitlines())-1
        else:
            index=next((i for i,x in enumerate(cases) if trial([x])[0]),-1)
        if not 0<=index<len(cases):
            raise ValueError('unable to isolate failure: '+log[-500:])
        sample=cases[index][:]
        def fails(row):
            code,output=trial([row])
            return code==1 and ('FAIL '+Path(a.file).name+':' in output or 'fault[' in output)
        if not fails(sample):
            raise ValueError('failed to reproduce predicate: '+log[-500:])
        for j,x in enumerate(sample):
            if type(x) is int:
                tries=[0,1,-1,2,-2]
                y=x
                while abs(y)>2:
                    y=int(y/2)
                    tries.append(y)
                tries=sorted(set(tries),key=abs)
                tries=[v for v in tries if abs(v)<abs(x)]
            elif isinstance(x,(str,list)):
                tries=[x[:i] for i in range(len(x))]
            else:
                tries=[False] if x is True else [0.0] if type(x) is float else []
            for v in tries:
                row=sample[:]
                row[j]=v
                if fails(row):
                    sample=row
                    break
        result.update(regression=example(sample),original=example(cases[index]))
    return emit(result,not code)

def run(argv,tail):
    parser=argparse.ArgumentParser(prog='hua')
    sub=parser.add_subparsers(dest='cmd',required=True)
    for name in ('identity','parity','applications','library','affected','compile','compare',
                 'property','bench','score','repro','lock','package'):
        p=sub.add_parser(name)
        if name not in ('identity','library','applications','parity'):
            p.add_argument('file',type=Path)
        if name in ('affected','property'):
            p.add_argument('symbol')
        if name in ('lock','compile','package'):
            p.add_argument('-o','--output',type=Path,required=True)
        if name in ('affected','lock','applications'):
            p.add_argument('--verify',action='store_true')
        if name=='compile':
            p.add_argument('--cc',default='cc')
            p.add_argument('--target')
            p.add_argument('--unicode-case',action='store_true')
            p.add_argument('--lean',action='store_true')
        if name=='property':
            p.add_argument('--seed',type=int,default=1)
            p.add_argument('--cases',type=int,default=32)
        if name=='bench':
            p.add_argument('--repeat',type=int,default=3)
    a=parser.parse_args(argv)
    if a.cmd=='identity':
        return emit(identity())
    if a.cmd=='library':
        return emit(dict(domains={'decimal':['bignum'],'text':['unicode','regex'],'graphics':['ui','image'],
            'network':['net','http','websocket','tls'],'storage':['fs','sqlite','postgres','mysql'],
            'ai':['ai'],'compression':['gzip','fs.zip'],'time':['time','dates','zones']},
            unconfirmed=['matrices','statistics','tensor operations','file watching','model training'],
            plugins=sorted(p.parent.name for p in (ROOT/'plugins').glob('*/plugin.json')),
                         topics=re.findall(r'<!-- chunk: (\w+) -->',FM.read_text(encoding='utf8'))))
    if a.cmd=='applications':
        entries=sorted((ROOT/'examples/reference').glob('*/*.hua'))
        # Use suite entry points where they exist, otherwise run inline examples on the app.
        entries=[p for p in entries if p.name=='tests.hua' or
                 (not p.with_name('tests.hua').exists() and 'rule main(' in p.read_text(encoding='utf8'))]
        status={}
        if a.verify:
            for p in entries:
                result=invoke([*LEGACY,'test',p],timeout=240,env=dict(os.environ,HUA_PLUGIN_ROOT=str(ROOT/'plugins')))
                status[str(p.relative_to(ROOT))]=dict(exit=result.returncode,output=(result.stdout+result.stderr).decode(errors='replace')[-500:])
        return emit(dict(entries=[str(p.relative_to(ROOT)) for p in entries],tests=status),
                    all(x['exit']==0 for x in status.values()))
    if a.cmd=='affected':
        return affected(a.file,a.symbol,a.verify)
    if a.cmd=='compare':
        return compare(a.file)
    if a.cmd=='compile':
        return compile_once(a)
    if a.cmd=='property':
        return property_test(a)
    if a.cmd=='score':
        return score(a.file)
    if a.cmd=='lock':
        success([*LEGACY,'check',a.file])
        spec=lock(a.file)
        if a.verify:
            valid=spec==json.loads(a.output.read_text(encoding='utf8'))
            return emit(dict(matched=valid),valid)
        with a.output.open('x',encoding='utf8') as w:
            json.dump(spec,w,sort_keys=True,indent=2)
        return emit(spec)
    with tempfile.TemporaryDirectory() as d:
        binary=Path(d)/'app'
        if a.cmd=='parity':
            success([HUA,'build',ROOT/'compiler/src/main.hua',binary])
            match=digest(binary)==digest(ROOT/'compiler/bootstrap/hua.c')
            return emit(dict(matches_seed=match,generated=digest(binary),compiler=digest(HUA)),match)
        if a.cmd=='repro':
            hashes=[build(a.file,binary,'cc') for _ in range(2)]
            return emit(dict(identical=hashes[0]==hashes[1],hashes=hashes),hashes[0]==hashes[1])
        if a.cmd=='bench':
            if not 1<=a.repeat<=1000:
                raise ValueError('repeat must be between 1 and 1000')
            ns=time.perf_counter_ns()
            sha=build(a.file,binary,'cc')
            took=time.perf_counter_ns()-ns
            times=[]
            for _ in range(a.repeat):
                ns=time.perf_counter_ns()
                p=sp.run([binary,*tail],stdout=sp.DEVNULL,timeout=60,stdin=sp.DEVNULL)
                if p.returncode:
                    raise ValueError(f'program exit {p.returncode}')
                times.append(time.perf_counter_ns()-ns)
            return emit(dict(build_ns=took,run_ns=times,binary=sha,compiler=digest(HUA)))
        if a.cmd=='package':
            success([*LEGACY,'test',a.file])
            result=lock(a.file)
            result['binary']=build(a.file,binary,'cc')
            result['capabilities']=inspect(a.file)['capabilities']
            with zipfile.ZipFile(a.output,'x') as archive:
                program=zipfile.ZipInfo(a.file.stem)
                program.external_attr=0o100755<<16
                archive.writestr(program,binary.read_bytes())
                archive.writestr(zipfile.ZipInfo('manifest.json'),json.dumps(result,sort_keys=True))
            return emit(result)
