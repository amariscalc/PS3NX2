"""Pulse Drop. Generate the whole game as guest PPC64 code and GCM data."""
import math
import struct
from mesh_demo import packet, words

LANES=(0,2,1,2,0,1,0,2,2,1)

def imports(data):
    data.extend(bytes(4096-len(data)))
    # Move the two existing library descriptors to make room for cellAudio.
    data[0x600:0x658]=data[160:248]
    struct.pack_into(">II",data,152,0x20600,0x20684)
    struct.pack_into(">H",data,0x632,4)
    struct.pack_into(">I",data,0x13c,0xa703a51d)
    struct.pack_into(">BBHHHHH4xIII",data,0x658,44,0,1,9,7,0,0,
                     0x20690,0x206c0,0x20160)
    data[0x690:0x69a]=b"cellAudio\0"
    struct.pack_into(">QQQf",data,0x6a0,2,8,0,1.0)
    struct.pack_into(">7I",data,0x6c0,0x0b168f92,0xcd7bc431,0x89be28f2,
                     0xdab029aa,0x5b1e2c73,0x4129fe2d,0xca5ac370)

def play(code,data,assets,call,setup,prefix,suffix):
    imports(data)
    # Each record holds the matrix, target paddle X and collision tick.
    for f in range(600):
        tick=f%60
        lane=LANES[f//60]
        a=f*math.tau/96
        c,s=math.cos(a),math.sin(a)
        z=[-s*.85,.52,c*.85,4.7]
        x=[.33*c,0,.33*s,0]
        y=[.30*s,.50,-.30*c,0]
        for j in range(4):
            x[j]+=(lane-1)*.625*z[j]
            y[j]+=(1-(31+min(tick,55)*1.48)/72)*z[j]
        struct.pack_into(">16fII",assets,0x20000+72*f,*x,*y,*z[:3],3.7,*z,
                         24+80*lane,int(tick==55))
    # Short decaying impact, eight blocks of stereo float samples.
    for i in range(2048):
        v=.15*(1-i/2048)**3*math.sin(.125*i+.000021*i*i)
        struct.pack_into(">ff",assets,0x30000+8*i,v,v)

    def rect(x,y,w,h,color):
        return packet(0x8c0,w<<16|x,h<<16|y)+packet(0x1d90,color,0xf0)
    full=packet(0x8c0,256<<16,144<<16)
    # Clear depth every frame. Lane rectangles overwrite all moving pixels.
    prefix=prefix[:4]+prefix[-2:]
    backdrop=[]
    for x in (10,90,170):
        backdrop+=rect(x,16,76,118,0xff101c36)
    active=len(prefix)-2+len(backdrop)+1
    backdrop+=rect(0,16,76,118,0xff183456)
    backdrop+=rect(0,98,76,36,0xff1a4160)
    backdrop+=rect(0,117,76,17,0xff215874)
    backdrop+=rect(0,16,76,2,0xff5682f4)
    backdrop+=rect(18,6,220,4,0xff253451)+full
    batch=prefix[:-2]+backdrop+prefix[-2:]
    matrix=len(batch)
    batch+=[0]*16+suffix
    paddle=len(batch)+1
    batch+=rect(0,125,48,5,0xff37ead3)
    score=len(batch)+1
    batch+=rect(18,6,0,4,0xffffb44d)
    batch+=rect(0,125,48,1,0xffcefff4)+full
    assert 4*(len(setup)+600*len(batch))<=0x40000
    assert 0x800+4*len(batch)<=0xb00
    data[0x800:0x800+4*len(batch)]=words(batch)
    for n in range(11):
        struct.pack_into("16s",data,0xb00+16*n,f"PULSE   {n:02} / 10 ".encode())
    code.append(0x38620700)
    call(7)
    call(8)
    code.extend([0x386206a0,0x388206bc])
    call(9)
    code.append(0x806206bc)
    call(10)
    # r18 frames, r20 record, r22 paddle X, r23 score in scissor units.
    code.extend([0x3a400258,0x3e800016,0x3ae00012,0x3b420b00])
    frame=len(code)
    code.extend([0x38600000,0x38820200])
    call(5)
    code.extend([0x3ac00068,0xa1220210,0x2c090040,0x40800008,0x3ac00018,
                 0x2c0900c0,0x41800008,0x3ac000b8,
                 0xa1220208,0x712a0080,0x41820008,0x3ac00018,
                 0x712a0020,0x41820008,0x3ac000b8])
    code.extend([0x81340044,0x2c090000])
    skip=len(code)
    code.extend([0,0x81340040,0x7c09b000,0,0x3ef70016,0x3b5a0010])
    code.extend([0x3f000017,0x3b200008])
    sound=len(code)
    code.extend([0x806206bc,0x38980000,0x38a00100,0xc02206b8])
    call(11)
    code.extend([0x3b180800,0x3b39ffff,0x2c190000])
    code.append(0x40820000|((sound-len(code))*4 & 0xfffc))
    for pos,branch in [(skip,0x41820000),(skip+3,0x40820000)]:
        code[pos]=branch|((len(code)-pos)*4)
    for i in range(len(batch)):
        if i in (active,active+6,active+12,active+18):
            code.extend([0x3d36004c,0x3929fff2])
        elif i==paddle or i==score+6:
            code.append(0x3d360030)
        elif i==score:
            code.append(0x39370000)
        elif matrix<=i<matrix+16:
            code.append(0x81340000+4*(i-matrix))
        else:
            code.append(0x81220800+4*i)
        code.append(0x912e0000+4*i)
    code.extend([0x3a940048,0x39ce0000+4*len(batch),0x91d30008,0x80620008,0x38800000])
    call(3)
    code.extend([0x3a52ffff,0x2c120000])
    code.append(0x40820000|((frame-len(code))*4 & 0xfffc))
    for slot in (12,13,14):
        code.append(0x806206bc)
        call(slot)
    # Write a 16-byte score line to the guest TTY on completion.
    code.extend([0x38600000,0x389a0000,0x38a00010,0x38c20030,0x39600193,0x44000002])
