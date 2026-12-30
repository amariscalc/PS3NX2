// SPDX-License-Identifier: GPL-2.0-only
// SPURS job chains. Structures, opcodes and error codes follow RPCS3's cellSpurs.h.
// The job manager runs on the host: it reads the command list of the title, loads
// each job with its input buffers into the local store of a free SPU and starts it.
// Jobs are real SPU programs. The local store layout below is this module's own.
enum { WORK_TASKSET=0x200, WORK_JOBS=0x300 };        // workload kind, in the policy module field
enum { JC_PC=0, JC_LINK=8, JC_HALTED=0x23, JC_AUTO=0x24, JC_VERSION=0x2d, JC_FIXED=0x2c, JC_URGENT=0x30, JC_GRAB=0x70, JC_SIZE=0x72, JC_WID=0x74, JC_SPURS=0x78,
       JC_ERROR=0x80, JC_CAUSE=0x88, JC_HANDLER=0x98, JC_BYTES=0x110, JC_READY=0xb0, JC_DEPTH=0xb1 }; // the last two are private to this module
enum { JOB_AGAIN=0x80410a01u, JOB_INVAL, JOB_PERM=0x80410a09u, JOB_BUSY, JOB_DESCRIPTOR, JOB_STAT=0x80410a0fu, JOB_ALIGN, JOB_NULL, JOB_MEMORY_SIZE=0x80410a17u, JOB_UNKNOWN,
       JOB_LIST_ALIGN, JOB_JOB_ALIGN, JOB_CALLS, JOB_ABORT, JOB_DMA_ELEMENT, JOB_CACHES, JOB_BINARY };
