#!/usr/bin/env python3
"""Random ARMv6K/VFPv2 programs for the 64-bit guest's translator (runtime/guest64/jit.cpp).

Each program is n blocks: every register, flag and VFP register set to random and edge values, six
random words the translator knows, then all registers, N Z C V Q, GE, s0-s31 and the whole FPSCR
printed through service-call lines (each line has r0-r4). tests/guest64/random.sh runs a program
under both guests and compares the lines.
Usage: gen.py <seed> <blocks> <out.elf>      (<out.elf>.txt: each block's address and words)
"""
import random
import struct
import sys
rng=random.Random(int(sys.argv[1])); out=[]
def emit(w): out.append(w&0xffffffff)
G=[0,1,2,3,4,5,6,7,8,9,10,12]
def r(): return rng.choice(G)
VALS=[0,1,2,0x7fffffff,0x80000000,0xffffffff,0xfffffffe,0xff,0x100,0x8000,0xffff8000,0x00ff00ff,31,32,33,63,64,255]
FV=[0,0x80000000,0x3f800000,0xbf800000,0x7f800000,0xff800000,0x7fc00000,0x00000001,0x00800000,0x80400000,0x4f000000,0xcf000000,0x4f800000,0x3eaaaaab,0x40490fdb,0x7f7fffff,0x3effffff,0x3f000000,0x3fc00000]
def val(): return rng.choice(VALS) if rng.random()<.5 else rng.getrandbits(32)
def fval():
    x=rng.random()
    if x<.4: return rng.choice(FV)
    if x<.8: return struct.unpack("<I",struct.pack("<f",rng.uniform(-1000,1000)))[0]
    return rng.getrandbits(32)
def li(rd,v):   # ldr rd,[pc] ; b +4 ; word
    emit(0xE59F0000|rd<<12); emit(0xEA000000); emit(v)
def cond(): return 14 if rng.random()<.6 else rng.randrange(14)
def ins():
    c=cond()<<28; k=rng.random()
    if k<.40:
        op=rng.randrange(16); s=1 if 8<=op<=11 else rng.getrandbits(1)
        rd=0 if 8<=op<=11 else r(); rn=0 if op in(13,15) else r()
        b=c|op<<21|s<<20|rn<<16|rd<<12; m=rng.random()
        if m<.35: return b|1<<25|rng.getrandbits(12)
        if m<.7: return b|rng.getrandbits(5)<<7|rng.getrandbits(2)<<5|r()
        return b|r()<<8|rng.getrandbits(2)<<5|1<<4|r()
    if k<.50:
        op=rng.choice([0,1,2,4,5,6,7]); a,b_,m,n=rng.sample(G,4)
        s=rng.getrandbits(1) if op<2 else 0
        return c|op<<21|s<<20|a<<16|(b_ if op else 0)<<12|m<<8|9<<4|n
    if k<.55:
        op=rng.randrange(4); a,b_,m,n=rng.sample(G,4); y=rng.getrandbits(2)
        rd=b_
        if op==3 or (op==1 and y&1): rd=0
        return c|0x01000080|op<<21|a<<16|rd<<12|m<<8|y<<5|n
    if k<.72:
        t=rng.randrange(9); a,b_,m,n=rng.sample(G,4)
        if t==0: return c|0x06800070|rng.choice([0,2,3,4,6,7])<<20|rng.choice([a,15])<<16|b_<<12|rng.getrandbits(2)<<10|n
        if t==1: return c|rng.choice([0x06BF0F30,0x06BF0FB0,0x06FF0FB0,0x016F0F10])|b_<<12|n
        if t==2: return c|0x06800010|a<<16|b_<<12|rng.getrandbits(5)<<7|rng.getrandbits(1)<<6|n
        if t==3: return c|rng.choice([0x06A00010,0x06E00010])|rng.getrandbits(5)<<16|b_<<12|rng.getrandbits(5)<<7|rng.getrandbits(1)<<6|n
        if t==4: return c|0x07000010|a<<16|rng.choice([b_,15])<<12|m<<8|rng.randrange(4)<<5|n
        if t==5: return c|0x07500010|a<<16|b_<<12|m<<8|rng.choice([0,1,6,7])<<5|n
        if t==6: return c|0x07800010|a<<16|rng.choice([b_,15])<<12|m<<8|n
        if t==7: return c|0x06000F10|rng.choice([1,2,3,5,6,7])<<20|a<<16|b_<<12|rng.choice([0,3,4,7])<<5|n
        return c|0x06800FB0|a<<16|b_<<12|n
    dbl=rng.random()<.25; x=0xB00 if dbl else 0xA00
    def f(hi,lo):   # a register field
        v=rng.randrange(16) if dbl else rng.randrange(32)
        return (v<<hi) if dbl else ((v>>1)<<hi|(v&1)<<lo)
    if rng.random()<.6:
        op=rng.choice([0x00,0x40,0x00100000,0x00100040,0x00200000,0x00200040,0x00300000,0x00300040,0x00800000])
        return c|0x0E000000|x|op|f(12,22)|f(16,7)|f(0,5)
    o2,b7=rng.choice([(0,0),(0,1),(1,0),(1,1),(4,0),(4,1),(5,1),(5,0)])
    if rng.random()<.6: return c|0x0EB00040|x|o2<<16|b7<<7|f(12,22)|(0 if o2==5 else f(0,5))
    s=lambda hi,lo:(lambda v:(v>>1)<<hi|(v&1)<<lo)(rng.randrange(32))
    t=rng.randrange(4)
    if t==0: return c|0x0EB80040|x|rng.getrandbits(1)<<7|f(12,22)|s(0,5)
    if t==1: return c|0x0EBC0040|x|rng.getrandbits(1)<<16|rng.getrandbits(1)<<7|s(12,22)|f(0,5)
    if t==2: return c|0x0EB700C0|x|(s(12,22)|f(0,5) if dbl else rng.randrange(16)<<12|s(0,5))
    return c|0x0EF1FA10
