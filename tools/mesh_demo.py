"""Build the geometry, texture atlas and command stream for MESH.ELF."""
import math
import struct

def packet(method,*values):
    return [len(values)<<18 | method,*values]

def words(values):
    return struct.pack(">%dI"%len(values),*values)

def build(code,data,call,mode="mesh"):
    # GCM I/O starts at 1 MiB. Keep assets above the command buffer.
    game=mode=="pulse"
    if game:
        mode="quads"
    base=0x40000 if game else 0x10000
    assets=bytearray(0x40000)
    indices=[]
    for face in range(6):
        axis=face//2
        sign=(-1,1)[face%2]
        for j,(u,v) in enumerate([(0,0),(1,0),(1,1),(0,1)]):
            p=[0,0,0]
            p[axis]=sign
            p[(axis+1)%3]=(2*u-1)*sign
            p[(axis+2)%3]=2*v-1
            struct.pack_into(">6f",assets,(4*face+j)*24,*p,1,
                             (face%3+(1+62*u)/64)/3,(face//3+(1+62*v)/64)/2)
        if face and mode in ("strip","fan"):
            indices.append(65535)
        order={"mesh":[0,1,2,0,2,3],"quads":[0,1,2,3],"fan":[0,1,2,3],"strip":[1,2,0,3]}
        indices.extend(4*face+i for i in order[mode])
    struct.pack_into(">%dH"%len(indices),assets,0x400,*indices)
    colors=[(19,216,215),(255,106,108),(146,96,249),(52,143,249),(255,172,46),(54,218,153)]
    for y in range(128):
        for x in range(192):
            i,j=x%64,y%64
            face=x//64+3*(y//64)
            edge=min(i,j,63-i,63-j)
            glow=.52+.48*(1-j/64)
            rgb=tuple(round(c*glow) for c in colors[face])
            if edge<3: rgb=(10,18,40)
            elif edge==3: rgb=(192,234,255)
            elif 17<j<46 and 0<=(i+j//2-24)<27 and (i+j//2-24)%10<6:
                rgb=(240,253,255)
            struct.pack_into(">4B",assets,0x1000+4*(192*y+x),255,*rgb)

    # Sixteen projection constants per frame. DP4 transforms the same 24 vertices.
    for zoom in range(2):
        for f in range(240):
            a=math.tau*f/240
            b=.53+.28*math.sin(2*a)
            ca,sa,cb,sb=math.cos(a),math.sin(a),math.cos(b),math.sin(b)
            scale=3.3 if zoom else 1.82
            x=scale*9/16
            z=[-sa*cb,sb,ca*cb,4.7]
            matrix=[x*ca,0,x*sa,0,scale*sa*sb,scale*cb,-scale*ca*sb,0,
                    z[0],z[1],z[2],z[3]-1,*z]
            struct.pack_into(">16f",assets,0x20000+zoom*0x4000+64*f,*matrix)

    # DP4 HPOS.{x,y,z,w}, v0, c[0..3], MOV TEX0, v8.
    vp=[]
    for k in range(4):
        vp+=[0x401f9c6c,(7<<22)|(k<<12)|13,0x81000000|(0x1b03<<6),
             (8>>k)<<13 | 0x1f80]
    vp+=[0x401f9c6c,0x0040080d,0x81000000,0x1ff9d]
    if game:
        # MOV R0, v8 followed by MAD TEX0, R0, c4, c4.zzzz.
        vp[-4:]=[0x1c6c,0x0040080d,0x81000000,0x1fffc,
                 0x401f9c6c,(4<<22)|(4<<12)|13,
                 0x80800000|(0x1b03<<6)|(0xaa03>>11),((0xaa03&2047)<<21)|0x1ff9d]
    setup=packet(0x200,256<<16,144<<16)+packet(0x20c,1024,0,0x40000)
    setup+=packet(0x22c,1024)+packet(0x8c0,256<<16,144<<16)
    setup+=packet(0xa6c,0x201,1,1)+packet(0x1e9c,0,0)+packet(0xb80,*vp)
    if game:
        setup+=packet(0x1efc,4,0x3f800000,0x3f800000,0,0)
        setup+=packet(0x1d90,0xff0a1229,0xf0)
    setup+=packet(0x8e4,0x30001)+packet(0x1680,0x80000000+base)+packet(0x16a0,0x80000010+base)
    setup+=packet(0x1740,0x1842)+packet(0x1760,0x1822)+packet(0x181c,base+0x400,17)
    setup+=packet(0x1a00,base+0x1000,0x1a52a,0x30303,0x80000000,0xaae4,0x02020000,192<<16|128)
    if mode in ("strip","fan"):
        setup+=packet(0x1dac,1,65535)
    setup+=packet(0x1840,0x100300)
    # TEX R0, TEX0, unit 0. Fragment instructions use swapped halfwords.
    data[448:464]=words([0x9e011700,0xc801001d,0,0])
    data.extend(bytes(1024))
    data[768:768+4*len(setup)]=words(setup)
    code.extend([0x81c20010,0x3dce0003])
    for i in range(4):
        code.extend([0x812201c0+4*i,0x912e0000+4*i])
    code.extend([0x3dc00010,0x82620008])
    for i in range(len(setup)):
        code.extend([0x81220300+4*i,0x912e0000+4*i])
    code.extend([0x39ce0000+4*len(setup),0x3a4000f0,0x3e800013])
    prefix=packet(0x1d8c,0xffffff00,0xff0a1229,1)+packet(0x1d94,0xf0)+[0x1efc|17<<18,0]
    primitive={"mesh":5,"strip":6,"fan":7,"quads":8}[mode]
    suffix=packet(0x1808,primitive)+packet(0x1824,(len(indices)-1)<<24)+packet(0x1808,0)
    if game:
        from pulse import play
        play(code,data,assets,call,setup,prefix,suffix)
        return assets
    batch=prefix+[0]*16+suffix
    assert 4*(len(setup)+240*len(batch))<=65536
    data[1152:1152+4*len(batch)]=words(batch)
    frame=len(code)
    code.extend([0x38600000,0x38820200])
    call(5)
    # Cross selects the close camera. The PPU copies a matrix into the FIFO.
    code.extend([0x3ab40000,0xa122020a,0x71290040,0x41820008,0x3ab54000])
    for i in range(len(batch)):
        j=i-len(prefix)
        code.extend([0x81350000+4*j if 0<=j<16 else 0x81220480+4*i,0x912e0000+4*i])
    code.extend([0x3a940040,0x39ce0000+4*len(batch),0x91d30008,0x80620008,0x38800000])
    call(3)
    code.extend([0x3a52ffff,0x2c120000])
    code.append(0x40820000|((frame-len(code))*4 & 0xfffc))
    return assets
