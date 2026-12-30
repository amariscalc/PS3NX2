// SPDX-License-Identifier: GPL-2.0-only
// Text conversion of cellL10n (the Unicode family), fixed size memory pools of sysPrxForUser, the user of the
// console and the state of its music player. Limits and error values follow RPCS3's cellL10n, sys_mempool,
// cellUserInfo and cellSysutil.
enum { TEXT8, TEXT16, TEXT32, TEXTUCS2 };
static const uint8_t text_unit[4]={1,2,4,2};
// Reads one character. Returns the units it takes, 0 when it is malformed or cut off.
static unsigned text_read(unsigned kind,const uint8_t *p,uint32_t room,uint32_t *out) {
    if (!room) return 0;
    if (kind==TEXT8) {
        unsigned a=p[0],n=a<0x80?1:a>=0xc2 && a<0xe0?2:(a&0xf0)==0xe0?3:(a&0xf8)==0xf0?4:0;
        if (!n || n>room) return 0;
        uint32_t v=n==1?a:a&(0x7fu>>n);
        for (unsigned i=1;i<n;i++) { if ((p[i]&0xc0)!=0x80) return 0; v=v<<6|(p[i]&63); }
        if ((n==3 && (v<0x800 || (v&~0x7ffu)==0xd800)) || (n==4 && (v<0x10000 || v>0x10ffff))) return 0;
        *out=v;
        return n;
    }
    if (kind==TEXT32) { uint32_t v=(uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3]; if (v>0x10ffff || (v&~0x7ffu)==0xd800) return 0; *out=v; return 1; }
    uint32_t v=(uint32_t)p[0]<<8|p[1];
    if ((v&0xf800)!=0xd800) { *out=v; return 1; }
    if (kind==TEXTUCS2 || v&0x400 || room<2) return 0;
    uint32_t low=(uint32_t)p[2]<<8|p[3];
    if ((low&0xfc00)!=0xdc00) return 0;
    *out=0x10000+((v&0x3ff)<<10|(low&0x3ff));
    return 2;
}
static unsigned text_write(unsigned kind,uint32_t v,uint8_t out[4]) { // units written, 0 when the form cannot hold it
    if (kind==TEXT8) {
        if (v<0x80) { out[0]=(uint8_t)v; return 1; }
        unsigned n=v<0x800?2:v<0x10000?3:4;
        for (unsigned i=n;--i;v>>=6) out[i]=(uint8_t)(0x80|(v&63));
        out[0]=(uint8_t)((0xf00u>>n)|v);
        return n;
    }
    if (kind==TEXT32) { out[0]=0; out[1]=(uint8_t)(v>>16); out[2]=(uint8_t)(v>>8); out[3]=(uint8_t)v; return 1; }
    if (v<0x10000) { out[0]=(uint8_t)(v>>8); out[1]=(uint8_t)v; return 1; }
    if (kind==TEXTUCS2) return 0;
    v-=0x10000;
    out[0]=(uint8_t)(0xd8|v>>18); out[1]=(uint8_t)(v>>10); out[2]=(uint8_t)(0xdc|(v>>8&3)); out[3]=(uint8_t)v;
    return 2;
}
static PpuStatus text_call(Ppu *c) {
    static const struct { uint16_t call; uint8_t from,to; } strings[]={
        {H_UTF8STOUTF16S,TEXT8,TEXT16},{H_UTF8STOUTF32S,TEXT8,TEXT32},{H_UTF8STOUCS2S,TEXT8,TEXTUCS2},{H_UTF16STOUTF8S,TEXT16,TEXT8},{H_UTF16STOUTF32S,TEXT16,TEXT32},{H_UTF16STOUCS2S,TEXT16,TEXTUCS2},
        {H_UTF32STOUTF8S,TEXT32,TEXT8},{H_UTF32STOUTF16S,TEXT32,TEXT16},{H_UTF32STOUCS2S,TEXT32,TEXTUCS2},{H_UCS2STOUTF8S,TEXTUCS2,TEXT8},{H_UCS2STOUTF16S,TEXTUCS2,TEXT16},{H_UCS2STOUTF32S,TEXTUCS2,TEXT32}},single[]={
        {H_UTF8TOUTF16,TEXT8,TEXT16},{H_UTF8TOUTF32,TEXT8,TEXT32},{H_UTF8TOUCS2,TEXT8,TEXTUCS2},{H_UTF16TOUTF8,TEXT16,TEXT8},{H_UTF16TOUTF32,TEXT16,TEXT32},{H_UTF16TOUCS2,TEXT16,TEXTUCS2},
        {H_UTF32TOUTF8,TEXT32,TEXT8},{H_UTF32TOUTF16,TEXT32,TEXT16},{H_UTF32TOUCS2,TEXT32,TEXTUCS2},{H_UCS2TOUTF8,TEXTUCS2,TEXT8},{H_UCS2TOUTF16,TEXTUCS2,TEXT16},{H_UCS2TOUTF32,TEXTUCS2,TEXT32}};
    uint64_t *g=c->gpr;
    uint32_t a=(uint32_t)g[3],b=(uint32_t)g[4],d=(uint32_t)g[5],e=(uint32_t)g[6],v=0;
    uint8_t unit[4];
    for (unsigned i=0;i<12;i++) if (single[i].call==g[11]) {
        unsigned from=single[i].from,to=single[i].to,used,made;
        if (from==TEXT8 || from==TEXT16) { // by address, up to the four bytes a character may take
            uint8_t raw[4]={0}; unsigned have=0;
            while (have<4 && ppu_at(c,(uint64_t)a+have,1)) { raw[have]=*ppu_at(c,(uint64_t)a+have,1); ++have; }
            used=text_read(from,raw,have/text_unit[from],&v);
        } else { uint8_t raw[4]={0}; if (from==TEXT32) for (unsigned k=0;k<4;k++) raw[k]=(uint8_t)(a>>(24-8*k)); else { raw[0]=(uint8_t)(a>>8); raw[1]=(uint8_t)a; } used=text_read(from,raw,1,&v); }
        if (!used || !(made=text_write(to,v,unit))) return reply(c,0);
        uint8_t *p=ppu_at(c,b,made*text_unit[to]);
        if (!p) return PPU_BAD_ADDRESS;
        memcpy(p,unit,made*text_unit[to]); ppu_dirty(c,b,made*text_unit[to]);
        if ((from==TEXT8 && to==TEXT16) || (from==TEXT16 && to==TEXT8)) { if (!pointer(c,d,4,4)) return PPU_BAD_ADDRESS; ppu_write32(c,d,made); }
        return reply(c,from==TEXT8 || from==TEXT16?used:made);
    }
    for (unsigned i=0;i<12;i++) if (strings[i].call==g[11]) { // source, its length, destination or null to measure, its room
        unsigned from=strings[i].from,to=strings[i].to;
        if (!pointer(c,b,4,4) || !pointer(c,e,4,4)) return PPU_BAD_ADDRESS;
        uint32_t n=get32(c,b),room=get32(c,e),at=0,len=0;
        if (!n) { ppu_write32(c,e,0); return reply(c,0); }
        const uint8_t *p=n<=0x10000000/text_unit[from]?ppu_at(c,a,(size_t)n*text_unit[from]):NULL;
        if (!p) return PPU_BAD_ADDRESS;
        while (at<n) {
            unsigned used=text_read(from,p+(size_t)at*text_unit[from],n-at,&v),made=used?text_write(to,v,unit):0;
            if (!made || (d && len+made>room)) { ppu_write32(c,b,n-at); ppu_write32(c,e,len); return reply(c,made?2:1); }
            if (d) {
                uint32_t bytes=made*text_unit[to];
                uint8_t *q=ppu_at(c,(uint64_t)d+(uint64_t)len*text_unit[to],bytes);
                if (!q) return PPU_BAD_ADDRESS;
                memcpy(q,unit,bytes); ppu_dirty(c,(uint64_t)d+(uint64_t)len*text_unit[to],bytes);
            }
            len+=made; at+=used;
        }
        ppu_write32(c,e,len);
        return reply(c,0);
    }
    return PPU_UNSUPPORTED;
}
static PpuStatus pool_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    MemoryPool *p=NULL;
    if (g[11]==H_SYS_MEMPOOL_CREATE) {
        uint64_t size=g[5],block=g[6],align=g[7]==0 || g[7]==2?4:g[7];
        uint32_t chunk=(uint32_t)g[4];
        if (!pointer(c,g[3],4,4)) return PPU_BAD_ADDRESS;
        if (!block || block>size || size>USER_MEMORY || align&(align-1) || chunk&7) return reply(c,E_INVAL);
        if (!ppu_at(c,chunk,1)) return reply(c,E_INVAL);
        for (unsigned i=0;i<POOLS && !p;i++) if (!s->pools[i].id) p=s->pools+i;
        uint32_t count=(uint32_t)(size/block),*free_list=p?malloc(count*sizeof *free_list):NULL;
        if (!free_list) return reply(c,E_AGAIN);
        for (uint32_t i=0;i<count;i++) free_list[i]=chunk+i*(uint32_t)block;
        *p=(MemoryPool){++s->serial,chunk,(uint32_t)size,(uint32_t)block,count,count,free_list};
        ppu_write32(c,g[3],p->id);
        return reply(c,0);
    }
    for (unsigned i=0;i<POOLS;i++) if (s->pools[i].id && s->pools[i].id==(uint32_t)g[3]) p=s->pools+i;
    switch (g[11]) {
    case H_SYS_MEMPOOL_DESTROY: if (p) { free(p->list); *p=(MemoryPool){0}; } return PPU_OK;
    case H_SYS_MEMPOOL_GET_COUNT: return reply(c,p?p->available:E_INVAL);
    case H_SYS_MEMPOOL_ALLOCATE_BLOCK: if (p && !p->available) return again(c,s); // fall through
    case H_SYS_MEMPOOL_TRY_ALLOCATE_BLOCK: return reply(c,p && p->available?p->list[--p->available]:0);
    case H_SYS_MEMPOOL_FREE_BLOCK: {
        uint32_t at=(uint32_t)g[4];
        if (!p || at<p->chunk || at-p->chunk>=p->size || (at-p->chunk)%p->block || p->available==p->count) return reply(c,E_INVAL);
        p->list[p->available++]=at;
        return reply(c,0);
    }
    }
    return PPU_UNSUPPORTED;
}
// One user, number 1, without a name on file: the console's own accounts are not read.
static const char user_name[]="PS3NX2",console_name[]="PS3NX2";
static int put_string(Ppu *c,uint32_t at,const char *v,uint32_t size) {
    uint8_t *p=ppu_at(c,at,size);
    if (!p) return 0;
    memset(p,0,size); memcpy(p,v,strlen(v)); ppu_dirty(c,at,size);
    return 1;
}
static PpuStatus user_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    uint32_t a=(uint32_t)g[3],b=(uint32_t)g[4],d=(uint32_t)g[5];
    switch (g[11]) {
    case H_CELLUSERINFOGETSTAT:
        if (a>99999999) return reply(c,0x8002c303u);
        if (a>1) return reply(c,0x8002c304u);
        if (b) { if (!pointer(c,b,68,4)) return PPU_BAD_ADDRESS; ppu_write32(c,b,1); put_string(c,b+4,user_name,64); }
        return reply(c,0);
    case H_CELLUSERINFOGETLIST:
        if (!a && (b || !d)) return reply(c,0x8002c303u);
        if ((a && !pointer(c,a,4,4)) || (b && !pointer(c,b,64,4)) || (d && !pointer(c,d,4,4))) return PPU_BAD_ADDRESS;
        if (a) ppu_write32(c,a,1);
        if (b) for (unsigned i=0;i<16;i++) ppu_write32(c,b+4*i,i==0);
        if (d) ppu_write32(c,d,1);
        return reply(c,0);
    case H_CELLSYSUTILGETSYSTEMPARAMSTRING: {
        uint32_t size=a==0x113?0x80:a==0x131?0x40:0;
        if (!b || !size) return reply(c,0x8002b102u);
        if (d!=size) return reply(c,0x8002b103u);
        return put_string(c,b,a==0x113?console_name:user_name,size)?reply(c,0):PPU_BAD_ADDRESS;
    }
    // No music plays behind a title here. The permission is kept, the player is always stopped.
    case H_CELLSYSUTILENABLEBGMPLAYBACK: case H_CELLSYSUTILDISABLEBGMPLAYBACK: s->music_allowed=g[11]==H_CELLSYSUTILENABLEBGMPLAYBACK; return reply(c,0);
    case H_CELLSYSUTILENABLEBGMPLAYBACKEX: case H_CELLSYSUTILDISABLEBGMPLAYBACKEX: case H_CELLSYSUTILSETBGMPLAYBACKEXTRAPARAM:
        if (!pointer(c,a,16,4)) return reply(c,0x8002d301u);
        for (unsigned i=0;i<4;i++) { int32_t v=(int32_t)get32(c,a+4*i); if (v<-1 || v>60000) return reply(c,0x8002d301u); }
        if (g[11]!=H_CELLSYSUTILSETBGMPLAYBACKEXTRAPARAM) s->music_allowed=g[11]==H_CELLSYSUTILENABLEBGMPLAYBACKEX;
        return reply(c,0);
    case H_CELLSYSUTILGETBGMPLAYBACKSTATUS: case H_CELLSYSUTILGETBGMPLAYBACKSTATUS2: {
        int second=g[11]==H_CELLSYSUTILGETBGMPLAYBACKSTATUS2; uint32_t size=second?8:32;
        if (!a) return reply(c,second?0x8002d301u:0x8002b101u);
        uint8_t *p=ppu_at(c,a,size);
        if (!p) return PPU_BAD_ADDRESS;
        memset(p,0,size); p[0]=1; if (!second) p[1]=!s->music_allowed;
        ppu_dirty(c,a,size);
        return reply(c,0);
    }
    }
    return PPU_UNSUPPORTED;
}
