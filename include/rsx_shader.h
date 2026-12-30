// SPDX-License-Identifier: MIT
// RSX vertex and fragment microcode: one decoded form shared by the software
// interpreter and the SPIR-V generator.
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef enum {
    RSX_NOP, RSX_MOV, RSX_MUL, RSX_ADD, RSX_MAD, RSX_DP2, RSX_DP2A, RSX_DP3, RSX_DP4, RSX_DPH, RSX_DST, RSX_MIN, RSX_MAX,
    RSX_SLT, RSX_SGE, RSX_SLE, RSX_SGT, RSX_SNE, RSX_SEQ, RSX_SFL, RSX_STR, RSX_SSG, RSX_ARL, RSX_FRC, RSX_FLR,
    RSX_RCP, RSX_RCC, RSX_RSQ, RSX_EXP, RSX_LOG, RSX_EX2, RSX_LG2, RSX_LIT, RSX_LIF, RSX_SIN, RSX_COS, RSX_LRP, RSX_POW, RSX_DIV, RSX_DIVSQ,
    RSX_NRM, RSX_REFL, RSX_DDX, RSX_DDY, RSX_TEX, RSX_TXP, RSX_TXD, RSX_TXB, RSX_TXL, RSX_BEM,
    RSX_PK2, RSX_UP2, RSX_PK4, RSX_UP4, RSX_PKB, RSX_UPB, RSX_PK16, RSX_UP16, RSX_PKG, RSX_UPG,
    RSX_KIL, RSX_BRA, RSX_CAL, RSX_RET, RSX_IF, RSX_LOOP, RSX_BRK, RSX_OPS
} RsxOp;
enum { RSX_SRC_NONE, RSX_SRC_TEMP, RSX_SRC_INPUT, RSX_SRC_CONST }; // FP constants index literal[]
enum { RSX_PREC_REAL, RSX_PREC_HALF, RSX_PREC_FIXED12, RSX_PREC_FIXED9, RSX_PREC_SAT };
enum { RSX_VP_MAX=512, RSX_FP_MAX=512, RSX_VP_CONSTANTS=468, RSX_NO_REG=0xff };
typedef struct {
    uint8_t kind,swizzle[4],negate,absolute,precision,half,relative,perspective; // relative: a0/a1, or the loop counter
    uint16_t index;
} RsxSrc;
typedef struct {
    uint8_t op,mask,saturate,half,precision,scale; // scale 1..3 multiply, 5..7 divide by 2, 4, 8
    uint8_t temp,output;                           // destinations or RSX_NO_REG. ARL writes address registers
    uint8_t set_cc;                                // 0 none, 1 cc0, 2 cc1
    uint8_t test,test_reg,test_swizzle[4];         // lt 1, eq 2, gt 4. Seven means unconditional
    uint8_t address,address_component;             // a0/a1 and component for relative sources
    uint8_t unit,expand;                           // texture unit, _bx2 expansion
    uint8_t paired;                                // reads its sources before the previous instruction writes
    uint8_t boolean,when;                          // branch on a boolean constant instead: bit index + 1
    uint8_t count,first,step;                      // LOOP
    uint8_t end;
    uint16_t target,done;                          // branch or else target, and end of the structure
    RsxSrc src[3];
} RsxInst;
typedef struct {
    int fragment;
    unsigned count;
    RsxInst inst[2*RSX_VP_MAX];
    uint16_t start[RSX_VP_MAX+1];     // VP slot to decoded instruction
    float literal[RSX_FP_MAX][4];
    unsigned literals;
    uint32_t inputs,outputs,textures; // register and unit masks
    uint32_t bytes;                   // microcode size
    int branches,kills,relative;
    unsigned registers;               // fragment: full registers it touches, counted from R0
    const char *error;                // reason when decoding failed
    uint32_t error_word[4];
    unsigned error_at;
    uint64_t hash,code_hash;          // the second ignores fragment literals
} RsxProgram;
int rsx_decode_vertex(RsxProgram *,const uint32_t *words,unsigned count,unsigned start);
// words in the byte order of guest memory, already loaded big-endian.
int rsx_decode_fragment(RsxProgram *,const uint32_t *words,unsigned count);
const char *rsx_op_name(unsigned op);

typedef struct { float v[4]; } RsxVec;
typedef struct {
    const RsxVec *input,*constant;    // 16 attributes, 512 constants
    uint32_t booleans;
    void *user;
    void (*sample)(void *user,unsigned unit,const RsxVec *coord,float lod,RsxVec *out);
} RsxVertexEnv;
// Returns 0 when the step limit is reached.
int rsx_run_vertex(const RsxProgram *,const RsxVertexEnv *,RsxVec output[16]);

// Fragments run in 2x2 quads so that derivatives exist.
typedef struct {
    RsxVec input[15][4];              // WPOS COL0 COL1 FOGC TEX0..TEX9 SSA, per lane
    float inverse_w[4];
    unsigned covered;                 // lanes that may write results
    void *user;
    // mode 0 implicit derivatives, 1 bias, 2 explicit level, 3 gradients
    void (*sample)(void *user,unsigned unit,const RsxVec coord[4],unsigned mode,const float extra[4],const RsxVec *dx,const RsxVec *dy,RsxVec out[4]);
} RsxFragmentEnv;
typedef struct { uint32_t r[48][4]; } RsxRegisters; // raw bits: H registers alias halves of R
// Returns the lanes that survived KIL.
unsigned rsx_run_fragment(const RsxProgram *,const RsxFragmentEnv *,RsxRegisters lane[4]);
void rsx_read_register(const RsxRegisters *,unsigned index,int half,float out[4]);
uint16_t rsx_half(float);
float rsx_unhalf(uint16_t);
void rsx_half4(const float in[4],uint16_t out[4]);
void rsx_unhalf4(const uint16_t in[4],float out[4]);
