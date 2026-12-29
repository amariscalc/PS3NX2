// SPDX-License-Identifier: MIT
#include "loader.h"
#include "guest_io.h"
#include <stdlib.h>
#include <string.h>

static uint64_t be(const uint8_t *p,unsigned n) { uint64_t v=0; while (n--) v=v<<8|*p++; return v; }
static int within(uint64_t off,uint64_t len,uint64_t limit) { return off<=limit && len<=limit-off; }
typedef struct { const char *module; uint32_t nid; unsigned call; const char *name; HleLevel level; } HleEntry;
static const HleEntry hle[]={
#define HLE(module,nid,call,name,level) {module,nid,call,name,level},
#include "hle_table.inc"
#undef HLE
};
// Functions the registry can name but not run. A module row has no function name.
typedef struct { uint32_t nid; const char *name; HleLevel level; } KnownName;
static const KnownName known[]={
#define MODULE(name) {0,name,HLE_COMPLETE},
#define NAME(nid,name,level) {nid,name,level},
#include "hle_names.inc"
#undef MODULE
#undef NAME
};
static const HleEntry *find_entry(const char *module,uint32_t nid) {
    for (unsigned i=0;i<sizeof hle/sizeof *hle;i++) if (hle[i].nid==nid && !strcmp(hle[i].module,module)) return hle+i;
    return NULL;
}
unsigned hle_find(const char *module,uint32_t nid) { const HleEntry *e=find_entry(module,nid); return e?e->call:0; }
HleLevel hle_level(const char *module,uint32_t nid,const char **name) {
    const HleEntry *e=find_entry(module,nid);
    if (e) { if (name) *name=e->name; return e->level; }
    const char *current="";
    for (unsigned i=0;i<sizeof known/sizeof *known;i++) {
        if (known[i].level==HLE_COMPLETE) current=known[i].name;
        else if (known[i].nid==nid && !strcmp(current,module)) { if (name) *name=known[i].name; return known[i].level; }
    }
    if (name) *name=NULL;
    return HLE_UNKNOWN;
}
const char *hle_name(const char *module,uint32_t nid) { const char *n; hle_level(module,nid,&n); return n; }
const char *hle_call_name(unsigned call) {
    for (unsigned i=0;i<sizeof hle/sizeof *hle;i++) if (hle[i].call==call) return hle[i].name;
    return NULL;
}
static uint32_t word(const Ppu *m,uint32_t a) { uint32_t v=0; ppu_read32(m,a,&v); return v; }
static int text(const Ppu *m,uint32_t a,char *out,size_t cap) {
    size_t i=0;
    for (;i+1<cap;i++) {
        const uint8_t *p=ppu_at(m,(uint64_t)a+i,1);
        if (!p) return 0;
        if (!*p) break;
        out[i]=*p>=32 && *p<127?(char)*p:'?';
    }
    out[i]=0;
    return i+1<cap;
}
static int copy_in(Ppu *m,uint32_t to,const uint8_t *from,size_t n) {
    while (n) {
        size_t part=65536-(to&65535);
        if (part>n) part=n;
        uint8_t *p=ppu_at(m,to,part);
        if (!p) return 0;
        memcpy(p,from,part);
        ppu_dirty(m,to,part);
        to+=(uint32_t)part;
        from+=part;
        n-=part;
    }
    return 1;
}
static void *grow(void *list,unsigned count,size_t item) { // capacity doubles at powers of two
    return count&(count-1)?list:realloc(list,(count?2*(size_t)count:1)*item);
}

