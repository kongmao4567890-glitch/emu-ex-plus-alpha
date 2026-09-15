#!/usr/bin/env python3
"""Build deterministic, offline, core-specific cheat assets; never guess bad codes."""
import argparse, collections, hashlib, json, pathlib, re, zipfile
ROOT = pathlib.Path(__file__).resolve().parents[2]
APPS = {'FC':'NES.emu','GBA':'GBA.emu','MD':'MD.emu','SFC':'Snes9x','SS':'Saturn.emu','GB':'GBC.emu'}
HEX = r'[0-9A-F]'
def convert(platform, text):
    s = text.strip().upper()
    if platform == 'FC':
        if re.fullmatch(r'[APZLGITYEOXUKSVN]{6}([APZLGITYEOXUKSVN]{2})?', s): return [(1,s)]
        m = re.fullmatch(r'([0-9A-F]{1,4})-(?:([0-9A-F]{1,2})-)?([0-9A-F]{1,8})',s)
        if m:
            a,w,v=m.groups(); a=int(a,16); w=int(w,16) if w else (len(v)+1)//2; v=int(v,16)
            if 1 <= w <= 4 and v < 1 << (8*w) and a+w<=65536:
                return [(0,f'{a+i:04X}:{(v>>(8*i))&255:02X}') for i in range(w)]
    if platform == 'SFC' and (re.fullmatch(HEX+'{8}',s) or re.fullmatch(HEX+'{4}-'+HEX+'{4}',s)): return [(0,s)]
    if platform == 'MD':
        if re.fullmatch(HEX+'{6}:'+HEX+'{4}',s):return [(0,s)]
        if re.fullmatch(r'[A-HJ-NPR-VW-Z0-9]{4}-[A-HJ-NPR-VW-Z0-9]{4}',s):return [(0,s)]
        m=re.fullmatch(r'([0-9A-F]{4})-([0-9A-F]{1,2}(?::[0-9A-F]{1,2})*)',s)
        if m:
            a=int(m[1],16); vals=m[2].split(':')
            if a+len(vals)<=65536:return [(0,f'{0xFF0000+a+i:06X}:{int(v,16):04X}') for i,v in enumerate(vals)]
    if platform == 'GBA':
        # Explicit CodeBreaker only. Unlabelled encrypted 16-digit codes cannot
        # distinguish GSA v1/v2 from v3 and must not be guessed.
        if re.fullmatch(HEX+'{8}[- ]'+HEX+'{4}',s): return [(0,s[:8]+' '+s[9:])]
    if platform == 'SS':
        m=re.fullmatch(r'([13])([0-9A-F]{7})-([0-9A-F]{4})',s)
        if m:
            typ,a,v=m.groups(); v=int(v,16)
            if typ=='1':return [(0,f'{int(a,16):08X} {v:04X}')]
            if v<=255:return [(0,f'{int(a,16):08X} {v:02X}')]
    if platform == 'GB' and (re.fullmatch(HEX+'{8}',s) or re.fullmatch(HEX+'{3}-'+HEX+'{3}-'+HEX+'{3}',s)):return [(0,s)]
    raise ValueError('unsupported or ambiguous code: '+s)
def entries(node, parents=()):
    if isinstance(node,list):
        for v in node:yield from entries(v,parents)
    elif isinstance(node,dict):
        title=str(node.get('Title','')).strip(); path=parents+((title,) if title else ())
        if node.get('Code'):yield ' / '.join(path),str(node['Code'])
        for k,v in node.items():
            if isinstance(v,(list,dict)):yield from entries(v,path)
def clean(s):return re.sub(r'[\x00-\x1f\x7f-\x9f\u2028\u2029]+',' ',s).strip()
def main():
    ap=argparse.ArgumentParser();ap.add_argument('zip');ap.add_argument('--upstream');a=ap.parse_args()
    games=collections.defaultdict(list); rejected=[]; stats=collections.defaultdict(collections.Counter)
    def add(p,key,title,options,source):
        accepted=[];seen=set()
        stats[p]['source_games']+=1
        for name,code in options:
            stats[p]['source_options']+=1
            try:
                codes=[]
                for token in re.split(r'[,;\n+]',code):
                    if token.strip():codes.extend(convert(p,token))
                if not codes:raise ValueError('empty code')
                if len(codes)>256:raise ValueError('more than 256 code lines')
                sig=(name,tuple(codes))
                if sig in seen:stats[p]['duplicates']+=1;continue
                seen.add(sig);accepted.append((clean(name),codes))
            except ValueError as e:
                stats[p]['rejected_options']+=1
                rejected.append(dict(platform=p,game=title,name=name,code=code,reason=str(e)))
        if accepted:
            games[p].append((key,clean(title),accepted,source));stats[p]['included_games']+=1;stats[p]['included_options']+=len(accepted)
    z=zipfile.ZipFile(a.zip)
    for fn in sorted(z.namelist()):
        if fn.endswith('.json'):
            d=json.loads(z.read(fn));p=d['Platform']
            add(p,'user-'+str(d['EmuId'])+'-'+hashlib.sha256(fn.encode()).hexdigest()[:8],d['Title'],list(entries(d.get('AiwuCheat',[])))+list(entries(d.get('UserCheat',[]))),'用户附件')
    if a.upstream:
        upstream=pathlib.Path(a.upstream)
        for folder in ['Nintendo - Game Boy','Nintendo - Game Boy Color']:
            for f in sorted((upstream/'cht'/folder).glob('*.cht')):
                data={}
                for line in f.read_text(errors='replace').splitlines():
                    m=re.match(r'\s*(\w+)\s*=\s*"?(.*?)"?\s*$',line)
                    if m:data[m[1]]=m[2]
                opts=[(v,data[k.replace('_desc','_code')]) for k,v in data.items() if k.endswith('_desc') and k.replace('_desc','_code') in data]
                key='libretro-'+hashlib.sha256(str(f.relative_to(upstream)).encode()).hexdigest()[:16]
                add('GB',key,f.stem,opts,'libretro / '+folder)
    for p,app in APPS.items():
        out=ROOT/app/'res/android/assets/local-cheats';out.mkdir(parents=True,exist_ok=True)
        for old in out.glob('*.tsv'):old.unlink()
        index=[]
        for key,title,opts,source in sorted(games[p],key=lambda x:(x[1],x[0])):
            index.append(f'{key}\t{title}\t{len(opts)}\t{source}\n')
            rows=[]
            for i,(name,codes) in enumerate(opts):
                # GBA core stores only 31 UTF-8 bytes. Prefix provides unique grouping.
                if p=='GBA':
                    prefix=f'{i+1:04d} ';name=prefix+name.encode()[:31-len(prefix)].decode('utf-8','ignore')
                rows.append(name+'\t'+'\t'.join(f'{flag}:{code}' for flag,code in codes)+'\n')
            (out/(key+'.tsv')).write_text(''.join(rows))
        (out/'index.tsv').write_text(''.join(index))
    report={'attachment_sha256':hashlib.sha256(pathlib.Path(a.zip).read_bytes()).hexdigest(),'platforms':dict(stats),'rejected':rejected}
    (ROOT/'tools/local-cheats/audit.json').write_text(json.dumps(report,ensure_ascii=False,indent=2)+'\n')
    print(json.dumps(dict(stats),ensure_ascii=False,indent=2))
if __name__=='__main__':main()
