// SPDX-License-Identifier: MIT
#include "report.h"
#include "loader.h"
#include "gpu.h"

static const char *or_none(const char *s) { return s && *s?s:"none"; }
static const char *level_name(unsigned l) { static const char *n[]={"unknown","not implemented","not compatible","partial","complete"}; return n[l<5?l:0]; }
const char *report_outcome(const GuestReport *r,const char *error) {
    if (error) return error;
    if (r->cancelled) return "stopped by the user";
    if (r->hung) return "watchdog: no activity";
    if (r->exited) return "guest exited";
    if (r->missing_nid) return "missing import";
    if (r->spu_error) return r->spu_error;
    if (r->rsx_error[0]) return r->rsx_error;
    switch (r->status) {
    case PPU_DEADLOCK: return "every guest thread waits for something that cannot happen";
    case PPU_BUDGET: return "work limit reached";
    default: return ppu_status(r->status);
    }
}
ReportStage report_stage(const GuestReport *r,const char *error) {
    if (error) return REPORT_REJECTED;
    if (r->exited) return REPORT_FINISHED;
    if (r->rsx.draws && r->frames>30) return REPORT_DRAWS;
    if (r->frames) return REPORT_FRAMES;
    return r->calls>10?REPORT_BOOTS:REPORT_LOADS;
}
static void rate(FILE *f,const GuestReport *r) {
    double seconds=(double)r->elapsed_us/1e6;
    if (seconds>.05) fprintf(f,"seconds=%.2f ppu_mips=%.1f spu_mips=%.1f fps=%.1f\n",seconds,(double)r->steps/1e6/seconds,(double)r->spu.steps/1e6/seconds,r->frames/seconds);
}
void report_write(FILE *f,const GuestReport *r,const char *error) {
    fprintf(f,"result=%s exited=%d exit=%u cancelled=%d\nreason=%s\n",error?error:ppu_status(r->status),r->exited,(unsigned)r->exit_code,r->cancelled,report_outcome(r,error));
    fprintf(f,"entry=%08X toc=%08X sdk=%08X container=%s\n",(unsigned)r->entry,(unsigned)r->toc,(unsigned)r->sdk,r->container?"SELF":"ELF");
    fprintf(f,"image_end=%u committed_bytes=%u tls_bytes=%u\n",r->image_size,r->arena_size,r->tls_size);
    fprintf(f,"imports=%u host=%u deferred=%u unresolved_variables=%u prx_loaded=%u\n",
        r->imports,r->hle_imports,r->deferred,r->unresolved_variables,r->modules);
    fprintf(f,"prx_path=%s prx_error=%s\n",or_none(r->module_path),or_none(r->module_error));
    if (*r->system_modules) fprintf(f,"system_modules: %s\n",r->system_modules);
    fprintf(f,"missing_module=%s missing_nid=%08X missing_name=%s return_pc=%08X\n",or_none(r->missing_module),(unsigned)r->missing_nid,
        r->missing_nid?or_none(hle_name(r->missing_module,r->missing_nid)):"none",(unsigned)r->missing_lr);
    if (r->missing_count) fprintf(f,"unprovided imports: %u\n",r->missing_count);
    for (unsigned i=0;i<r->missing_count && i<MISSING;i++) fprintf(f,"  %-20s %08X %-40s %s\n",r->missing[i].module,(unsigned)r->missing[i].nid,or_none(hle_name(r->missing[i].module,r->missing[i].nid)),level_name(r->missing[i].level));
    if (error) return;
    fprintf(f,"steps=%llu calls=%llu pc=%08X opcode=%08X last_call=%llu\n",(unsigned long long)r->steps,
        (unsigned long long)r->calls,(unsigned)r->pc,(unsigned)r->opcode,(unsigned long long)r->syscall_id);
    rate(f,r);
    fprintf(f,"jit_backend=%s failure=%s result=%08X native_blocks=%u regions=%u inlined=%u called=%u translated=%.1f%%\n",or_none(r->jit_backend),
        or_none(r->jit_failure),(unsigned)r->jit_result,r->jit_blocks,r->jit_regions,r->jit_inlined,r->jit_called,r->steps?100.*(double)r->native_steps/(double)r->steps:0);
    fprintf(f,"blocks=%llu block_hits=%llu retired=%llu peak_bytes=%llu\n",(unsigned long long)r->blocks,(unsigned long long)r->block_hits,(unsigned long long)r->blocks_retired,(unsigned long long)r->peak_bytes);
    fprintf(f,"thread=%08X workers=%u switches=%u joins=%u alive=%u\n",(unsigned)r->thread_id,r->workers,r->switches,r->joins,r->threads_alive);
    static const char *states[]={"unused","created","ready","waiting","finished"};
    for (unsigned i=0;i<r->threads_alive;i++) fprintf(f,"  %08X %-8s pc=%08X lr=%08X blocked=%08X priority=%d\n",(unsigned)r->thread_state[i].id,states[(unsigned)r->thread_state[i].state<5?r->thread_state[i].state:0],
        (unsigned)r->thread_state[i].pc,(unsigned)r->thread_state[i].lr,(unsigned)r->thread_state[i].blocked,r->thread_state[i].priority);
    fprintf(f,"SPU steps=%llu translated=%llu pc=%08X op=%08X GET=%u PUT=%u mailbox=%u/%u\n",(unsigned long long)r->spu.steps,(unsigned long long)r->spu.native_steps,(unsigned)r->spu.pc,
        (unsigned)r->spu.opcode,(unsigned)r->spu.get_bytes,(unsigned)r->spu.put_bytes,(unsigned)r->spu.received,(unsigned)r->spu.sent);
    if (r->job_chains) fprintf(f,"SPURS job_chains=%u commands=%u jobs=%u finished=%u errors=%u input_bytes=%llu\n",r->job_chains,r->job_commands,r->jobs,r->jobs_finished,r->job_errors,(unsigned long long)r->job_input);
    fprintf(f,"host spu_workers=%u rsx_thread=%d rsx_busy_us=%llu present_us=%llu audio_thread=%d audio_rate=%.5f audio_gaps=%u\n",r->spu_workers,r->rsx_thread,(unsigned long long)r->rsx_busy_us,(unsigned long long)r->present_us,r->audio_thread,r->audio_rate,r->audio_gaps);
    for (unsigned i=0;i<r->spus_alive;i++) fprintf(f,"  SPU %08X state=%u pc=%05X op=%08X events=%03X/%03X line=%08X stall=%u in=%u out=%u intr=%u queued=%u\n",(unsigned)r->spu_state[i].id,(unsigned)r->spu_state[i].state,(unsigned)r->spu_state[i].pc,(unsigned)r->spu_state[i].op,
        (unsigned)r->spu_state[i].events,(unsigned)r->spu_state[i].mask,(unsigned)r->spu_state[i].reservation,(unsigned)r->spu_state[i].stall,(unsigned)r->spu_state[i].mail&255,(unsigned)r->spu_state[i].mail>>8&1,(unsigned)r->spu_state[i].mail>>9&1,(unsigned)r->spu_state[i].queued);
    fprintf(f,"SPU groups=%u threads=%u running=%u dma=%u queued=%u atomics=%u stalls=%u blocks=%u error=%s\n",r->spu_groups,r->spu_threads,r->spu_groups_running,r->spu.dma_commands,r->mfc_queued,r->spu.atomics,(unsigned)r->spu.stalls,r->spu_blocks,or_none(r->spu_error));
    if (r->spurs_dispatches) fprintf(f,"SPURS dispatches=%u system_calls=%u finished=%u\n",r->spurs_dispatches,r->spurs_syscalls,r->spurs_finished);
    if (r->spu_error) for (unsigned i=0;i<128;i++) fprintf(f,"s%-3u %08X %08X %08X %08X%c",i,(unsigned)r->spu_registers[i][0],(unsigned)r->spu_registers[i][1],(unsigned)r->spu_registers[i][2],(unsigned)r->spu_registers[i][3],i%2?'\n':' ');
    fprintf(f,"RSX methods=%u clears=%u last=%04x triangles=%u fragments=%u vertices=%u indices=%u texels=%u clipped=%u\n",
        r->methods,r->clears,r->last_method,r->triangles,r->fragments,r->vertices,r->indices,r->texels,r->clipped);
    fprintf(f,"RSX backend=%s draws=%llu culled=%u vertex_programs=%u fragment_programs=%u transfers=%llu semaphores=%llu error=%s (%08X %08X %08X %08X)\n",or_none(r->graphics),(unsigned long long)r->rsx.draws,r->rsx.culled,
        r->rsx.vertex_compiles,r->rsx.fragment_compiles,(unsigned long long)r->rsx.transfers,(unsigned long long)r->rsx.semaphores,or_none(r->rsx_error),(unsigned)r->rsx_words[0],(unsigned)r->rsx_words[1],(unsigned)r->rsx_words[2],(unsigned)r->rsx_words[3]);
    if (r->gpu_stats) {
        const GpuStats *g=r->gpu_stats;
        fprintf(f,"GPU draws=%llu software_draws=%llu last_reason=%s programs=%u/%u compile_ms=%.1f surfaces=%u textures=%u uploads=%llu upload_bytes=%llu downloads=%llu\n",(unsigned long long)g->draws,(unsigned long long)g->fallbacks,or_none(g->last_fallback),
            (unsigned)g->compiled,g->programs,(double)g->compile_us/1000,g->surfaces,g->textures,(unsigned long long)g->uploads,(unsigned long long)g->upload_bytes,(unsigned long long)g->downloads);
    }
    fprintf(f,"frames=%u size=%ux%u pad_reads=%u audio_blocks=%u files=%u file_bytes=%u\n",
        r->frames,r->width,r->height,r->polls,r->audio_blocks,r->opens,r->bytes);
    fprintf(f,"audio_dropped_blocks=%u audio_clipped=%u rumbles=%u dialogs=%u socket_calls=%u media_units=%u pictures=%u decode_us=%llu\n",r->audio_underruns,r->audio_clipped,r->rumbles,r->dialogs,r->net_calls,r->media_units,r->media_pictures,(unsigned long long)r->media_us);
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
static void quoted(FILE *f,const char *s) {
    fputc('"',f);
    for (const unsigned char *p=(const unsigned char*)(s?s:"");*p;p++) {
        if (*p=='"' || *p=='\\') fprintf(f,"\\%c",*p);
        else if (*p<32 || *p==127) fprintf(f,"\\u%04x",*p);
        else fputc(*p,f); // UTF-8 passes through
    }
    fputc('"',f);
}
static void field(FILE *f,const char *name,const char *value) { fprintf(f,"\"%s\":",name); quoted(f,value); fputc(',',f); }
void report_json(FILE *f,const GuestReport *r,const char *error,const ReportContext *c) {
    static const char *stages[]={"rejected","loads","boots","frames","draws","finished"};
    #define N(name,value) fprintf(f,"\"" name "\":%llu,",(unsigned long long)(value))
    fputs("{",f);
    field(f,"version",c->version); field(f,"commit",c->commit); field(f,"title",c->title); field(f,"id",c->id); field(f,"boot",c->boot); field(f,"config",c->config);
    field(f,"stage",stages[report_stage(r,error)]); field(f,"reason",report_outcome(r,error));
    fprintf(f,"\"exited\":%s,\"cancelled\":%s,\"hung\":%s,",r->exited?"true":"false",r->cancelled?"true":"false",r->hung?"true":"false");
    N("exit_code",r->exit_code); N("elapsed_us",r->elapsed_us);
    fputs("\n\"loader\":{",f); N("entry",r->entry); N("toc",r->toc); N("sdk",r->sdk); N("imports",r->imports); N("host_functions",r->hle_imports); N("modules",r->modules); N("unresolved_variables",r->unresolved_variables);
    field(f,"module_error",r->module_error); field(f,"system_modules",r->system_modules);
    fputs("\"missing\":[",f);
    for (unsigned i=0;i<r->missing_count && i<MISSING;i++) {
        fprintf(f,"%s\n{",i?",":""); field(f,"module",r->missing[i].module); fprintf(f,"\"nid\":\"%08X\",",(unsigned)r->missing[i].nid); field(f,"name",hle_name(r->missing[i].module,r->missing[i].nid));
        fprintf(f,"\"level\":\"%s\"}",level_name(r->missing[i].level));
    }
    fputs("],\"missing_call\":",f);
    if (r->missing_nid) { fprintf(f,"{\"nid\":\"%08X\",\"lr\":%u,",(unsigned)r->missing_nid,(unsigned)r->missing_lr); field(f,"module",r->missing_module); fputs("\"name\":",f); quoted(f,hle_name(r->missing_module,r->missing_nid)); fputs("}",f); }
    else fputs("null",f);
    fputs("},\n\"ppu\":{",f); N("instructions",r->steps); N("translated_instructions",r->native_steps); N("blocks_decoded",r->blocks); N("blocks_translated",r->jit_blocks); N("regions",r->jit_regions); N("blocks_in_regions",r->jit_region_blocks); N("block_runs",r->block_hits); N("blocks_retired",r->blocks_retired);
    N("operations_translated",r->jit_inlined); N("operations_calling_interpreter",r->jit_called); field(f,"backend",r->jit_backend); field(f,"backend_failure",r->jit_failure);
    N("pc",r->pc); N("opcode",r->opcode); N("lr",r->lr); N("ctr",r->ctr); N("cr",r->cr);
    fputs("\"gpr\":[",f); for (unsigned i=0;i<32;i++) fprintf(f,"%s\"%016llX\"",i?",":"",(unsigned long long)r->gpr[i]);
    fputs("]},\n\"threads\":[",f);
    for (unsigned i=0;i<r->threads_alive;i++) fprintf(f,"%s{\"id\":%u,\"state\":%d,\"pc\":%u,\"lr\":%u,\"blocked\":%u,\"priority\":%d}",i?",":"",(unsigned)r->thread_state[i].id,r->thread_state[i].state,(unsigned)r->thread_state[i].pc,(unsigned)r->thread_state[i].lr,(unsigned)r->thread_state[i].blocked,r->thread_state[i].priority);
    fputs("],\n\"spu\":{",f); N("instructions",r->spu.steps); N("translated_instructions",r->spu.native_steps); N("blocks_translated",r->spu_blocks); N("groups_created",r->spu_groups); N("host_workers",r->spu_workers); N("job_chains",r->job_chains); N("jobs",r->jobs); N("jobs_finished",r->jobs_finished); N("job_errors",r->job_errors); N("job_input_bytes",r->job_input); N("threads_created",r->spu_threads); N("groups_running",r->spu_groups_running);
    N("dma_commands",r->spu.dma_commands); N("dma_queued",r->mfc_queued); N("get_bytes",r->spu.get_bytes); N("put_bytes",r->spu.put_bytes); N("atomics",r->spu.atomics); N("spurs_dispatches",r->spurs_dispatches); N("spurs_tasks_finished",r->spurs_finished);
    N("pc",r->spu.pc); N("opcode",r->spu.opcode); field(f,"error",r->spu_error);
    fputs("\"registers\":",f);
    if (r->spu_error) { fputc('[',f); for (unsigned i=0;i<128;i++) fprintf(f,"%s\"%08X%08X%08X%08X\"",i?",":"",(unsigned)r->spu_registers[i][0],(unsigned)r->spu_registers[i][1],(unsigned)r->spu_registers[i][2],(unsigned)r->spu_registers[i][3]); fputc(']',f); } else fputs("null",f);
    fputs("},\n\"rsx\":{",f); field(f,"backend",r->graphics); N("frames",r->frames); N("width",r->width); N("height",r->height); N("methods",r->rsx.methods); N("draws",r->rsx.draws); N("vertices",r->rsx.vertices); N("triangles",r->rsx.triangles); N("fragments",r->rsx.fragments);
    N("vertex_programs",r->rsx.vertex_compiles); N("fragment_programs",r->rsx.fragment_compiles); N("transfers",r->rsx.transfers); N("semaphores",r->rsx.semaphores); N("last_method",r->rsx.last_method);
    if (r->gpu_stats) { const GpuStats *g=r->gpu_stats; N("gpu_draws",g->draws); N("software_draws",g->fallbacks); field(f,"software_reason",g->last_fallback); N("shader_compile_us",g->compile_us); N("uploads",g->uploads); N("downloads",g->downloads); }
    fprintf(f,"\"error_words\":[%u,%u,%u,%u],\"error\":",(unsigned)r->rsx_words[0],(unsigned)r->rsx_words[1],(unsigned)r->rsx_words[2],(unsigned)r->rsx_words[3]); quoted(f,r->rsx_error);
    fputs("},\n\"audio\":{",f); N("blocks",r->audio_blocks); N("dropped_blocks",r->audio_underruns); fprintf(f,"\"clipped_samples\":%u},\n\"memory\":{",r->audio_clipped); N("committed_bytes",r->arena_size); N("peak_bytes",r->peak_bytes); fprintf(f,"\"video_bytes\":%llu},\n\"calls\":[",(unsigned long long)r->vram_bytes);
    uint64_t first=r->calls>TRACE?r->calls-TRACE:0;
    for (uint64_t i=first;i<r->calls && !error;i++) {
        const GuestCall *t=r->trace+i%TRACE;
        fprintf(f,"%s\n{\"id\":%u,\"name\":",i>first?",":"",(unsigned)t->id); quoted(f,t->id>=0x7000?hle_call_name(t->id):"");
        fprintf(f,",\"thread\":%u,\"lr\":%u,\"arguments\":[%u,%u,%u],\"result\":%u}",(unsigned)t->thread,(unsigned)t->lr,(unsigned)t->arg[0],(unsigned)t->arg[1],(unsigned)t->arg[2],(unsigned)t->result);
    }
    fputs("],\n\"tty\":",f); quoted(f,r->tty); fputs("}\n",f);
    #undef N
}
