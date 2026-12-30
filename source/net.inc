// SPDX-License-Identifier: MIT
// Sockets: LV2 700-716 and the sys_net library, on the host's own TCP/IP stack. Without GuestIO.network nothing
// leaves the machine: only loopback addresses can be reached and servers listen on loopback.
#include <errno.h>
#include <fcntl.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <unistd.h>
#include <sys/socket.h>
#ifdef __SWITCH__
#include <switch.h>
#endif
enum { SOCKETS=64, NET_ENOENT=2, NET_EBADF=9, NET_EFAULT=14, NET_EINVAL=22, NET_EMFILE=24, NET_EAGAIN=35, NET_EINPROGRESS=36, NET_ENOPROTOOPT=42, NET_EPROTONOSUPPORT=43,
    NET_EOPNOTSUPP=45, NET_EAFNOSUPPORT=47, NET_ENETDOWN=50, NET_ENETUNREACH=51, NET_ETIMEDOUT=60 };
typedef struct { int used,fd,nonblock,stream,connecting; uint32_t receive_us,send_us; } NetSocket;
struct Net { NetSocket socket[SOCKETS]; uint32_t errors,host; int system; };

static struct Net *net_open(Session *s) {
    if (!s->net && (s->net=calloc(1,sizeof *s->net))) {
#ifdef __SWITCH__
        s->net->system=R_SUCCEEDED(socketInitializeDefault());
#else
        s->net->system=1;
#endif
    }
    return s->net;
}
static void net_free(Session *s) {
    if (!s->net) return;
    for (unsigned i=0;i<SOCKETS;i++) if (s->net->socket[i].used) close(s->net->socket[i].fd);
#ifdef __SWITCH__
    if (s->net->system) socketExit();
#endif
    free(s->net); s->net=NULL;
}
static int net_errno(int e) {
    static const struct { int host,guest; } map[]={{EPERM,1},{ENOENT,2},{EINTR,4},{EBADF,9},{ENOMEM,12},{EACCES,13},{EFAULT,14},{EINVAL,22},{EMFILE,24},{EPIPE,32},{EAGAIN,35},{EWOULDBLOCK,35},{EINPROGRESS,36},
        {EALREADY,37},{ENOTSOCK,38},{EDESTADDRREQ,39},{EMSGSIZE,40},{EPROTOTYPE,41},{ENOPROTOOPT,42},{EPROTONOSUPPORT,43},{EOPNOTSUPP,45},{EAFNOSUPPORT,47},{EADDRINUSE,48},{EADDRNOTAVAIL,49},{ENETDOWN,50},
        {ENETUNREACH,51},{ECONNABORTED,53},{ECONNRESET,54},{ENOBUFS,55},{EISCONN,56},{ENOTCONN,57},{ETIMEDOUT,60},{ECONNREFUSED,61},{EHOSTUNREACH,65}};
    for (unsigned i=0;i<sizeof map/sizeof *map;i++) if (map[i].host==e) return map[i].guest;
    return NET_EINVAL;
}
// Guest addresses: length, family, port, address, eight zero bytes.
static int net_address(Ppu *c,uint32_t at,uint32_t size,struct sockaddr_in *a) {
    const uint8_t *p=size>=8?ppu_at(c,at,8):NULL;
    if (!p) return NET_EFAULT;
    if (p[1]!=2) return NET_EAFNOSUPPORT;
    memset(a,0,sizeof *a);
    a->sin_family=AF_INET;
    memcpy(&a->sin_port,p+2,2); memcpy(&a->sin_addr,p+4,4);
    return 0;
}
static int net_store(Ppu *c,uint32_t at,uint32_t length,const struct sockaddr_in *a) {
    if (!at) return 0;
    if (!pointer(c,length,4,4)) return NET_EFAULT;
    uint8_t p[16]={16,2};
    memcpy(p+2,&a->sin_port,2); memcpy(p+4,&a->sin_addr,4);
    uint32_t n=get32(c,length);
    if (n>16) n=16;
    if (n && !guest_store(c,at,p,n)) return NET_EFAULT;
    ppu_write32(c,length,16);
    return 0;
}
static int net_allowed(const Session *s,const struct sockaddr_in *a) {
    return (s->io && s->io->network) || ntohl(a->sin_addr.s_addr)>>24==127;
}
static NetSocket *net_socket(Session *s,uint64_t fd) { return s->net && (uint32_t)fd<SOCKETS && s->net->socket[(uint32_t)fd].used?s->net->socket+(uint32_t)fd:NULL; }
static int net_new(Session *s,int fd,int stream) {
    for (int i=0;i<SOCKETS;i++) if (!s->net->socket[i].used) {
        fcntl(fd,F_SETFL,fcntl(fd,F_GETFL,0)|O_NONBLOCK);
        s->net->socket[i]=(NetSocket){.used=1,.fd=fd,.stream=stream};
        return i;
    }
    close(fd);
    return -NET_EMFILE;
}
enum { NET_REPEAT=-1000 };
// A blocking call that cannot finish sleeps a moment and is made again. limit: microseconds, zero waits for ever.
static int net_wait(Session *s,uint64_t limit) {
    GuestThread *t=s->threads+s->current;
    uint64_t now=guest_now(s);
    if (!t->net_since) t->net_since=now+1;
    if (limit && now+1-t->net_since>=limit) return -NET_EAGAIN;
    t->repeat=1;
    return NET_REPEAT;
}
static int net_revents(int r) { return (r&POLLIN?1:0)|(r&POLLPRI?2:0)|(r&POLLOUT?4:0)|(r&POLLERR?8:0)|(r&POLLHUP?16:0)|(r&POLLNVAL?32:0); }
static int net_poll(Ppu *c,Session *s) { // descriptors, count, milliseconds
    const uint64_t *g=c->gpr;
    struct pollfd p[SOCKETS];
    uint32_t n=(uint32_t)g[4]; int32_t ms=(int32_t)g[5]; int ready=0;
    if (n>SOCKETS) return -NET_EINVAL;
    if (n && !pointer(c,g[3],8*n,4)) return -NET_EFAULT;
    for (uint32_t i=0;i<n;i++) {
        NetSocket *k=net_socket(s,get32(c,g[3]+8*i));
        uint32_t e=get32(c,g[3]+8*i+4)>>16;
        p[i]=(struct pollfd){.fd=k?k->fd:-1,.events=(short)((e&0x41?POLLIN:0)|(e&2?POLLPRI:0)|(e&4?POLLOUT:0))};
    }
    if (n && poll(p,n,0)<0) return -net_errno(errno);
    for (uint32_t i=0;i<n;i++) {
        uint32_t fd=get32(c,g[3]+8*i);
        int r=(int32_t)fd<0?0:p[i].fd<0?32:net_revents(p[i].revents);
        ppu_write32(c,g[3]+8*i+4,(get32(c,g[3]+8*i+4)&0xffff0000u)|(uint32_t)r);
        ready+=r!=0;
    }
    if (ready || !ms) return ready;
    int rc=net_wait(s,ms<0?0:(uint64_t)ms*1000);
    return rc==-NET_EAGAIN?0:rc;
}
static int net_select(Ppu *c,Session *s) { // highest+1, read, write, error, timeval
    const uint64_t *g=c->gpr;
    struct pollfd p[SOCKETS]; unsigned index[SOCKETS],n=0,count=(unsigned)g[3]; int ready=0;
    static const short want[3]={POLLIN,POLLOUT,POLLPRI};
    if (count>1024) return -NET_EINVAL;
    for (unsigned k=0;k<3;k++) if (g[4+k] && !pointer(c,g[4+k],128,4)) return -NET_EFAULT;
    for (unsigned i=0;i<count;i++) {
        short e=0;
        for (unsigned k=0;k<3;k++) if (g[4+k] && get32(c,g[4+k]+i/32*4)>>(i&31)&1) e|=want[k];
        if (!e) continue;
        NetSocket *q=net_socket(s,i);
        if (!q) return -NET_EBADF;
        p[n]=(struct pollfd){.fd=q->fd,.events=e}; index[n++]=i;
    }
    if (n && poll(p,n,0)<0) return -net_errno(errno);
    uint32_t out[3][32]={{0}};
    for (unsigned i=0;i<n;i++) {
        int r=p[i].revents;
        if (r&(POLLIN|POLLHUP|POLLERR) && p[i].events&POLLIN) { out[0][index[i]/32]|=1u<<(index[i]&31); ready++; }
        if (r&(POLLOUT|POLLERR) && p[i].events&POLLOUT) { out[1][index[i]/32]|=1u<<(index[i]&31); ready++; }
        if (r&POLLPRI) { out[2][index[i]/32]|=1u<<(index[i]&31); ready++; }
    }
    if (!ready) {
        uint64_t us=0; int wait=1;
        if (g[7]) {
            if (!pointer(c,g[7],16,8)) return -NET_EFAULT;
            us=get64(c,(uint32_t)g[7])*1000000+get64(c,(uint32_t)g[7]+8); wait=us!=0;
        }
        if (wait) { int rc=net_wait(s,us); if (rc!=-NET_EAGAIN) return rc; }
    }
    for (unsigned k=0;k<3;k++) if (g[4+k]) for (unsigned i=0;i<32;i++) ppu_write32(c,g[4+k]+4*i,out[k][i]);
    return ready;
}
static int net_option(Ppu *c,Session *s,NetSocket *k,int set) { // socket, level, name, value, length
    const uint64_t *g=c->gpr;
    uint32_t level=(uint32_t)g[4],name=(uint32_t)g[5],at=(uint32_t)g[6],size=set?(uint32_t)g[7]:0;
    (void)s;
    if (!set) { if (!pointer(c,g[7],4,4)) return -NET_EFAULT; size=get32(c,g[7]); }
    if (size<4 || !pointer(c,at,size,1)) return -NET_EINVAL;
    if (level==0xffff && (name==0x1005 || name==0x1006)) { // timeouts
        uint32_t *us=name==0x1005?&k->send_us:&k->receive_us;
        if (size<16) return -NET_EINVAL;
        if (set) *us=(uint32_t)(get64(c,at)*1000000+get64(c,at+8));
        else { put64(c,at,*us/1000000); put64(c,at+8,*us%1000000); ppu_write32(c,g[7],16); }
        return 0;
    }
    if (level==0xffff && name==0x1100) { // non-blocking
        if (set) k->nonblock=get32(c,at)!=0; else { ppu_write32(c,at,(uint32_t)k->nonblock); ppu_write32(c,g[7],4); }
        return 0;
    }
    int hl=SOL_SOCKET,hn=-1;
    if (level==0xffff) hn=name==4?SO_REUSEADDR:name==8?SO_KEEPALIVE:name==0x20?SO_BROADCAST:name==0x1001?SO_SNDBUF:name==0x1002?SO_RCVBUF:name==0x1007?SO_ERROR:name==0x1008?SO_TYPE:name==0x80?SO_LINGER:-1;
    else if (level==6 && name==1) { hl=IPPROTO_TCP; hn=TCP_NODELAY; }
    if (hn<0) return -NET_ENOPROTOOPT;
    if (hn==SO_LINGER && hl==SOL_SOCKET) {
        struct linger l; socklen_t n=sizeof l;
        if (size<8) return -NET_EINVAL;
        if (set) { l.l_onoff=(int)get32(c,at); l.l_linger=(int)get32(c,at+4); return setsockopt(k->fd,hl,hn,&l,n)?-net_errno(errno):0; }
        if (getsockopt(k->fd,hl,hn,&l,&n)) return -net_errno(errno);
        ppu_write32(c,at,(uint32_t)l.l_onoff); ppu_write32(c,at+4,(uint32_t)l.l_linger); ppu_write32(c,g[7],8);
        return 0;
    }
    int v=(int)get32(c,at); socklen_t n=sizeof v;
    if (set) return setsockopt(k->fd,hl,hn,&v,n)?-net_errno(errno):0;
    if (getsockopt(k->fd,hl,hn,&v,&n)) return -net_errno(errno);
    if (hn==SO_ERROR) { k->connecting=0; v=v?net_errno(v):0; }
    ppu_write32(c,at,(uint32_t)v); ppu_write32(c,g[7],4);
    return 0;
}
static int net_operation(Ppu *c,Session *s,unsigned id) {
    const uint64_t *g=c->gpr;
    struct sockaddr_in a; socklen_t n=sizeof a; int rc;
    if (id==713) { // domain, type, protocol
        if (!net_open(s) || !s->net->system) return -NET_ENETDOWN;
        if (g[3]!=2) return -NET_EAFNOSUPPORT;
        if (g[4]!=1 && g[4]!=2) return -NET_EPROTONOSUPPORT; // P2P sockets need Sony's servers
        int fd=socket(AF_INET,g[4]==1?SOCK_STREAM:SOCK_DGRAM,0);
        return fd<0?-net_errno(errno):net_new(s,fd,g[4]==1);
    }
    if (id==715) return net_poll(c,s);
    if (id==716) return net_select(c,s);
    NetSocket *k=net_socket(s,g[3]);
    if (!k) return -NET_EBADF;
    switch (id) {
    case 700:
        rc=accept(k->fd,(struct sockaddr*)&a,&n);
        if (rc<0) return (errno==EAGAIN || errno==EWOULDBLOCK) && !k->nonblock?net_wait(s,k->receive_us):-net_errno(errno);
        rc=net_new(s,rc,1);
        if (rc>=0) { int bad=net_store(c,(uint32_t)g[4],(uint32_t)g[5],&a); if (bad) return -bad; }
        return rc;
    case 701:
        if ((rc=net_address(c,(uint32_t)g[4],(uint32_t)g[5],&a))) return -rc;
        if (!net_allowed(s,&a)) { if (a.sin_addr.s_addr!=INADDR_ANY) return -49; a.sin_addr.s_addr=htonl(INADDR_LOOPBACK); }
        { int on=1; setsockopt(k->fd,SOL_SOCKET,SO_REUSEADDR,&on,sizeof on); } // the console frees a port with its program
        return bind(k->fd,(struct sockaddr*)&a,sizeof a)?-net_errno(errno):0;
    case 702:
        if ((rc=net_address(c,(uint32_t)g[4],(uint32_t)g[5],&a))) return -rc;
        if (!k->connecting) {
            if (!net_allowed(s,&a)) return -NET_ENETUNREACH;
            if (!connect(k->fd,(struct sockaddr*)&a,sizeof a)) return 0;
            if (errno!=EINPROGRESS) return -net_errno(errno);
            k->connecting=1;
            if (k->nonblock) return -NET_EINPROGRESS;
        }
        {
            struct pollfd p={.fd=k->fd,.events=POLLOUT};
            if (poll(&p,1,0)<=0) return k->nonblock?-37:net_wait(s,0);
            int e=0; socklen_t size=sizeof e;
            getsockopt(k->fd,SOL_SOCKET,SO_ERROR,&e,&size);
            k->connecting=0;
            return e?-net_errno(e):0;
        }
    case 703: case 704:
        if ((id==703?getpeername:getsockname)(k->fd,(struct sockaddr*)&a,&n)) return -net_errno(errno);
        return -net_store(c,(uint32_t)g[4],(uint32_t)g[5],&a);
    case 705: case 711: return net_option(c,s,k,id==711);
    case 706: return listen(k->fd,(int)g[4]>0?(int)g[4]:1)?-net_errno(errno):0;
    case 707: { // buffer, length, flags, address, address length
        uint32_t size=(uint32_t)g[5],flags=(uint32_t)g[6];
        uint8_t *p=size?ppu_at(c,g[4],size):NULL;
        if (size && !p) return -NET_EFAULT;
        rc=(int)recvfrom(k->fd,p,size,flags&2?MSG_PEEK:0,(struct sockaddr*)&a,&n);
        if (rc<0) return (errno==EAGAIN || errno==EWOULDBLOCK) && !k->nonblock && !(flags&0x80)?net_wait(s,k->receive_us):-net_errno(errno);
        if (rc) ppu_dirty(c,(uint32_t)g[4],(uint32_t)rc);
        if (!k->stream && g[7]) { int bad=net_store(c,(uint32_t)g[7],(uint32_t)g[8],&a); if (bad) return -bad; }
        return rc;
    }
    case 710: {
        uint32_t size=(uint32_t)g[5],flags=(uint32_t)g[6];
        const uint8_t *p=size?ppu_at(c,g[4],size):NULL;
        if (size && !p) return -NET_EFAULT;
        if (g[7]) {
            if ((rc=net_address(c,(uint32_t)g[7],(uint32_t)g[8],&a))) return -rc;
            if (!net_allowed(s,&a)) return -NET_ENETUNREACH;
        }
        rc=(int)sendto(k->fd,p,size,MSG_NOSIGNAL,g[7]?(struct sockaddr*)&a:NULL,g[7]?sizeof a:0);
        if (rc<0) return (errno==EAGAIN || errno==EWOULDBLOCK) && !k->nonblock && !(flags&0x80)?net_wait(s,k->send_us):-net_errno(errno);
        return rc;
    }
    case 712: return shutdown(k->fd,(int)g[4]==0?SHUT_RD:(int)g[4]==1?SHUT_WR:SHUT_RDWR)?-net_errno(errno):0;
    case 714: close(k->fd); k->used=0; return 0;
    default: return -NET_EOPNOTSUPP;
    }
}
static int net_finish(Ppu *c,Session *s,int rc) {
    GuestThread *t=s->threads+s->current;
    if (rc==NET_REPEAT) { (void)c; park(s,t,0,s->clock?500:100); return 0; }
    t->net_since=0;
    ++s->report->net_calls;
    return 1;
}
static PpuStatus net_call(Ppu *c,Session *s) { // LV2: negative error numbers
    if (c->gpr[11]==708 || c->gpr[11]==709 || c->gpr[11]>716) return PPU_UNSUPPORTED;
    int rc=net_operation(c,s,(unsigned)c->gpr[11]);
    if (net_finish(c,s,rc)) c->gpr[3]=(uint64_t)(int64_t)rc;
    return PPU_OK;
}
// The library keeps an error number per thread.
static uint32_t net_error(Session *s) {
    if (!net_open(s)) return 0;
    if (!s->net->errors) {
        s->net->errors=heap_alloc(s,THREADS*8,16);
        Ppu *c=&s->threads[0].cpu;
        if (s->net->errors) { memset(ppu_at(c,s->net->errors,THREADS*8),0,THREADS*8); ppu_dirty(c,s->net->errors,THREADS*8); }
    }
    return s->net->errors?s->net->errors+8*s->current:0;
}
static int guest_text(Ppu *c,uint64_t at,char *out,unsigned size) {
    unsigned n=0; const uint8_t *p;
    while (n+1<size && (p=ppu_at(c,at+n,1)) && *p) out[n++]=(char)*p;
    out[n]=0;
    return ppu_at(c,at,1)!=NULL;
}
static PpuStatus net_library(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    static const struct { unsigned h,sc; } map[]={{H_ACCEPT,700},{H_BIND,701},{H_CONNECT,702},{H_GETPEERNAME,703},{H_GETSOCKNAME,704},{H_GETSOCKOPT,705},{H_LISTEN,706},{H_RECVFROM,707},{H_SENDTO,710},
        {H_SETSOCKOPT,711},{H_SHUTDOWN,712},{H_SOCKET,713},{H_SOCKETCLOSE,714},{H_SOCKETPOLL,715},{H_SOCKETSELECT,716}};
    uint32_t error=net_error(s);
    if (!error) return PPU_BAD_ADDRESS;
    unsigned id=(unsigned)g[11],call=0;
    uint64_t seven=g[7],eight=g[8];
    if (id==H_RECV) { call=707; g[7]=g[8]=0; } else if (id==H_SEND) { call=710; g[7]=g[8]=0; }
    for (unsigned i=0;i<sizeof map/sizeof *map;i++) if (map[i].h==id) call=map[i].sc;
    if (call) {
        int rc=net_operation(c,s,call);
        if (rc==NET_REPEAT) { g[7]=seven; g[8]=eight; }
        if (!net_finish(c,s,rc)) return PPU_OK;
        if (rc<0) ppu_write32(c,error,(uint32_t)-rc);
        g[3]=rc<0?UINT64_MAX:(uint64_t)rc;
        return PPU_OK;
    }
    char text[256]; struct in_addr a;
    switch (id) {
    case H_SYS_NET_ERRNO_LOC: g[3]=error; return PPU_OK;
    case H_SYS_NET_H_ERRNO_LOC: g[3]=error+4; return PPU_OK;
    case H_SYS_NET_INITIALIZE_NETWORK_EX: return reply(c,s->net->system?0:0x80010002u);
    case H_SYS_NET_FINALIZE_NETWORK: case H_SYS_NET_FREE_THREAD_CONTEXT: return reply(c,0);
    case H_INET_ADDR: case H_INET_ATON:
        if (!guest_text(c,g[3],text,sizeof text)) return PPU_BAD_ADDRESS;
        if (!inet_aton(text,&a)) { g[3]=id==H_INET_ADDR?0xffffffffu:0; return PPU_OK; }
        if (id==H_INET_ADDR) { g[3]=ntohl(a.s_addr); return PPU_OK; }
        if (!guest_store(c,g[4],(const uint8_t*)&a,4)) return PPU_BAD_ADDRESS;
        g[3]=1; return PPU_OK;
    case H_INET_PTON:
        if ((uint32_t)g[3]!=2) { ppu_write32(c,error,NET_EAFNOSUPPORT); g[3]=UINT64_MAX; return PPU_OK; }
        if (!guest_text(c,g[4],text,sizeof text)) return PPU_BAD_ADDRESS;
        if (inet_pton(AF_INET,text,&a)!=1) { g[3]=0; return PPU_OK; }
        if (!guest_store(c,g[5],(const uint8_t*)&a,4)) return PPU_BAD_ADDRESS;
        g[3]=1; return PPU_OK;
    case H_INET_NTOP: {
        const uint8_t *p=ppu_at(c,g[4],4);
        if ((uint32_t)g[3]!=2) { ppu_write32(c,error,NET_EAFNOSUPPORT); g[3]=0; return PPU_OK; }
        if (!p) return PPU_BAD_ADDRESS;
        int n=snprintf(text,sizeof text,"%u.%u.%u.%u",p[0],p[1],p[2],p[3]);
        if ((uint32_t)g[6]<=(uint32_t)n) { ppu_write32(c,error,28); g[3]=0; return PPU_OK; }
        if (!guest_store(c,g[5],(const uint8_t*)text,(uint32_t)n+1)) return PPU_BAD_ADDRESS;
        g[3]=(uint32_t)g[5]; return PPU_OK;
    }
    case H_GETHOSTBYNAME: { // hostent, alias list, address list, address, name
        if (!guest_text(c,g[3],text,sizeof text)) return PPU_BAD_ADDRESS;
        if (!strcmp(text,"localhost")) a.s_addr=htonl(INADDR_LOOPBACK);
        else if (!inet_aton(text,&a)) {
            struct addrinfo want={.ai_family=AF_INET},*found=NULL;
            if (!s->io || !s->io->network || getaddrinfo(text,NULL,&want,&found) || !found) { ppu_write32(c,error+4,1); g[3]=0; return PPU_OK; } // host not found
            a=((struct sockaddr_in*)(void*)found->ai_addr)->sin_addr;
            freeaddrinfo(found);
        }
        if (!s->net->host) s->net->host=heap_alloc(s,48+sizeof text,16); // the result is overwritten by the next call, as on the console
        uint32_t at=s->net->host;
        if (!at) { ppu_write32(c,error+4,3); g[3]=0; return PPU_OK; }
        ppu_write32(c,at,at+48); ppu_write32(c,at+4,at+20); ppu_write32(c,at+8,2); ppu_write32(c,at+12,4); ppu_write32(c,at+16,at+24);
        ppu_write32(c,at+20,0); ppu_write32(c,at+24,at+32); ppu_write32(c,at+28,0);
        guest_store(c,at+32,(const uint8_t*)&a,4); guest_store(c,at+48,(const uint8_t*)text,(uint32_t)strlen(text)+1);
        g[3]=at; return PPU_OK;
    }
    default: return PPU_UNSUPPORTED;
    }
}
