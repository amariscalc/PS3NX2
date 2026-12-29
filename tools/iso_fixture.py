"""Small ISO 9660 regression images with an optional sparse high-LBA member."""
from pathlib import Path
import struct
import sys

source=Path(sys.argv[1])
root=Path(sys.argv[2])
root.mkdir(parents=True,exist_ok=True)
def both(n,fmt="I"):
    return struct.pack("<"+fmt,n)+struct.pack(">"+fmt,n)
def record(name,lba,size,directory=False):
    key=name if isinstance(name,bytes) else name.encode()
    length=33+len(key)+(len(key)%2==0)
    return (bytes([length,0])+both(lba)+both(size)+bytes(7)+
            bytes([2 if directory else 0,0,0])+both(1,"H")+bytes([len(key)])+key).ljust(length,b"\0")
def build(name,kind):
    path=root/name
    boot=(source/"USRDIR/BOOT.ELF").read_bytes()
    if kind=="self": boot=b"SCE\0"+bytes(64)
    if kind in ("visible","overflow","outside"):
        # Synthetic public header tables only, with no executable payload.
        elf=boot[:64]
        table=bytearray(boot[64:176])
        struct.pack_into(">Q",table,16,0xffffffffffffffff if kind=="overflow" else 0x15000000)
        boot=bytearray(512)
        struct.pack_into(">4sIHHIQQ",boot,0,b"SCE\0",2,0,1,0,512,0)
        struct.pack_into(">QQQQ",boot,32,3,112,144,480 if kind=="outside" else 208)
        boot[144:208]=elf
        boot[208:320]=table
    sfo=(source/"PARAM.SFO").read_bytes()
    if kind=="demo":
        sfo=sfo.replace(b"Aurora Lab",b"Aurora ISO").replace(b"NX2DEMO01",b"NX2DEMO03")
    icon=(source/"ICON0.PNG").read_bytes()
    asset=(source/"USRDIR/AURORA.DAT").read_bytes()
    last=2097180 if kind=="sparse" else 60
    with path.open("wb") as f:
        def write(lba,data):
            f.seek(lba*2048)
            f.write(data)
        f.truncate((last+1)*2048)
        pvd=bytearray(2048)
        pvd[:7]=b"\x01CD001\x01"
        pvd[80:88]=both(last+1)
        pvd[128:132]=both(2048,"H")
        pvd[156:190]=record(b"\0",20,2048,True)
        write(16,pvd)
        write(17,b"\xffCD001\x01")
        write(20,record("PS3_GAME",21,4096,True))
        write(21,record("PARAM.SFO;1",25,len(sfo))+record("ICON0.PNG;1",26,len(icon)))
        write(22,record("USRDIR",23,2048,True))
        member="BOOT.ELF;1" if kind=="sparse" else "EBOOT.BIN;1"
        write(23,record(member,last+2 if kind=="bad" else 40,len(boot))+
                 record("AURORA.DAT;1",last,len(asset)))
        write(25,sfo)
        write(26,icon)
        write(40,boot)
        write(last,asset+b"NOT GUEST DATA")
if "--demo" in sys.argv:
    build("AuroraLab.iso","demo")
    sys.exit(0)
for kind in ["sparse","plain","self","bad","visible","overflow","outside"]:
    build(kind+".ISO",kind)
(root/"short.iso").write_bytes(b"short")
