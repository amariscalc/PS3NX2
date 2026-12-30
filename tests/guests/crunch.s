# SPDX-License-Identifier: MIT
# SPU program of the parallel, DMA and multicore laboratories. Arguments: r3 mode, r4 effective address of
# {row counter, rows, output, width}, r5 index, r6 extra.
# Mode 1 fractal rows handed out by an atomic counter, 2 every kind of transfer
_start:
    il $80,0
    il $2,0
    rotqbyi $3,$3,4
    rotqbyi $4,$4,4
    rotqbyi $5,$5,4
    rotqbyi $6,$6,4
    ceqi $10,$3,1
    brnz $10,rows
    ceqi $10,$3,2
    brnz $10,transfers
    il $80,99
exit:
    wrch 28,$80
    stop 0x102
    br exit

dma:                         # r20 lsa, r21 ea, r22 size, r23 command, r24 tag; waits for it
    wrch 16,$20
    wrch 17,$2
    wrch 18,$21
    wrch 19,$22
    wrch 20,$24
    wrch 21,$23
wait:                        # r24 tag
    il $25,1
    shl $25,$25,$24
    wrch 22,$25
    il $25,2
    wrch 23,$25
    rdch $25,24
    bi $0

next_row:                    # r41 = fetch and increment of the counter at r4
    ila $20,line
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
    brnz $25,next_row
    bi $0

rows:                        # 256 points per row, four at a time, 48 iterations, one word per point
    brsl $0,next_row
    ila $20,line
    lqd $45,0($20)
    rotqbyi $46,$45,4        # rows
    rotqbyi $47,$45,8        # output
    cgt $48,$46,$41
    brz $48,rows_done
    ai $80,$80,1
    # imaginary part: row/64 - 1.0
    ilhu $51,0x3f80
    ila $70,splat
    lqd $70,0($70)
    csflt $50,$41,6
    fs $50,$50,$51
    shufb $50,$50,$50,$70
    ila $52,start
    lqd $52,0($52)           # real parts of the first four points
    ila $53,step
    lqd $53,0($53)
    ila $54,four
    lqd $54,0($54)
    ila $55,buffer
    il $56,64
points:
    il $57,0                 # zr, zi, count
    il $58,0
    il $59,0
    il $60,48
iterate:
    fm $61,$57,$57
    fm $62,$58,$58
    fa $63,$61,$62
    fcgt $64,$54,$63         # still inside
    sf $59,$64,$59           # count += 1 where inside (mask is -1)
    fm $65,$57,$58
    fs $66,$61,$62
    fa $66,$66,$52
    fa $65,$65,$65
    fa $65,$65,$50
    selb $57,$57,$66,$64
    selb $58,$58,$65,$64
    ai $60,$60,-1
    brnz $60,iterate
    stqd $59,0($55)
    ai $55,$55,16
    fa $52,$52,$53
    ai $56,$56,-1
    brnz $56,points
    ila $20,buffer
    shli $21,$41,10
    a $21,$21,$47
    il $22,1024
    il $23,0x20
    il $24,4
    brsl $0,dma
    br rows
rows_done:
    br exit

transfers:                   # r4 source of 64 KiB, r5 index, r6 destination. Local sum comes back in the exit code
    il $29,1024
    # sixteen tags, one KiB each, waited for all at once
    il $30,0
    ila $31,buffer
    ori $32,$4,0
many:
    wrch 16,$31
    wrch 17,$2
    wrch 18,$32
    il $22,1024
    wrch 19,$22
    wrch 20,$30
    il $23,0x40
    wrch 21,$23
    a $31,$31,$29
    a $32,$32,$29
    ai $30,$30,1
    ceqi $33,$30,16
    brz $33,many
    ilhu $25,0
    iohl $25,0xffff
    wrch 22,$25
    il $25,2
    wrch 23,$25
    rdch $25,24
    # put it back elsewhere behind a barrier, then read the copy with a fence
    ila $20,buffer
    wrch 16,$20
    wrch 17,$2
    wrch 18,$6
    il $22,16384
    wrch 19,$22
    il $24,5
    wrch 20,$24
    il $23,0x21              # putb
    wrch 21,$23
    ila $20,copy
    ori $21,$6,0
    il $23,0x42              # getf
    brsl $0,dma
    # small sizes: 1, 2, 4 and 8 bytes at matching offsets
    ila $20,small+1
    ai $21,$6,1
    il $22,1
    il $23,0x40
    brsl $0,dma
    ila $20,small+2
    ai $21,$6,2
    il $22,2
    brsl $0,dma
    ila $20,small+4
    ai $21,$6,4
    il $22,4
    brsl $0,dma
    ila $20,small+8
    ai $21,$6,8
    il $22,8
    brsl $0,dma
    # a list whose second element stalls until it is acknowledged
    ila $34,elements
    ilhu $35,0
    iohl $35,1024
    ilhu $36,0x8000
    iohl $36,1024
    ori $37,$6,0
    a $38,$6,$29
    il $39,0
    cwd $43,0($34)
    lqd $40,0($34)
    shufb $40,$35,$40,$43
    cwd $43,4($34)
    shufb $40,$37,$40,$43
    cwd $43,8($34)
    shufb $40,$36,$40,$43
    cwd $43,12($34)
    shufb $40,$38,$40,$43
    stqd $40,0($34)
    lqd $40,16($34)
    a $38,$38,$29
    cwd $43,0($34)
    shufb $40,$35,$40,$43
    cwd $43,4($34)
    shufb $40,$38,$40,$43
    stqd $40,16($34)
    ila $20,gathered
    wrch 16,$20
    wrch 17,$2
    wrch 18,$34
    il $22,24
    wrch 19,$22
    il $24,7
    wrch 20,$24
    il $23,0x44
    wrch 21,$23
    rdch $26,25              # stalled tags
    ila $27,128
    ceq $27,$27,$26
    brz $27,wrong
    wrch 26,$24
    brsl $0,wait
    # sums of the copy, the list and the small pieces
    ila $30,copy
    il $31,1024
    il $32,0
sum1:
    lqd $33,0($30)
    a $32,$32,$33
    ai $30,$30,16
    ai $31,$31,-1
    brnz $31,sum1
    ila $30,gathered
    il $31,192
sum2:
    lqd $33,0($30)
    sf $32,$33,$32
    ai $30,$30,16
    ai $31,$31,-1
    brnz $31,sum2
    ila $30,small
    lqd $33,0($30)
    xor $32,$32,$33
    rotqbyi $33,$32,8
    a $32,$32,$33
    rotqbyi $33,$32,4
    a $80,$32,$33
    br exit
wrong:
    il $80,98
    br exit

.align 4
splat: .long 0x00010203, 0x00010203, 0x00010203, 0x00010203
start: .long 0xc0000000, 0xbffd0000, 0xbffa0000, 0xbff70000
step:  .long 0x3dc00000, 0x3dc00000, 0x3dc00000, 0x3dc00000
four:  .long 0x40800000, 0x40800000, 0x40800000, 0x40800000
small: .space 16
elements: .space 32
.align 7
line: .space 128
buffer: .space 16384
copy: .space 16384
gathered: .space 4096
.long 0
