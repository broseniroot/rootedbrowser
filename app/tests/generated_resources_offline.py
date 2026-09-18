"""Regenerate static resources into a disposable directory and compare the delivery.
No native compilation or browser/network use. API generator remains authoritative.
"""
from pathlib import Path
from html.parser import HTMLParser
from urllib.parse import urlsplit, unquote
import json
import re
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
class References(HTMLParser):
    def __init__(self): super().__init__(); self.references=[]; self.styles=[]; self.in_style=False
    def handle_starttag(self, tag, attrs):
        values=dict(attrs)
        for key in ('src','href'):
            if values.get(key):self.references.append((tag,values[key]))
        if values.get('style'):self.styles.append(values['style'])
        if tag=='style':self.in_style=True
    def handle_endtag(self, tag):
        if tag=='style':self.in_style=False
    def handle_data(self, data):
        if self.in_style:self.styles.append(data)

def main():
    with tempfile.TemporaryDirectory(prefix='rooted-generated-') as temp:
        fresh=Path(temp)
        subprocess.run([sys.executable,str(ROOT/'ui-source/build.py'),str(fresh)],cwd=ROOT,check=True,timeout=60)
        expected={p.relative_to(fresh/'ui').as_posix() for p in (fresh/'ui').rglob('*') if p.is_file()}
        shipped={p.relative_to(ROOT/'ui').as_posix() for p in (ROOT/'ui').rglob('*') if p.is_file()}
        assert expected==shipped, (expected-shipped,shipped-expected)
        for name in expected:
            a,b=fresh/'ui'/name,ROOT/'ui'/name
            if a.suffix=='.zip':
                with zipfile.ZipFile(a) as x, zipfile.ZipFile(b) as y:
                    assert x.testzip() is None and y.testzip() is None
                    assert x.namelist()==y.namelist()
                    for member in x.namelist():assert x.read(member)==y.read(member),(name,member)
            else:assert a.read_bytes()==b.read_bytes(),name
        extra=['preview.html']+[p.relative_to(fresh).as_posix() for p in (fresh/'src').glob('*.h')]
        for name in extra:assert (fresh/name).read_bytes()==(ROOT/name).read_bytes(),name
    scheme=(ROOT/'src/scheme.cc').read_text()
    whitelist=set(re.findall(r'"(/[^\"]+)"',re.search(r'static const std::set<std::string> files=\{(.*?)\};',scheme,re.S).group(1)))
    hosts=set(re.findall(r'"([^\"]+)"',re.search(r'ui_hosts=\{(.*?)\};',scheme,re.S).group(1)))
    assert whitelist=={'/'+name for name in shipped},'Whitelist and actual resources differ'
    dependency_count=0
    def check(ref):
        nonlocal dependency_count
        parts=urlsplit(ref)
        if parts.scheme and parts.scheme not in ('rooted',):return
        if ref.startswith(('#','//')):return
        if parts.scheme=='rooted' and parts.netloc not in hosts:raise AssertionError(ref)
        if parts.scheme=='rooted' and parts.path in ('','/'):
            if parts.netloc=='app':path='/index.html'
            elif parts.netloc in ('history','bookmarks'):path='/data.html'
            elif parts.netloc=='passwords':path='/password-manager.html'
            else:path='/'+parts.netloc+'.html'
        else:path='/'+unquote(parts.path).lstrip('/')
        assert path in whitelist and (ROOT/'ui'/path.lstrip('/')).is_file(),ref
        dependency_count+=1
    styles=[]
    for page in (ROOT/'ui').glob('*.html'):
        parser=References();parser.feed(page.read_text());styles+=parser.styles
        for _,ref in parser.references:check(ref)
    styles += [p.read_text() for p in (ROOT/'ui').glob('*.css')]
    for style in styles:
        for match in re.finditer(r'url\(\s*(?:"([^"]*)"|\x27([^\x27]*)\x27|([^)]*))\s*\)',style):
            ref=next(x for x in match.groups() if x is not None).strip()
            if ref:check(ref)
    for marker in ["object-src 'none'", "base-uri 'none'", "worker-src 'self' rooted://app", "script-src 'self' rooted://app", 'path=="/automation.html"?"ws://127.0.0.1:*":"\'none\'"']:
        assert marker in scheme, marker
    print(json.dumps({'generatedUiFiles':len(shipped),'otherGeneratedFiles':len(extra),'localDependencyReferences':dependency_count,'sourceToGenerated':'PASS','whitelistAndCspSource':'PASS','nativeBrowserExecuted':False}))
if __name__=='__main__':main()
