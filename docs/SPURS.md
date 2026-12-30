# SPURS

`source/spurs.inc` implements tasksets and `source/jobs.inc` job chains. Structure layouts and the state machine come from RPCS3 (GPL-2.0). No firmware module is used: the policy module that would run on each SPU is replaced by host code, while tasks are real SPU programs running from their local store.

| Area | State |
| --- | --- |
| Instance | create with or without attributes, SPU count, priorities, contention, event queues, finalize |
| Tasksets | up to 16 per instance, selection by priority per SPU and contention, shutdown and join |
| Tasks | up to 128 per taskset, arguments, context save area and local store pattern, exit |
| Task system calls | exit, yield, wait for signal, poll, wait for workload flag |
| Signals | from the PPU, and from tasks that change the taskset with their own atomic code |
| Event flags | PPU set, clear, wait and try wait, automatic and manual clear, waiting tasks in AND and OR mode |

## Job chains

Commands `NOP`, `RESET_PC`, `SYNC`, `LWSYNC`, `NEXT`, `CALL` (three levels), `RET`, `FLUSH`, jobs, `JOBLIST`, `GUARD`, `JTS`, `ABORT` and `END`, urgent commands and calls, job guards, contention and priority per SPU, kick, run, shutdown and join. Each job is a real SPU binary: the host manager gathers its input lists into the local store, passes the job context, runs it and transfers what it queued. Lists of jobs run in parallel on every SPU of the instance.

The layouts of the chain and the commands follow RPCS3. The header of a job binary and the context it receives follow public descriptions and the laboratories, and **have not been checked with a commercial title**. An exception handler or a labelled synchronization stops the title with its name.

Not implemented: custom policy modules (`cellSpursAddWorkload`), taskset version 2, exit code containers, queues, semaphores, barriers, job queues and traces. They are classified as such in [HLE.md](HLE.md) and stop the title with their name.

A blocked task shows up in the report as a dispatch count that stops growing; an inconsistent taskset stops the run with the reason.
