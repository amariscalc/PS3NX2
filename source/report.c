// SPDX-License-Identifier: MIT
#include "report.h"
#include "loader.h"

static const char *or_none(const char *s) { return s && *s?s:"none"; }
void report_write(FILE *f,const GuestReport *r,const char *error) {
    fprintf(f,"result=%s exited=%d exit=%u cancelled=%d\n",error?error:ppu_status(r->status),r->exited,(unsigned)r->exit_code,r->cancelled);
    fprintf(f,"entry=%08X toc=%08X sdk=%08X container=%s\n",(unsigned)r->entry,(unsigned)r->toc,(unsigned)r->sdk,r->container?"SELF":"ELF");
    fprintf(f,"image_end=%u committed_bytes=%u tls_bytes=%u\n",r->image_size,r->arena_size,r->tls_size);
    fprintf(f,"imports=%u host=%u deferred=%u unresolved_variables=%u prx_loaded=%u\n",
        r->imports,r->hle_imports,r->deferred,r->unresolved_variables,r->modules);
    fprintf(f,"prx_path=%s prx_error=%s\n",or_none(r->module_path),or_none(r->module_error));
    fprintf(f,"missing_module=%s missing_nid=%08X return_pc=%08X\n",or_none(r->missing_module),(unsigned)r->missing_nid,(unsigned)r->missing_lr);
    if (error) return;
    fprintf(f,"steps=%llu calls=%llu pc=%08X opcode=%08X last_call=%llu\n",(unsigned long long)r->steps,
        (unsigned long long)r->calls,(unsigned)r->pc,(unsigned)r->opcode,(unsigned long long)r->syscall_id);
    fprintf(f,"jit_backend=%s failure=%s result=%08X native_blocks=%u inlined=%u called=%u\n",or_none(r->jit_backend),
        or_none(r->jit_failure),(unsigned)r->jit_result,r->jit_blocks,r->jit_inlined,r->jit_called);
    fprintf(f,"blocks=%llu block_hits=%llu retired=%llu\n",(unsigned long long)r->blocks,(unsigned long long)r->block_hits,(unsigned long long)r->blocks_retired);
    fprintf(f,"thread=%08X workers=%u switches=%u joins=%u\n",(unsigned)r->thread_id,r->workers,r->switches,r->joins);
    fprintf(f,"SPU steps=%llu translated=%llu pc=%08X op=%08X GET=%u PUT=%u mailbox=%u/%u\n",(unsigned long long)r->spu.steps,(unsigned long long)r->spu.native_steps,(unsigned)r->spu.pc,
        (unsigned)r->spu.opcode,(unsigned)r->spu.get_bytes,(unsigned)r->spu.put_bytes,(unsigned)r->spu.received,(unsigned)r->spu.sent);
    fprintf(f,"RSX methods=%u clears=%u last=%04x triangles=%u fragments=%u vertices=%u indices=%u texels=%u clipped=%u\n",
        r->methods,r->clears,r->last_method,r->triangles,r->fragments,r->vertices,r->indices,r->texels,r->clipped);
    fprintf(f,"frames=%u size=%ux%u pad_reads=%u audio_blocks=%u files=%u file_bytes=%u\n",
        r->frames,r->width,r->height,r->polls,r->audio_blocks,r->opens,r->bytes);
    fprintf(f,"lr=%08X ctr=%08X cr=%08X\n",(unsigned)r->lr,(unsigned)r->ctr,(unsigned)r->cr);
    for (unsigned i=0;i<32;i++) fprintf(f,"r%u=%016llX%c",i,(unsigned long long)r->gpr[i],i%4==3?'\n':' ');
    uint64_t first=r->calls>TRACE?r->calls-TRACE:0;
    fputs("trace: call thread lr (r3,r4,r5) -> r3\n",f);
    for (uint64_t i=first;i<r->calls;i++) {
        const GuestCall *t=r->trace+i%TRACE;
        const char *name=t->id>=0x7000?hle_call_name(t->id):NULL;
        if (name) fprintf(f,"  %s",name); else fprintf(f,"  sc %u",(unsigned)t->id);
        fprintf(f," %08X %08X (%08X,%08X,%08X) -> %08X\n",(unsigned)t->thread,(unsigned)t->lr,
            (unsigned)t->arg[0],(unsigned)t->arg[1],(unsigned)t->arg[2],(unsigned)t->result);
    }
    fprintf(f,"tty:\n%s\n",r->tty);
}
