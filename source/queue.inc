// SPDX-License-Identifier: MIT
// Process-local PPU event queues. Payloads are four big-endian u64s in
// tryreceive buffers, but receive returns them directly in r4 through r7.
static void deliver_event(Ppu *cpu,const QueueEvent *event) {
    for (unsigned j=0;j<4;j++) cpu->gpr[4+j]=event->word[j];
}
static int queue_send(Session *s,unsigned id,const QueueEvent *event) {
    EventQueue *q=NULL;
    for (unsigned i=0;i<QUEUES;i++) if (id && s->queues[i].id==id) q=s->queues+i;
    if (!q) return 0;
    GuestThread *t=oldest(s,id);
    if (t) {
        deliver_event(&t->cpu,event);
        wake(t);
        return 1;
    }
    if (q->count==q->capacity) return 0;
    q->items[(q->head+q->count++)%q->capacity]=*event;
    return 1;
}
static EventQueue *new_queue(Session *s,unsigned type,unsigned capacity,uint64_t key) {
    for (unsigned i=0;i<QUEUES;i++) if (!s->queues[i].id) {
        QueueEvent *items=calloc(capacity,sizeof *items);
        if (!items) return NULL;
        s->queues[i]=(EventQueue){.id=0x8d000000u+(++s->serial),.type=type,.key=key,.capacity=capacity,.items=items};
        return s->queues+i;
    }
    return NULL;
}
static PpuStatus queue_call(Ppu *c,Session *s) {
    const unsigned invalid=0x80010002u, missing=0x80010005u, busy=0x8001000au;
    const unsigned connected=0x80010015u, disconnected=0x80010016u;
    uint64_t *g=c->gpr,a=g[3],b=g[4],sc=g[11];
    expire_waits(s);
    if (sc==128 || sc==134) {
        if (!pointer(c,a,4,4)) return PPU_BAD_ADDRESS;
        if (sc==128) {
            if (!pointer(c,b,16,8)) return PPU_BAD_ADDRESS;
            uint32_t protocol,type;
            ppu_read32(c,b,&protocol);
            ppu_read32(c,b+4,&type);
            if (!g[6] || g[6]>127) return reply(c,invalid);
            if (protocol<1 || protocol>2 || type<1 || type>2) return reply(c,invalid);
            for (unsigned i=0;g[5] && i<QUEUES;i++) if (s->queues[i].id && s->queues[i].key==g[5]) return reply(c,0x80010014u);
            EventQueue *made=new_queue(s,type,(unsigned)g[6],g[5]);
            if (made) { ppu_write32(c,a,made->id); return reply(c,0); }
        } else {
            if (b!=1) return reply(c,invalid);
            for (unsigned i=0;i<PORTS;i++) if (!s->ports[i].id) {
                unsigned id=0x0e000000u+(++s->serial);
                s->ports[i]=(EventPort){id,0,g[5]?g[5]:(1ull<<32)|id};
                ppu_write32(c,a,id);
                return reply(c,0);
            }
        }
        return reply(c,0x80010001u);
    }
    EventPort *port=NULL;
    unsigned qid=(unsigned)a;
    if (sc>=135) {
        for (unsigned i=0;i<PORTS;i++)
            if (s->ports[i].id && s->ports[i].id==(unsigned)a) port=s->ports+i;
        if (!port) return reply(c,missing);
        if (sc==135) {
            if (port->queue) return reply(c,connected);
            port->id=0;
            return reply(c,0);
        }
        if (sc==136) {
            if (port->queue) return reply(c,connected);
            qid=(unsigned)b;
        } else {
            if (!port->queue) return reply(c,disconnected);
            if (sc==137) { port->queue=0; return reply(c,0); }
            qid=port->queue;
        }
    }
    EventQueue *q=NULL;
    for (unsigned i=0;i<QUEUES;i++) if (qid && s->queues[i].id==qid) q=s->queues+i;
    if (!q) return reply(c,missing);
    GuestThread *t;
    switch (sc) {
    case 129:
        if (b>1) return reply(c,invalid);
        if (!b && oldest(s,qid)) return reply(c,busy);
        while ((t=oldest(s,qid))) {
            t->cpu.gpr[3]=0x80010013u;
            wake(t);
        }
        for (unsigned i=0;i<PORTS;i++) if (s->ports[i].queue==qid) s->ports[i].queue=0;
        if (q->audio) --s->audio.queues;
        free(q->items);
        *q=(EventQueue){0};
        break;
    case 130:
        if (q->count) {
            deliver_event(c,q->items+q->head);
            q->head=(q->head+1)%q->capacity;
            --q->count;
        } else {
            park(s,s->threads+s->current,qid,g[5]);
        }
        break;
    case 131: {
        if (g[5]>0x7fffffffu) return reply(c,invalid);
        unsigned n=g[5]<q->count?(unsigned)g[5]:q->count;
        if (!pointer(c,g[6],4,4) || (n && !pointer(c,b,32*n,8))) return PPU_BAD_ADDRESS;
        for (unsigned i=0;i<n;i++) {
            for (unsigned j=0;j<4;j++) put64(c,b+32*i+8*j,q->items[q->head].word[j]);
            q->head=(q->head+1)%q->capacity;
        }
        q->count-=n;
        ppu_write32(c,g[6],n);
        break;
    }
    case 133: q->head=q->count=0; break;
    case 136: port->queue=qid; break;
    case 138: {
        QueueEvent event={{port->name,b,g[5],g[6]}};
        if (!queue_send(s,qid,&event)) return reply(c,busy);
        break;
    }
    default: return PPU_UNSUPPORTED;
    }
    return reply(c,0);
}
