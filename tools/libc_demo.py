"""Static PowerPC guest checking real sys_libc imports through OPDs."""
from pathlib import Path
import struct
import sys
data=bytearray(512)
struct.pack_into(">II",data,0,0x10000,0x20000)
struct.pack_into(">II16xII",data,128,32,0x1b434cec,0x200a0,0x200cc)
struct.pack_into(">BBHHHHH4xIII",data,160,44,0,1,9,4,0,0,0x200d0,0x200e0,0x200f0)
data[208:217]=b"sys_libc\0"
struct.pack_into(">4I",data,224,0x5909e3c4,0x831d70a5,0x5b162b7f,0xc3e14cbe)
data[256:264]=b"12345678"
data[272:282]=b"1212345678"
code=[]
fail=[]
def call(index,dst,src,n):
    code.extend([0x38620000+dst,(0x38820000 if index else 0x38800000)+src,0x38a00000+n,
                 0x818200f0+4*index,0x818c0000,0x7d8903a6,0x4e800421])
def expect(ins):
    code.append(ins)
    fail.append(len(code))
    code.append(0)
call(0,320,73,16)
code.append(0x8922014f)
expect(0x2c090049)
call(1,320,256,8)
call(2,322,320,8)
call(3,320,272,10)
expect(0x2c030000)
call(3,320,256,8)
expect(0x2c030000)
code[-1]=0x41820000
code.extend([0x8862014f,0x39600016,0x44000002])
for i in fail:
    code[i]=(code[i] or 0x40820000)|((len(code)-i)*4)
code.extend([0x38600001,0x39600016,0x44000002])
text=struct.pack(">%dI"%len(code),*code)
ident=b"\x7fELF\x02\x02\x01\x66".ljust(16,b"\0")
elf=struct.pack(">16sHHIQQQIHHHHHH",ident,2,21,1,0x20000,64,0,0,64,56,3,0,0,0)
for flags,off,va,blob in [(5,4096,0x10000,text),(6,8192,0x20000,data)]:
    elf+=struct.pack(">IIQQQQQQ",1,flags,off,va,va,len(blob),len(blob),4096)
elf+=struct.pack(">IIQQQQQQ",0x60000002,4,8320,0x20080,0x20080,32,32,4)
Path(sys.argv[1]).write_bytes(elf.ljust(4096,b"\0")+text.ljust(4096,b"\0")+data)