SVC=0xEF00003D; BUF=0x00180000
def dump():
    # mrs r11 -> all flags and GE, then push everything in chunks of r0-r4 through svc lines
    emit(0xE10FB000)              # mrs r11, cpsr
    emit(0xE1A0B82B)              # lsr r11, r11, #16: N Z C V Q and GE
    emit(0xE3CBB0F0); emit(0xE3CBBC07)   # without IT, J and bits 8-10
    li(14,BUF); emit(0xE88E1FFF&~0); # stmia lr, {r0-r12}
    emit(0xE28E0040); emit(0xECA00A20)   # add r0, lr, #64 ; vstmia r0!, {s0-s31}
    emit(0xEEF17A10); emit(0xE5807000)  # vmrs r7, fpscr ; str r7,[r0]
    for o in range(0,196,20):
        li(14,BUF+o); emit(0xE89E001F)       # ldm lr, {r0-r4}
        emit(0xEF000028)
n=int(sys.argv[2]); meta=[]
emit(0xE3A00000)
li(0,0x03000000); emit(0xEEE10A10)           # vmsr fpscr, r0: FZ and DN, as the game
for t in range(n):
    li(0,0x03000000); emit(0xEEE10A10)       # the exception bits start clear
    for i in range(32):
        li(0,fval()); emit(0xEE000A10|(i>>1)<<16|(i&1)<<7)
    li(0,rng.getrandbits(4)<<28|rng.getrandbits(4)<<16); emit(0xE12CF000)   # msr cpsr_fs, r0
    for g in G: li(g,val())
    blk=[ins() for _ in range(6)]
    for x in blk: emit(x)
    meta.append((0x100000+4*(len(out)-6),blk))
    dump()
emit(0xEF000003)
code=b"".join(struct.pack("<I",w) for w in out)
assert len(code)<0x7f000,len(code)

eh=b"\x7fELF\x01\x01\x01"+bytes(9)+struct.pack("<HHIIIIIHHHHHH",2,40,1,0x100000,52,0,0x05000000,52,32,2,40,0,0)
ph=struct.pack("<8I",1,0x1000,0x100000,0x100000,len(code),0x100000,7,0x1000)+struct.pack("<8I",0x6474e551,0,0,0,0,0x4000,6,16)
open(sys.argv[3],"wb").write((eh+ph).ljust(0x1000,b"\0")+code)
open(sys.argv[3]+".txt","w").write("\n".join("%08x "%a+" ".join("%08x"%x for x in b) for a,b in meta))