// Relocation arithmetic shared by PRX tables and variable references.
static int relocate(Ppu *m,uint32_t type,uint32_t at,uint64_t value) {
    uint8_t *p=ppu_at(m,at,type==38 || type==44?8:type==1 || type==10 || type==11?4:2);
    if (!p) return 0;
    uint64_t rel=value-at;
    uint32_t old;
    switch (type) {
    case 1: for (unsigned i=0;i<4;i++) p[i]=(uint8_t)(value>>(24-8*i)); break;
    case 4: p[0]=(uint8_t)(value>>8); p[1]=(uint8_t)value; break;
    case 5: p[0]=(uint8_t)(value>>24); p[1]=(uint8_t)(value>>16); break;
    case 6: value+=0x8000; p[0]=(uint8_t)(value>>24); p[1]=(uint8_t)(value>>16); break;
    case 57: p[0]=(uint8_t)(value>>8); p[1]=(uint8_t)((value&0xfc)|(p[1]&3)); break;
    case 10: case 11: {
        uint32_t mask=type==10?0x03fffffcu:0xfffcu;
        int64_t reach=(int64_t)rel;
        if ((rel&3) || reach>=(type==10?0x2000000:0x8000) || reach< -(type==10?0x2000000:0x8000)) return 0;
        old=(uint32_t)be(p,4);
        old=(old&~mask)|((uint32_t)rel&mask);
        for (unsigned i=0;i<4;i++) p[i]=(uint8_t)(old>>(24-8*i));
        break;
    }
    case 38: case 44:
        if (type==44) value=rel;
        for (unsigned i=0;i<8;i++) p[i]=(uint8_t)(value>>(56-8*i));
        break;
    default: return 0;
    }
    ppu_dirty(m,at,type==38 || type==44?8:4);
    return 1;
}
// Table of {type, address, addend}, terminated by type 0.
static int patch_references(Ppu *m,uint32_t table,uint32_t target) {
    for (unsigned i=0;i<65536;i++,table+=12) {
        if (!ppu_at(m,table,12)) return 0;
        uint32_t type=word(m,table);
        if (!type) return 1;
        if (!relocate(m,type,word(m,table+4),target+word(m,table+8))) return 0;
    }
    return 0;
}

