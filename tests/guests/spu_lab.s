# SPDX-License-Identifier: MIT
# Managed SPU thread. Arguments: r3 mode, r4 effective address, r5 index, r6 extra.
# Mode 1 vector sum with DMA, 2 atomic counter, 3 event echo, 4 signals, 5 float kernel, 6 list DMA, 7 spin
_start:
    il $80,0
    rotqbyi $3,$3,4          # 64 bit arguments, the low word carries the value
    rotqbyi $4,$4,4
    rotqbyi $5,$5,4
    rotqbyi $6,$6,4
    ceqi $10,$3,1
    brnz $10,vector
    ceqi $10,$3,2
    brnz $10,atomic
    ceqi $10,$3,3
    brnz $10,event
    ceqi $10,$3,4
    brnz $10,signals
    ceqi $10,$3,5
    brnz $10,floats
    ceqi $10,$3,6
    brnz $10,list
    ceqi $10,$3,7
    brnz $10,spin
    il $80,99
exit:                        # sys_spu_thread_exit(r80)
    wrch 28,$80
    stop 0x102
    br exit

dma:                         # r20 lsa, r21 ea, r22 size, r23 command; waits for tag 3
    il $24,3
    wrch 16,$20
    wrch 17,$2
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

vector:                      # sums 1024 words at ea + index*4096, result to ea + 0x8000 + index*16
    il $2,0
    ila $20,buffer
    shli $21,$5,12
    a $21,$21,$4
    il $22,4096
    il $23,0x40
    brsl $0,dma
    ila $30,buffer
    il $31,256
    il $32,0
sum:
    lqd $33,0($30)
    a $32,$32,$33
    ai $30,$30,16
    ai $31,$31,-1
    brnz $31,sum
    rotqbyi $33,$32,8
    a $32,$32,$33
    rotqbyi $33,$32,4
    a $32,$32,$33            # every slot holds the total
    fsmbi $34,0xf000
    ila $20,buffer
    and $33,$32,$34
    ori $80,$33,0
    stqd $33,0($20)
    ilhu $21,0
    iohl $21,0x8000
    a $21,$21,$4
    shli $35,$5,4
    a $21,$21,$35
    il $22,16
    il $23,0x20
    brsl $0,dma
    br exit

atomic:                      # r6 increments of the word at ea, contended
    il $2,0
    ori $40,$6,0
    ila $20,line
retry:
    wrch 16,$20
    wrch 17,$2
    wrch 18,$4
    il $24,0xd0
    wrch 21,$24
    rdch $25,27
    lqd $41,0($20)
    il $42,1
    cwd $43,0($20)
    a $44,$41,$42
    shufb $44,$44,$41,$43
    stqd $44,0($20)
    wrch 16,$20
    wrch 17,$2
    wrch 18,$4
    il $24,0xb4
    wrch 21,$24
    rdch $25,27
    brnz $25,retry
    ai $40,$40,-1
    brnz $40,retry
    il $80,7
    br exit

event:                       # receives on SPU queue 5, answers on port 9
    il $50,5
    wrch 28,$50
    stop 0x110
    rdch $51,29
    brnz $51,exit
    rdch $52,29
    rdch $53,29
    rdch $54,29
    a $55,$52,$53
    a $55,$55,$54
    wrch 28,$55
    ilhu $56,0x0900
    iohl $56,0x123
    wrch 30,$56
    rdch $57,29              # result of the send
    brnz $57,exit
    ai $6,$6,-1
    brnz $6,event
    il $80,11
    br exit

signals:                     # passes a token around the group through sndsig, then a flag bit
    ori $60,$6,0             # rounds
    ila $20,token
    il $2,0
    brnz $5,relay
    il $61,1
    br send
relay:
    rdch $61,3
send:
    ai $62,$61,1
    stqd $62,0($20)
    ai $63,$5,1
    andi $63,$63,3
    shli $63,$63,20
    ilhu $64,0xf005
    iohl $64,0x400c
    a $64,$64,$63
    ila $20,token+12         # element with the low address bits of the target
    rotqbyi $65,$62,4
    stqd $65,0($20)
    wrch 16,$20
    wrch 17,$2
    wrch 18,$64
    il $24,4
    wrch 19,$24
    il $24,0
    wrch 20,$24
    il $24,0xa0
    wrch 21,$24
    ila $20,token
    ai $60,$60,-1
    brnz $60,relay
    brnz $5,passed
    rdch $62,3               # the token comes home
passed:
    ori $80,$62,0
    br exit

floats:                      # sum of k*0.5+0.25 for k below r6, truncated
    il $70,0
    ilhu $71,0x3f00
    ilhu $72,0x3e80
    il $73,0
    ori $74,$6,0
fl:
    csflt $75,$73,0
    fma $75,$75,$71,$72
    fa $70,$70,$75
    ai $73,$73,1
    ai $74,$74,-1
    brnz $74,fl
    cflts $80,$70,2
    br exit

list:                        # gathers r6 scattered blocks of 16 bytes, checks their sum
    il $2,0
    ila $30,elements
    ori $31,$6,0
    ori $32,$4,0
make:
    il $33,16
    ila $34,0x00010203
    fsmbi $35,0
    cdd $36,0($30)
    fsmbi $37,0x00f0
    rotqbyi $38,$32,12       # {size, ea}
    fsmbi $39,0xf000
    and $33,$33,$39
    fsmbi $39,0x0f00
    and $38,$38,$39
    or $33,$33,$38
    lqd $40,0($30)
    shufb $40,$33,$40,$36
    stqd $40,0($30)
    ai $30,$30,8
    ai $32,$32,256
    ai $31,$31,-1
    brnz $31,make
    il $24,3
    ila $20,buffer
    wrch 16,$20
    wrch 17,$2
    ila $21,elements
    wrch 18,$21
    shli $22,$6,3
    wrch 19,$22
    wrch 20,$24
    il $23,0x44
    wrch 21,$23
    il $24,8
    wrch 22,$24
    il $24,2
    wrch 23,$24
    rdch $25,24
    il $80,0
    ila $30,buffer
    ori $31,$6,0
gather:
    lqd $33,0($30)
    a $80,$80,$33
    ai $30,$30,16
    ai $31,$31,-1
    brnz $31,gather
    br exit

spin:
    ai $90,$90,1
    br spin

.align 4
token: .space 32
.align 7
line: .space 128
elements: .space 1024
buffer: .space 4096
.long 0
