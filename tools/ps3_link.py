"""Import stubs, linker scripts and containers for the compiled test title.
Everything here is synthetic. SELF output uses the unencrypted development layout."""
from pathlib import Path
import struct
import sys
import zlib
from gen_hle import TABLE, nid

LIBRARY={name:module.split("@")[-1] for module,rows in TABLE.items() for name,_ in rows}
TITLE="""_sys_printf _sys_snprintf sys_time_get_system_time _sys_malloc _sys_memalign _sys_free _sys_strlen _sys_strcmp _sys_strncmp
_sys_strcpy _sys_strncpy _sys_strcat _sys_strchr _sys_memset _sys_memcpy _sys_memcmp sys_initialize_tls sys_process_exit
sys_lwmutex_create sys_lwmutex_destroy sys_lwmutex_lock sys_lwmutex_trylock sys_lwmutex_unlock
sys_lwcond_create sys_lwcond_wait sys_lwcond_signal sys_lwcond_signal_all sys_lwcond_destroy
sys_ppu_thread_create sys_ppu_thread_get_id sys_ppu_thread_exit sys_ppu_thread_once
sys_prx_load_module sys_prx_start_module sys_prx_stop_module sys_prx_unload_module
cellSysmoduleLoadModule cellSysmoduleIsLoaded cellSysutilGetSystemParamInt cellVideoOutGetResolution cellVideoOutGetState
cellFsOpen cellFsRead cellFsClose cellFsOpendir cellFsReaddir cellFsClosedir""".split()

def function(name,body):
    return f"""
.section .opd,"aw"
.align 3
.globl {name}
{name}: .quad .{name},.TOC.@tocbase,0
.text
.globl .{name}
.type .{name},@function
.{name}:
{body}
"""
def descriptor(name,target):
    return f"""
.section .data.descriptor,"aw"
.align 3
.globl {name}
{name}: .long .{target},toc_base
"""
def imports(names,variables=()):
    text=[]
    groups={}
    for n in names: groups.setdefault(LIBRARY.get(n,"TestModule"),[]).append(n)
    for lib,items in groups.items():
        tag="lib_"+lib
        extra=[v for v,l in variables if l==lib]
        text.append(f"""
.section .rodata.imports,"a"
{tag}_name: .asciz "{lib}"
.align 2
{tag}_nids: .long {",".join(hex(nid(n)) for n in items)}
""")
        if extra: text.append(f"{tag}_vnids: .long {','.join(hex(nid(v)) for v in extra)}\n{tag}_vrefs: .long {','.join(v+'_table' for v in extra)}\n")
        text.append(f"""
.section .data.slots,"aw"
.align 2
{tag}_slots: .space {4*len(items)}
.section .lib.stub,"a"
.byte 44,0
.short 1,9,{len(items)},{len(extra)},0
.byte 0,0,0,0
.long {tag}_name,{tag}_nids,{tag}_slots,{tag+'_vnids' if extra else 0},{tag+'_vrefs' if extra else 0},0,0
""")
        for v in extra: text.append(f"""
.section .rodata.imports,"a"
.align 2
{v}_table: .long 1,{v}_ref,0,0,0,0
.section .data
.align 2
.globl {v}_ref
{v}_ref: .long 0
""")
        for i,n in enumerate(items):
            load=f"lis 12,({tag}_slots+{4*i})@ha\nlwz 12,({tag}_slots+{4*i})@l(12)\nlwz 0,0(12)\n"
            if lib=="TestModule": # another TOC: keep ours in a frame
                body=f"mflr 0\nstd 0,16(1)\nstdu 1,-112(1)\nstd 2,40(1)\n{load}lwz 2,4(12)\nmtctr 0\nbctrl\nld 2,40(1)\naddi 1,1,112\nld 0,16(1)\nmtlr 0\nblr"
            else: body=load+"mtctr 0\nbctr"
            text.append(function(n,body))
    return "".join(text)

