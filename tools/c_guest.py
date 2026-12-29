"""Extract a single relocation-free PPC64 ELFv2 function and add a CELL entry stub."""
import struct
import sys
from pathlib import Path

obj = Path(sys.argv[1]).read_bytes()
if obj[:6] != b"\x7fELF\x02\x02" or obj[16:20] != b"\0\1\0\x15":
    raise ValueError("need a big-endian PPC64 object")
off = struct.unpack_from(">Q",obj,40)[0]
size,num,names = struct.unpack_from(">HHH",obj,58)
sections = [struct.unpack_from(">IIQQQQIIQQ",obj,off+i*size) for i in range(num)]
strings = obj[sections[names][4]:][:sections[names][5]]
idx = next(i for i,s in enumerate(sections) if strings[s[0]:].split(b"\0")[0]==b".text")
if any(s[1] in (4,9) and s[7]==idx and s[5] for s in sections):
    raise ValueError("unsupported text relocation")
sec = sections[idx]
body = obj[sec[4]:][:sec[5]]
if not body or len(body)>4064 or len(body)%4:
    raise ValueError("unexpected function size")
# Pass r2+16 to guest, call it, exit using the return value.
stub = struct.pack(">8I",0x38620010,0x4800001d,0x39600016,0x44000002,0,0,0,0)
text = stub+body
data = struct.pack(">IIII3B",0x10000,0x20000,0,0,7,9,10)
ident = b"\x7fELF\x02\x02\x01\x66".ljust(16,b"\0")
elf = struct.pack(">16sHHIQQQIHHHHHH",ident,2,21,1,0x20000,64,0,0,64,56,2,0,0,0)
for flags,offset,va,blob in [(5,4096,0x10000,text),(6,8192,0x20000,data)]:
    elf += struct.pack(">IIQQQQQQ",1,flags,offset,va,va,len(blob),len(blob),4096)
Path(sys.argv[2]).write_bytes(elf.ljust(4096,b"\0")+text.ljust(4096,b"\0")+data)
