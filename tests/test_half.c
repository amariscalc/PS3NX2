// SPDX-License-Identifier: MIT
// Vectorised half conversions against the scalar reference: every half and one float in thirteen.
#include "rsx_shader.h"
#include <stdio.h>
#include <string.h>
int main(void){ unsigned bad=0; for(unsigned i=0;i<65536;i+=4){uint16_t h[4]={i,i+1,i+2,i+3};float o[4];rsx_unhalf4(h,o);for(int k=0;k<4;k++){float e=rsx_unhalf(h[k]);if(memcmp(&e,o+k,4)&&!(e!=e&&o[k]!=o[k]))bad++;}}
 if (bad) return 1;
 for(uint64_t i=0;i<0x100000000ull;i+=4*13){float f[4];uint16_t o[4];for(int k=0;k<4;k++){uint32_t v=(uint32_t)(i+k*13);memcpy(f+k,&v,4);}rsx_half4(f,o);for(int k=0;k<4;k++)if(o[k]!=rsx_half(f[k]))bad++;}
 if (bad) return 1;
 uint32_t e[]={0x33000000,0x33000001,0x33800000,0x387fc000,0x387fe000,0x477fefff,0x477ff000,0x7f800000,0xff800000,0x7fc00000,0x7f800001,0x80000000}; for(int i=0;i<12;i++){float f[4];uint16_t o[4];for(int k=0;k<4;k++)memcpy(f+k,e+i,4);rsx_half4(f,o);if(o[0]!=rsx_half(f[0]))return 1;}
 puts("PASS half conversions"); return 0; }
