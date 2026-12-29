"""Produce equivalent draw streams and invalid variants from the packaged ELF."""
import struct
import sys
from pathlib import Path

root=Path(sys.argv[1])
original=(root/"mesh.elf").read_bytes()
indices=struct.unpack_from(">36H",original,12288+1024)

def patch(image,old,new):
    token=struct.pack(">I",old)
    assert image.count(token)==1
    return image.replace(token,struct.pack(">I",new))

wide=bytearray(patch(original,0x00010400,0x00010480))
struct.pack_into(">36I",wide,12288+1152,*indices)
dma=struct.pack(">III",0x8181c,0x10480,17)
assert wide.count(dma)==1
wide=wide.replace(dma,dma[:-1]+bytes([1]))
(root/"wide.elf").write_bytes(wide)
array=bytearray(patch(original,0x41824,0x41814))
for i,j in enumerate(indices):
    array[12288+i*24:12288+i*24+24]=original[12288+j*24:12288+j*24+24]
(root/"array.elf").write_bytes(array)
(root/"point.elf").write_bytes(patch(original,0x02020000,0x01010000))
(root/"badtex.elf").write_bytes(patch(original,0x100300,0x100004))
struct.pack_into(">I",wide,12288+1152,0xffffffff)
(root/"badindex.elf").write_bytes(wide)
