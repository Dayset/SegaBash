#!/usr/bin/env python3
"""Read the SB_PROF sampling profile from a BlastEm GST savestate.
Usage: prof_dump.py STATE.gst out/rom.out
Build: tools/build.sh EXTRA_FLAGS="-fno-store-merging -DSB_PROF
  -DREPLAY_INTERVALS=32 -DPROF_NB=1024" (profile buffer needs the RAM)."""
import sys, struct, subprocess, bisect, os
gst, elf = sys.argv[1], sys.argv[2]
fine = len(sys.argv) > 3
d = open(gst,'rb').read()
ram = d[0x2478:0x2478+0x10000]
i = ram.find(b'PROF')
swap = False
if i < 0:
    # word byte-swapped
    ram = bytes(b for k in range(0,len(ram),2) for b in (ram[k+1], ram[k]))
    i = ram.find(b'PROF'); swap = True
assert i >= 0, 'no magic'
h = struct.unpack('>27I', ram[i:i+108])
magic, base, shift, nb, samples, other, chunks, chunk_lines, chunk_max, phys, sat, steps, bt, bp, bs, pf, pc, sh, ss, sd, sf, sbg, ssl, shl, sth, ckn, ckb = h
if ckn: print(f'CHECK: {ckn} taken turns re-run normally, {ckb} differed')
print(f'STATE HASH after turns: {sth:08x}')
print(f'BACKGROUND: {sh} turns taken from it, {sd} runs finished in {sf/max(sd,1):.1f} frames each ({sbg} before Start), {ssl} frame slices, stack {ss} bytes')
if sh: print(f'PAUSE when taken from it: {shl/sh:.0f} lines ({shl/sh/262:.2f} frames)')
if pc: print(f'PLAYBACK {pc} chunks: {pf/pc:.2f} frames from first to last sample (9 = no dropped frames)')
print(f'BENCH 4 chunks: total {bt} lines = {bt/4:.0f}/chunk ({bt/4/262:.2f} frames); physics {bp/4:.0f}, sprites {bs/4:.0f}')
hist = struct.unpack('>%dH' % nb, ram[i+108:i+108+2*nb])
print(f'swap={swap} samples={samples} out_of_range={other} chunks={chunks} steps={steps}')
if chunks:
    print(f'per chunk: total {chunk_lines/chunks:.0f} lines ({chunk_lines/chunks/262:.2f} frames), max {chunk_max} lines; physics {phys/chunks:.0f}, framing/sprites {sat/chunks:.0f}; physics per step {phys/max(steps,1):.0f} lines')
env = dict(os.environ)
nm = subprocess.run(['m68k-elf-nm','-S','--defined-only',elf],capture_output=True,text=True,env=env).stdout.split('\n')
syms = []
for l in nm:
    p = l.split()
    if len(p) == 4 and p[2] in 'tTwW':
        syms.append((int(p[0],16), int(p[1],16), p[3]))
syms.sort()
starts = [s[0] for s in syms]
def name(a):
    k = bisect.bisect_right(starts, a) - 1
    if k >= 0 and a < syms[k][0] + syms[k][1]: return syms[k][2]
    return '?%x' % a
tot = sum(hist) or 1
agg = {}
for b, c in enumerate(hist):
    if not c: continue
    a = base + (b << shift) + (1 << shift)//2
    agg[name(a) if not fine else '%06x %s' % (base + (b << shift), name(a))] = agg.get(name(a) if not fine else '%06x %s' % (base + (b << shift), name(a)), 0) + c
for k, v in sorted(agg.items(), key=lambda x: -x[1])[:40]:
    print(f'{100*v/tot:5.1f}% {v:6d} {k}')
