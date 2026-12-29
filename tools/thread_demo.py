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

# OPDs and parameters at TOC+0..23. IDs at +32, results at +96.
for i in range(7):
    code.extend([0x38620020+8*i, 0x38820010, 0x38a00001+i, 0x38c00000,
                 0x38e003e8, 0x39002000, 0x39200001, 0x39400000])
    call(52)
for i in range(7):
    code.append(0xe8620020+8*i)
    call(53)
for i in range(7):
    code.extend([0xe8620020+8*i, 0x38820060+8*i])
    call(44)
    code.append(0xe9620060+8*i)
    expect(11, 6*(i+1))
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
call(43)
# Atomically increment the shared TOC+152 counter, retry on reservation loss.
code.extend([0x38e20098, 0x7d003828, 0x39080001, 0x7d00392d, 0x4082fff4, 0x7c0004ac])
code.extend([0xe8610030, 0x1c630006, 0x39600029, 0x44000002])
for i in fail:
    code[i] = 0x40820000 | ((len(code)-i)*4)
code.extend([0x38600001, 0x39600016, 0x44000002])
text = struct.pack(">%dI"%len(code), *code)
data = struct.pack(">6I", 0x10000, 0x20000, worker, 0x20000, 0x20008, 123).ljust(160,b"\0")
ident = b"\x7fELF\x02\x02\x01\x66".ljust(16,b"\0")
elf = struct.pack(">16sHHIQQQIHHHHHH",ident,2,21,1,0x20000,64,0,0,64,56,2,0,0,0)
for flags,off,va,blob in [(5,4096,0x10000,text),(6,8192,0x20000,data)]:
    elf += struct.pack(">IIQQQQQQ",1,flags,off,va,va,len(blob),len(blob),4096)
Path(sys.argv[1]).write_bytes(elf.ljust(4096,b"\0")+text.ljust(4096,b"\0")+data)
