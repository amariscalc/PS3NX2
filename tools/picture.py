"""Writes the test pictures of the FILESYSTEM laboratory: picture.py <png> [jpg]. The JPEG needs Pillow and is kept in the tree."""
import struct,sys,zlib
W,H=64,48
rows=b"".join(b"\0"+b"".join(bytes((x*4,y*5,128,255-x)) for x in range(W)) for y in range(H))
def chunk(kind,data): return struct.pack(">I",len(data))+kind+data+struct.pack(">I",zlib.crc32(kind+data))
open(sys.argv[1],"wb").write(b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">IIBBBBB",W,H,8,6,0,0,0))+chunk(b"IDAT",zlib.compress(rows,9))+chunk(b"IEND",b""))
if len(sys.argv)>2:
    from PIL import Image
    Image.frombytes("RGB",(W,H),bytes(v for y in range(H) for x in range(W) for v in (x*4,y*5,128))).save(sys.argv[2],quality=95)
