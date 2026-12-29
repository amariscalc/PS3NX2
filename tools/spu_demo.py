"""A freestanding PPU ELF that loads a RawSPU program and checks every output lane."""
from pathlib import Path
import struct
import sys

def ila(rt, value):
    return (0x21<<25) | (value<<7) | rt

def wr(ch, rt):
    return (0x10d<<21) | (ch<<7) | rt

def rd(ch, rt):
    return (0xd<<21) | (ch<<7) | rt

def wait():
    return [ila(10,1),wr(22,10),ila(10,2),wr(23,10),rd(24,11)]

# Receive input EA, GET one vector, add seven to each word, PUT and acknowledge.
spu=[rd(29,1),ila(2,0x1000),ila(3,16),ila(4,0),ila(5,0x40),
     wr(16,2),wr(17,4),wr(18,1),wr(19,3),wr(20,4),wr(21,5),*wait(),
     0x34000106, 0x1c01c306, 0x24000106, # lqd, ai, stqd
     ila(7,0x20030),ila(5,0x20),wr(16,2),wr(17,4),wr(18,7),wr(19,3),wr(20,4),wr(21,5),
     *wait(),wr(28,6),2]
if "--vector" in sys.argv:
    # Accumulate seven increments, then check the zero counter with CEQ and AND.
    at=spu.index(0x1c01c306)
    spu[at:at+1]=[ila(8,7),ila(9,1),
        (0xc0<<21)|(9<<14)|(6<<7)|6,
        (0x40<<21)|(8<<14)|(9<<7)|8,
        (0x42<<23)|(0xfffe<<7)|8,
        (0x3c0<<21)|(4<<14)|(8<<7)|12,
        (0xc1<<21)|(12<<14)|(6<<7)|6]
ppu=[]
checks=[]
def expect(reg,value):
    ppu.append(0x2c000000 | reg<<16 | value)
    checks.append(len(ppu))
    ppu.append(0)
def call(num):
    ppu.extend([0x39600000|num,0x44000002])
    expect(3,0)

count=5 if "--multi" in sys.argv else 1
ppu.extend([0x38600000|(6-count),0x38800000|count])
call(169)
data=bytearray(struct.pack(">II",0x10000,0x20000).ljust(0x100,b"\0"))
for slot in range(count):
    ppu.extend([0x38620008+4*slot,0x38800000])
    call(160)
    ppu.append(0x80620008+4*slot)
    expect(3,slot)
    ppu.extend([0x3ce0e000+16*slot,0x3d00e004+16*slot])
    offset=len(data)
    data+=struct.pack(">4I",35+slot,10,20,30)+bytes(16)
    program=spu.copy()
    program[program.index(ila(7,0x20030))]=ila(7,0x20000+offset+16)
    data+=struct.pack(">%dI"%len(program),*program)
    data+=bytes(-len(data)%16)
    for i in range(len(program)):
        ppu.extend([0x81220020+offset+4*i,0x91270000+4*i])
    # Start each worker blocked on its own mailbox.
    ppu.extend([0x39200000,0x91284034,0x39200001,0x9128401c])
stride=(32+4*len(spu)+15)&~15
for slot in range(count):
    ppu.extend([0x3d00e004+16*slot,0x39220100+slot*stride,0x9128400c])
for slot in reversed(range(count)):
    ppu.extend([0x3d00e004+16*slot,0x81284014,0x71290001,0x4182fff8,0x81284004])
    expect(9,42+slot)
    for i,value in enumerate([42+slot,17,27,37]):
        ppu.append(0x81220110+slot*stride+i*4)
        expect(9,value)
    ppu.append(0x80620008+slot*4)
    call(161)
ppu.extend([0x3860002a,0x39600016,0x44000002])
for i in checks:
    ppu[i]=0x40820000|((len(ppu)-i)*4)
ppu.extend([0x38600001,0x39600016,0x44000002])
text=struct.pack(">%dI"%len(ppu),*ppu)
assert len(text)<=4096
ident=b"\x7fELF\x02\x02\x01\x66".ljust(16,b"\0")
elf=struct.pack(">16sHHIQQQIHHHHHH",ident,2,21,1,0x20000,64,0,0,64,56,2,0,0,0)
for flags,off,va,blob in [(5,4096,0x10000,text),(6,8192,0x20000,data)]:
    elf+=struct.pack(">IIQQQQQQ",1,flags,off,va,va,len(blob),len(blob),4096)
Path(sys.argv[1]).write_bytes(elf.ljust(4096,b"\0")+text.ljust(4096,b"\0")+data)
