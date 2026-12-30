# SPDX-License-Identifier: MIT
# Physics thread of the demo. r3: address of the bodies, r4: count.
# Waits for signal 1, advances every body by one step and stores the step number after them.
_start:
    rotqbyi $80,$3,4
    rotqbyi $81,$4,4
    il $2,0
    il $90,0
frame:
    rdch $82,3               # signal 1: zero ends the thread
    brz $82,finish
    il $23,0x40
    brsl $0,dma
    ila $10,bodies
    ori $11,$81,0
    lqr $20,gravity
    lqr $21,step
    lqr $22,low
    lqr $24,high
    lqr $25,damping
    lqr $26,sign
body:
    lqd $30,0($10)           # position
    lqd $31,16($10)          # velocity
    fma $31,$20,$21,$31
    fma $32,$31,$21,$30
    fcgt $33,$22,$32         # below the box: back inside, upwards and slower
    selb $32,$32,$22,$33
    andc $34,$31,$26
    fm $34,$34,$25
    selb $31,$31,$34,$33
    fcgt $33,$32,$24         # above it
    selb $32,$32,$24,$33
    or $34,$31,$26
    selb $31,$31,$34,$33
    stqd $32,0($10)
    stqd $31,16($10)
    ai $10,$10,32
    ai $11,$11,-1
    brnz $11,body
    il $23,0x20
    brsl $0,dma
    ai $90,$90,1             # the counter goes out behind a barrier
    stqr $90,done
    ila $40,done
    shli $41,$81,5
    a $41,$41,$80
    wrch 16,$40
    wrch 17,$2
    wrch 18,$41
    il $42,16
    wrch 19,$42
    il $42,3
    wrch 20,$42
    il $42,0x22
    wrch 21,$42
    il $42,8
    wrch 22,$42
    il $42,2
    wrch 23,$42
    rdch $42,24
    br frame
finish:
    wrch 28,$90
    stop 0x102
dma:
    ila $40,bodies
    wrch 16,$40
    wrch 17,$2
    wrch 18,$80
    shli $41,$81,5
    wrch 19,$41
    il $42,3
    wrch 20,$42
    wrch 21,$23
    il $42,8
    wrch 22,$42
    il $42,2
    wrch 23,$42
    rdch $42,24
    bi $0
.align 4
gravity: .long 0,0xc1100000,0,0
step:    .long 0x3c888889,0x3c888889,0x3c888889,0
low:     .long 0xc0a00000,0x3eb33333,0xc0a00000,0xff000000
high:    .long 0x40a00000,0x41200000,0x40a00000,0x7f000000
damping: .long 0x3f733333,0x3f4ccccd,0x3f733333,0
sign:    .long 0x80000000,0x80000000,0x80000000,0
done:    .long 0,0,0,0
.align 7
bodies:  .space 8192