enum { JOB_CONTEXT=0x4a80, JOB_COPY=0x4b00, JOB_PROGRAM=0x5000, JOB_RETURN=0xa90, JOB_STOP=0x3ff1, JOB_TOP=0x3ffd0 };
static uint64_t load64(Ppu *c,uint32_t a) { return (uint64_t)get32(c,a)<<32|get32(c,(uint64_t)a+4); }
static unsigned load16(Ppu *c,uint32_t a) { return ts8(c,a)<<8|ts8(c,a+1); }
static void job_error(Ppu *c,Spurs *o,uint32_t chain,uint32_t code,uint64_t cause) { // the chain halts, the title asks with GetError
    ppu_write32(c,chain+JC_ERROR,code); put64(c,chain+JC_CAUSE,cause);
    set8(c,chain+JC_HALTED,1);
    ++o->session->report->job_errors;
}
static unsigned contention(const Spurs *,uint32_t);
static PpuStatus again(Ppu *,Session *);
// Reads the next command without consuming it. 0: nothing can start now.
static int job_ready(Ppu *c,Spurs *o,uint32_t wid,uint32_t chain) {
    if (!ts8(c,chain+JC_READY) || ts8(c,chain+JC_HALTED)) return 0;
    if (o->job[wid].left) return 1;
    for (unsigned i=0;i<4;i++) if (load64(c,chain+JC_URGENT+8*i)) return 1;
    uint32_t pc=get32(c,chain+JC_PC+4);
    if (pc&7 || !ppu_at(c,pc,8)) return 1; // reports the error
    uint64_t cmd=load64(c,pc);
    if (cmd==(UINT64_C(0x800000000)|18)) return 0; // waits until the title replaces the command
    if ((cmd&7)==2 || (cmd&7)==5) return !contention(o,wid);
    if ((cmd&0x7f)==15) return get32(c,(uint32_t)cmd&~127u)==0;
    return 1;
}
static uint32_t load_job(Ppu *c,Spurs *o,SpursSpu *p,uint32_t chain,uint32_t job,uint64_t *cause) {
    Spu *spu=p->spu;
    uint32_t size=load16(c,chain+JC_SIZE);
    if (!size) size=256;
    *cause=job;
    if (job&(size==64?63:127)) return JOB_JOB_ALIGN;
    if (size>1024 || !ppu_at(c,job,size)) return JOB_DESCRIPTOR;
    uint32_t binary=get32(c,job+4),bytes=16*load16(c,job+8),list=load16(c,job+10),high=get32(c,job+12),both=get32(c,job+16),in=get32(c,job+20),out=get32(c,job+24);
    uint32_t stack=16*load16(c,job+28),scratch=16*load16(c,job+30),cached=get32(c,job+36);
    if (get32(c,job) || !binary || binary&15 || !bytes || !ppu_at(c,binary,bytes)) return JOB_BINARY;
    if (list&7 || cached&7 || 48+list+cached>size) return JOB_DESCRIPTOR;
    if (cached>32) return JOB_CACHES;
    if (high || get32(c,job+32)) return JOB_DMA_ELEMENT; // user memory ends below 4 GiB
    uint32_t used=0,cache_bytes=0;
    for (uint32_t i=0;i<list+cached;i+=8) {
        uint32_t n=get32(c,job+48+i)&0x7fff,ea=get32(c,job+48+i+4);
        if (n>16384 || n&15 || ea&15 || (n && !ppu_at(c,ea,n))) return JOB_DMA_ELEMENT;
        if (i<list) used+=n; else cache_bytes+=(n+127)&~127u;
    }
    if (used>in) return JOB_DESCRIPTOR;
    if (!stack) stack=8192;
    uint32_t at=(JOB_PROGRAM+bytes+127)&~127u,io=at,cache,output,buffer;
    at+=(in+127)&~127u; cache=at;
    at+=cache_bytes; output=at;
    if (!both) at+=(out+127)&~127u;
    buffer=at; at+=scratch;
    if (in>SPU_LS || out>SPU_LS || at+stack>JOB_TOP) return JOB_MEMORY_SIZE;
    // Everything a job could have left behind goes away, results must not depend on it.
    clear_ls(spu,JOB_CONTEXT);
    spu_ls_write(spu,JOB_COPY,ppu_at(c,job,size),size);
    spu_ls_write(spu,JOB_PROGRAM,ppu_at(c,binary,bytes),bytes);
    uint32_t to=io,caches[4]={0},count=0;
    for (uint32_t i=0;i<list+cached;i+=8) {
        uint32_t n=get32(c,job+48+i)&0x7fff,ea=get32(c,job+48+i+4);
        if (i==list) to=cache;
        if (i>=list) caches[count++]=n?to:0;
        if (n) spu_ls_write(spu,to,ppu_at(c,ea,n),n);
        to+=i<list?n:(n+127)&~127u;
    }
    // CellSpursJobContext2
    ls32(spu,JOB_CONTEXT,in?io:0);
    for (unsigned i=0;i<4;i++) ls32(spu,JOB_CONTEXT+4+4*i,caches[i]);
    ls32(spu,JOB_CONTEXT+20,(list/8)<<16|count);
    ls32(spu,JOB_CONTEXT+24,!both && out?output:0); ls32(spu,JOB_CONTEXT+28,scratch?buffer:0);
    ls32(spu,JOB_CONTEXT+32,ts8(c,chain+0x2a)); ls32(spu,JOB_CONTEXT+36,0);
    ls32(spu,JOB_CONTEXT+40,0); ls32(spu,JOB_CONTEXT+44,job);
    ls32(spu,0x1c4,o->address); ls32(spu,0x1c8,(uint32_t)(p-o->spu)); ls32(spu,0x1cc,31); ls32(spu,0x1dc,p->wid);
    ls32(spu,JOB_RETURN,JOB_STOP);
    memset(spu->r,0,sizeof spu->r);
    spu->r[0][0]=JOB_RETURN; spu->r[1][0]=JOB_TOP; spu->r[3][0]=JOB_CONTEXT; spu->r[4][0]=JOB_COPY;
    spu->pc=JOB_PROGRAM;
    spu->state=SPU_RUNNING;
    spu->deferred=spu->fault=spu->passes=0;
    p->active=1; p->taskset=chain; p->task=job;
    GuestReport *r=o->session->report;
    ++r->jobs; r->job_input+=used+cache_bytes;
    return 0;
}
// Executes commands until a job starts on p or the chain has to wait.
static void job_advance(Ppu *c,Spurs *o,SpursSpu *p,uint32_t wid,uint32_t chain) {
    uint32_t error=0; uint64_t cause=0;
    p->wid=wid;
    for (unsigned budget=0;budget<256 && !error;budget++) {
        if (!job_ready(c,o,wid,chain)) return;
        if (o->job[wid].left) { // inside a job list
            uint32_t job=o->job[wid].next;
            --o->job[wid].left; o->job[wid].next+=o->job[wid].size;
            error=load_job(c,o,p,chain,job,&cause);
            if (!error) return;
            break;
        }
        uint32_t pc=get32(c,chain+JC_PC+4),next=pc+8;
        uint64_t cmd=0;
        int urgent=0;
        for (unsigned i=0;i<4 && !cmd;i++) if ((cmd=load64(c,chain+JC_URGENT+8*i))) { put64(c,chain+JC_URGENT+8*i,0); urgent=1; next=pc; }
        cause=pc;
        if (!cmd) { if (pc&7 || !ppu_at(c,pc,8)) { error=JOB_ALIGN; break; } cmd=load64(c,pc); }
        uint32_t ea=(uint32_t)cmd&~7u;
        unsigned depth=ts8(c,chain+JC_DEPTH);
        ++o->session->report->job_commands;
        switch (cmd&7) {
        case 0: // a job, or nothing
            if (!cmd) break;
            put64(c,chain+JC_PC,next);
            error=load_job(c,o,p,chain,(uint32_t)cmd,&cause);
            if (!error) return;
            break;
        case 1: next=ea; break;                      // RESET_PC
        case 2: if (cmd&8) error=JOB_UNKNOWN; break; // SYNC, LWSYNC: job_ready waited. Labels are not known here
        case 3: next=ea; break;                      // NEXT
        case 4:                                      // CALL, three levels
            if (depth==3) { error=JOB_CALLS; break; }
            put64(c,chain+JC_LINK+8*depth,next); set8(c,chain+JC_DEPTH,depth+1);
            next=ea; break;
        case 5: break;                               // FLUSH
        case 6:                                      // JOBLIST: count, stride, address
            if (ea&15 || !ppu_at(c,ea,16)) { error=JOB_LIST_ALIGN; break; }
            o->job[wid].left=get32(c,ea); o->job[wid].size=get32(c,ea+4); o->job[wid].next=get32(c,ea+12);
            break;
        case 7: switch (cmd>>3&15) {
            case 0: error=JOB_ABORT; break;
            case 1: { uint32_t guard=(uint32_t)cmd&~127u; if (get32(c,guard+0x20)) ppu_write32(c,guard,get32(c,guard+4)); break; }
            case 14: if (!depth) { error=JOB_UNKNOWN; break; } next=get32(c,chain+JC_LINK+8*(depth-1)+4); set8(c,chain+JC_DEPTH,depth-1); break;
            case 15: next=pc; set8(c,chain+JC_READY,0); break; // END, runs again when the title kicks it
            default: error=JOB_UNKNOWN;
            }
        }
        (void)urgent;
        if (!error) put64(c,chain+JC_PC,next);
    }
    if (error) job_error(c,o,chain,error,cause);
}
static uint32_t check_chain(Ppu *c,uint32_t entry,uint32_t size,uint32_t grab,uint32_t priority,uint32_t tag1,uint32_t tag2,uint32_t most) {
    if (!entry) return JOB_NULL;
    if (entry&7) return JOB_ALIGN;
    if (!grab || grab>16 || tag1>31 || tag2>31 || (size%128 && size!=64)) return JOB_INVAL;
    for (unsigned i=0;i<8;i++) if (ts8(c,priority+i)>15) return JOB_INVAL;
    if (most && (most<256 || most>1024 || most%128)) return JOB_INVAL;
    return 0;
}
static uint32_t create_chain(Ppu *c,Session *s,uint32_t at,uint32_t chain,uint32_t entry,uint32_t size,uint32_t grab,uint32_t priority,uint32_t most,uint32_t tag1,uint32_t tag2,uint32_t version) {
    if (!at || !chain) return JOB_NULL;
    if ((at|chain)&127 || !ppu_at(c,chain,JC_BYTES)) return JOB_ALIGN;
    Spurs *o=find_spurs(s,at);
    if (!o) return JOB_STAT;
    uint32_t enabled=get32(c,at+WS_ENABLED),wid=0;
    while (wid<16 && enabled>>(31-wid)&1) ++wid;
    if (wid==16) return JOB_AGAIN;
    memset(ppu_at(c,chain,JC_BYTES),0,JC_BYTES);
    ppu_dirty(c,chain,JC_BYTES);
    put64(c,chain+JC_PC,entry); put64(c,chain+JC_SPURS,at); ppu_write32(c,chain+JC_WID,wid);
    ppu_write32(c,chain+JC_GRAB,grab<<16|size);
    set8(c,chain+0x2a,tag1); set8(c,chain+0x2b,tag2); set8(c,chain+JC_VERSION,version);
    uint32_t info=at+WS_INFO+32*wid;
    put64(c,info,WORK_JOBS); put64(c,info+8,chain); ppu_write32(c,info+16,0);
    for (unsigned i=0;i<8;i++) set8(c,info+0x18+i,ts8(c,priority+i));
    set8(c,at+0x50+wid,!most || most>8?8:most); set8(c,at+WS_STATUS+wid,0);
    ppu_write32(c,at+WS_ENABLED,enabled|1u<<(31-wid));
    set8(c,at+WS_STATE+wid,2);
    memset(&o->job[wid],0,sizeof o->job[wid]);
    ++s->report->job_chains;
    return 0;
}
static PpuStatus kick_chain(Ppu *c,uint32_t chain,int run) {
    if (get32(c,chain+JC_WID)>15) return reply(c,JOB_INVAL);
    if ((ts8(c,chain+JC_VERSION)>1)!=run) return reply(c,JOB_PERM);
    set8(c,chain+JC_READY,1);
    return reply(c,0);
}
static PpuStatus jobs_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    uint32_t a=(uint32_t)g[3],b=(uint32_t)g[4],d=(uint32_t)g[5],id=(uint32_t)g[11];
    // Stack arguments of functions with more than eight parameters
    #define STACKED(n) get32(c,(uint32_t)g[1]+112+8*(n)+4)
    switch (id) {
    case H_CELLSPURSJOBCHAINATTRIBUTEINITIALIZE: {
        // jm revision, sdk, attribute, entry, descriptor size, grab, priorities, contention | auto, tag1, tag2, fixed, most, initial
        uint32_t e=d,priority=(uint32_t)g[9];
        if (!e || !pointer(c,priority,8,1)) return reply(c,JOB_NULL);
        if (!pointer(c,e,512,8)) return reply(c,JOB_ALIGN);
        uint32_t rc=check_chain(c,(uint32_t)g[6],(uint32_t)g[7]&0xffff,(uint32_t)g[8]&0xffff,priority,STACKED(1),STACKED(2),STACKED(4));
        if (rc) return reply(c,rc);
        memset(ppu_at(c,e,512),0,512); ppu_dirty(c,e,512);
        ppu_write32(c,e,a); ppu_write32(c,e+4,b); ppu_write32(c,e+8,(uint32_t)g[6]); ppu_write32(c,e+12,((uint32_t)g[7]&0xffff)<<16|((uint32_t)g[8]&0xffff));
        for (unsigned i=0;i<8;i++) set8(c,e+16+i,ts8(c,priority+i));
        ppu_write32(c,e+0x18,(uint32_t)g[10]); set8(c,e+0x1c,STACKED(0)&1); ppu_write32(c,e+0x20,STACKED(1)); ppu_write32(c,e+0x24,STACKED(2));
        set8(c,e+0x28,STACKED(3)&1); ppu_write32(c,e+0x2c,STACKED(4)); ppu_write32(c,e+0x30,STACKED(5));
        return reply(c,0);
    }
    case H_CELLSPURSJOBCHAINATTRIBUTESETNAME: case H_CELLSPURSJOBCHAINATTRIBUTESETHALTONERROR: case H_CELLSPURSJOBCHAINATTRIBUTESETJOBTYPEMEMORYCHECK:
        if (!a || (id==H_CELLSPURSJOBCHAINATTRIBUTESETNAME && !b)) return reply(c,JOB_NULL);
        if (!pointer(c,a,64,8)) return reply(c,JOB_ALIGN);
        if (id==H_CELLSPURSJOBCHAINATTRIBUTESETNAME) ppu_write32(c,a+0x38,b); else if (id==H_CELLSPURSJOBCHAINATTRIBUTESETHALTONERROR) ppu_write32(c,a+0x34,1); else set8(c,a+0x3c,1);
        return reply(c,0);
    case H_CELLSPURSCREATEJOBCHAINWITHATTRIBUTE: {
        if (!d) return reply(c,JOB_NULL);
        if (!pointer(c,d,64,8)) return reply(c,JOB_ALIGN);
        uint32_t version=get32(c,d),rc=check_chain(c,get32(c,d+8),load16(c,d+12),load16(c,d+14),d+16,get32(c,d+0x20),get32(c,d+0x24),get32(c,d+0x2c));
        if (!rc && version!=2 && version!=3) rc=JOB_INVAL;
        if (!rc) rc=create_chain(c,s,a,b,get32(c,d+8),load16(c,d+12),load16(c,d+14),d+16,get32(c,d+0x18),get32(c,d+0x20),get32(c,d+0x24),version);
        if (!rc) { set8(c,b+JC_AUTO,ts8(c,d+0x1c)); set8(c,b+JC_FIXED,ts8(c,d+0x28)<<7|((get32(c,d+0x2c)-256)/128&7)<<4); set8(c,b+0x28,get32(c,d+0x30)); ppu_write32(c,b+0x90,get32(c,d+4)); }
        return reply(c,rc);
    }
    case H_CELLSPURSCREATEJOBCHAIN: { // spurs, chain, entry, size, grab, priorities, contention, auto | tag1, tag2
        uint32_t priority=(uint32_t)g[8];
        if (!pointer(c,priority,8,1)) return reply(c,JOB_NULL);
        uint32_t rc=check_chain(c,d,(uint32_t)g[6]&0xffff,(uint32_t)g[7]&0xffff,priority,STACKED(0),STACKED(1),0);
        if (!rc) rc=create_chain(c,s,a,b,d,(uint32_t)g[6]&0xffff,(uint32_t)g[7]&0xffff,priority,(uint32_t)g[9],STACKED(0),STACKED(1),1);
        if (!rc) set8(c,b+JC_AUTO,g[10]&1);
        return reply(c,rc);
    }
    case H_CELLSPURSJOBGUARDINITIALIZE:
        if (!a || !b) return reply(c,JOB_NULL);
        if (!pointer(c,a,JC_BYTES,128) || !pointer(c,b,128,128)) return reply(c,JOB_ALIGN);
        memset(ppu_at(c,b,128),0,128); ppu_dirty(c,b,128);
        ppu_write32(c,b,d); ppu_write32(c,b+4,d); ppu_write32(c,b+8,a); ppu_write32(c,b+0x10,(uint32_t)g[6]&255); ppu_write32(c,b+0x20,(uint32_t)g[7]&255);
        return reply(c,0);
    case H_CELLSPURSJOBGUARDNOTIFY: case H_CELLSPURSJOBGUARDRESET: {
        if (!a) return reply(c,JOB_NULL);
        if (!pointer(c,a,128,128)) return reply(c,JOB_ALIGN);
        if (id==H_CELLSPURSJOBGUARDRESET) { ppu_write32(c,a,get32(c,a+4)); return reply(c,0); }
        uint32_t *lock=line_lock(a),old=get32(c,a),chain=get32(c,a+8);
        if (old) ppu_write32(c,a,old-1);
        line_updated(lock);
        line_unlock(lock);
        if (!old) return reply(c,0x8041070fu);
        if (old==1 && ts8(c,chain+JC_VERSION)<2) set8(c,chain+JC_READY,1);
        return reply(c,0);
    }
    }
    if (!a) return reply(c,JOB_NULL);
    if (!pointer(c,a,JC_BYTES,128)) return reply(c,JOB_ALIGN);
    uint32_t at=get32(c,a+JC_SPURS+4),wid=get32(c,a+JC_WID);
    Spurs *o=find_spurs(s,at);
    switch (id) {
    case H_CELLSPURSKICKJOBCHAIN: return kick_chain(c,a,0);
    case H_CELLSPURSRUNJOBCHAIN: return kick_chain(c,a,1);
    case H_CELLSPURSSHUTDOWNJOBCHAIN: case H_CELLSPURSJOINJOBCHAIN: {
        if (wid>15 || !o) return reply(c,JOB_INVAL);
        unsigned state=ts8(c,at+WS_STATE+wid);
        if (id==H_CELLSPURSSHUTDOWNJOBCHAIN) { if (state<2) return reply(c,JOB_STAT); if (state==2) set8(c,at+WS_STATE+wid,contention(o,wid)?3:4); return reply(c,0); }
        if (state<3) return reply(c,JOB_STAT);
        if (state==3) return again(c,s);
        ppu_write32(c,at+WS_ENABLED,get32(c,at+WS_ENABLED)&~(1u<<(31-wid)));
        set8(c,at+WS_STATE+wid,0);
        ppu_write32(c,a+JC_WID,32);
        return reply(c,get32(c,a+JC_ERROR));
    }
    case H_CELLSPURSGETJOBCHAINID: if (!pointer(c,b,4,4)) return reply(c,JOB_NULL); ppu_write32(c,b,wid); return reply(c,0);
    case H_CELLSPURSJOBCHAINGETSPURSADDRESS: if (!pointer(c,b,4,4)) return reply(c,JOB_NULL); ppu_write32(c,b,at); return reply(c,0);
    case H_CELLSPURSJOBCHAINGETERROR: { uint32_t e=get32(c,a+JC_ERROR); if (pointer(c,b,4,4)) ppu_write32(c,b,e?get32(c,a+JC_CAUSE+4):0); return reply(c,e); }
    case H_CELLSPURSJOBSETMAXGRAB:
        if (!b || b>16) return reply(c,JOB_INVAL);
        if (!o || wid>15) return reply(c,JOB_STAT);
        ppu_write32(c,a+JC_GRAB,b<<16|load16(c,a+JC_SIZE)); return reply(c,0);
    case H_CELLSPURSADDURGENTCOMMAND: case H_CELLSPURSADDURGENTCALL: {
        uint64_t cmd=g[4];
        if (id==H_CELLSPURSADDURGENTCALL) { if (!b) return reply(c,JOB_NULL); if (b&7) return reply(c,JOB_ALIGN); cmd=b|4u; }
        if (wid>15) return reply(c,JOB_INVAL);
        for (unsigned i=0;i<4;i++) if (!load64(c,a+JC_URGENT+8*i)) { put64(c,a+JC_URGENT+8*i,cmd); return reply(c,0); }
        return reply(c,JOB_BUSY);
    }
    case H_CELLSPURSGETJOBCHAININFO: {
        if (!pointer(c,b,0x54,8)) return reply(c,b?JOB_ALIGN:JOB_NULL);
        if (wid>15 || !o) return reply(c,JOB_INVAL);
        for (unsigned i=0;i<4;i++) put64(c,b+8*i,load64(c,a+JC_URGENT+8*i));
        ppu_write32(c,b+0x20,get32(c,a+JC_PC+4));
        for (unsigned i=0;i<3;i++) ppu_write32(c,b+0x24+4*i,get32(c,a+JC_LINK+8*i+4));
        ppu_write32(c,b+0x30,get32(c,a+JC_CAUSE+4)); ppu_write32(c,b+0x34,get32(c,a+JC_ERROR));
        ppu_write32(c,b+0x38,(ts8(c,a+JC_FIXED)&0x70)*8+0x100); ppu_write32(c,b+0x3c,wid);
        set8(c,b+0x40,ts8(c,a+JC_AUTO)!=0); set8(c,b+0x41,ts8(c,a+JC_HALTED)!=0); set8(c,b+0x42,ts8(c,a+JC_FIXED)>>7); set8(c,b+0x43,0);
        ppu_write32(c,b+0x44,load16(c,a+JC_GRAB)<<16); ppu_write32(c,b+0x48,0); ppu_write32(c,b+0x4c,get32(c,a+JC_HANDLER+4)); ppu_write32(c,b+0x50,get32(c,a+JC_HANDLER+12));
        return reply(c,0);
    }
    }
    return PPU_UNSUPPORTED;
    #undef STACKED
}
