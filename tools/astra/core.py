"""Shared source and diagnostic services. Compiler output is authoritative.
The lexical inventory is advisory. Never infer native safety from absent text.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess as sp
import tempfile
import sys
from contextlib import contextmanager

ROOT = Path(__file__).resolve().parents[2]
HUA = ROOT/'bin/hua'
LEGACY = ['sh', str(ROOT/'hua.sh')]
FM = ROOT/'docs/FM.md'
ID = r'[A-Za-z_][A-Za-z_0-9]*'
RULE = re.compile(r'^\s*(?:native\s+)?rule\s+('+ID+r')\s*\(([^)]*)\)(.*)$')
DECL = re.compile(r'^\s*(?:native\s+)?(rule|data|choice)\s+('+ID+r')\b')
CAP = {'fs.Files':'files','fs.Read':'files.read','io.Out':'out','io.In':'in',
       'net.Net':'net','http.Client':'http','proc.Runner':'proc','rand.Source':'random',
       'time.Clock':'clock','ui.Ui':'ui','signal.Watch':'signals','env.Env':'env',
       'dialogs.Picker':'dialogs','ai.Model':'model'}
SYS = {'print':'out','warn':'out','read_line':'in','stdin_bytes':'in','vars':'env',
       'stdin':'in','stderr':'out','stdout':'out'}
TRAPS = """n div 2 for Int division. / gives Float. // starts a comment.
each x from xs. xs.map(rule_name). s.trim without parentheses.
xs.pop() -> T? (Hold or Absent). Handle Options and Results before arithmetic.
Use Pass(value) or Fail(error) for fails rules. Reassign returned value copies.
"""

def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def invoke(args, **kw):
    return sp.run(list(map(str,args)), capture_output=True, timeout=kw.pop('timeout',90), **kw)

def scrub(s):
    """Preserve columns. Keep expressions within f-strings, omit comments and literals."""
    def sub(m):
        token=m[0]
        chars=[' ']*len(token)
        if token.startswith('f"'):
            for it in re.finditer(r'\{([^{}]*)\}',token):
                chars[it.start(1):it.end(1)] = it[1]
        return ''.join(chars)
    return re.sub(r'f?"(?:\\.|[^"\\])*"|//.*',sub,s)

def imports(text):
    return re.findall(r'(?m)^\s*use\s+('+ID+r')\b','\n'.join(map(scrub,text.splitlines())))

def project(path):
    """Traverse explicit module names only, never enumerate unrelated project files."""
    todo=[('entry',path.resolve())]
    seen=set()
    while todo:
        name,p=todo.pop()
        if p in seen:
            continue
        seen.add(p)
        text=p.read_text(encoding='utf-8-sig')
        yield name,p,text
        for dep in imports(text):
            child=p.with_name(dep+'.hua')
            if child.is_file():
                todo.append((dep,child.resolve()))

@contextmanager
def overlay(path, text, buffers=None):
    """Check unsaved edits in an isolated sibling-module project."""
    with tempfile.TemporaryDirectory() as work:
        target=Path(work)/path.name
        pending=[(path.resolve(),text)]
        seen=set()
        while pending:
            original,src=pending.pop()
            if original.name in seen:
                continue
            seen.add(original.name)
            (target.parent/original.name).write_text(src,encoding='utf8')
            for name in imports(src):
                child=original.with_name(name+'.hua')
                if child in (buffers or {}):
                    pending.append((child,buffers[child]))
                elif child.is_file() and not child.is_symlink():
                    pending.append((child,child.read_text(encoding='utf-8-sig')))
        yield target

def declarations(text):
    raw=text.splitlines()
    clean=list(map(scrub,raw))
    for i,line in enumerate(clean):
        match=RULE.match(line)
        if not match:
            continue
        name,params,result=match.groups()
        end=i+1
        depth=int(not line.lstrip().startswith('native '))
        while depth and end<len(raw):
            x=clean[end].strip()
            if DECL.match(x):
                break
            if re.match(r'(if|each|while|when)\b',x):
                depth+=1
            if x=='end':
                depth-=1
            end+=1
        start=i
        while start and raw[start-1].strip().startswith(('//','>>')):
            start-=1
        examples=[x.strip() for x in raw[start:i] if x.strip().startswith('>>')]
        purpose=' '.join(x.strip()[2:].strip() for x in raw[start:i] if x.strip().startswith('//'))
        yield dict(name=name,line=i+1,end=end,start=start+1,signature=raw[i].strip(),
                   purpose=purpose,examples=examples,params=params,result=result.strip() or 'Nothing')

def labels(text):
    """Index named assertions wherever written. Short examples bind to the next declaration."""
    rules=list(declarations(text))
    names={r['name']:r for r in rules}
    for r in rules:
        r.update(examples=[],example_lines=[])
    for n,raw in enumerate(text.splitlines(),1):
        line=raw.strip()
        if not line.startswith('>>'):
            continue
        target=re.match(r'>>\s*('+ID+r')\s*\(',scrub(line))
        owner=names.get(target[1]) if target else None
        if owner is None:
            owner=next((r for r in rules if r['line']>n),None)
        if owner is not None:
            owner['examples'].append(line)
            owner['example_lines'].append(n)
    yield from rules

def check(path):
    with tempfile.TemporaryDirectory() as d:
        return invoke([HUA,'test',path,Path(d)/'probe.c'])

def explain(topic):
    for line in FM.read_text(encoding='utf8').splitlines():
        if topic in line and not line.startswith('<!--'):
            return line.strip()[:620]
    return ''

def diagnostic(path,msg,n,col,src,details):
    lines=src.splitlines()
    line=lines[n-1] if 0<n<=len(lines) else ''
    rule=next((r['name'] for r in labels(src) if r['start']<=n<=r['end']),None)
    d=dict(file=str(path),line=n,column=col,rule=rule,message=msg,code='H100',severity='error')
    for regex,code,topic,hint in [
        ('expected .from. after .each','H101','each x from','Write each x from xs.'),
        ('trim.*argument','H102','Properties','Use .trim or .trim(chars).'),
        ('expected .*end|unexpected .rule','H103','Explicit','Check the preceding block for a missing end.'),
        ('Float|Int operands','H104','/.*','Use div for integer division.'),
        ('Option|Result|fails|!Text','H105','Propagate early','Unwrap the value or handle both arms.'),
        ('expects|expected|found','H106','Types & Values','Check the declared types.')]:
        if re.search(regex,msg):
            d.update(code=code,suggestion=hint)
            if details:
                d['manual']=explain('ALWAYS returns' if code=='H104' else topic)
            break
    hit=None
    if d['code']=='H101':
        hit=re.search(r'\beach\s+\w+\s+(in)\b',scrub(line))
        replacement='from'
    elif d['code']=='H102':
        hit=re.search(r'\.trim(\(\))',scrub(line))
        replacement=''
    if '=>' in line and 'in call' in msg:
        d.update(code='H107',suggestion='Declare a named rule and pass its name to map, keep, any or all.')
    if hit:
        a,b=hit.span(1)
        lines[n-1]=line[:a]+replacement+line[b:]
        with overlay(path,'\n'.join(lines)+'\n') as copy:
            valid=check(copy).returncode==0
        d.update(column=a+1,edit=dict(start=a,end=b,text=replacement,checked=valid))
    pair=re.search(r'expects ([^,]+), found ([^ ;]+)',msg)
    if pair:
        d.update(expected=pair[1],found=pair[2])
    return d

def diagnose(path,details=False):
    result=check(path)
    errors=[]
    if result.returncode:
        source={}
        for name,p,src in (project(path) if path.exists() else []):
            source[name]=(p,src)
            source.setdefault(p.name,(p,src))  # diagnostics name the file: `b.hua: line 3` (entry), `util.hua: line 3` (module)
        for row in result.stderr.decode(errors='replace').splitlines():
            if re.fullmatch(r'\d+ error\(s\)(, \d+ shown)?',row) or re.fullmatch(r'\(\+\d+ more errors\)',row):
                continue
            m=re.match(r'(?:(.*?): )?line (\d+)(?::(\d+))?: (.*)',row)
            mod,n,c,msg=m.groups() if m else ('entry','1',None,row)
            p,src=source.get(mod or 'entry',(path,''))
            errors.append(diagnostic(p,msg,int(n),int(c or 1),src,details))
        if not errors:
            errors.append(diagnostic(path,'compiler exited '+str(result.returncode),1,1,'',False))
    return errors

def repair(path):
    errors=diagnose(path,True)
    snippets=[]
    for d in errors:
        if d['rule'] and Path(d['file']).is_file():
            src=Path(d['file']).read_text(encoding='utf8')
            functions=list(labels(src))
            rule=next(x for x in functions if x['name']==d['rule'])
            body='\n'.join(src.splitlines()[rule['start']-1:rule['end']])
            peers=[x['signature'] for x in functions if x!=rule and
                   (re.search(r'\b'+x['name']+r'\s*\(',body) or re.search(r'\b'+rule['name']+r'\s*\(','\n'.join(src.splitlines()[x['line']:x['end']])))]
            snippets.extend([body,*peers])
    return dict(diagnostics=errors,context='\n'.join(dict.fromkeys(snippets)))

def inspect(path):
    operations=set()
    exemptions=[]
    warnings,functions,evidence,deps,native,files,decls=[],[],[],[],[],[],[]
    def warn(code,n,msg):
        warnings.append(dict(code=code,file=str(p),line=n,message=msg))
    def note(cap,n,why):
        evidence.append(dict(capability=cap,file=str(p),line=n,source=why))
    for mod,p,src in project(path):
        files.append(str(p))
        raw=src.splitlines()
        cleaned=list(map(scrub,raw))
        for dep in imports(src):
            deps.append(dep)
            if p.with_name(dep+'.hua').exists():
                continue
            plugin=Path(os.getenv('HUA_PLUGIN_ROOT',ROOT/'plugins'))/dep/'plugin.json'
            if plugin.is_file():
                spec=json.loads(plugin.read_text(encoding='utf8'))
                files.append(str(plugin))
                for cap in spec.get('needs',[]):
                    note(cap,1,'plugin '+dep)
                if spec.get('kind')=='native':
                    native.append(dep)
        file_vars=set(re.findall(r'\b(\w+)\s+fs\.(?:Files|Read)\b','\n'.join(cleaned)))
        file_vars.update(re.findall(r'\b(\w+)\s*=\s*sys\s*\.\s*files\b','\n'.join(cleaned)))
        for i,line in enumerate(cleaned,1):
            for target,method in re.findall(r'(\w+)\s*\.\s*(\w+)\s*\(',line):
                if target in file_vars or target=='files':
                    operations.add('files.'+method)
            if re.search(r'\bsys\s*\.\s*(http|net)\b',line):
                operations.add('network')
            if DECL.match(line):
                decls.append(DECL.match(line)[1])
            for m in re.finditer(r'\bsys\s*\.\s*('+ID+r')',line):
                note(SYS.get(m[1],m[1]),i,'sys.'+m[1])
            if re.search(r'\b\w+\s*//\s*(?:\d+|\w+)\s*$',raw[i-1]):
                warn('L105',i,'Possible // division. Integer division uses div.')
            if re.search(r'\b(\w+)\s*=\s*\1\s*\+',line):
                warn('P101',i,'Possible prefix copying. For growing Text use +=.')
                candidate=re.fullmatch(r'(\s*)(\w+)\s*=\s*\2\s*\+\s*("[^"]*"|\w+)',raw[i-1])
                if candidate:
                    warnings[-1]['replacement']=candidate[1]+candidate[2]+' += '+candidate[3]
            if re.search(r'\b\w+\s*/=',line):
                warn('L106',i,'Review widening. /= always produces Float.')
            if len(re.findall(r'\w+\[\w+\]',line))>=2:
                warn('P102',i,'Repeated indexing. Check for UTF-8 scans on alternating texts.')
        for r in labels(src):
            tests='\n'.join(map(scrub,r['examples']))
            exercises=bool(re.search(r'\b'+r['name']+r'\s*\(|>>\s*\(.*\)\s*==',tests))
            functions.append(dict(module=mod,file=str(p),exercises_rule=exercises,**r))
            n=r['line']
            body='\n'.join(cleaned[n:r['end']])
            for arg,ty in re.findall(r'(\w+)\s+(\w+\.\w+)',r['params']):
                if ty in CAP:
                    note(CAP[ty],n,'parameter '+arg)
                    if not re.search(r'\b'+arg+r'\b',body):
                        warn('L104',n,'Unused capability '+arg)
            if r['name']=='main' or r['name'].startswith('_'):
                continue
            exemption=re.search(r'(?m)^\s*//\s*exempt:\s*(\S.+)$','\n'.join(raw[r['start']-1:n-1]))
            if exemption:
                exemptions.append(dict(rule=r['name'],reason=exemption[1]))
                continue
            if not r['purpose']:
                warn('L101',n,'Missing purpose comment.')
            tests='\n'.join(map(scrub,r['examples']))
            if not re.search(r'\b'+r['name']+r'\s*\(|>>\s*\(.*\)\s*==',tests):
                warn('L102',n,'No attached example calling '+r['name'])
            if 'fails' in r['result'] and not all(re.search(x,tests) for x in (r'Pass\(|\.is_pass',r'Fail\(|\.is_fail')):
                warn('L103',n,'Check success and failure example coverage.')
    return dict(exemptions=exemptions,operations=sorted(operations),files=files,dependencies=sorted(set(deps)),native=sorted(set(native)),rules=functions,
                capabilities=sorted(set(x['capability'] for x in evidence)),evidence=evidence,warnings=warnings,
                examples=sum(len(r['examples']) for r in functions),tests='not run',
                declarations={k:decls.count(k) for k in set(decls)},
                scope='Lexical inventory including declarations. Native behavior and indirect effects are unverified.')

def manual(path,args):
    out=[]
    if args.traps:
        out.append(TRAPS)
    for name,p,src in project(path):
        if name!='entry' and not args.dependencies:
            continue
        for r in labels(src):
            prefix='' if name=='entry' else name+'.'
            out.append(r['signature'].replace('rule ','rule '+prefix,1))
            if args.level!='signatures':
                out.extend(r['examples'])
        if args.level in (None,'full'):
            cmd=[HUA,'fm',p]
            if args.brief:
                cmd.append('--brief')
            got=invoke(cmd)
            if got.returncode:
                raise ValueError(got.stderr.decode(errors='replace'))
            out.extend(got.stdout.decode().splitlines())
    if args.dependencies and any('fails ' in x or 'json.' in x or 'fs.' in x for x in out):
        out.insert(0,explain('Propagate early'))
    remaining=args.budget
    total=omitted=0
    if remaining is not None and remaining<=0:
        raise ValueError('positive byte ceiling required')
    for s in dict.fromkeys(out):
        size=len((s+'\n').encode())
        if remaining is None or size<=remaining:
            print(s)
            total+=size
            if remaining is not None:
                remaining-=size

        else:
            omitted+=1
    if args.stats:
        print(json.dumps(dict(bytes=total,omitted_lines=omitted,unit='UTF-8 bytes')),file=sys.stderr)

def violations(r,allow,deny):
    # Capability grants are broad. A narrower deny must not silently permit the parent.
    bad=set(r['operations']).intersection(deny)
    for cap in r['capabilities']:
        names={cap}
        if cap in ('net','http'):
            names.add('network')
        if cap=='proc':
            names.add('process')
        if cap.startswith('files'):
            names.add('fs')
        if names.intersection(deny) or any(d.startswith(cap+'.') for d in deny) or (allow is not None and not names.intersection(allow)):
            bad.add(cap)
    if allow is not None or deny:
        bad.update('unverified native plugin '+dep for dep in r['native'])
    return sorted(bad)
