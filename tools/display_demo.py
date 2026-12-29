"""A PPC64 ELF that draws directly into GCM local memory and reads pad zero."""
from pathlib import Path
import struct
import sys

code = []
fail = []
data = bytearray(768)
struct.pack_into(">II", data, 0, 0x10000, 0x20000)
struct.pack_into(">II16xII", data, 128, 32, 0x1b434cec, 0x200a0, 0x200f8)
for i, (name, ids) in enumerate([
    (b"cellGcmSys", [0x15bae46b, 0xe315a0b2, 0xa53d12ae, 0xdc09357e]),
    (b"sys_io", [0x1cf98800, 0x8b72cda1, 0x4d9b75d5]),
]):
    struct.pack_into(">BBHHHHH4xIII", data, 160+44*i, 44, 0, 1, 9, len(ids), 0, 0,
                     0x20100+16*i, 0x20120+16*i, 0x20140+16*i)
    data[256+16*i:256+16*i+len(name)] = name
    struct.pack_into(">%dI"%len(ids), data, 288+16*i, *ids)

def call(slot):
    code.extend([0x81820140+4*slot, 0x818c0000, 0x7d8903a6, 0x4e800421, 0x2c030000])
    fail.append(len(code))
    code.append(0)

def repeat(start):
    code.append(0x42000000 | ((start-len(code))*4 & 0xfffc))

pulse="--pulse" in sys.argv
code.extend([0x38620008, 0x3c800004 if pulse else 0x3c800001, 0x3ca00010, 0x3cc00010])
call(0)
code.append(0x38620010)
call(1)
mesh=pulse or "--mesh" in sys.argv
code.extend([0x38600000,0x38800000,0x38a00400,0x38c00100,0x38e00090] if mesh else
            [0x38600000,0x38800000,0x38a00280,0x38c000a0,0x38e0005a])
call(2)
code.append(0x38600001)
call(4)
if mesh:
    from mesh_demo import build
    mode=next((k for k in ("strip","fan","quads") if "--"+k in sys.argv),"mesh")
    assets=build(code,data,call,"pulse" if pulse else mode)