SCRIPT="""ENTRY(entry_descriptor)
PHDRS {{ text PT_LOAD FLAGS(5); data PT_LOAD FLAGS(6); {extra} }}
SECTIONS {{
  . = {text};
  .text : {{ *(.text .text.*) }} :text
  .rodata : {{ *(.rodata .rodata.*) }} :text
  .lib.ent : {{ lib_ent_start = .; KEEP(*(.lib.ent)) lib_ent_end = .; }} :text
  .lib.stub : {{ lib_stub_start = .; KEEP(*(.lib.stub)) lib_stub_end = .; }} :text
  .param : ALIGN(16) {{ KEEP(*(.param)) }} :text {param}
  .prxparam : ALIGN(16) {{ KEEP(*(.prxparam)) }} :text {prx}
  . = {data};
  .data : ALIGN(16) {{ *(.data.descriptor) *(.data .data.*) *(.toc1) *(.sdata .sdata.*) }} :data
  .opd : ALIGN(8) {{ KEEP(*(.opd)) }} :data
  .got : ALIGN(256) {{ toc_base = . + 0x8000; *(.got .toc) }} :data
  {tls}
  .bss : ALIGN(16) {{ *(.bss .bss.* COMMON .sbss*) }} :data
  /DISCARD/ : {{ *(.comment .note* .gnu.attributes .eh_frame*) }}
}}
"""
# Entry registers: r3 argc, r4 argv, r7 thread, r8 to r10 the TLS template.
STARTUP="""
.text
._start:
stdu 1,-160(1)
std 3,120(1)
std 4,128(1)
mr 3,7
mr 4,8
mr 5,9
mr 6,10
bl .sys_initialize_tls
nop
ld 3,120(1)
ld 4,128(1)
bl .main
nop
bl .sys_process_exit
nop
.section .param,"a"
.long 32,0x13bcc5f6,0x330000,0x00340001,1001,0x10000,0x100000,0
.section .prxparam,"a"
.long 40,0x1b434cec,4,0,0,0,lib_stub_start,lib_stub_end,0x01010000,0
"""
TITLE_SCRIPT=SCRIPT.format(text="0x10200",data="0x10000000",extra="tls PT_TLS; param 0x60000001; prxparam 0x60000002;",
    param=":param",prx=":prxparam",tls=".tdata : { *(.tdata .tdata.*) } :data :tls\n  .tbss : { *(.tbss .tbss.*) } :data :tls")
def stubs(out):
    crt=imports(TITLE+["module_mix"],[("module_counter","TestModule")])
    crt+=descriptor("entry_descriptor","_start")+descriptor("worker_descriptor","worker_body")+descriptor("once_descriptor","once_body")
    crt+=STARTUP
    (out/"title.S").write_text(crt)
    (out/"title.ld").write_text(TITLE_SCRIPT)
    mod=imports(["_sys_strlen"])
    mod+=descriptor("start_descriptor","start_body")+descriptor("stop_descriptor","stop_body")+descriptor("mix_descriptor","mix_body")
    mod+=f"""
.section .rodata.exports,"a"
.align 2
export_name: .asciz "TestModule"
.align 2
special_nids: .long 0xbc9a0086,0xab779874
special_addresses: .long start_descriptor,stop_descriptor
export_nids: .long {nid('module_mix'):#x},{nid('module_counter'):#x}
export_addresses: .long mix_descriptor,module_counter
.section .lib.ent,"a"
.byte 28,0
.short 0,0x8000,2,0,0
.byte 0,0,0,0
.long 0,special_nids,special_addresses
.byte 28,0
.short 1,1,1,1,0
.byte 0,0,0,0
.long export_name,export_nids,export_addresses
.section .param,"a"
.globl module_info
module_info: .short 0
.byte 1,1
.ascii "PS3NX2_TestModule"
.space 11
.long toc_base,lib_ent_start,lib_ent_end,lib_stub_start,lib_stub_end
"""
    (out/"module.S").write_text(mod)
    (out/"module.ld").write_text(SCRIPT.format(text="0",data="ALIGN(0x10000)",extra="",param="",prx="",tls="").replace("ENTRY(entry_descriptor)\n",""))

