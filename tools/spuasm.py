#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Small SPU assembler. Produces a 32 bit big-endian SPU ELF or raw big-endian code.
  spuasm.py program.s out.elf [-DNAME=value ...] [--raw]
Opcodes come from the emulator's own table, which is checked against RPCS3's.
Syntax: labels, .org N, .align N, .long v[,v], .space N, .equ NAME,expr; operands are $reg or $0-$127,
expressions with + - * << | and labels; memory operands are off($r)."""
import re,struct,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parent.parent
def opcodes():
    text=(ROOT/"source/spu.c").read_text()
    table={}
    for m,v,n in re.findall(r"[EC]\((\d),(0x[0-9a-f]+|\d+),(\w+)\)",text): table.setdefault(n,(int(m),int(v,0)))
    return table
NAMES=opcodes()
ALIAS={"lnop":(0,1),"nop":(0,0x201),"hbr":(0,0x1ac),"hbra":(4,8),"hbrr":(4,9),"dsync":(0,3),"mtspr":(0,0x10c)}
NAMES.update(ALIAS)
RI7=set("roti rotmi rotmai shli rothi rothmi rotmahi shlhi rotqbii rotqmbii shlqbii rotqbyi rotqmbyi shlqbyi".split())
ONE=set("clz cntb xsbh xshw xswd orx fsm fsmh fsmb gb gbh gbb frest frsqest fesd frds".split())
REG={"lr":0,"sp":1}
def assemble(text,defines):
    symbols=dict(defines); code={}
    def value(e,at):
        e=re.sub(r"\$?\b([A-Za-z_]\w*)\b",lambda m:str(symbols[m.group(1)]),e.replace("@",str(at)))
        return int(eval(e,{"__builtins__":{}}))
    lines=[]
    for number,line in enumerate(text.splitlines(),1):
        line=re.sub(r"(#|//).*","",line).strip()
        while (m:=re.match(r"(\w+):\s*",line)): lines.append((number,"label",m.group(1))); line=line[m.end():]
        if line: parts=line.split(None,1); lines.append((number,parts[0].lower(),parts[1] if len(parts)>1 else ""))
    def run(final):
        at=0; high=0
        for number,op,rest in lines:
            args=[a.strip() for a in rest.split(",")] if rest else []
            try:
                if op=="label": symbols[rest]=at; continue
                if op==".equ": symbols[args[0]]=value(args[1],at); continue
                if op==".org": at=value(args[0],at); continue
                if op==".align": n=1<<value(args[0],at); at=(at+n-1)&-n; continue
                if op==".space": at+=value(args[0],at); high=max(high,at); continue
                if op==".long":
                    for a in args:
                        if final: code[at]=value(a,at)&0xffffffff
                        at+=4
                    high=max(high,at); continue
                if final: code[at]=encode(op,args,at,value)
                at+=4; high=max(high,at)
            except Exception as e: raise SystemExit(f"line {number}: {op} {rest}: {e!r}")
        return high
    run_names={}
    for number,op,rest in lines:
        if op=="label": symbols[rest]=0
    run(False); run(False); size=run(True)
    return code,size,symbols
def reg(a):
    a=a.lstrip("$")
    n=REG[a] if a in REG else int(a[1:] if a[0]=="r" else a)
    assert 0<=n<128
    return n
def encode(op,a,at,value):
    hint=0
    if op.endswith("d") and op[:-1] in ("bi","bisl","biz","binz","iret"): op,hint=op[:-1],0x80000
    elif op.endswith("e") and op[:-1] in ("bi","bisl","biz","binz","iret"): op,hint=op[:-1],0x40000
    if op=="lr": op,a="ori",a+["0"]
    magnitude,v=NAMES[op]; base=v<<(21+magnitude)|hint
    n=lambda i:value(a[i],at)
    if op in ("nop","lnop","sync","dsync"): return base
    if op=="iret": return base
    if op=="stop": return base|(n(0)&0x3fff)
    if op in ("rdch","rchcnt"): return base|n(1)<<7|reg(a[0])
    if op=="wrch": return base|n(0)<<7|reg(a[1])
    if op in ("mfspr","fscrrd"): return base|reg(a[0])
    if op=="fscrwr": return base|reg(a[0])<<7
    if op in ("lqd","stqd","cbd","chd","cwd","cdd"):
        m=re.match(r"(.*)\((.*)\)$",a[1]); k=value(m.group(1) or "0",at)
        if op[0]=="c": return base|(k&127)<<14|reg(m.group(2))<<7|reg(a[0])
        assert not k&15 and -8192<=k<8192
        return base|((k>>4)&1023)<<14|reg(m.group(2))<<7|reg(a[0])
    if op in ("br","brsl","brz","brnz","brhz","brhnz","lqr","stqr"):
        d=value(a[-1],at)-at; r=reg(a[0]) if len(a)>1 else 0
        return base|((d>>2)&0xffff)<<7|r
    if op in ("bra","brasl","lqa","stqa"): return base|((n(len(a)-1)>>2)&0xffff)<<7|(reg(a[0]) if len(a)>1 else 0)
    if op=="bi": return base|reg(a[0])<<7
    if op in ("bisl","bisled","biz","binz","bihz","bihnz"): return base|reg(a[1])<<7|reg(a[0])
    if op=="hbr": return base
    if op in ("hbra","hbrr"): return base
    if op=="fsmbi" or magnitude==2: return base|(n(1)&0xffff)<<7|reg(a[0])
    if op=="ila": return base|(n(1)&0x3ffff)<<7|reg(a[0])
    if magnitude==7: return base|reg(a[0])<<21|reg(a[2])<<14|reg(a[1])<<7|reg(a[3])
    if op in ONE: return base|reg(a[1])<<7|reg(a[0])
    if op in RI7: return base|(n(2)&127)<<14|reg(a[1])<<7|reg(a[0])
    if op in ("csflt","cuflt"): return base|(155-n(2))<<14|reg(a[1])<<7|reg(a[0])
    if op in ("cflts","cfltu"): return base|(173-n(2))<<14|reg(a[1])<<7|reg(a[0])
    if op in ("heqi","hgti","hlgti"): return base|(n(1)&1023)<<14|reg(a[0])<<7
    if op in ("heq","hgt","hlgt"): return base|reg(a[1])<<14|reg(a[0])<<7
    if magnitude==3:
        assert -512<=n(2)<512, "immediate out of range"
        return base|(n(2)&1023)<<14|reg(a[1])<<7|reg(a[0])
    return base|reg(a[2])<<14|reg(a[1])<<7|reg(a[0])
def build(path,defines,raw=False):
    code,size,symbols=assemble(Path(path).read_text(),defines)
    start=min(code) if not raw else 0
    size=(size+15)&-16
    image=bytearray(size-start)
    for at,v in code.items(): struct.pack_into(">I",image,at-start,v)
    if raw: return bytes(image)
    entry=symbols.get("_start",start)
    head=struct.pack(">16sHHIIIIIHHHHHH",b"\x7fELF\x01\x02\x01".ljust(16,b"\0"),2,23,1,entry,52,0,0,52,32,1,40,0,0)
    offset=128
    head+=struct.pack(">IIIIIIII",1,offset,start,start,len(image),len(image)+symbols.get("BSS",0),7,128)
    return head.ljust(offset,b"\0")+bytes(image)
if __name__=="__main__":
    defines={}; args=[]; raw=False
    for a in sys.argv[1:]:
        if a.startswith("-D"): k,_,v=a[2:].partition("="); defines[k]=int(v or "1",0)
        elif a=="--raw": raw=True
        else: args.append(a)
    Path(args[1]).write_bytes(build(args[0],defines,raw))
