"""Produce a freestanding LV2 allocation, free and size check using the demo layout."""
import struct
import sys
import subprocess
from pathlib import Path
out=Path(sys.argv[1])
subprocess.run([sys.executable,str(Path(__file__).with_name("demo.py")),str(out)],check=True)
buf=bytearray(out.read_bytes())
code=[]
fail=[]
def check():
    code.append(0x2c030000)
    fail.append(len(code))
    code.append(0)
def call(num):
    code.extend([0x39600000|num,0x44000002])
    check()
code.extend([0x3c600001,0x38800200,0x38a20008]) # allocate 64 KiB
call(348)
code.extend([0x80620008,0x38800049,0x90830000,0x81030000]) # write and read 73
call(349)
code.append(0x38620010)
call(352)
code.extend([0x80820010,0x80a20014,0x7c652050]) # free == total
check()
code.extend([0x38680000,0x39600016,0x44000002])
for i in fail:
    code[i]=0x40820000|((len(code)-i)*4)
code.extend([0x38600001,0x39600016,0x44000002])
text=struct.pack(">%dI"%len(code),*code)
struct.pack_into(">QQ",buf,64+32,len(text),len(text))
buf[4096:4096+len(text)]=text
out.write_bytes(buf)
