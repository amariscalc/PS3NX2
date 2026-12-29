"""Original 48 kHz stereo channel test, two short non-musical sine bursts."""
import math
import struct
import sys
from pathlib import Path

mode=sys.argv[2] if len(sys.argv)>2 else "stereo"
channels,nid={"stereo":(2,0xdab029aa),"pair":(2,0x9e4b1db8),
              "six":(6,0x832df17e),"eight":(8,0xdab029aa)}[mode]
stride=channels*256*4
data=bytearray(512+2*stride)
struct.pack_into(">II",data,0,0x10000,0x20000)
struct.pack_into(">QQQf",data,32,2 if mode=="stereo" else 8,8,0,1.0)
struct.pack_into(">II16xII",data,128,32,0x1b434cec,0x200a0,0x200cc)
struct.pack_into(">BBHHHHH4xIII",data,160,44,0,1,9,7,0,0,0x200d0,0x200e0,0x20100)
data[208:218]=b"cellAudio\0"
struct.pack_into(">7I",data,224,0x0b168f92,0xcd7bc431,0x89be28f2,nid,
                 0x5b1e2c73,0x4129fe2d,0xca5ac370)
for i in range(256):
    sample=0.1*math.sin(2*math.pi*4*i/256)
    # Route each burst through the last pair of channels.
    if channels>2:
        sample*=math.sqrt(2)
    for side in range(2):
        struct.pack_into(">f",data,512+side*stride+4*(i*channels+channels-2+side),sample)
code=[]
fail=[]
def call(i):
    code.extend([0x81820100+4*i,0x818c0000,0x7d8903a6,0x4e800421,0x2c030000])
    fail.append(len(code))
    code.append(0)
call(0)
code.extend([0x38620020,0x38820008])
call(1)
code.append(0x80620008)
call(2)
for offset in (512,512+stride):
    code.append(0x39c00040)
    start=len(code)
    code.extend([0x80620008,0x38820000+offset,0x38a00100,0xc0220038])
    call(3)
    code.extend([0x39ceffff,0x2c0e0000])
    code.append(0x40820000|((start-len(code))*4 & 0xfffc))
for i in (4,5,6):
    code.append(0x80620008)
    call(i)
code.extend([0x3860002a,0x39600016,0x44000002])
for i in fail:
    code[i]=0x40820000|((len(code)-i)*4)
code.extend([0x38600001,0x39600016,0x44000002])
text=struct.pack(">%dI"%len(code),*code)
ident=b"\x7fELF\x02\x02\x01\x66".ljust(16,b"\0")
elf=struct.pack(">16sHHIQQQIHHHHHH",ident,2,21,1,0x20000,64,0,0,64,56,3,0,0,0)
for flags,off,va,blob in [(5,4096,0x10000,text),(6,8192,0x20000,data)]:
    elf+=struct.pack(">IIQQQQQQ",1,flags,off,va,va,len(blob),len(blob),4096)
elf+=struct.pack(">IIQQQQQQ",0x60000002,4,8320,0x20080,0x20080,32,32,4)
Path(sys.argv[1]).write_bytes(elf.ljust(4096,b"\0")+text.ljust(4096,b"\0")+data)
