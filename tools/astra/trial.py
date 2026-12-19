"""Apply exactly one additive syntax patch in a temporary directory per request."""
import argparse, json, os, re, subprocess as sp, sys, tempfile
from pathlib import Path
import runpy
from core import ROOT, LEGACY, overlay
from tasks import property_test

NAMES=('static','domain','property','policy','contracts','generic')

def run(argv,tail):
    p=argparse.ArgumentParser(prog='hua trial')
    p.add_argument('name',choices=NAMES)
    p.add_argument('action',choices=['check','test','run','show'])
    p.add_argument('file',type=Path)
    p.add_argument('--cases',type=int,default=32)
    p.add_argument('--seed',type=int,default=1)
    a=p.parse_args(argv)
    src=a.file.read_text(encoding='utf-8-sig')
    with tempfile.TemporaryDirectory() as d:
        rel=Path('tools/astra/grammar')/(a.name+'.py')
        plugin=ROOT/rel
        if not plugin.is_file():
            plugin=Path(d)/rel
            plugin.parent.mkdir(parents=True)
            with (ROOT/'patches/astra'/(a.name+'.patch')).open('rb') as diff:
                result=sp.run(['patch','-s','--batch','-p1'],stdin=diff,cwd=d)
                if result.returncode:
                    raise ValueError('unable to apply isolated trial')
        transform=runpy.run_path(str(plugin))['transform']
        lowered,properties=transform(src)
        if a.action=='show':
            print(lowered,end='')
            return 0
        with overlay(a.file,lowered) as path:
            if a.name=='policy':
                runpy.run_path(str(plugin))['validate'](path,src)
            if properties and a.action=='check':
                # check is never allowed to execute application code.
                return sp.call([*LEGACY,'check',path])
            if a.action=='test':
                for symbol in properties:
                    if property_test(argparse.Namespace(file=path,symbol=symbol,cases=a.cases,seed=a.seed)):
                        return 1
            return sp.call([*LEGACY,a.action,path,*(['--',*tail] if tail else [])])
