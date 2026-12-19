"""Small stdio language server, full text sync, no project code execution."""
import json
import re
import sys
from pathlib import Path
from urllib.parse import urlsplit,unquote
from core import ID, RULE, labels, overlay, diagnose, scrub, invoke, HUA

def pos(n,s,i):
    return dict(line=n,character=len(s[:i].encode('utf-16-le'))//2)

def span(n,s,a,b):
    return dict(start=pos(n,s,a),end=pos(n,s,b))

def send(**msg):
    payload=json.dumps(dict(jsonrpc='2.0',**msg)).encode()
    sys.stdout.buffer.write(b'Content-Length: %d\r\n\r\n'%len(payload)+payload)
    sys.stdout.buffer.flush()

def receive():
    length=None
    while True:
        line=sys.stdin.buffer.readline(8192)
        if not line:
            return
        if not line.strip():
            break
        if line.lower().startswith(b'content-length:'):
            length=int(line.split(b':',1)[1])
    if length is None or not 0<length<=16000000:
        raise ValueError('invalid frame length')
    return json.loads(sys.stdin.buffer.read(length))

def path(uri):
    u=urlsplit(uri)
    if u.scheme!='file' or u.netloc not in ('','localhost'):
        raise ValueError('local file URI required')
    return Path(unquote(u.path)).resolve()

def checked(doc,src,buffers):
    lines=src.splitlines() or ['']
    result=[]
    with overlay(doc,src,buffers) as copy:
        for d in diagnose(copy):
            n=min(len(lines)-1,max(0,d['line']-1))
            a=min(len(lines[n]),d['column']-1)
            edit=d.get('edit',{})
            if Path(d['file'])!=copy:
                n,a,edit=0,0,{}
            b=edit.get('end',min(a+1,len(lines[n])))
            result.append(dict(range=span(n,lines[n],a,b),source='hua',severity=1,
                               code=d['code'],message=d['message'],data=edit))
    return result

def query(method,p,src,diags,buffers):
    uri=p['textDocument']['uri']
    lines=src.split('\n')
    defs=list(labels(src))
    if method=='completion':
        return ([dict(label=r['name'],kind=3,detail=r['signature']) for r in defs]+
                [dict(label=w,kind=14) for w in 'rule data choice each from when end fails Pass Fail Hold Absent'.split()]+
                [dict(label='each block',kind=15,insertTextFormat=2,insertText='each ${1:x} from ${2:xs}\n    $0\nend')])
    if method=='codeAction':
        return [dict(title='Replace with '+repr(d['data']['text']),kind='quickfix',
                     edit=dict(changes={uri:[dict(range=d['range'],newText=d['data']['text'])]}))
                for d in diags if d['data'].get('checked')]
    if method=='formatting':
        with overlay(path(uri),src,buffers) as copy:
            r=invoke([HUA,'fmt',copy,'--stdout'])
            if r.returncode:
                return []
            return [dict(range=dict(start=pos(0,'',0),end=pos(len(lines)-1,lines[-1],len(lines[-1]))),
                         newText=r.stdout.decode())]
    n=p['position']['line']
    line=lines[n]
    col=len(line.encode('utf-16-le')[:2*p['position']['character']].decode('utf-16-le','ignore'))
    words=[m[0] for m in re.finditer(ID,scrub(line)) if m.start()<=col<=m.end()]
    if method=='signatureHelp':
        words=re.findall(r'(\w+)\s*\([^()]*$',scrub(line)[:col])
    if not words:
        return None
    word=words[-1]
    rule=next((r for r in defs if r['name']==word),None)
    if not rule:
        return None
    if method=='hover':
        return dict(contents=f"{rule['signature']}\n{rule['purpose']}\n{len(rule['examples'])} example(s), not run. {len(diags)} document diagnostic(s).")
    if method=='signatureHelp':
        return dict(signatures=[dict(label=rule['signature'],documentation=rule['purpose'])])
    ranges=[span(i,s,m.start(),m.end()) for i,s in enumerate(lines)
            for m in re.finditer(r'(?<![\w.])'+word+r'\b',scrub(s))]
    if method=='definition':
        return dict(uri=uri,range=next(r for r in ranges if r['start']['line']==rule['line']-1))
    if method=='references':
        return [dict(uri=uri,range=r) for r in ranges]
    if method=='rename':
        name=p['newName']
        if not re.fullmatch(ID,name) or word=='main' or re.search(r'\b'+name+r'\b',src):
            raise ValueError('unsupported or conflicting name')
        # Refuse ambiguous bindings. Only local direct rule declarations and calls are safe.
        replaced=[]
        for s in lines:
            clean=scrub(s)
            edits=list(re.finditer(r'(?<![\w.])'+word+r'\b',clean))
            for m in reversed(edits):
                if not re.match(r'\s*\(',clean[m.end():]):
                    raise ValueError('ambiguous references')
                s=s[:m.start()]+name+s[m.end():]
            replaced.append(s)
        if checked(path(uri),'\n'.join(replaced),buffers):
            raise ValueError('renamed buffer does not check')
        return dict(changes={uri:[dict(range=r,newText=name) for r in ranges]})
    raise ValueError('unsupported request')

def serve():
    buffers={}
    issues={}
    stopped=False
    while (msg:=receive()) is not None:
        if 'method' not in msg:
            continue
        m=msg['method']
        p=msg.get('params') or {}
        try:
            if m=='exit':
                return int(not stopped)
            if m=='initialize':
                result=dict(capabilities=dict(textDocumentSync=1,hoverProvider=True,definitionProvider=True,
                    referencesProvider=True,completionProvider={},renameProvider=True,codeActionProvider=True,
                    documentFormattingProvider=True,signatureHelpProvider=dict(triggerCharacters=['(',','])))
            elif m=='shutdown':
                stopped=True
                result=None
            elif m.startswith('textDocument/'):
                doc=p['textDocument']
                uri=doc['uri']
                file=path(uri)
                action=m.split('/')[1]
                if action in ('didOpen','didChange','didClose'):
                    if action=='didClose':
                        buffers.pop(file,None)
                        issues.pop(file,None)
                    else:
                        buffers[file]=doc['text'] if action=='didOpen' else p['contentChanges'][-1]['text']
                        issues[file]=checked(file,buffers[file],buffers)
                    send(method='textDocument/publishDiagnostics',
                         params=dict(uri=uri,version=doc.get('version'),diagnostics=issues.get(file,[])))
                    continue
                result=query(action,p,buffers[file],issues[file],buffers)
            else:
                if 'id' in msg:
                    send(id=msg['id'],error=dict(code=-32601,message='Unknown method'))
                continue
            if 'id' in msg:
                send(id=msg['id'],result=result)
        except (ValueError,KeyError,IndexError,OSError) as exc:
            if 'id' in msg:
                send(id=msg['id'],error=dict(code=-32602,message=str(exc)))
            else:
                send(method='window/logMessage',params=dict(type=1,message=str(exc)))
    return 0
