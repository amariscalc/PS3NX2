// SPDX-License-Identifier: MIT
// Second tier. A hot address is compiled together with the code around it that it
// can reach inside its 4 KiB page: loops, both sides of branches, local calls and
// their return points. The registers used most have a home for the whole region, so
// they cross block edges without touching memory. Comparisons that only feed the
// next branch write no CR field, and exits compute the fields that are still live.
typedef struct {
    uint32_t pc,taken,next;       // successors inside the page or 1
    uint16_t first; uint8_t count,control,returns; // returns: next is the return point of a call
    uint8_t in,use,def;           // CR liveness
    uint32_t weight;
    uint32_t *label,*entry;
} RegionBlock;
typedef struct { uint32_t *from; int to; uint32_t pc; int field,sign; } Edge; // to: block, or -1 for an exit to pc
typedef struct {
    RegionBlock block[REGION_BLOCKS]; unsigned blocks;
    PpuJitOp op[REGION_OPS]; uint8_t call[REGION_OPS],after[REGION_OPS]; unsigned ops;
    uint8_t leader[1024];
    uint32_t base; const uint8_t *page;
    struct { uint32_t *from; int to; } jump[4*REGION_BLOCKS]; unsigned jumps;
    Edge edge[3*REGION_BLOCKS]; unsigned edges;
    uint32_t *leaving[REGION_BLOCKS];
    int mode;
} Region;
static uint32_t fetch(const Region *g,uint32_t pc) { uint32_t v; memcpy(&v,g->page+(pc&4095),4); return __builtin_bswap32(v); }
static int inside(const Region *g,uint32_t pc) { return pc>>12==g->base>>12 && !(pc&3); }
static int find_block(const Region *g,uint32_t pc) { for (unsigned i=0;i<g->blocks;i++) if (g->block[i].pc==pc) return (int)i; return -1; }

