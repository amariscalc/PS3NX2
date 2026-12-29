// SPDX-License-Identifier: MIT
// Read only the visible SCE, ELF and program headers. Never map SELF segments.
static uint64_t header_be(const uint8_t *p,unsigned n) {
    uint64_t value=0;
    for (unsigned i=0;i<n;i++) value=value*256+p[i];
    return value;
}
static int header_read(IsoVolume *v,IsoExtent e,uint64_t limit,uint64_t off,void *p,size_t n) {
    return limit<=e.size && off<=limit && n<=limit-off && iso_fetch(v,e.start+off,p,n);
}
static void inspect_self(IsoVolume *v,IsoExtent e,char *report,size_t cap) {
    uint8_t h[112],elf[64],ph[56];
    snprintf(report,cap,"container=SELF\nheader_status=truncated\n");
    if (!header_read(v,e,e.size,0,h,sizeof h)) return;
    unsigned version=(unsigned)header_be(h+4,4),kind=(unsigned)header_be(h+10,2);
    uint64_t limit=header_be(h+16,8),eh=header_be(h+48,8),table=header_be(h+56,8);
    int prefix=snprintf(report,cap,"container=SELF\nsce_version=%u\nsce_type=%u\nheader_bytes=%llu\n",
                        version,kind,(unsigned long long)limit);
    if (prefix<0 || (size_t)prefix>=cap) return;
    report+=prefix;
    cap-=(size_t)prefix;
    snprintf(report,cap,"header_status=unsupported_layout\n");
    if (kind!=1 || version!=2 || eh<sizeof h || table<sizeof h ||
        !header_read(v,e,limit,eh,elf,sizeof elf)) return;
    snprintf(report,cap,"header_status=no_readable_elf64_be\n");
    if (memcmp(elf,"\177ELF\002\002\001",7) || header_be(elf+52,2)!=64) return;
    unsigned count=(unsigned)header_be(elf+56,2);
    snprintf(report,cap,"header_status=invalid_program_table\n");
    if (!count || count>128 || header_be(elf+54,2)!=56 || table>limit ||
        count>(limit-table)/56 || !(table+count*56<=eh || table>=eh+64)) return;
    unsigned loads=0,dynamic=0,prx=0,tls=0;
    uint64_t high=0,load_sum=0,tls_sum=0;
    for (unsigned i=0;i<count;i++) {
        if (!header_read(v,e,limit,table+56*i,ph,sizeof ph)) return;
        uint64_t type=header_be(ph,4);
        dynamic+=type==2 || type==3;
        prx+=type==0x60000002;
        if (type==7) {
            uint64_t size=header_be(ph+40,8);
            if (size>UINT64_MAX-tls_sum || header_be(ph+32,8)>size) return;
            tls_sum+=size;
            ++tls;
        }
        if (type!=1) continue;
        uint64_t va=header_be(ph+16,8),size=header_be(ph+40,8);
        if (size>UINT64_MAX-va || header_be(ph+32,8)>size) return;
        if (size>UINT64_MAX-load_sum) return;
        load_sum+=size;
        if (size && va+size>high) high=va+size;
        ++loads;
    }
    snprintf(report,cap,"header_status=readable\nelf_machine=%u\nelf_type=%u\nelf_entry=0x%llx\n"
             "program_headers=%u\nload_segments=%u\nload_end_exclusive=0x%llx\n"
             "load_memsz_sum=%llu\ntls_memsz_sum=%llu\n"
             "guest_image_limit=0x%x\nload_range_exceeds_limit=%s\n"
             "dynamic_or_interp=%u\ntls_headers=%u\nprx_parameters=%u\n",
             (unsigned)header_be(elf+18,2),(unsigned)header_be(elf+16,2),
             (unsigned long long)header_be(elf+24,8),count,loads,(unsigned long long)high,
             (unsigned long long)load_sum,(unsigned long long)tls_sum,
             (unsigned)ELF_IMAGE_LIMIT,high>ELF_IMAGE_LIMIT?"yes":"no",dynamic,tls,prx);
}