static uint32_t veneer(Ppu *m,Linker *l,unsigned call) {
    if (l->veneers>=VENEER_SIZE/VENEER_BYTES) return 0;
    uint32_t at=VENEER_BASE+l->veneers++*VENEER_BYTES;
    ppu_write32(m,at,at+8);
    ppu_write32(m,at+4,l->toc);
    ppu_write32(m,at+8,0x39600000u|call); // li r11,call
    ppu_write32(m,at+12,0x44000002u);     // sc
    ppu_write32(m,at+16,0x4e800020u);     // blr
    return at;
}
static const PrxExport *find_export(const Linker *l,const char *module,uint32_t nid,int variable) {
    for (unsigned i=l->export_count;i--;) {
        const PrxExport *e=l->exports+i;
        if (e->nid==nid && e->variable==variable && e->address && !strcmp(e->module,module)) return e;
    }
    return NULL;
}
// Guest modules first, then host implementations, then a trap that names the missing function.
static int bind_import(Ppu *m,Linker *l,PrxImport *i) {
    const PrxExport *e=find_export(l,i->module,i->nid,i->variable);
    if (i->variable) {
        i->resolved=e!=NULL;
        return !e || patch_references(m,i->slot,e->address);
    }
    uint32_t target;
    if (e) { target=e->address; i->resolved=1; }
    else {
        unsigned call=hle_find(i->module,i->nid);
        i->resolved=call!=0;
        if (!call) {
            unsigned k=0;
            while (k<l->trap_count && (l->traps[k].nid!=i->nid || strcmp(l->traps[k].module,i->module))) k++;
            if (k==l->trap_count) {
                if (k==PRX_TRAPS) return 0;
                void *list=grow(l->traps,k,sizeof *l->traps);
                if (!list) return 0;
                l->traps=list;
                memcpy(l->traps[k].module,i->module,sizeof i->module);
                l->traps[k].nid=i->nid;
                ++l->trap_count;
            }
            call=PRX_TRAP+k;
        }
        target=veneer(m,l,call);
        if (!target) return 0;
    }
    return ppu_write32(m,i->slot,target)==PPU_OK;
}
static void count_variables(Linker *l) {
    l->unresolved_variables=0;
    for (unsigned i=0;i<l->import_count;i++)
        l->unresolved_variables+=l->imports[i].slot && l->imports[i].variable && !l->imports[i].resolved;
}
int loader_link_exports(Ppu *m,Linker *l,uint32_t start,uint32_t end,unsigned owner,PrxModule *special) {
    if (end<start || end-start>1024*1024) return 0;
    for (uint32_t at=start;at<end;) {
        const uint8_t *p=ppu_at(m,at,28);
        if (!p) return 0;
        unsigned step=p[0]?p[0]:44,attr=(unsigned)be(p+4,2),funcs=(unsigned)be(p+6,2),vars=(unsigned)be(p+8,2);
        uint32_t name=(uint32_t)be(p+16,4),nids=(uint32_t)be(p+20,4),addrs=(uint32_t)be(p+24,4);
        if (step<28 || (funcs+vars && (!ppu_at(m,nids,4*(funcs+vars)) || !ppu_at(m,addrs,4*(funcs+vars))))) return 0;
        at+=step;
        if (!(attr&1)) {
            // Management entries: module_start and module_stop.
            if (special && attr&0x8000) for (unsigned i=0;i<funcs;i++) {
                uint32_t id=word(m,nids+4*i),a=word(m,addrs+4*i);
                if (id==0xbc9a0086u) special->start=a;
                if (id==0xab779874u) special->stop=a;
            }
            continue;
        }
        PrxExport e={.owner=owner};
        if (!text(m,name,e.module,sizeof e.module)) return 0;
        for (unsigned i=0;i<funcs+vars;i++) {
            e.nid=word(m,nids+4*i);
            e.address=word(m,addrs+4*i);
            e.variable=i>=funcs;
            void *list=grow(l->exports,l->export_count,sizeof e);
            if (!list) return 0;
            l->exports=list;
            l->exports[l->export_count++]=e;
            for (unsigned j=0;j<l->import_count;j++) {
                PrxImport *in=l->imports+j;
                if (in->slot && in->nid==e.nid && in->variable==e.variable && !strcmp(in->module,e.module) &&
                    !bind_import(m,l,in)) return 0;
            }
        }
    }
    count_variables(l);
    return 1;
}
int loader_link_imports(Ppu *m,Linker *l,uint32_t start,uint32_t end,unsigned owner) {
    if (end<start || end-start>1024*1024) return 0;
    for (uint32_t at=start;at<end;) {
        const uint8_t *p=ppu_at(m,at,28);
        if (!p) return 0;
        unsigned step=p[0]?p[0]:44,funcs=(unsigned)be(p+6,2),vars=(unsigned)be(p+8,2),tls=(unsigned)be(p+10,2);
        if (step<28 || tls || (vars && step<36) || (vars && !ppu_at(m,at,36))) return 0;
        uint32_t name=(uint32_t)be(p+16,4),list[2][2]={{(uint32_t)be(p+20,4),(uint32_t)be(p+24,4)},{0,0}};
        if (vars) { list[1][0]=(uint32_t)be(p+28,4); list[1][1]=(uint32_t)be(p+32,4); }
        PrxImport in={.owner=owner};
        if ((funcs || vars) && !text(m,name,in.module,sizeof in.module)) return 0;
        for (unsigned kind=0;kind<2;kind++) {
            unsigned count=kind?vars:funcs;
            if (count && (!ppu_at(m,list[kind][0],4*count) || !ppu_at(m,list[kind][1],4*count))) return 0;
            for (unsigned i=0;i<count;i++) {
                in.variable=(int)kind;
                in.nid=word(m,list[kind][0]+4*i);
                in.slot=kind?word(m,list[kind][1]+4*i):list[kind][1]+4*i;
                if (!in.slot || (in.slot&3)) return 0;
                for (unsigned j=0;!kind && j<l->import_count;j++) if (l->imports[j].slot==in.slot) return 0;
                void *grown=grow(l->imports,l->import_count,sizeof in);
                if (!grown) return 0;
                l->imports=grown;
                l->imports[l->import_count]=in;
                if (!bind_import(m,l,l->imports+l->import_count++)) return 0;
                if (kind) ++l->variable_imports; else ++l->function_imports;
            }
        }
        at+=step;
    }
    count_variables(l);
    return 1;
}
void loader_release(Linker *l) {
    free(l->exports);
    free(l->imports);
    free(l->traps);
}