static int by_address(const void *a,const void *b) { uint32_t x=((const RegionBlock*)a)->pc,y=((const RegionBlock*)b)->pc; return (x>y)-(x<y); }
// Follows control flow from pc. Leaders found inside a block split it on the next pass.
static int discover(Region *g,uint32_t pc) {
    for (unsigned pass=0;pass<8;pass++) {
        uint32_t todo[REGION_BLOCKS]; unsigned waiting=1,split=0;
        todo[0]=pc; g->blocks=g->ops=0; g->leader[pc>>2&1023]=1;
        while (waiting) {
            uint32_t at=todo[--waiting];
            if (find_block(g,at)>=0) continue;
            if (g->blocks==REGION_BLOCKS) break;
            RegionBlock *k=g->block+g->blocks;
            *k=(RegionBlock){.pc=at,.taken=1,.next=1,.first=(uint16_t)g->ops};
            uint32_t to[2]; unsigned n=0;
            while (k->count<PPU_BLOCK && inside(g,at+4u*k->count) && g->ops<REGION_OPS) {
                uint32_t here=at+4u*k->count,word=fetch(g,here);
                if (k->count && g->leader[here>>2&1023]) break;
                int control; PpuFn fn=ppu_decode(word,&control);
                if (!fn) break;
                g->op[g->ops++]=(PpuJitOp){fn,word}; ++k->count;
                if (control) { k->control=1; break; }
                if (changes_mode(word)) break;
            }
            if (!k->count) continue; // stays an exit
            ++g->blocks;
            uint32_t last=g->op[g->ops-1].word,here=at+4u*(k->count-1u);
            unsigned m=last>>26;
            if (!k->control) { if (!changes_mode(last)) k->next=here+4; }
            else if (m==18) {
                uint32_t t=(uint32_t)((int32_t)(last<<6)>>6)&~3u;
                k->taken=last&2?t:here+t;
                if (last&1) { k->next=here+4; k->returns=1; }
            } else if (m==16 && !(last&1)) {
                uint32_t t=(uint32_t)(int32_t)(int16_t)last&~3u;
                k->taken=last&2?t:here+t;
                if ((last>>21&20)!=20) k->next=here+4;
            } else if (m==19 && !(last&1) && (last>>21&20)!=20) k->next=here+4;
            else if (m==19 && last&1) { k->next=here+4; k->returns=1; } // comes back later through its own entry
            if (k->taken!=1 && inside(g,k->taken)) to[n++]=k->taken;
            if (k->next!=1 && inside(g,k->next)) to[n++]=k->next;
            for (unsigned i=0;i<n;i++) {
                unsigned slot=to[i]>>2&1023;
                if (!g->leader[slot]) {
                    g->leader[slot]=1;
                    for (unsigned q=0;q<g->blocks;q++) if (to[i]>g->block[q].pc && to[i]<g->block[q].pc+4u*g->block[q].count) split=1;
                }
                if (find_block(g,to[i])<0 && waiting<REGION_BLOCKS) todo[waiting++]=to[i];
            }
        }
        if (!split) break;
    }
    qsort(g->block,g->blocks,sizeof *g->block,by_address);
    return g->blocks>0 && find_block(g,pc)>=0;
}
// Keeps the blocks that lie on a cycle through pc. Everything else is an exit, so
// registers of code that merely follows the loop do not compete for homes.
static void trim(Region *g,uint32_t pc) {
    uint64_t to[REGION_BLOCKS]={0},forward,backward,points=0;
    int start=find_block(g,pc);
    for (unsigned i=0;i<g->blocks;i++) if (g->block[i].returns) { int n=find_block(g,g->block[i].next); if (n>=0) points|=UINT64_C(1)<<n; }
    for (unsigned i=0;i<g->blocks;i++) {
        const RegionBlock *k=g->block+i;
        uint32_t last=g->op[k->first+k->count-1u].word;
        int t=k->taken==1?-1:find_block(g,k->taken),n=k->next==1?-1:find_block(g,k->next);
        if (t>=0) to[i]|=UINT64_C(1)<<t;
        if (n>=0) to[i]|=UINT64_C(1)<<n;
        if (k->control && last>>26==19 && (last>>1&1023)==16) to[i]|=points;
    }
    forward=to[start]; backward=0;
    for (int moved=1;moved;) {
        uint64_t f=forward,r=backward;
        for (unsigned i=0;i<g->blocks;i++) { if (f>>i&1) f|=to[i]; if (to[i]&(r|UINT64_C(1)<<start)) r|=UINT64_C(1)<<i; }
        moved=f!=forward || r!=backward;
        forward=f; backward=r;
    }
    uint64_t keep=forward&backward;
    if (!(keep>>start&1)) return; // no cycle: take what is reachable
    unsigned n=0;
    for (unsigned i=0;i<g->blocks;i++) if (keep>>i&1) g->block[n++]=g->block[i];
    g->blocks=n;
}
// CR fields an instruction reads and writes. called: it goes through its handler.
static void cr_effect(uint32_t op,int called,uint8_t *use,uint8_t *def) {
    unsigned m=op>>26,xo=(op>>1)&1023;
    *use=*def=0;
    if (m==17) { *use=255; return; }
    if (m==16 || (m==19 && (xo==16 || xo==528))) { if (!(op>>21&16)) *use=(uint8_t)(1u<<((op>>18)&7)); return; }
    if (called) { *use=255; return; }
    if (m==10 || m==11 || (m==31 && (xo==0 || xo==32)) || (m==63 && (xo==0 || xo==32))) { *def=(uint8_t)(1u<<((op>>23)&7)); return; }
    if (m==13 || m==28 || m==29 || ((m==20 || m==21 || m==23 || m==30) && op&1)) { *def=1; return; }
    if (m==31 && xo==19) { *use=255; return; }
    if (m==31 && xo==144) { for (unsigned i=0;i<8;i++) if (op&(0x80000u>>i)) *def|=(uint8_t)(1u<<i); return; }
    // Rows 8-11, 24 and 26-28 hold the arithmetic with a record form. The bit is reserved elsewhere.
    if (m==31 && op&1 && ((0x1d000f00u>>(xo&31)&1) || xo==150 || xo==214)) { *def=1; return; }
    if (m==4 && (op&63)==6 && op&1024) { *def=64; return; }
    if (m==19 && xo==0) { *use=(uint8_t)(1u<<((op>>18)&7)); *def=(uint8_t)(1u<<((op>>23)&7)); return; }
    if (m==19 && xo!=150) *use=(uint8_t)(1u<<((op>>23)&7)|1u<<((op>>18)&7)|1u<<((op>>13)&7));
}
static void liveness(Region *g) {
    for (int moved=1;moved;) {
        moved=0;
        for (unsigned i=g->blocks;i--;) {
            RegionBlock *k=g->block+i;
            int t=k->taken==1?-1:find_block(g,k->taken),n=k->next==1 || k->returns?-1:find_block(g,k->next);
            uint8_t live=0;
            // Unknown successors read everything
            if (t>=0) live|=g->block[t].in; else if (k->taken!=1) live=255;
            if (n>=0) live|=g->block[n].in; else if (k->next!=1 && !k->returns) live=255;
            uint32_t last=g->op[k->first+k->count-1u].word; unsigned m=last>>26;
            if ((k->taken==1 && k->next==1) || m==17 || m==19 || (k->control && m!=16 && m!=18)) live=255;
            for (unsigned o=k->count;o--;) {
                uint8_t use,def;
                g->after[k->first+o]=live;
                cr_effect(g->op[k->first+o].word,g->call[k->first+o],&use,&def);
                live=(uint8_t)((live&~def)|use);
            }
            if (live!=k->in) { k->in=live; moved=1; }
        }
    }
}
// End of a block: only homes stay in registers, all of them valid. Host flags survive.
static void settle(Block *b) {
    for (unsigned i=0;i<GENERAL;i++) if (!(b->xhomes>>i&1) && b->map.x[i]>=0) wash(b,i);
    for (unsigned i=0;i<VECTORS;i++) if (!(b->vhomes>>i&1) && b->map.v[i]>=0) { if (b->map.vdirty>>i&1) vstore(b->e,vectors[i],b->map.v[i]); b->map.vdirty&=~(1u<<i); b->map.v[i]=-1; }
    for (unsigned r=0;r<R_COUNT;r++) if (b->xhome[r]>=0) {
        unsigned i=(unsigned)b->xhome[r];
        if (b->map.x[i]<0) { ldx(b->e,general[i],xat((int)r)); b->map.x[i]=(int8_t)r; }
        else if (b->map.konst>>i&1) { imm(b->e,general[i],(uint64_t)b->map.value[i]); b->map.konst&=~(1u<<i); }
    }
    for (int r=0;r<64;r++) if (b->vhome[r]>=0 && b->map.v[(unsigned)b->vhome[r]]<0) { vload(b->e,vectors[(unsigned)b->vhome[r]],r); b->map.v[(unsigned)b->vhome[r]]=(int8_t)r; }
    if (b->region==2 && !b->map.cr) { ldw(b->e,27,FIELD(cr)); b->map.cr=1; }
}
static void arrive(Block *b,uint64_t xwritten,uint64_t vwritten,int crwritten) { // state at the start of every block
    forget(b);
    for (unsigned r=0;r<R_COUNT;r++) if (b->xhome[r]>=0) { unsigned i=(unsigned)b->xhome[r]; b->map.x[i]=(int8_t)r; if (xwritten>>r&1) b->map.xdirty|=1u<<i; }
    for (unsigned r=0;r<64;r++) if (b->vhome[r]>=0) { unsigned i=(unsigned)b->vhome[r]; b->map.v[i]=(int8_t)r; if (vwritten>>r&1) b->map.vdirty|=1u<<i; }
    if (b->region==2) { b->map.cr=1; b->map.crdirty=crwritten!=0; }
}
static void go(Region *g,Block *b,uint32_t *from,uint32_t pc) { // from: a branch to resolve, NULL emits a jump
    int to=pc==1?-1:find_block(g,pc),field=b->lazy-1;
    uint8_t live=to>=0?g->block[to].in:255;
    if (field>=0 && !(live>>field&1)) field=-1;
    if (field<0 && to>=0) { if (!from) from=jump(b->e); g->jump[g->jumps].from=from; g->jump[g->jumps++].to=to; return; }
    if (!from) from=jump(b->e);
    g->edge[g->edges++]=(Edge){from,to,pc,field,b->flags_signed};
}
// The closing branch. Returns 0 when a handler has to run it.
static int region_branch(Region *g,Block *b,unsigned index,uint32_t pc) {
    Emit *e=b->e;
    RegionBlock *k=g->block+index;
    const PpuJitOp *ins=b->ops+b->body;
    uint32_t op=ins->word;
    unsigned m=op>>26,bo=RT,bi=RA,xo=(op>>1)&1023;
    b->pin_x=b->pin_v=0;
    if (m==18) {
        if (op&1) xset(b,R_LR,(int64_t)pc+4);
        settle(b); float_mode(b,g->mode);
        go(g,b,NULL,k->taken); return 1;
    }
    if (m!=16 && !(m==19 && (xo==16 || xo==528))) return 0;
    if (m==16 && op&1) return 0;
    int ctr=!(bo&4) && !(m==19 && xo==528),test=!(bo&16);
    unsigned cond=C_NE; int conditional=ctr || test,fused=0;
    if (test && b->flags==(int)(bi>>2) && (bi&3)<3 && !ctr) {
        unsigned bit=bi&3;
        fused=1;
        cond=bit==0?(b->flags_signed==2?C_MI:b->flags_signed?C_LT:C_LO):bit==1?(b->flags_signed?C_GT:C_HI):C_EQ; // 2: fcmp, where unordered is none of the three
        if (!(bo&8)) cond^=1;
    }
    if (test && !fused) use_cr(b,0);
    unsigned count=0;
    if (ctr) { // counted before the register may be written back, and the flags last
        xuse(b,R_CTR); count=xdef(b,R_CTR);
        w(e,(test?0xd1000400u:0xf1000400u)|count<<5|count); // sub(s) ctr,ctr,#1
    }
    if (m==19) { // target before anything else needs the register
        unsigned v=xuse(b,xo==16?R_LR:R_CTR);
        w(e,0xaa0003e1u|v<<16);                 // mov x1,v
        if (op&1) xset(b,R_LR,(int64_t)pc+4);
    }
    settle(b); float_mode(b,g->mode);
    if (m==19 && xo==16) {
        Stub *s=stub(b,ins,STUB_CONTROL);
        leaves(s,e->p); w(e,0xb4000001u);       // LR zero is the return sentinel: the handler reports it
    }
    if (ctr) {
        cond=bo&2?C_EQ:C_NE;
        if (test) {
            w(e,0x53007c02u|((31-bi)&31)<<16|27<<5); // lsr w2,w27,#31-bi
            if (!(bo&8)) w(e,0x52000042u);      // eor w2,w2,#1
            w(e,0xf100001fu|count<<5);          // cmp ctr,#0
            w(e,0x1a9f07e3u|(cond^C_NE)<<12);   // cset w3,cond
            w(e,0x0a030042u); w(e,0x7200005fu); // and w2,w2,w3; tst w2,#1
            cond=C_NE;
        }
    } else if (test && !fused) { w(e,0x72000000u|((bi+1)&31)<<16|27<<5|31); cond=bo&8?C_NE:C_EQ; }
    if (m==16) {
        if (!conditional) { go(g,b,NULL,k->taken); return 1; }
        int straight=index+1<g->blocks && g->block[index+1].pc==k->next && !b->lazy;
        go(g,b,bcond(e,cond),k->taken);
        if (!straight) go(g,b,NULL,k->next);
        return 1;
    }
    // Indirect: the return points of this region first, then the entry table.
    if (conditional) go(g,b,bcond(e,cond^1),k->next);
    if (b->lazy) { write_field(b,(unsigned)b->lazy-1,b->flags_signed); b->lazy=0; }
    w(e,0x121e7421u);                           // and w1,w1,#~3
    unsigned tried=0;
    if (xo==16) for (unsigned i=0;i<g->blocks && tried<3;i++) if (g->block[i].returns && inside(g,g->block[i].next) && find_block(g,g->block[i].next)>=0) {
        ++tried;
        imm(e,2,g->block[i].next); w(e,0x6b02003fu);
        g->jump[g->jumps].from=bcond(e,C_EQ); g->jump[g->jumps++].to=find_block(g,g->block[i].next);
    }
    g->edge[g->edges++]=(Edge){jump(e),-2,0,-1,0};
    return 1;
}
static void lower(Region *g,Block *b,PpuJit *j,uint64_t xwritten,uint64_t vwritten,int crwritten) {
    Emit *e=b->e;
    b->stubs=0; g->jumps=g->edges=0;
    for (unsigned i=0;i<g->blocks;i++) {
        RegionBlock *k=g->block+i;
        unsigned body=k->count-(unsigned)k->control;
        b->pc=k->pc; b->count=k->count; b->ops=g->op+k->first; b->body=body; b->weight=k->weight;
        b->mode=g->mode; b->lazy=0;
        k->label=e->p;
        w(e,0xf10002d6u|(uint32_t)k->count<<10); // subs x22,x22,#count
        g->leaving[i]=bcond(e,C_LT);
        arrive(b,xwritten,vwritten,crwritten);
        uint32_t last=k->control?b->ops[body].word:0;
        for (unsigned o=0;o<body;o++) {
            const PpuJitOp *ins=b->ops+o;
            b->index=o;
            b->live=g->after[k->first+o];
            b->defer=-1;
            if (o+1==body && (last>>26==16 || last>>26==19) && !(last&1) && (last>>21&20)==4 && (last>>16&3)<3 && b->region) {
                unsigned x=(last>>1)&1023;
                if (last>>26==16 || x==16 || x==528) b->defer=(int)(last>>18&7);
            }
            if (!g->call[k->first+o]) { if (translate(b,ins)) continue; g->call[k->first+o]=1; b->defer=-1; }
            through_handler(b,ins);
        }
        b->index=body; b->live=255;
        uint32_t at=k->pc+4*body;
        if (!k->control) {
            if (changes_mode(b->ops[body-1].word)) { spill(e,&b->map); float_mode(b,0); set_pc(e,at); w(e,0x52800000u); far(e,j,j->leave); continue; }
            settle(b); float_mode(b,g->mode);
            if (!(i+1<g->blocks && g->block[i+1].pc==k->next)) go(g,b,NULL,k->next);
            continue;
        }
        if (region_branch(g,b,i,at)) continue;
        spill(e,&b->map); forget(b);
        float_mode(b,0);
        set_pc(e,at);
        set_steps(b,1);
        count_call(e);
        invoke(e,b->ops+body);
        leaves(stub(b,b->ops+body,STUB_FAIL),cbnz(e,0));
        w(e,0x52800000u|PPU_JIT_SERVICE<<5);
        far(e,j,j->leave);
    }
    // Edges that write a CR field or leave
    uint32_t *out[4*REGION_BLOCKS],*stop[REGION_BLOCKS]; unsigned outs=0,stops=0;
    for (unsigned i=0;i<g->edges;i++) {
        Edge *x=g->edge+i;
        if (x->to==-2) { out[outs++]=x->from; continue; }
        aim(x->from,e->p);
        if (x->field>=0) write_field(b,(unsigned)x->field,x->sign);
        if (x->to>=0) { aim(jump(e),g->block[x->to].label); continue; }
        imm(e,1,x->pc);
        out[outs++]=jump(e);
    }
    for (unsigned i=0;i<g->jumps;i++) aim(g->jump[i].from,g->block[g->jump[i].to].label);
    for (unsigned i=0;i<g->blocks;i++) { // out of budget: the block has not started
        aim(g->leaving[i],e->p);
        w(e,0x910002d6u|(uint32_t)g->block[i].count<<10);
        imm(e,1,g->block[i].pc);
        stop[stops++]=jump(e);
    }
    for (unsigned pass=0;pass<2;pass++) {
        uint32_t **from=pass?stop:out; unsigned n=pass?stops:outs;
        for (unsigned i=0;i<n;i++) aim(from[i],e->p);
        arrive(b,xwritten,vwritten,crwritten);
        spill(e,&b->map);
        if (g->mode) { ldx(e,0,FIELD(host_scalar_mode)); w(e,0xd51b4400u); }
        stw(e,1,FIELD(pc));
        if (pass) { w(e,0x52800000u); far(e,j,j->leave); } else far(e,j,j->dispatch);
    }
    stubs(b,j);
    for (unsigned i=0;i<g->blocks;i++) { // entries from other code
        g->block[i].entry=e->p;
        w(e,0xd503249fu);
        arrive(b,0,0,0);
        reload(e,&b->map);
        if (g->mode) { ldx(e,0,FIELD(host_vector_mode)); w(e,0xd51b4400u); }
        aim(jump(e),g->block[i].label);
    }
}
static void homes(Block *b,const uint32_t *uses,unsigned n,int8_t *home,uint32_t *taken,unsigned slots,unsigned spare) {
    unsigned distinct=0;
    for (unsigned r=0;r<n;r++) distinct+=uses[r]!=0;
    unsigned most=distinct+2<=slots?slots-2:slots-spare;
    (void)b;
    for (unsigned k=0;k<most;k++) {
        int best=-1;
        for (unsigned r=0;r<n;r++) if (home[r]<0 && uses[r]>=8 && (best<0 || uses[r]>uses[best])) best=(int)r;
        if (best<0) return;
        home[best]=(int8_t)k; *taken|=1u<<k;
    }
}
unsigned ppu_jit_region(PpuJit *j,const GuestMap *map,uint32_t pc,uint32_t version,void (*install)(void *,PpuEntryPoint),void *user) {
    if (!j || !j->enter || j->code.failure || j->code.size-j->code.used<REGION_ROOM || !code_writable(&j->code)) return 0;
    static Region region; static Block block;
    Region *g=&region; Block *b=&block;
    memset(g,0,sizeof *g);
    g->base=pc&~4095u;
    g->page=guest_map_at(map,g->base,4096);
    if (!g->page || !discover(g,pc)) return 0;
    trim(g,pc);
    // Blocks between the target and the source of a backward edge run more often.
    int loops=0;
    for (unsigned i=0;i<g->blocks;i++) g->block[i].weight=1;
    for (unsigned i=0;i<g->blocks;i++) for (unsigned k=0;k<2;k++) {
        uint32_t to=k?g->block[i].next:g->block[i].taken;
        int t=to==1 || (k && g->block[i].returns)?-1:find_block(g,to);
        if (t<0 || g->block[t].pc>g->block[i].pc) continue;
        ++loops;
        for (unsigned q=(unsigned)t;q<=i;q++) if (g->block[q].weight<4096) g->block[q].weight*=8;
    }
    if (g->blocks==1 && !loops) return 0; // nothing to gain over the first tier
    size_t first=j->code.used;
    Emit code={j->code.rw+first},*e=&code;
    // The first pass measures register use and finds what needs a handler. Its code is thrown away.
    memset(b,0,offsetof(Block,stub));
    fresh(b);
    memset(g->after,255,sizeof g->after);
    b->e=e; b->counting=1;
    lower(g,b,j,0,0,0);
    int vector=0,scalar=0;
    for (unsigned i=0;i<g->ops;i++) { unsigned m=g->op[i].word>>26,x=g->op[i].word&63; if (m==4 && (x==46 || x==47 || x==10 || (x==6 && (g->op[i].word>>6&3)==3))) vector=1; if (m==59 || m==63 || (m>=48 && m<=55)) scalar=1; if (g->call[i]) scalar=1; }
    uint32_t xuses[R_COUNT],vuses[64]; uint64_t xwritten=b->xwritten,vwritten=b->vwritten; int crused=b->crused,crwritten=b->crwritten;
    memcpy(xuses,b->xuses,sizeof xuses); memcpy(vuses,b->vuses,sizeof vuses);
    code.p=j->code.rw+first;
    memset(b,0,offsetof(Block,stub));
    fresh(b);
    b->e=e;
    b->region=crused?2:1;
    g->mode=vector && !scalar;
    homes(b,xuses,R_COUNT,b->xhome,&b->xhomes,GENERAL,5);
    homes(b,vuses,64,b->vhome,&b->vhomes,VECTORS,5);
    liveness(g);
    lower(g,b,j,xwritten,vwritten,crwritten);
    size_t n=(size_t)(e->p-(j->code.rw+first));
    if (!code_publish(&j->code,first,n)) { j->info.failure=j->code.failure; j->info.result=j->code.result; return 0; }
    j->code.used+=n;
    j->info.bytes=4*j->code.used;
    ++j->info.regions; j->info.region_blocks+=g->blocks;
    for (unsigned i=0;i<g->blocks;i++) install(user,(PpuEntryPoint){g->block[i].pc,version,j->code.rx+4*(g->block[i].entry-j->code.rw)});
    return g->blocks;
}
