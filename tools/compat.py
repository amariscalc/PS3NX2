#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Runs programs that were not written for this emulator and compares them with what they are known to print.
  compat.py <compat_run> <dir with .self/.elf> <out dir> [--expect tests/compat/psl1ght.txt] [--markdown table.md] [--only a,b]
A program counts as OK when it ends (or keeps running) as listed, draws the frames and prints the texts. Programs without an
entry are run and reported. Every result is what this run produced: nothing is carried over."""
import argparse, json, os, subprocess, sys, time
from pathlib import Path
a=argparse.ArgumentParser(); a.add_argument("runner"); a.add_argument("programs"); a.add_argument("out"); a.add_argument("--expect"); a.add_argument("--markdown"); a.add_argument("--only"); a=a.parse_args()
expect={}
if a.expect:
    for line in Path(a.expect).read_text().splitlines():
        if line and line[0]!="#": n,v,s,f,c,t=line.split("|",5); expect[n]=(v,int(s),int(f),c,[x for x in t.split(";;") if x])
out=Path(a.out).resolve(); out.mkdir(parents=True,exist_ok=True); rows=[]
only=set(a.only.split(",")) if a.only else None
for p in sorted(Path(a.programs).iterdir()):
    if p.suffix not in (".self",".elf") or (only and p.stem not in only): continue
    verdict,seconds,frames,client,texts=expect.get(p.stem,(None,8,0,"",[]))
    for attempt in range(2):
        env=dict(os.environ); env.pop("CLIENT",None)
        if client: env["CLIENT"]=client
        for old in out.glob(p.stem+".*"): old.unlink()
        started=time.time()
        try: subprocess.run([str(Path(a.runner).resolve()),str(p.resolve()),str(out),str(seconds)],env=env,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=seconds+60); crashed=False
        except subprocess.TimeoutExpired: crashed=True
        r=json.loads((out/(p.stem+".json")).read_text()) if (out/(p.stem+".json")).exists() else {"verdict":"crash" if not crashed else "hang","frames":0,"colors":0,"audible_blocks":0,"reason":"the emulator itself stopped"}
        said=(out/(p.stem+".tty")).read_text(errors="replace") if (out/(p.stem+".tty")).exists() else ""
        heard=(out/(p.stem+".net")).read_text(errors="replace") if (out/(p.stem+".net")).exists() else ""
        missing=[t for t in texts if t.removeprefix("net:") not in (heard if t.startswith("net:") else said)]
        ok=None if verdict is None else r["verdict"] in verdict.split("/") and r["frames"]>=frames and not missing and "FAIL" not in said
        if ok or ok is None: break
        time.sleep(2)
    note="" if ok or ok is None else (f"expected {verdict!r}" if r["verdict"] not in verdict.split("/") else f"missing text {missing[0]!r}" if missing else f"{r['frames']} frames" if r["frames"]<frames else "the program reports a failure")
    rows.append((p.stem,ok,r,note,time.time()-started,attempt))
    print(f"{'OK  ' if ok else '--  ' if ok is None else 'FAIL'} {p.stem:18} {r['verdict']:22} {r['frames']:5} frames {r.get('audible_blocks',0):5} audible  {note or r.get('reason','')}{' (second attempt)' if attempt and ok else ''}",flush=True)
good=sum(1 for x in rows if x[1]); known=sum(1 for x in rows if x[1] is not None)
print(f"{good} of {known} programs behave as listed")
if a.markdown:
    with open(a.markdown,"w") as f:
        f.write("| Program | Result | Verdict | Frames | Audible blocks | PPU instructions | SPU instructions | RSX draws |\n|---|---|---|---:|---:|---:|---:|---:|\n")
        for n,ok,r,note,_,_ in rows: f.write(f"| {n} | {'OK' if ok else 'not listed' if ok is None else 'FAIL: '+note} | {r['verdict']} | {r['frames']} | {r.get('audible_blocks',0)} | {r.get('ppu',0):,} | {r.get('spu',0):,} | {r.get('draws',0):,} |\n")
sys.exit(good!=known)
