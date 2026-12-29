#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The SPU decode table must agree with RPCS3's for all 2048 keys."""
import re,sys
from pathlib import Path
root=Path(__file__).resolve().parent.parent
theirs=(Path(sys.argv[1])/"rpcs3/Emu/Cell/SPUOpcodes.h").read_text()
ours=(root/"source/spu.c").read_text()
def expand(rows):
    t=[None]*2048
    for m,v,n in rows:
        for k in range(1<<int(m)): t[int(v,0)<<int(m)|k]=n.lower()
    return t
a=expand(re.findall(r"\{ (\d), (0x[0-9a-f]+), GET\((\w+)\) \}",theirs))
b=expand(re.findall(r"[EC]\((\d),(0x[0-9a-f]+),(\w+)\)",ours))
same={"lnop":"nop","dsync":"nop","hbr":"nop","hbra":"nop","hbrr":"nop","mtspr":"nop","stopd":"stop"}
missing=set()
for i,(x,y) in enumerate(zip(a,b)):
    x=same.get(x,x)
    if x and not y: missing.add(x); continue
    assert x==y,(hex(i),x,y)
# RPCS3 names these PowerXCell double compares but stops on them too.
assert missing<={"dfcgt","dfcmgt","dftsv","dfceq","dfcmeq"},missing
print("PASS: SPU decoder agrees with RPCS3 on 2048 keys,",sum(x is not None for x in b),"executable")