def guest(out,name,undefined):
    """Import stubs for a stand-alone guest: undefined symbols found in the import library."""
    crt=imports([n for n in undefined if n in LIBRARY])
    crt+=descriptor("entry_descriptor","_start")
    for n in undefined:
        if n.endswith("_descriptor"): crt+=descriptor(n,n[:-11])
    (out/f"{name}.crt.S").write_text(crt+STARTUP)
    (out/"guest.ld").write_text(TITLE_SCRIPT)

def headers(raw):
    off=struct.unpack_from(">Q",raw,32)[0]; count=struct.unpack_from(">H",raw,56)[0]
    return [list(struct.unpack_from(">IIQQQQQQ",raw,off+56*i)) for i in range(count)]
def sections(raw):
    off=struct.unpack_from(">Q",raw,40)[0]; count=struct.unpack_from(">H",raw,60)[0]
    return [struct.unpack_from(">IIQQQQIIQQ",raw,off+64*i) for i in range(count)]
def image(kind,entry,segments):
    """Compact ELF: header, program table, then segment data. Headers may alias loaded data."""
    ident=b"\x7fELF\x02\x02\x01\x66".ljust(16,b"\0")
    body=bytearray(struct.pack(">16sHHIQQQIHHHHHH",ident,kind,21,1,entry,64,0,0,64,56,len(segments),0,0,0))
    table=len(body); body+=bytes(56*len(segments)); loads=[]
    for i,(ptype,flags,va,pa,data,mem,align) in enumerate(segments):
        host=next(((o,v) for o,v,n in loads if v<=va and va+len(data)<=v+n and ptype!=1),None)
        if host: off=host[0]+va-host[1]
        else:
            body+=bytes(-len(body)%16); off=len(body); body+=data
            if ptype==1: loads.append((off,va,len(data)))
        struct.pack_into(">IIQQQQQQ",body,table+56*i,ptype,flags,off,va,pa(off) if callable(pa) else pa,len(data),mem,align)
    return bytes(body)
def title(raw):
    segs=[(t,f,va,va,raw[o:o+fs],ms,al) for t,f,o,va,_,fs,ms,al in headers(raw)]
    return image(2,struct.unpack_from(">Q",raw,24)[0],segs)
def module(raw):
    ph=[h for h in headers(raw) if h[0]==1]; sh=sections(raw)
    def segment(a): return 1 if a>=ph[1][3] else 0
    relocs=bytearray(); names=None
    symbols={}
    for s in sh:
        if s[1]!=2: continue
        for x in range(s[4],s[4]+s[5],24):
            e=struct.unpack_from(">IBBHQQ",raw,x)
            symbols[raw[sh[s[6]][4]+e[0]:].split(b"\0")[0]]=e[4]
    toc,info=symbols[b"toc_base"],symbols[b"module_info"]
    for s in sh:
        if s[1]!=4 or not sh[s[7]][2]&2: continue
        symtab=sh[s[6]]; names=sh[symtab[6]]
        for at in range(s[4],s[4]+s[5],24):
            where,packed,addend=struct.unpack_from(">QQq",raw,at)
            kind=packed&0xffffffff; sym=struct.unpack_from(">IBBHQQ",raw,symtab[4]+24*(packed>>32))
            label=raw[names[4]+sym[0]:].split(b"\0")[0]
            value=sym[4]+addend
            if kind==51: kind,value=38,toc
            elif label==b".TOC.": value=toc+addend
            if kind in (0,10,47,48,49,50,63,64,107,108,109): continue # position independent once segments keep their layout
            if kind not in (1,4,5,6,38,57): raise SystemExit(f"unsupported relocation {kind} {label}")
            a,v=segment(where),segment(value)
            relocs+=struct.pack(">QHBBIq",where-ph[a][3],0,v,a,kind,value-ph[v][3])
    segs=[(1,h[1],h[3]-ph[i][3] if i else 0,(lambda off,d=info-ph[0][3]: off+d) if not i else 0,raw[h[2]:h[2]+h[5]],h[6],h[7]) for i,h in enumerate(ph)]
    segs.append((0x700000a4,0,0,0,bytes(relocs),0,16))
    return image(0xffa4,0,segs)
