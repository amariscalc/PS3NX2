"""Generate a freestanding LV2 program that fills all seven worker slots."""
from pathlib import Path
import struct
import sys

code = []
fail = []

def expect(reg, value):
    code.append(0x2c000000 | reg << 16 | value)
    fail.append(len(code))
    code.append(0)

def call(sc):
    code.extend([0x39600000 | sc, 0x44000002])
    expect(3, 0)

queue="--queue" in sys.argv
sync="--sync" in sys.argv or queue
if queue:
    # IDs at +0x130 and +0x134, FIFO attributes at +0x138.
    code.extend([0x38620130,0x38820138,0x38a00000,0x38c00002])
    call(128)
    code.extend([0x38620134,0x38800001,0x38a00055])
    call(134)
    code.extend([0x80620134,0x80820130])
    call(136)
    def send(value):
        code.extend([0x80620134,0x38800000|value,0x38a00020,0x38c00030])
    for n in (10,11):
        send(n)
        call(138)
    send(12)
    code.extend([0x3960008a,0x44000002,0x5463043e])
    expect(3,10)
    code.extend([0x80620130,0x38820150,0x38a00002,0x38c20148])
    call(131)
    for off,value in [(0x148,2),(0x154,85),(0x15c,10),(0x17c,11)]:
        code.append(0x81020000|off)
        expect(8,value)
    send(13)
    call(138)
    code.append(0x80620130)
    call(133)
    code.extend([0x80620130,0x38800000,0x38a00064,0x39600082,0x44000002,0x5463043e])
    expect(3,11)
if sync:
    code.extend([0x386200a0,0x388200b0])
    call(100)
    code.extend([0x386200a4,0x388200e0,0x38a00000,0x38c00007])
    call(90)
    code.extend([0x386200ac,0x38820100,0x38a00000])
    call(82)
    # A finite wait on an empty semaphore must expire before workers start.
    code.extend([0x806200a4,0x38800064,0x3960005c,0x44000002,0x5463043e])
    expect(3,11)
    code.append(0x3860000a)
    call(141)
# OPDs and parameters at TOC+0..23. IDs at +32, results at +96.
for i in range(7):
    code.extend([0x38620020+8*i, 0x38820010, 0x38a00001+i, 0x38c00000,
                 0x38e003e8, 0x39002000, 0x39200001, 0x39400000])
    call(52)
for i in range(7):
    code.append(0xe8620020+8*i)
    call(53)
if queue:
    for i in range(7):
        code.extend([0x80620130,0x38800000,0x38a00000])
        call(130)
        for reg,value in [(4,85),(5,i+1),(6,32),(7,48)]:
            expect(reg,value)
    for sc in (137,135):
        code.append(0x80620134)
        call(sc)
    code.extend([0x80620130,0x38800000])
    call(129)
if sync:
    code.extend([0x806200ac,0x38800003,0x38a00001 if queue else 0x38a00011,0x38c20120,0x38e00000])
    call(85)
    code.append(0x81020124)
    expect(8,3)
    for _ in range(7):
        code.extend([0x806200a4,0x38800000])
        call(92)
for i in range(7):
    code.extend([0xe8620020+8*i, 0x38820060+8*i])
    call(44)
    code.append(0xe9620060+8*i)
    expect(11, 6*(i+1))
if sync:
    code.extend([0x806200a4,0x388200a8])
    call(114)
    code.append(0x810200a8)
    expect(8,0)
    code.append(0x806200a4)
    call(91)
    code.append(0x806200a0)
    call(101)
    code.extend([0x806200ac,0x38820120])
    call(139)
    code.append(0x81020124)
    expect(8,3)
    # Invalid mode, unsatisfied trywait, then timeout while bit 2 is absent.
    for sc,mode,err,result in [(86,0x31,2,0),(86,1,10,0),(85,1,11,3)]:
        code.extend([0x806200ac,0x38800004,0x38a00000|mode,0x38c20120,
                     0x38e00064,0x39600000|sc,0x44000002,0x5463043e])
        expect(3,err)
        code.append(0x81020124)
        expect(8,result)
    code.extend([0x806200ac,0x38800002])
    call(118)
    code.extend([0x806200ac,0x38800002,0x38a00022,0x38c20120])
    call(86)
    code.append(0x81020124)
    expect(8,2)
    code.extend([0x806200ac,0x38820120])
    call(132)
    code.append(0x806200ac)
    call(83)
code.append(0x81020098)
expect(8, 7)
code.extend([0x3860002a, 0x39600016, 0x44000002])
worker = 0x10000+4*len(code)
# Save argument on this thread's stack, query stack size and joinability,
# then yield with the value still live in guest memory.
code.extend([0xf8610030, 0x38610040])
call(49)
code.append(0x81010044)
expect(8, 8192)
code.append(0x38610048)
call(46)
code.append(0x81010048)
expect(8, 1)
expect(13, 123)
if sync:
    code.extend([0x806200a0,0x38800000])
    call(102)
call(43)
# Atomically increment the shared TOC+152 counter, retry on reservation loss.
code.extend([0x38e20098, 0x7d003828, 0x39080001, 0x7d00392d, 0x4082fff4, 0x7c0004ac])
if sync:
    code.append(0x806200a0)
    call(104)
    code.extend([0x806200a4,0x38800001])
    call(94)
    code.extend([0x806200ac,0x38800003])
    call(87)
if queue:
    code.extend([0x80620134,0xe8810030,0x38a00020,0x38c00030])
    call(138)
    call(43)
code.extend([0xe8610030, 0x1c630006, 0x39600029, 0x44000002])
for i in fail:
    code[i] = 0x40820000 | ((len(code)-i)*4)
code.extend([0x38600001, 0x39600016, 0x44000002])
text = struct.pack(">%dI"%len(code), *code)
data = struct.pack(">6I", 0x10000, 0x20000, worker, 0x20000, 0x20008, 123).ljust(160,b"\0")
if sync:
    data+=bytes(16)+struct.pack(">IIII",1,32,512,8192)+bytes(32)+struct.pack(">II",1,512)+bytes(24)
    data+=struct.pack(">II12xI8x",1,512,0x20000)+bytes(8)
if queue:
    data=data.ljust(0x138,b"\0")+struct.pack(">II",1,1)+bytes(80)
ident = b"\x7fELF\x02\x02\x01\x66".ljust(16,b"\0")
elf = struct.pack(">16sHHIQQQIHHHHHH",ident,2,21,1,0x20000,64,0,0,64,56,2,0,0,0)
for flags,off,va,blob in [(5,4096,0x10000,text),(6,8192,0x20000,data)]:
    elf += struct.pack(">IIQQQQQQ",1,flags,off,va,va,len(blob),len(blob),4096)
Path(sys.argv[1]).write_bytes(elf.ljust(4096,b"\0")+text.ljust(4096,b"\0")+data)
