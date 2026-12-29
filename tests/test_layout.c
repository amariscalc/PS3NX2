// SPDX-License-Identifier: MIT
#include "elf64.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static void put(uint8_t *p,uint64_t value) {
    for (unsigned j=8;j;j--) { p[j-1]=(uint8_t)value; value>>=8; }
}
int main(int argc,char **argv) {
    assert(argc==2);
    FILE *f=fopen(argv[1],"rb");
    assert(f && !fseek(f,0,SEEK_END));
    long length=ftell(f);
    assert(length>4096);
    rewind(f);
    uint8_t *file=malloc((size_t)length);
    assert(file && fread(file,1,length,f)==(size_t)length);
    fclose(f);
    ElfLayout plan={0};
    assert(elf64_layout(file,length,&plan)==ELF64_OK);
    assert(plan.image_size==260*1024*1024 && plan.tls_size==276 && plan.tls_file==4);
    uint8_t *high=file+64+5*56,*tls=high+56;
    put(high+16,ELF_IMAGE_LIMIT-0x660);
    assert(elf64_layout(file,length,&plan)==ELF64_OK && plan.image_size==ELF_IMAGE_LIMIT);
    put(high+16,ELF_IMAGE_LIMIT-0x65f);
    assert(elf64_layout(file,length,&plan)==ELF64_RANGE);
    put(high+16,UINT64_MAX-8);
    assert(elf64_layout(file,length,&plan)==ELF64_RANGE);
    put(high+16,0x1034e000);
    put(tls+40,3);
    assert(elf64_layout(file,length,&plan)==ELF64_FORMAT);
    put(tls+40,256*1024+1);
    assert(elf64_layout(file,length,&plan)==ELF64_FORMAT);
    put(tls+40,64);
    put(tls+48,24);
    assert(elf64_layout(file,length,&plan)==ELF64_FORMAT);
    put(tls+48,16);
    put(tls+8,length-1);
    assert(elf64_layout(file,length,&plan)==ELF64_FORMAT);
    free(file);
    puts("PASS: ELF image ceiling, address overflow and static TLS bounds");
}
