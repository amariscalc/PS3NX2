"""Generate a disc-layout fixture with static PPU ELF, SFO and an original asset."""
from pathlib import Path
import struct
import sys
import zlib

root=Path(sys.argv[1])/"games"/"AuroraLab"/"PS3_GAME"
usr=root/"USRDIR"
usr.mkdir(parents=True,exist_ok=True)
(usr/"AURORA.DAT").write_bytes(b"PS3NX2!!"+struct.pack(">I",83))
keys=bytearray()
values=bytearray()
entries=bytearray()
for key,value in [("TITLE","Aurora Lab"),("TITLE_ID","NX2DEMO01"),("APP_VER","00.53"),("CATEGORY","HG")]:
    raw=value.encode()+bytes(1)
    entries+=struct.pack("<HHIII",len(keys),0x204,len(raw),(len(raw)+3)&~3,len(values))
    keys+=key.encode()+bytes(1)
    values+=raw+bytes((-len(raw))%4)
keys+=bytes((-len(keys))%4)
(root/"PARAM.SFO").write_bytes(struct.pack("<4sIIII",b"\x00PSF",0x101,84,84+len(keys),4)+entries+keys+values)
def chunk(tag,body):
    return struct.pack(">I",len(body))+tag+body+struct.pack(">I",zlib.crc32(tag+body))
# Cyan and violet diagonal ribbons on a dark blue background.
rows=bytearray()
for y in range(176):
    rows.append(0)
    for x in range(320):
        u=(x+y//2)-100
        color=(45,232,224) if 0<u<44 else (87,178,255) if 52<u<96 else (158,118,255) if 104<u<148 else (10,24,49)
        rows+=bytes(color)
(root/"ICON0.PNG").write_bytes(b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">IIBBBBB",320,176,8,2,0,0,0))+chunk(b"IDAT",zlib.compress(rows))+chunk(b"IEND",b""))
code=[]
checks=[]
def check(reg,expected):
    code.append(0x2c000000 | reg<<16 | expected)
    checks.append(len(code))
    code.append(0)
def call(num):
    code.extend([0x39600000|num,0x44000002])
    check(3,0)
code.extend([0x38620040,0x38800000,0x38a20008])
call(801)
code.extend([0x80620008,0x38800008,0x38a00000,0x38c20010])
call(818)
code.extend([0x80620008,0x38820020,0x38a00004,0x38c20018])
call(802)
code.append(0x8082001c)
check(4,4)
code.append(0x80620008)
call(804)
code.extend([0x80620020,0x39600016,0x44000002])
for i in checks:
    code[i]=0x40820000|((len(code)-i)*4)
code.extend([0x38600001,0x39600016,0x44000002])
text=struct.pack(">%dI"%len(code),*code)
data=struct.pack(">II",0x10000,0x20000).ljust(64,b"\0")+b"/dev_bdvd/PS3_GAME/USRDIR/AURORA.DAT\0"
header=struct.pack(">16sHHIQQQIHHHHHH",b"\x7fELF\x02\x02\x01\x66",2,21,1,0x20000,64,0,0,64,56,2,0,0,0)
for flags,off,va,blob in [(5,4096,0x10000,text),(6,8192,0x20000,data)]:
    header+=struct.pack(">IIQQQQQQ",1,flags,off,va,va,len(blob),len(blob),4096)
(usr/"BOOT.ELF").write_bytes(header.ljust(4096,b"\0")+text.ljust(4096,b"\0")+data)
