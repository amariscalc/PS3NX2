// SPDX-License-Identifier: MIT
// Differential PPU test. "gen" writes random single-instruction cases for every
// decoder entry; "check" compares the interpreter with the oracle output.
#include "ppu.h"
#include "ppu_record.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint64_t state=UINT64_C(0x9e3779b97f4a7c15);
static uint64_t rnd(void) { state^=state<<13; state^=state>>7; state^=state<<17; return state*UINT64_C(0x2545f4914f6cdd1d); }
static uint64_t be(uint64_t v) { return __builtin_bswap64(v); }
static uint64_t integer(void) {
    switch (rnd()%6) {
    case 0: return rnd()%64;
    case 1: return UINT64_MAX-rnd()%4;
    case 2: return UINT64_C(1)<<(rnd()&63);
    case 3: return (uint64_t)(int64_t)(int32_t)rnd();
    default: return rnd();
    }
}
static uint32_t single(void) {
    static const uint32_t special[]={0,0x80000000u,0x7f800000u,0xff800000u,0x7fc12345u,0xffc00001u,0x7f812345u,1,0x80400000u,0x3f800000u,0x4f000000u,0xcf000000u,0x4effffffu,0x7f7fffffu};
    if (rnd()%4==0) return special[rnd()%14];
    if (rnd()&1) return (uint32_t)((rnd()&0x807fffffu)|((112+rnd()%40)<<23));
    return (uint32_t)rnd();
}
static uint64_t dbl(void) {
    if (rnd()&1) {
        uint32_t w=single(); float f; double d; uint64_t v;
        memcpy(&f,&w,4); d=f; memcpy(&v,&d,8); return v;
    }
    static const uint64_t special[]={0,UINT64_C(0x8000000000000000),UINT64_C(0x7ff0000000000000),UINT64_C(0xfff0000000000000),
        UINT64_C(0x7ff8000000001234),UINT64_C(0xfff8000000000001),UINT64_C(0x7ff0000000001234),1,UINT64_C(0x43e0000000000000),UINT64_C(0xc3e0000000000000),UINT64_C(0x3fe0000000000000),UINT64_C(0x4004000000000000)};
    if (rnd()%5==0) return special[rnd()%12];
    if (rnd()&1) return (rnd()&UINT64_C(0x800fffffffffffff))|((1023-40+rnd()%100)<<52);
    return rnd();
}
static unsigned xo31(uint32_t w) { return (w>>1)&1023; }
static int memory_op(uint32_t w) {
    unsigned m=w>>26;
    if (m>=32 && m<=55) return 1;
    if (m==58 || m==62) return 1;
    if (m!=31) return 0;
    switch (xo31(w)) {
    case 7: case 20: case 21: case 23: case 39: case 53: case 55: case 71: case 84: case 87: case 103: case 119:
    case 135: case 149: case 151: case 167: case 181: case 183: case 199: case 215: case 231: case 247: case 279: case 311:
    case 341: case 343: case 359: case 373: case 375: case 407: case 439: case 487: case 532: case 534: case 535: case 567:
    case 599: case 631: case 660: case 662: case 663: case 695: case 727: case 759: case 790: case 918: case 983:
    case 597: case 725: case 533: case 661: return 1;
    }
    return 0;
}
static int skip(uint32_t w) {
    unsigned m=w>>26,x=xo31(w);
    if (m>=16 && m<=18) return 1;
    if (m==19) return x==16 || x==528;
    if (m==2 || m==3) return 0;
    if (m==46 || m==47) return 1; // lmw and stmw touch the oracle's own registers
    if (m==31) switch (x) {
        case 4: case 68: return 0;
        case 150: case 214: case 1014: case 339: case 371: case 467: // reservations, dcbz size, SPRs: unit tests
        case 519: case 551: case 647: case 679: case 775: case 807: case 903: case 935: // Cell only
        case 342: case 374: case 822: case 982: case 54: case 86: case 246: case 278: return 1;
        case 19: case 144: return (w>>20)&1; // the one-field forms leave the rest undefined
    }
    if (m==4) { unsigned v=w&2047; return v==0x10a || v==0x14a || v==0x18a || v==0x1ca; }
    if (m==59 && ((w>>1)&31)==24) return 1;
    if (m==63 && ((w>>1)&31)==26) return 1;
    return 0;
}
static uint32_t fields(uint32_t key) {
    unsigned m=key>>26;
    uint32_t w=key|((uint32_t)rnd()&0x03fff800u);
    int mem=memory_op(key),x=m==31 || m==30 || m==19;
    if (m!=4 && m!=59 && m!=63) {
        unsigned rt=3+rnd()%10,ra=3+rnd()%4,rb=7+rnd()%3;
        if (!mem) ra=3+rnd()%10,rb=3+rnd()%10;
        int fp=(m>=48 && m<=55);
        if (m==31) { unsigned q=xo31(key); fp=(q>=535 && q<=759 && ((q&31)==23)) || q==983 || (q&31)==7 || q==6 || q==38; }
        if (m==19) return xo31(key)==150?key:w;
        if (m==10 || m==11 || m==2 || m==3 || (m==31 && (xo31(key)==0 || xo31(key)==32 || xo31(key)==4 || xo31(key)==68))) rt=(rnd()&31)&(m==2||m==3||xo31(key)==4||xo31(key)==68?31:29);
        if (!fp && mem) rt=10+rnd()%3;
        if (fp) rt=rnd()&31;
        w=(w&~0x03ff0000u)|rt<<21|ra<<16;
        if (x && m==31 && xo31(key)!=824 && (xo31(key)&~1u)!=826) w=(w&~0xf800u)|rb<<11;
        if (m==23 || (m==30 && (key&31)>=16)) w=(w&~0xf800u)|rb<<11;
        if (mem && !x) w=(w&~0xffffu)|((uint32_t)(int32_t)((int)(rnd()%96)-48)&(m>=58?0xfffcu:0xffffu))|(m>=58?key&3:0);
        if (m==31 && (xo31(key)==597 || xo31(key)==725)) { w=(w&~0x03e0f800u)|7u<<21|(1+rnd()%16)<<11; }
        if (m==31 && (xo31(key)==533 || xo31(key)==661)) w=(w&~0x03e00000u)|9u<<21,w=(w&~0xf800u)|7u<<11;
        // Fields that must be zero
        if (m==31) switch (xo31(key)&511) { case 104: case 200: case 202: case 232: case 234: w&=~0xf800u; }
        if (m==31) switch (xo31(key)) { case 26: case 58: case 922: case 954: case 986: w&=~0xf800u; break;
            case 19: w&=~0x1ff800u; break; case 144: w&=~0x100800u; break;
            case 598: case 854: w&=~0x03fff800u; break; }
    } else if (m==4) {
        switch (key&2047) {
        case 0x604: w&=~0x1ff800u; break;
        case 0x644: w&=~0x03ff0000u; break;
        case 0x30c: case 0x34c: case 0x38c: w&=~0xf800u; break;
        case 0x20c: w&=~0x100000u; break;
        case 0x24c: w&=~0x180000u; break;
        case 0x28c: w&=~0x1c0000u; break;
        case 0x20a: case 0x24a: case 0x28a: case 0x2ca: case 0x20e: case 0x24e: case 0x28e: case 0x2ce: case 0x34e: case 0x3ce: w&=~0x1f0000u; break;
        }
        if ((key&63)==44) w&=~0x400u;
    } else {
        unsigned s=(key>>1)&31,q=(key>>1)&1023;
        if (s==18 || s==20 || s==21) w&=~0x7c0u;
        else if (s==22) w&=~0x1f07c0u;
        else if (s==25) w&=~0xf800u;
        else if (s<16) switch (q) {
        case 0: case 32: w&=~0x600000u; break;
        case 64: w&=~0x63f800u; break;
        case 38: case 70: w&=~0x1ff800u; w|=30u<<21; break;
        case 134: w&=~0x7fc800u; w|=7u<<23; break;
        case 583: w&=~0x1ff800u; break;
        case 711: w&=~0x2010000u; break;
        default: w&=~0x1f0000u;
        }
    }
    return w;
}
static void generate(FILE *f) {
    unsigned cases=0,groups=0;
    for (unsigned m=0;m<64;m++) for (unsigned low=0;low<2048;low++) {
        uint32_t key=m<<26;
        int dform=(m<16 && m!=4) || (m>=24 && m<30) || (m>=32 && m<56);
        if (dform && low) break;
        if (m>=20 && m<24 && low>1) break;
        if ((m==58 || m==62) && low>3) break;
        if ((m==59 || m==63) && ((low>>1)&31)>=16 && low>=64) continue;
        if (m==4 && (low&63)>=32 && low>=64) continue;
        if (m==30 && low>=32) continue;
        key|=low;
        if (!ppu_decode(key,NULL) || skip(key)) continue;
        // Record bit is reserved for these; hardware and the oracle differ on it.
        if (m==31 && (low&1) && memory_op(key)) continue;
        if (m==31 && (low&1) && (xo31(key)==0 || xo31(key)==32 || xo31(key)==4 || xo31(key)==68 || xo31(key)==6 || xo31(key)==38 || xo31(key)==19 || xo31(key)==144 || xo31(key)==598 || xo31(key)==854)) continue;
        if (m==31 && (low&1024)) switch (xo31(key)&511) { case 9: case 11: case 73: case 75: continue; }
        if (m==19 && (low&1)) continue;
        if (m==63 && (low&1) && (low==1 || low==65 || low==129)) continue;
        ++groups;
        for (unsigned k=0;k<48;k++,cases++) {
            Record r;
            memset(&r,0,sizeof r);
            uint32_t w=m>=20 && m<24?(key|((uint32_t)rnd()&0x7feu)):key;
            w=fields(w);
            r.word=be(w);
            for (unsigned i=0;i<32;i++) { r.gpr[i]=be(integer()); r.fpr[i]=be(dbl()); }
            for (unsigned i=0;i<32;i++) for (unsigned j=0;j<4;j++) {
                uint32_t v=k&1?single():(uint32_t)rnd();
                if (k%8==2) v=(uint32_t)(v&0x1f1f1f1f);
                v=__builtin_bswap32(v);
                memcpy(r.vr[i]+4*j,&v,4);
            }
            for (unsigned i=0;i<256;i++) r.mem[i]=(uint8_t)rnd();
            for (unsigned j=0;j<8;j++) { uint32_t v=__builtin_bswap32(single()); memcpy(r.mem+32*j,&v,4); }
            if (memory_op(w)) {
                for (unsigned i=3;i<7;i++) r.gpr[i]=be(TEST_MEMORY+64+(rnd()%64&~(k&1?7u:0u)));
                for (unsigned i=7;i<10;i++) r.gpr[i]=be(rnd()%80&~(k&1?7u:0u));
            }
            // Keep exception enables clear and directed rounding off negated sums:
            // the ISA rounds before negating, QEMU negates first.
            if (m==63 && ((w>>1)&1023)==711) for (unsigned i=0;i<32;i++) r.fpr[i]=be(rnd()&3);
            r.vscr[13]=1; // non-Java mode, as LV2 runs guests
            r.cr=be((uint32_t)rnd());
            r.xer=be((uint64_t)(rnd()&7)<<29|(1+rnd()%16));
            r.ctr=be(rnd());
            r.fpscr=be(k%4!=3?0:(m==59 || m==63) && ((w>>1)&31)>=30?1:rnd()&3);
            fwrite(&r,1,sizeof r,f);
        }
    }
    fprintf(stderr,"generated %u cases over %u encodings\n",cases,groups);
}
static uint64_t defined_gpr(uint32_t w) { // bits the architecture defines in RT
    if (w>>26!=31) return UINT64_MAX;
    switch (xo31(w)&511) { case 75: case 11: case 459: case 491: return UINT32_MAX; }
    return UINT64_MAX;
}
static int check(FILE *in,FILE *out) {
    Record a,b;
    unsigned total=0,bad=0,illegal=0;
    static unsigned char seen[1<<17];
    GuestMap *map=guest_map_create();
    assert(map);
    uint8_t *mem=guest_map_add(map,TEST_MEMORY,65536);
    assert(mem);
    while (fread(&a,1,sizeof a,in)==sizeof a) {
        assert(fread(&b,1,sizeof b,out)==sizeof b);
        uint32_t w=(uint32_t)be(a.word);
        ++total;
        if (be(b.fault)==4) { ++illegal; if (!(seen[(w>>26<<11)|(w&2047)]++)) fprintf(stderr,"oracle rejects %08x\n",w); continue; }
        Ppu c;
        ppu_init(&c,NULL,0,0);
        c.map=map;
        memcpy(mem,a.mem,256);
        for (unsigned i=0;i<32;i++) { uint64_t v=be(a.fpr[i]); c.gpr[i]=be(a.gpr[i]); memcpy(&c.fpr[i],&v,8); }
        memcpy(c.vr,a.vr,sizeof c.vr);
        c.cr=(uint32_t)be(a.cr);
        uint64_t x=be(a.xer);
        c.so=(x>>31)&1; c.ov=(x>>30)&1; c.ca=(x>>29)&1; c.xer_count=x&127;
        c.ctr=be(a.ctr);
        c.fpscr=(uint32_t)be(a.fpscr);
        PpuStatus rc=ppu_decode(w,NULL)(&c,w);
        const char *why=NULL;
        unsigned at=0,m=w>>26,rt=(w>>21)&31;
        if ((rc==PPU_BAD_ADDRESS)!=(be(b.fault)==11 || be(b.fault)==7)) why="fault";
        else if ((rc==PPU_TRAP)!=(be(b.fault)==5)) why="trap";
        else if (rc==PPU_BAD_ADDRESS || rc==PPU_TRAP) continue;
        int undefined=0;
        if (m==31 && !why) switch (xo31(w)&511) { // divide overflow leaves RT and CR0 undefined
        case 457: undefined=!be(a.gpr[(w>>11)&31]); break;
        case 459: undefined=!(uint32_t)be(a.gpr[(w>>11)&31]); break;
        case 489: undefined=!be(a.gpr[(w>>11)&31]) || (be(a.gpr[(w>>16)&31])==UINT64_C(1)<<63 && be(a.gpr[(w>>11)&31])==UINT64_MAX); break;
        case 491: undefined=!(uint32_t)be(a.gpr[(w>>11)&31]) || ((uint32_t)be(a.gpr[(w>>16)&31])==0x80000000u && (uint32_t)be(a.gpr[(w>>11)&31])==UINT32_MAX); break;
        }
        for (unsigned i=0;!why && i<13;i++) {
            if (i==1 || i==2 || (undefined && i==rt)) continue;
            uint64_t mask=i==rt?defined_gpr(w):UINT64_MAX;
            if ((c.gpr[i]^be(b.gpr[i]))&mask) { why="gpr"; at=i; }
        }
        for (unsigned i=0;!why && i<32;i++) {
            uint64_t v,mask=UINT64_MAX;
            memcpy(&v,&c.fpr[i],8);
            unsigned q=(w>>1)&1023;
            if (m==63 && i==rt && (q==14 || q==15)) mask=UINT32_MAX;
            if (m==63 && i==rt && q==583) mask=3;
            if ((v^be(b.fpr[i]))&mask) { why="fpr"; at=i; }
        }
        for (unsigned i=0;!why && i<32;i++) {
            // Element loads define a single lane.
            if (m==31 && (xo31(w)==7 || xo31(w)==39 || xo31(w)==71) && i==rt) {
                unsigned n=xo31(w)==7?1:xo31(w)==39?2:4;
                unsigned ea=(unsigned)(c.gpr[(w>>16)&31]+c.gpr[(w>>11)&31])&15&~(n-1);
                if (memcmp(c.vr[i]+ea,b.vr[i]+ea,n)) why="vr";
                continue;
            }
            if (memcmp(c.vr[i],b.vr[i],16)) { why="vr"; at=i; }
        }
        if (!why && memcmp(mem,b.mem,256)) why="memory";
        uint32_t crmask=UINT32_MAX;
        if ((m==59 || m==63) && (w&1)) crmask=~0x0f000000u; // CR1 mirrors FPSCR exception flags, not modeled
        if (m==63 && ((w>>1)&1023)==64) crmask=0;
        if (undefined || (m==31 && (w&1) && defined_gpr(w)!=UINT64_MAX)) crmask=~0xe0000000u;
        if (!why && ((c.cr^(uint32_t)be(b.cr))&crmask)) why="cr";
        uint64_t xer=(uint64_t)c.so<<31|(uint64_t)c.ov<<30|(uint64_t)c.ca<<29;
        if (!why && ((xer^be(b.xer))&0xe0000000u)) why="xer";
        if (!why && c.vsat!=(b.vscr[15]&1)) why="vscr";
        if (!why && ((c.fpscr^be(b.fpscr))&3)) why="fpscr";
        if (why) {
            ++bad;
            if (seen[(w>>26<<11)|(w&2047)]<2) {
                seen[(w>>26<<11)|(w&2047)]++;
                uint64_t v=0,e=0;
                if (at<32) { memcpy(&v,&c.fpr[at],8); e=be(b.fpr[at]); }
                if (*why=='g') { v=c.gpr[at]; e=be(b.gpr[at]); }
                if (*why=='c') { v=c.cr; e=be(b.cr); }
                fprintf(stderr,"MISMATCH %08x op=%u xo=%u/%03x %s%u got %016llx want %016llx fault=%llu\n",w,m,(w>>1)&1023,w&2047,why,at,
                    (unsigned long long)v,(unsigned long long)e,(unsigned long long)be(b.fault));
                if (*why=='v') for (unsigned k=0;k<5;k++) {
                    const uint8_t *p=k==0?c.vr[at]:k==1?b.vr[at]:k==2?a.vr[(w>>16)&31]:k==3?a.vr[(w>>11)&31]:a.vr[(w>>6)&31];
                    for (unsigned j=0;j<16;j++) fprintf(stderr,"%02x",p[j]);
                    fputs(k==0?" got\n":k==1?" want\n":k==2?" a\n":k==3?" b\n":" c\n",stderr);
                }
            }
        }
    }
    guest_map_destroy(map);
    fprintf(stderr,"%s: %u cases, %u mismatches, %u rejected by the oracle CPU\n",bad?"FAIL":"PASS: PPU differential",total,bad,illegal);
    return bad!=0 || !total;
}
int main(int argc,char **argv) {
    assert(argc>=3);
    if (!strcmp(argv[1],"gen")) { FILE *f=fopen(argv[2],"wb"); assert(f); generate(f); return fclose(f)!=0; }
    FILE *in=fopen(argv[2],"rb"),*out=fopen(argv[3],"rb");
    assert(in && out);
    return check(in,out);
}
