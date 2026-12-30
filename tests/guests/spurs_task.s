# SPDX-License-Identifier: MIT
# SPURS task. r3: mode, effective address, index, count. r4: taskset argument and instance.
# Mode 1 vector work, 2 signal waits, 3 cooperative yields, 4 event flag wait, 5 error returns
.org 0x3000
_start:
    ori $80,$3,0             # registers 80 to 127 survive a system call
    rotqbyi $81,$3,4         # address
    rotqbyi $82,$3,8         # index
    rotqbyi $83,$3,12        # count
    il $84,0x27c4
    lqd $85,0($84)
    rotqbyi $85,$85,4        # system call address
    il $86,0
    ceqi $10,$80,1
    brnz $10,work
    ceqi $10,$80,2
    brnz $10,signals
    ceqi $10,$80,3
    brnz $10,yields
    ceqi $10,$80,4
    brnz $10,flag
    ceqi $10,$80,5
    brnz $10,errors
leave:
    il $3,0                  # exit
    bisl $0,$85

dma:                         # r20 lsa, r21 ea, r22 size, r23 command
    il $24,3
    wrch 16,$20
    wrch 17,$86
    wrch 18,$21
    wrch 19,$22
    wrch 20,$24
    wrch 21,$23
    il $24,8
    wrch 22,$24
    il $24,2
    wrch 23,$24
    rdch $25,24
    bi $0

add:                         # atomically adds r30 to the word at r31
    ila $20,line
again:
    wrch 16,$20
    wrch 17,$86
    wrch 18,$31
    il $24,0xd0
    wrch 21,$24
    rdch $25,27
    andi $26,$31,0x7f
    a $26,$26,$20
    lqd $41,0($26)
    rotqby $42,$41,$26
    a $42,$42,$30
    cwd $43,0($26)
    shufb $44,$42,$41,$43
    stqd $44,0($26)
    wrch 16,$20
    wrch 17,$86
    wrch 18,$31
    il $24,0xb4
    wrch 21,$24
    rdch $25,27
    brnz $25,again
    bi $0

work:                        # 1024 floats at ea + index*4096: x = x*2.5 + 1, sum of results added as integers
    shli $87,$82,12
    a $87,$87,$81
    ila $20,buffer
    ori $21,$87,0
    il $22,4096
    il $23,0x40
    brsl $0,dma
    ilhu $50,0x4020          # 2.5
    ilhu $51,0x3f80          # 1.0
    ila $52,buffer
    il $53,256
    il $54,0
loop:
    lqd $55,0($52)
    fma $55,$55,$50,$51
    stqd $55,0($52)
    cflts $56,$55,0
    a $54,$54,$56
    ai $52,$52,16
    ai $53,$53,-1
    brnz $53,loop
    rotqbyi $57,$54,8
    a $54,$54,$57
    rotqbyi $57,$54,4
    a $30,$54,$57
    ila $20,buffer
    ori $21,$87,0
    il $22,4096
    il $23,0x20
    brsl $0,dma
    ila $31,0x8000
    a $31,$31,$81
    brsl $0,add              # total
    ai $31,$31,4
    il $30,1
    brsl $0,add              # finished tasks
    br leave

signals:                     # waits count times; a register and a local variable cross the context switches
    ila $88,local
    il $89,0
next:
    il $3,2
    bisl $0,$85
    brnz $3,failed
    ai $89,$89,1
    lqd $90,0($88)
    ai $90,$90,1
    stqd $90,0($88)
    ceq $10,$90,$89
    brz $10,failed
    il $30,1
    ori $31,$81,0
    brsl $0,add
    ai $83,$83,-1
    brnz $83,next
    br leave

yields:
    il $30,1
    ori $31,$81,0
    brsl $0,add
    il $3,1
    bisl $0,$85
    brnz $3,failed
    ai $83,$83,-1
    brnz $83,yields
    br leave

flag:                        # AND wait for the bits in count through slot index of the event flag at ea
    ila $20,line
    il $91,1
    il $92,15
    sf $92,$82,$92
    shl $91,$91,$92          # slot bit
    a $93,$82,$82
    ai $93,$93,0x10          # offset of the wait mask
register:
    wrch 16,$20
    wrch 17,$86
    wrch 18,$81
    il $24,0xd0
    wrch 21,$24
    rdch $25,27
    lqd $41,0($20)
    rotqbyi $42,$41,8        # used slots and modes
    shli $43,$91,16
    or $43,$43,$91
    or $42,$42,$43
    cwd $44,8($20)
    shufb $41,$42,$41,$44
    stqd $41,0($20)
    a $45,$20,$93
    lqd $41,0($45)
    chd $44,0($45)
    shufb $41,$83,$41,$44
    stqd $41,0($45)
    ai $45,$20,0x50
    a $45,$45,$82
    lqd $41,0($45)
    il $46,0x27d0
    lqd $47,0($46)
    rotqbyi $47,$47,4        # own task id
    cbd $44,0($45)
    shufb $41,$47,$41,$44
    stqd $41,0($45)
    wrch 16,$20
    wrch 17,$86
    wrch 18,$81
    il $24,0xb4
    wrch 21,$24
    rdch $25,27
    brnz $25,register
    il $3,2
    bisl $0,$85
    brnz $3,failed
    ila $20,line
release:                     # take the events and free the slot
    wrch 16,$20
    wrch 17,$86
    wrch 18,$81
    il $24,0xd0
    wrch 21,$24
    rdch $25,27
    ai $45,$20,0x20
    a $45,$45,$93
    lqd $41,0($45)
    rotqby $94,$41,$45       # events in the upper half
    rotmi $94,$94,-16
    lqd $41,0($20)
    andc $42,$41,$91         # pending bit of the first word
    cwd $44,0($20)
    shufb $41,$42,$41,$44
    rotqbyi $42,$41,8
    shli $43,$91,16
    or $43,$43,$91
    andc $42,$42,$43
    cwd $44,8($20)
    shufb $41,$42,$41,$44
    stqd $41,0($20)
    wrch 16,$20
    wrch 17,$86
    wrch 18,$81
    il $24,0xb4
    wrch 21,$24
    rdch $25,27
    brnz $25,release
    ori $30,$94,0
    ai $31,$81,0x100
    brsl $0,add
    br leave

errors:                      # no context area: waiting must fail, polling must work
    il $3,2
    bisl $0,$85
    ori $30,$3,0
    ori $31,$81,0
    brsl $0,add
    il $3,9
    bisl $0,$85
    ori $30,$3,0
    ai $31,$81,4
    brsl $0,add
    br leave
failed:
    ori $30,$3,0
    ai $31,$81,0x40
    brsl $0,add
    br leave
.align 7
line: .space 128
local: .long 0,0,0,0
.align 7
buffer: .space 4096
