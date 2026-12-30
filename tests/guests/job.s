# SPDX-License-Identifier: MIT
# SPURS job, position independent. r3: context, r4: descriptor. The title appends to the DMA lists:
# mode, output address, completion counter, number of quadwords. r4+48 plus both list sizes holds them.
# Mode 1 transforms vectors with a 4x4 matrix, 2 expands runs, 3 blends two key frames, 4 returns at once
.org 0
_start:
    ori $90,$0,0
    ori $80,$3,0
    lqd $10,0($4)
    rotqbyi $10,$10,10       # size of the DMA list in the upper half
    rotmi $10,$10,-16
    lqd $11,32($4)
    rotqbyi $11,$11,4        # size of the cache list
    a $10,$10,$11
    ai $10,$10,48
    lqx $81,$10,$4
    rotqbyi $82,$81,4        # output address
    rotqbyi $83,$81,8        # counter
    rotqbyi $84,$81,12       # quadwords
    ai $1,$1,-512
    andi $1,$1,-128
    lqd $20,0($80)           # input and output buffer
    lqd $21,16($80)
    rotqbyi $22,$21,8        # separate output buffer
    lqd $23,0($80)
    rotqbyi $23,$23,4        # first cache buffer
    ceqi $12,$81,1
    brnz $12,transform
    ceqi $12,$81,2
    brnz $12,expand
    ceqi $12,$81,3
    brnz $12,blend
done:                        # count this job at the address in r83
    il $24,0
again:
    wrch 16,$1
    wrch 17,$24
    wrch 18,$83
    il $25,0xd0
    wrch 21,$25
    rdch $26,27
    andi $27,$83,0x7f
    a $27,$27,$1
    lqd $41,0($27)
    rotqby $42,$41,$27
    ai $42,$42,1
    cwd $43,0($27)
    shufb $44,$42,$41,$43
    stqd $44,0($27)
    wrch 16,$1
    wrch 17,$24
    wrch 18,$83
    il $25,0xb4
    wrch 21,$25
    rdch $26,27
    brnz $26,again
    bi $90

put:                         # r60 local buffer, r84 quadwords to r82
    il $24,0
    il $25,5
    shli $61,$84,4
    wrch 16,$60
    wrch 17,$24
    wrch 18,$82
    wrch 19,$61
    wrch 20,$25
    il $25,0x20
    wrch 21,$25
    il $25,32
    wrch 22,$25
    il $25,2
    wrch 23,$25
    rdch $26,24
    bi $0

transform:                   # 4 matrix rows, then vectors: x*row0 + y*row1 + z*row2 + w*row3
    lqd $30,0($20)
    lqd $31,16($20)
    lqd $32,32($20)
    lqd $33,48($20)
    ila $50,0x10203          # splat patterns
    ilhu $51,0x0405
    iohl $51,0x0607
    ilhu $52,0x0809
    iohl $52,0x0a0b
    ilhu $53,0x0c0d
    iohl $53,0x0e0f
    ai $34,$20,64
    ori $60,$34,0
    ori $35,$84,0
vector:
    lqd $36,0($34)
    shufb $37,$36,$36,$50
    shufb $38,$36,$36,$51
    shufb $39,$36,$36,$52
    shufb $40,$36,$36,$53
    fm $41,$37,$30
    fma $41,$38,$31,$41
    fma $41,$39,$32,$41
    fma $41,$40,$33,$41
    stqd $41,0($34)
    ai $34,$34,16
    ai $35,$35,-1
    brnz $35,vector
    brsl $0,put
    br done

expand:                      # pairs of count and value until count is zero
    ori $60,$22,0
    ori $34,$20,0
    ori $35,$22,0
run:
    lqd $36,0($34)
    rotqby $36,$36,$34
    rotqbyi $37,$36,4
    ai $34,$34,8
    brz $36,expanded
word:
    lqd $38,0($35)
    cwd $39,0($35)
    shufb $38,$37,$38,$39
    stqd $38,0($35)
    ai $35,$35,4
    ai $36,$36,-1
    brnz $36,word
    br run
expanded:
    brsl $0,put
    br done

blend:                       # a + (b-a)*t, the second frame follows the first, t comes from the cache buffer
    ori $60,$20,0
    ori $34,$20,0
    shli $35,$84,4
    a $35,$35,$20
    lqd $36,0($23)
    ori $37,$84,0
frame:
    lqd $38,0($34)
    lqd $39,0($35)
    fs $40,$39,$38
    fma $38,$40,$36,$38
    stqd $38,0($34)
    ai $34,$34,16
    ai $35,$35,16
    ai $37,$37,-1
    brnz $37,frame
    brsl $0,put
    br done
