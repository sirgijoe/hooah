"""Select an instrumented runtime only for the current launch."""
import os, subprocess as sp, sys, re, json
from core import ROOT, LEGACY, inspect, diagnose, violations

CALL=re.compile(r'(enter|leave) (\d+) (\S+) \(line (\d+)\)$')
PROFILE=re.compile(r'profile (\S+) \(line (\d+)\) calls=(\d+) inclusive_cpu_ms=([\d.]+) allocations=(\d+)$')

def event(s):
    m=CALL.fullmatch(s)
    if m:
        return dict(event=m[1],depth=int(m[2]),rule=m[3],line=int(m[4]))
    m=PROFILE.fullmatch(s)
    if m:
        return dict(event='profile',rule=m[1],line=int(m[2]),calls=int(m[3]),
                    inclusive_cpu_ms=float(m[4]),allocations=int(m[5]))
    return dict(event='stderr',message=s)

def run(cmd,opts,tail,parser):
    group=parser.add_mutually_exclusive_group()
    allowed=['coverage'] if cmd=='test' else ['trace','profile','stack'] if cmd=='run' else []
    for mode in allowed:
        group.add_argument('--'+mode,action='store_const',const=mode,dest='mode')
    parser.add_argument('--rule')
    parser.add_argument('--json',action='store_true')
    parser.add_argument('--failures',action='store_true')
    parser.add_argument('--policy')
    args=parser.parse_args(opts)
    mode=getattr(args,"mode",None) or cmd
    if args.policy:
        with open(args.policy,encoding='utf8') as f:
            policy=json.load(f)
        if not isinstance(policy,dict) or not policy or set(policy)-{'allow','deny'} or not all(
           isinstance(a,list) and all(isinstance(v,str) for v in a) for a in policy.values()):
            raise ValueError('expected allow or deny lists of exact capability names')
        if diagnose(args.file):
            raise ValueError('cannot authorize a program that fails check')
        denied=violations(inspect(args.file),policy.get('allow'),policy.get('deny',[]))
        if denied:
            raise ValueError('policy refused '+', '.join(denied))
    action='test' if cmd=='test' else 'run'
    launch=[*LEGACY,action,args.file,'--',*tail]
    env=os.environ.copy()
    if mode not in ('run','test'):
        env.update(HUA_CC=str(ROOT/'tools/astra/observe-cc'),
                   HUA_OBSERVE_MODE='trace' if mode=='coverage' else mode,
                   HUA_OBSERVE_RULE=args.rule or '')
    if action=='test' and args.json:
        errors=diagnose(args.file)
        if errors:
            print(json.dumps(dict(diagnostics=errors)))
            return 1
    if not args.json and mode!='coverage' and not args.failures:
        return sp.call(launch,env=env)
    if mode=='debug':
        raise ValueError('interactive debug requires a terminal')
    if action=='run':
        # Drain events continuously. Child stdout stays byte-for-byte intact.
        with sp.Popen(launch,env=env,stderr=sp.PIPE) as proc:
            for line in proc.stderr:
                s=line.decode(errors='replace').rstrip('\n')
                e=event(s)
                if args.failures and e['event'] in ('enter','leave'):
                    continue
                print(json.dumps(e) if args.json else s,file=sys.stderr,flush=True)
            return proc.wait()
    p=sp.run(launch,env=env,stderr=sp.PIPE,stdout=sp.PIPE if args.json else None)
    hit=set()
    errors=[]
    for line in p.stderr.decode(errors='replace').splitlines():
        m=CALL.fullmatch(line)
        if mode=='coverage' and m:
            hit.add(m[3])
        elif args.json:
            errors.append(line)
        else:
            print(line,file=sys.stderr)
    coverage={}
    if mode=='coverage':
        for r in inspect(args.file)['rules']:
            name=r['module']+'.'+r['name']
            coverage[name]=name in hit
            if not args.json:
                print('covered' if name in hit else 'unseen',name,file=sys.stderr)
    if args.json:
        output=p.stdout.decode(errors='replace')
        m=re.search(r'(\d+) examples: (\d+) passed, (\d+) failed',output+'\n'+'\n'.join(errors))
        counts=dict(zip(('examples','passed','failed'),map(int,m.groups()))) if m else {}
        print(json.dumps(dict(exit=p.returncode,output=output,stderr=errors,coverage=coverage,**counts)))
    return p.returncode
