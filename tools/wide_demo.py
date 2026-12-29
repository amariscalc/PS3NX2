"""Repackage our own Pulse Drop as a high-address PPC64 integration test."""
from pathlib import Path
import struct
import sys

image=bytearray(Path(sys.argv[1]).read_bytes())
assert struct.unpack_from(">H",image,56)==(4,)
assert struct.unpack_from(">Q",image,24)==(0x20000,)
# The entry descriptor lives in a separate segment. No game data is used.
struct.pack_into(">Q",image,24,0x882cb0)
struct.pack_into(">H",image,56,8)
def header(i,kind,flags,off,va,length,size,align):
    struct.pack_into(">IIQQQQQQ",image,64+i*56,kind,flags,off,va,va,length,size,align)
header(4,1,6,1024,0x882cb0,8,8,8)
header(5,1,6,1040,0x1034e000,4,0x660,16)
header(6,7,4,1040,0x1034e000,4,276,16)
header(7,0,0,0,0,0,0,0)
struct.pack_into(">II",image,1024,0x10000,0x20000)
struct.pack_into(">I",image,1040,73)
# Validate the last mapped word, zero fill, TLS initializer and private copy.
code=[]
fail=[]
def check(load,value):
    code.extend([load,0x2c090000|value])
    fail.append(len(code))
    code.append(0)
code.extend([0x3d001035,0x3908e000])
check(0x81280000,73)
check(0x8128065c,0)
check(0x812d9000,73)
check(0x812d9110,0)
code.extend([0x3920002a,0x9128065c,0x912d9000])
check(0x8128065c,42)
check(0x81280000,73)
check(0x812d9000,42)
code.append(0x48000010)
for pos in fail:
    code[pos]=0x40820000|((len(code)-pos)*4)
code.extend([0x38600001,0x39600016,0x44000002])
prefix=struct.pack(">%dI"%len(code),*code)
length=struct.unpack_from(">Q",image,96)[0]
assert len(prefix)+length<=4096
image[4096:4096+length+len(prefix)]=prefix+image[4096:4096+length]
struct.pack_into(">QQ",image,96,length+len(prefix),length+len(prefix))
# Match the reported aggregate PT_LOAD size, not the original segment layout.
# Place the additional zero-fill after our descriptor, away from guest I/O.
used=sum(struct.unpack_from(">Q",image,64+i*56+40)[0] for i in (0,1,3,5))
descriptor_size=12706600-used
assert 8<=descriptor_size<0x1034e000-0x882cb0
header(4,1,6,1024,0x882cb0,8,descriptor_size,8)
Path(sys.argv[2]).write_bytes(image)
