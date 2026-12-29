// SPDX-License-Identifier: GPL-2.0-only
// Runs the SPU cases through RPCS3's own SPUInterpreter.cpp and writes the results.
// Built by tools/spu_oracle.sh. The rest of the emulator is not needed.
#include "SPUInterpreter_host.cpp"
#include "spu_cases.h"
#include <cstdio>
#include "spu_estimates.inc"
#include "spu_imm.inc"
const spu_imm_table_t g_spu_imm;
int main() {
    auto *mem=static_cast<spu_thread*>(aligned_alloc(4096,(sizeof(spu_thread)+4095)&~size_t(4095)));
    std::memset(static_cast<void*>(mem),0,sizeof(spu_thread));
    _mm_setcsr(0x1f80|0x6000|0x8040); // truncate and flush denormals
    static const spu_intrp_func_t table[SPU_OP_COUNT]={
#define X(n,v,f,k) &n<>,
SPU_OPS(X)
#undef X
    };
    auto store=[](v128 &r,const uint32_t *w) { for (int i=0;i<4;i++) r._u32[3-i]=w[i]; };
    for (unsigned o=0;o<SPU_OP_COUNT;o++) for (unsigned n=0;n<SPU_CASES;n++) {
        SpuCase c=spu_case(o,n);
        store(mem->gpr[2],c.a); store(mem->gpr[3],c.b); store(mem->gpr[1],c.t);
        spu_opcode_t op{c.op};
        table[o](*mem,op);
        v128 r=mem->gpr[spu_ops[o].form==6?4:1];
        uint32_t w[4]={r._u32[3],r._u32[2],r._u32[1],r._u32[0]};
        std::fwrite(w,4,4,stdout);
    }
}