const char *loader_exec(Ppu *m,const uint8_t *f,size_t n,ExecImage *out,Linker *l) {
    ElfLayout layout;
    Elf64Status rc=elf64_layout(f,n,&layout);
    if (rc!=ELF64_OK) return rc==ELF64_RANGE?"Segment or entry outside guest memory":
        rc==ELF64_FORMAT?"Bad PPC64 ELF or entry descriptor":"Requires static PPC64 ELF (no dynamic segments)";
    *out=(ExecImage){.priority=1001,.stack_size=1024*1024,.malloc_page=1024*1024};
    const uint8_t *ph=f+be(f+32,8);
    unsigned count=(unsigned)be(f+56,2);
    // Collect the pages of every segment first. Neighbours then share one host
    // block, so guest buffers may span them.
    uint8_t needed[(ELF_IMAGE_LIMIT>>16)+1]={0};
    for (unsigned i=0;i<count;i++) {
        const uint8_t *p=ph+56*i;
        uint64_t a=be(p+16,8),size=be(p+40,8);
        if (be(p,4)!=1 || !size) continue;
        memset(needed+(a>>16),1,(size_t)(((a+size-1)>>16)-(a>>16)+1));
        ++out->segments;
        if (a+size>out->image_end) out->image_end=(uint32_t)(a+size);
    }
    for (uint32_t page=0;page<ELF_IMAGE_LIMIT>>16;page++) {
        uint32_t first=page;
        while (needed[page]) ++page;
        if (page==first) continue;
        if (!guest_map_add(m->map,first<<16,(page-first)<<16)) return "Insufficient memory for guest image";
        out->committed+=(page-first)<<16;
    }
    for (unsigned i=0;i<count;i++) {
        const uint8_t *p=ph+56*i;
        if (be(p,4)==1 && be(p+40,8) && !copy_in(m,(uint32_t)be(p+16,8),f+be(p+8,8),(size_t)be(p+32,8)))
            return "Segment copy failed";
    }
    out->entry_descriptor=(uint32_t)be(f+24,8);
    out->entry=layout.entry;
    out->toc=layout.toc;
    for (unsigned i=0;i<count;i++) {
        const uint8_t *p=ph+56*i;
        uint32_t type=(uint32_t)be(p,4),a=(uint32_t)be(p+16,8);
        uint64_t size=be(p+32,8);
        if (type==7) {
            out->tls_address=a;
            out->tls_file=(uint32_t)size;
            out->tls_size=(uint32_t)be(p+40,8);
            // The initializer must be readable by the guest runtime.
            if (size && !ppu_at(m,a,(size_t)size)) return "TLS initializer outside loaded segments";
        } else if (type==0x60000001 && size>=32 && within(be(p+8,8),32,n)) {
            const uint8_t *q=f+be(p+8,8);
            if (be(q+4,4)!=0x13bcc5f6) return "Bad process parameter segment";
            out->sdk=(uint32_t)be(q+12,4);
            out->priority=(uint32_t)be(q+16,4);
            uint32_t s=(uint32_t)be(q+20,4);
            static const uint16_t kib[]={0,32,64,96,128,256,512,1024}; // codes 0x10 to 0x70
            if (s>=0x10 && s<=0x70 && !(s&15)) out->stack_size=kib[s>>4]*1024u;
            else out->stack_size=s<65536?65536:s>1024*1024?1024*1024:(s+4095)&~4095u;
            if (be(q+24,4)) out->malloc_page=(uint32_t)be(q+24,4);
        } else if (type==0x60000002 && size) {
            const uint8_t *q=ppu_at(m,a,32);
            if (!q || size<32 || be(q+4,4)!=0x1b434cec) return "Invalid PRX import table";
            uint32_t range[4];
            for (unsigned k=0;k<4;k++) range[k]=(uint32_t)be(q+16+4*k,4);
            if (!loader_link_exports(m,l,range[0],range[1],0,NULL)) return "Invalid PRX export table";
            if (!loader_link_imports(m,l,range[2],range[3],0)) return "Invalid or unsupported PRX bindings";
        }
    }
    return NULL;
}