else:
    # Paint a blue-to-violet field. Each row advances one red and one green level.
    code.extend([0x81c20010, 0x3de00010, 0x61ef2090, 0x3e000001, 0x62100100, 0x3a20005a])
    row = len(code)
    code.extend([0x392000a0, 0x7d2903a6])
    pixel = len(code)
    code.extend([0x91ee0000, 0x39ce0004])
    repeat(pixel)
    code.extend([0x7def8214, 0x3a31ffff, 0x2c110000])
    code.append(0x40820000 | ((row-len(code))*4 & 0xfffc))
    # Submit surface/clip and scissor once, then append color and clear each frame.
    packets = [0x80200, 160<<16, 90<<16, 0x8020c, 640, 0,
               0x808c0, 160<<16, (2<<16)|43, 0x81d90, 0xf0]
    if "--triangle" in sys.argv:
        data.extend(bytes(1024))
        def packet(method,*values):
            return [len(values)<<18 | method, *values]
        def mov(src,dst,end):
            return [0x401f9c6c, (1<<22)|(src<<8)|13, 0x81000000,
                    0x1ff80|(dst<<2)|end]
        # MOV o[HPOS], v0; MOV o[COL0], v3. Identity swizzle xyzw.
        program = mov(0,0,0)+mov(3,1,1)
        commands = packets[:6]+packet(0x8c0,160<<16,90<<16)
        commands += packet(0x214,0x20000)+packet(0x22c,640)
        commands += packet(0xa6c,0x201,1,1)+packet(0x1d8c,0xffffff00)+packet(0x1d94,1)
        commands += packet(0x1e9c,0,0)+packet(0xb80,*program)
        commands += packet(0x8e4,0x10001)+packet(0x1808,5)
        def vec(x,y,z,w):
            return struct.unpack(">4I",struct.pack(">4f",x,y,z,w))
        for pos,color in [((0,.85,.1,1),(1,.2,.3,1)),
                          ((-1.6,-1.4,1,2),(.1,1,.6,1)),
                          ((.8,-.7,.3,1),(.2,.3,1,1))]:
            commands+=packet(0x1c30,*vec(*color))+packet(0x1c00,*vec(*pos))
        # A second triangle behind the first must fail the LESS comparison.
        for x,y in [(0,.85),(-.8,-.7),(.8,-.7)]:
            commands+=packet(0x1c30,*vec(1,1,1,1))+packet(0x1c00,*vec(x,y,.95,1))
        commands+=packet(0x1808,0)
        struct.pack_into(">%dI"%len(commands),data,768,*commands)
        # Fragment MOV R0, COL0. RSX fragment instructions swap halfwords.
        struct.pack_into(">4I",data,448,0x3e010100,0xc801001d,0,0)
        code.extend([0x81c20010,0x3dce0001])
        for i in range(4):
            code.extend([0x812201c0+4*i,0x912e0000+4*i])
        code.extend([0x3dc00010,0x82620008])
        for i in range(len(commands)):
            code.extend([0x81220300+4*i,0x912e0000+4*i])
        code.extend([0x39ce0000+4*len(commands),0x91d30008,0x3a4000f0])
        frame=len(code)
        code.extend([0x80620008,0x38800000])
        call(3)
        code.extend([0x3a52ffff,0x2c120000])
        code.append(0x40820000|((frame-len(code))*4 & 0xfffc))
    else:
        struct.pack_into(">11I", data, 384, *packets)
        code.extend([0x3dc00010, 0x82620008])
        for i in range(9):
            code.extend([0x81220180+4*i, 0x912e0000+4*i])
        code.extend([0x39ce0024, 0x3a4000f0])
        frame = len(code)
        code.extend([0x38600000, 0x38820200])
        call(5)
        # Orange bar while Cross is held, cyan at rest.
        code.extend([0xa122020a, 0x71290040, 0x3de00024, 0x61efe8dd, 0x4182000c,
                     0x3de000ff, 0x61ef7830, 0x812201a4, 0x912e0000, 0x91ee0004,
                     0x812201a8, 0x912e0008, 0x39ce000c, 0x91d30008])
        code.extend([0x80620008, 0x38800000])
        call(3)
        code.extend([0x3a52ffff, 0x2c120000])
        code.append(0x40820000 | ((frame-len(code))*4 & 0xfffc))
call(6)
code.extend([0x3860002a, 0x39600016, 0x44000002])
for i in fail:
    code[i] = 0x40820000 | ((len(code)-i)*4)
code.extend([0x38600001, 0x39600016, 0x44000002])
text = struct.pack(">%dI"%len(code), *code)
ident = b"\x7fELF\x02\x02\x01\x66".ljust(16,b"\0")
elf = struct.pack(">16sHHIQQQIHHHHHH",ident,2,21,1,0x20000,64,0,0,64,56,4 if mesh else 3,0,0,0)
# The data segment also reserves the 1 MiB command and asset window at 0x100000.
asset_base = 0x140000 if pulse else 0x110000
window = (asset_base if mesh else 0x200000)-0x20000
for flags,off,va,blob,size in [(5,4096,0x10000,text,len(text)),(6,8192,0x20000,data,window)]:
    elf += struct.pack(">IIQQQQQQ",1,flags,off,va,va,len(blob),size,4096)
elf += struct.pack(">IIQQQQQQ",0x60000002,4,8320,0x20080,0x20080,32,32,4)
if mesh:
    elf+=struct.pack(">IIQQQQQQ",1,6,12288,asset_base,asset_base,len(assets),0x200000-asset_base,4096)
assert len(text)<=4096 and len(data)<=4096
image=elf.ljust(4096,b"\0")+text.ljust(4096,b"\0")+data
Path(sys.argv[1]).write_bytes(image.ljust(12288,b"\0")+assets if mesh else image)