def fself(elf,compress):
    """Development container: flag 0x8000, no metadata, segments stored in the clear."""
    ph=headers(elf); n=len(ph); eh=0x90; pt=eh+64; ext=pt+56*n; size=(ext+32*n+0x7f)&~0x7f
    out=bytearray(size)
    struct.pack_into(">4sIHHIQQ",out,0,b"SCE\0",2,0x8000,1,0,size,len(elf))
    struct.pack_into(">10Q",out,32,3,0x70,eh,pt,0,ext,0,0,0,0)
    out[eh:eh+64]=elf[:64]; out[pt:pt+56*n]=elf[64:64+56*n]
    for i,h in enumerate(ph):
        data=elf[h[2]:h[2]+h[5]]
        if h[0] not in (1,0x700000a4) or not data: continue
        stored=zlib.compress(data,9) if compress else data
        out+=bytes(-len(out)%16)
        struct.pack_into(">QQIIQ",out,ext+32*i,len(out),len(stored),2 if compress else 1,0,0)
        out+=stored
    return bytes(out)
def iso(path,files):
    """ISO 9660 volume with PS3_GAME/USRDIR and one extent per file."""
    def both(n,f="I"): return struct.pack("<"+f,n)+struct.pack(">"+f,n)
    def rec(name,lba,size,folder=False):
        k=name if isinstance(name,bytes) else name.encode(); l=33+len(k)+(len(k)%2==0)
        return (bytes([l,0])+both(lba)+both(size)+bytes(7)+bytes([2*folder,0,0])+both(1,"H")+bytes([len(k)])+k).ljust(l,b"\0")
    lba=24; usr=b""; game=b""; blobs=[]
    for name,data in files.items():
        blobs.append((lba,data)); r=rec(name.split("/")[-1]+";1",lba,len(data))
        if "/" in name: usr+=r
        else: game+=r
        lba+=(len(data)+2047)//2048 or 1
    pvd=bytearray(2048); pvd[:7]=b"\x01CD001\x01"; pvd[80:88]=both(lba); pvd[128:132]=both(2048,"H"); pvd[156:190]=rec(b"\0",20,2048,True)
    with open(path,"wb") as f:
        def put(at,d): f.seek(at*2048); f.write(d)
        f.truncate(lba*2048); put(16,pvd); put(17,b"\xffCD001\x01"); put(20,rec("PS3_GAME",21,2048,True))
        put(21,game+rec("USRDIR",22,2048,True)); put(22,usr)
        for at,d in blobs: put(at,d)
def pack(out):
    elf=title((out/"title.raw").read_bytes()); prx=module((out/"module.raw").read_bytes())
    (out/"title.elf").write_bytes(elf)
    (out/"title.self").write_bytes(fself(elf,False))
    (out/"title.zself").write_bytes(fself(elf,True))
    usr=out/"disc/PS3_GAME/USRDIR"
    (usr/"DATA.BIN").write_bytes(b"PS3NX2!\n"); (usr/"MODULE.PRX").write_bytes(prx)
    iso(out/"title.iso",{"USRDIR/EBOOT.BIN":fself(elf,True),"USRDIR/DATA.BIN":b"PS3NX2!\n","USRDIR/MODULE.PRX":fself(prx,True)})
    retail=bytearray(fself(elf,False)); struct.pack_into(">H",retail,8,1)
    (out/"encrypted.self").write_bytes(retail)
    print(f"title {len(elf)} bytes, module {len(prx)} bytes, compressed SELF {len(fself(elf,True))} bytes")
if __name__=="__main__":
    if sys.argv[1]=="guest": guest(Path(sys.argv[2]),sys.argv[3],sys.argv[4:])
    elif sys.argv[1]=="link": Path(sys.argv[3]).write_bytes(title(Path(sys.argv[2]).read_bytes()))
    else: {"stubs":stubs,"pack":pack}[sys.argv[1]](Path(sys.argv[2]))