const char *loader_prx(Ppu *m,Linker *l,const uint8_t *f,size_t n,const char *path,
                       uint32_t low,uint32_t high,PrxModule **result) {
    if (n<64 || memcmp(f,"\177ELF\2\2\1",7) || be(f+18,2)!=21 || be(f+16,2)!=0xffa4 || be(f+54,2)!=56) return "Not a PRX module";
    uint64_t table=be(f+32,8);
    unsigned count=(unsigned)be(f+56,2);
    if (!count || count>32 || !within(table,56u*count,n)) return "Bad PRX program table";
    PrxModule *mod=NULL;
    for (unsigned i=0;i<MODULES && !mod;i++) if (l->modules[i].state==MODULE_FREE) mod=l->modules+i;
    if (!mod) return "Too many PRX modules";
    memset(mod,0,sizeof *mod);
    const char *error="Bad PRX segment";
    const uint8_t *ph=f+table;
    // RPCS3 numbers segments by PT_LOAD order, including empty ones.
    for (unsigned i=0;i<count;i++) {
        const uint8_t *p=ph+56*i;
        if (be(p,4)!=1) continue;
        uint64_t off=be(p+8,8),file=be(p+32,8),size=be(p+40,8);
        if (mod->segments==8 || file>size || size>64*1024*1024 || !within(off,file,n)) goto fail;
        unsigned k=mod->segments++;
        if (!size) continue;
        uint32_t bytes=(uint32_t)((size+65535)&~UINT64_C(65535)),base=guest_map_reserve(m->map,low,high,bytes,65536);
        if (!base || !guest_map_add(m->map,base,bytes)) { error="Insufficient memory for PRX"; goto fail; }
        mod->segment[k]=base;
        mod->size[k]=(uint32_t)size;
        copy_in(m,base,f+off,(size_t)file);
    }
    if (!mod->segments || !mod->segment[0]) goto fail;
    for (unsigned i=0;i<count;i++) {
        const uint8_t *p=ph+56*i;
        if (be(p,4)!=0x700000a4) continue;
        uint64_t off=be(p+8,8),size=be(p+32,8);
        error="Bad PRX relocation";
        if (size%24 || !within(off,size,n)) goto fail;
        for (const uint8_t *r=f+off,*end=r+size;r<end;r+=24) {
            uint64_t at=be(r,8);
            unsigned value=r[10],target=r[11];
            if (target>=mod->segments || !mod->segment[target] || at>=mod->size[target] ||
                (value!=255 && (value>=mod->segments || !mod->segment[value]))) goto fail;
            uint64_t data=(value==255?0:mod->segment[value])+be(r+16,8);
            if (!relocate(m,(uint32_t)be(r+12,4),mod->segment[target]+(uint32_t)at,data)) goto fail;
        }
    }
    uint32_t info=mod->segment[0]+(uint32_t)(be(ph+24,8)-be(ph+8,8));
    error="Bad PRX library information";
    if (!ppu_at(m,info,52)) goto fail;
    char name[29]={0};
    text(m,info+4,name,sizeof name);
    strcpy(mod->name,name);
    if (path) { strncpy(mod->path,path,sizeof mod->path-1); }
    mod->toc=word(m,info+32);
    mod->id=0x23000000u+(++l->serial);
    mod->state=MODULE_LOADED;
    unsigned owner=mod->id;
    error="Invalid PRX linkage tables";
    // Library exports become visible when the module starts. Collect the entry points now.
    if (!loader_link_exports(m,l,0,0,owner,mod)) goto fail;
    uint32_t es=word(m,info+36),ee=word(m,info+40);
    if (ee<es || !loader_link_imports(m,l,word(m,info+44),word(m,info+48),owner) ||
        !loader_link_exports(m,l,es,ee,owner,mod)) goto fail;
    *result=mod;
    return NULL;
fail:
    mod->id=mod->id?mod->id:UINT32_MAX;
    loader_unload(m,l,mod);
    return error;
}
int loader_unload(Ppu *m,Linker *l,PrxModule *mod) {
    unsigned owner=mod->id;
    for (unsigned i=0;i<l->export_count;i++) if (l->exports[i].owner==owner) l->exports[i].address=0;
    for (unsigned i=0;i<l->import_count;i++) if (l->imports[i].owner==owner) l->imports[i].slot=0;
    for (unsigned i=0;i<mod->segments;i++) if (mod->segment[i]) guest_map_remove(m->map,mod->segment[i]);
    // Remaining importers fall back to the host implementation or to a named trap.
    for (unsigned i=0;i<l->import_count;i++) {
        PrxImport *in=l->imports+i;
        if (in->slot && in->resolved && !in->variable && !find_export(l,in->module,in->nid,0)) bind_import(m,l,in);
    }
    mod->state=MODULE_FREE;
    return 1;
}
