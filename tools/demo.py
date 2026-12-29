"""Generate an original freestanding PPU ELF with a CELL_LV2 entry descriptor."""
import struct
import sys
from pathlib import Path

message = b"Hello from the PPU on PS3NX2!\n"
code = [
    0xf821ff81,  # stdu r1,-128(r1)
    0x38600000,  # li r3,0
    0x38820010,  # addi r4,r2,16 (message)
    0x38a00000 | len(message),
    0x38c20008,  # addi r6,r2,8 (written)
    0x39600193, 0x44000002,  # sys_tty_write
    0x80e20008,  # lwz r7,8(r2)
    0x2c070000 | len(message), 0x40820024,  # bne fail
    0x38600000, 0x38800007, 0x7c8903a6,  # sum=0; mtctr 7
    0x38630006, 0x4200fffc,  # add 6; bdnz
    0x2c03002a, 0x40820008, 0x48000008,
    0x38600001,  # fail: exit 1
    0xe8210000,  # restore stack pointer
    0x39600016, 0x44000002,  # _sys_process_exit
]
text = struct.pack(">%dI" % len(code), *code)
data = struct.pack(">IIII", 0x10000, 0x20000, 0, 0) + message
ident = b"\x7fELF\x02\x02\x01\x66".ljust(16,b"\0")
elf = struct.pack(">16sHHIQQQIHHHHHH",ident,2,21,1,0x20000,64,0,0,64,56,2,0,0,0)
for flags,off,va,blob in [(5,4096,0x10000,text),(6,8192,0x20000,data)]:
    elf += struct.pack(">IIQQQQQQ",1,flags,off,va,va,len(blob),len(blob),4096)
Path(sys.argv[1]).write_bytes(elf.ljust(4096,b"\0")+text.ljust(4096,b"\0")+data)
