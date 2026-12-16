#!/usr/bin/env python3
"""Random programs for the 64-bit guest's translator (runtime/guest64/jit.cpp), beside gen.py: what
that one leaves out. Compared by tests/guest64/random.sh.
  memory  every load and store with its addressing modes, r13, r14 and pc as operands, MRS and MSR,
          VMOV, every rounding mode with FZ and DN on and off, branches that write pc each way
  flags   long blocks of partial flag setters, conditional words and forward branches: a flag the
          translator takes for dead and is read later shows here
Each block ends with all registers, the FPSCR and a checksum of the memory around the buffers printed
through service-call lines.
Usage: gen_flow.py memory|flags <seed> <blocks> <out.elf>      (<out.elf>.txt: the blocks' words)
"""
import random
import struct
import sys
KIND=sys.argv.pop(1)
assert KIND in ("memory","flags"),KIND
rng=random.Random(int(sys.argv[1])); out=[]
def emit(w): out.append(w&0xffffffff)
BUF=0x190000; SLOT=0x1f0000; VFPD=0x1e0000
VALS=[0,1,2,0x7fffffff,0x80000000,0xffffffff,0xfffffffe,0xff,0x100,0x8000,0xffff8000,0x00ff00ff,31,32,33,63,64,255]
FV=[0,0x80000000,0x3f800000,0xbf800000,0x7f800000,0xff800000,0x7fc00000,0xffc00001,0x7f800001,0xff800123,0x00000001,0x00800000,0x80400000,0x4f000000,0xcf000000,0x4f800000,0x3eaaaaab,0x40490fdb,0x7f7fffff,0x3effffff,0x3f000000,0x3fc00000,0x00400000,0x80000003]
def val(): return rng.choice(VALS) if rng.random()<.5 else rng.getrandbits(32)
def fval():
    x=rng.random()
    if x<.5: return rng.choice(FV)
    if x<.8: return struct.unpack("<I",struct.pack("<f",rng.uniform(-1000,1000)))[0]
    return rng.getrandbits(32)
def li(rd,v): emit(0xE59F0000|rd<<12); emit(0xEA000000); emit(v)
def cond(): return 14 if rng.random()<.6 else rng.randrange(14)
def blk():
    regs=list(range(15)); rng.shuffle(regs)
    A,A2,U,X1,X2=regs[:5]; D=regs[5:]     # aligned bases, unaligned base, indices, data
    dst=lambda: rng.choice(D)
    src=lambda: rng.randrange(15)
    srcpc=lambda: 15 if rng.random()<.12 else rng.randrange(15)
    code=[]   # words or ("b",cond,link,n)
    def off12(al):
        o=rng.choice([0,4,8,255,256,257,rng.randrange(64),rng.randrange(4096) if rng.random()<.4 else rng.randrange(128)])
        return o&~3 if al else o
    def mem(last=False):
        c=cond()<<28; k=rng.randrange(9)
        P=rng.getrandbits(1);Uu=rng.getrandbits(1);W=rng.getrandbits(1) if P else 0
        pu=P<<24|Uu<<23|W<<21; wb=W or not P
        L=rng.getrandbits(1)
        if k<=1:   # ldr/str/b immediate
            b=rng.choice([A,A2,U]); B=rng.getrandbits(1)
            if last and L and not wb: rd=b
            else: rd=dst() if L else rng.choice([r for r in range(15) if r!=b or not wb])
            return c|0x04000000|pu|B<<22|L<<20|b<<16|rd<<12|off12(b!=U)
        if k==2:   # register offset
            b=U; x=rng.choice([X1,X2]); B=rng.getrandbits(1); ty=rng.choice([0,0,1,2]); am=rng.choice([0,1,2,3]) if ty==0 else rng.choice([0,1,2,5,31])
            rd=(b if last and L and not wb else x if last and L else dst()) if L else rng.choice([r for r in range(15) if r!=b or not wb])
            return c|0x06000000|pu|B<<22|L<<20|b<<16|rd<<12|am<<7|ty<<5|x
        if k==3:   # halfword, signed
            b=U; i=rng.getrandbits(1); sh=rng.choice([1,2,3]) if L else 1
            rd=(b if last and L and not wb else dst()) if L else rng.choice([r for r in range(15) if r!=b or not wb])
            o=rng.randrange(256)
            return c|0x90|sh<<5|pu|i<<22|L<<20|b<<16|rd<<12|((o>>4)<<8|o&15 if i else rng.choice([X1,X2]))
        if k==4:   # dual
            b=rng.choice([A,A2]); o=rng.randrange(64)*4
            ld=L; cand=[r for r in range(0,14,2) if ((r in D and r+1 in D) if ld else (not wb or b not in (r,r+1)))]
            if not cand: return 0xE1A00000
            rd=rng.choice(cand)
            return c|0x004000D0|(0 if ld else 0x20)|pu|b<<16|rd<<12|(o>>4)<<8|o&15
        if k in(5,6): # ldm stm
            b=rng.choice([A,A2]); W=rng.getrandbits(1)
            if L: lst=sum(1<<r for r in D if rng.random()<.5) or 1<<D[0]
            else:
                lst=rng.getrandbits(15) or 1
                if W and lst>>b&1: lst&=~((1<<b)-1)
            if last and L and not W: lst|=1<<b
            return c|0x08000000|P<<24|Uu<<23|W<<21|L<<20|b<<16|lst
        if k==7:
            b=rng.choice([A,A2]); d=rng.getrandbits(1); v=rng.randrange(16) if d else rng.randrange(32); o=rng.choice([0,1,63,64,255,rng.randrange(256)])
            return c|0x0D000A00|d<<8|Uu<<23|L<<20|b<<16|(v<<12 if d else (v>>1)<<12|(v&1)<<22)|o
        b=rng.choice([A,A2]); d=rng.getrandbits(1); m=rng.choice([(0,1,0),(0,1,1),(1,0,1)])
        if d: v=rng.randrange(16); n=rng.randrange(1,17-v)*2+(1 if rng.random()<.15 else 0); f=v<<12
        else: v=rng.randrange(32); n=rng.randrange(1,33-v); f=(v>>1)<<12|(v&1)<<22
        return c|0x0C000A00|d<<8|m[0]<<24|m[1]<<23|m[2]<<21|L<<20|b<<16|f|n
    def dp():
        c=cond()<<28; k=rng.random()
        if k<.7:
            op=rng.randrange(16); s=1 if 8<=op<=11 else rng.getrandbits(1)
            rd=0 if 8<=op<=11 else dst(); m=rng.random()
            rn=0 if op in(13,15) else (srcpc() if m<.7 else src())
            b=c|op<<21|s<<20|rn<<16|rd<<12
            if m<.35: return b|1<<25|rng.getrandbits(12)
            if m<.7: return b|rng.choice([0,0,1,31,rng.getrandbits(5)])<<7|rng.getrandbits(2)<<5|srcpc()
            return b|src()<<8|rng.getrandbits(2)<<5|1<<4|src()
        if k<.85: # mul, any sharing of sources and dests that is defined
            op=rng.choice([0,0,1,1,2,4,5,6,7]); hi,lo=rng.sample(D,2); s=rng.getrandbits(1) if op<2 else 0
            if op<2: lo=src() if op else 0
            return c|op<<21|s<<20|hi<<16|lo<<12|src()<<8|9<<4|src()
        if k<.9:
            op=rng.randrange(4); y=rng.getrandbits(2); hi,lo=rng.sample(D,2)
            if op!=2: lo=src()
            if op==3 or (op==1 and y&1): lo=0
            return c|0x01000080|op<<21|hi<<16|lo<<12|src()<<8|y<<5|src()
        t=rng.randrange(6)
        if t==0: return c|0x06800070|rng.choice([0,2,3,4,6,7])<<20|rng.choice([src(),15])<<16|dst()<<12|rng.getrandbits(2)<<10|src()
        if t==1: return c|rng.choice([0x06A00010,0x06E00010])|rng.getrandbits(5)<<16|dst()<<12|rng.getrandbits(5)<<7|rng.getrandbits(1)<<6|src()
        if t==2: return c|0x06000F10|rng.choice([1,2,3,5,6,7])<<20|src()<<16|dst()<<12|rng.choice([0,3,4,7])<<5|src()
        if t==3: return c|0x06800FB0|src()<<16|dst()<<12|src()
        if t==4: return c|0x016F0F10|dst()<<12|src()
        return c|0x07000010|dst()<<16|rng.choice([src(),15])<<12|src()<<8|rng.randrange(4)<<5|src()
    def sysr():
        c=cond()<<28; t=rng.randrange(7)
        if t==0: return c|0x0128F000|rng.choice([4,8,12])*0x10000&0x000C0000|0x01200000|0xF000|src()
        if t==1: return [0xE10F0000|(r:=dst())<<12, 0xE3C00000|r<<16|r<<12|0xFF, 0xE3C00C07|r<<16|r<<12]   # mode bits out
        if t==2: return c|0x0EF1FA10
        if t==3: return c|0x0EF10A10|dst()<<12
        if t==4:
            r=dst(); v=rng.getrandbits(4)<<28|rng.getrandbits(4)<<22|(rng.getrandbits(8)&0x9f)
            return [("li",r,v),c|0x0EE10A10|r<<12]
        if t==5:
            d=rng.getrandbits(1); L=rng.getrandbits(1); m=rng.randrange(16) if d else rng.randrange(31)
            a,b=rng.sample(D,2) if L else (src(),src())
            return c|0x0C400A10|d<<8|L<<20|b<<16|a<<12|(m if d else m>>1|(m&1)<<5)
        L=rng.getrandbits(1); r=dst() if L else src()
        if rng.getrandbits(1): return c|0x0E000B10|rng.getrandbits(1)<<21|L<<20|rng.randrange(16)<<16|r<<12
        n=rng.randrange(32); return c|0x0E000A10|L<<20|(n>>1)<<16|(n&1)<<7|r<<12
    def vfp():
        c=cond()<<28; dbl=rng.random()<.3; x=0xB00 if dbl else 0xA00
        def f(hi,lo):
            v=rng.randrange(16) if dbl else rng.randrange(32)
            return (v<<hi) if dbl else ((v>>1)<<hi|(v&1)<<lo)
        s=lambda hi,lo:(lambda v:(v>>1)<<hi|(v&1)<<lo)(rng.randrange(32))
        if rng.random()<.5:
            return c|0x0E000000|x|rng.choice([0,0x40,0x100000,0x100040,0x200000,0x200040,0x300000,0x300040,0x800000])|f(12,22)|f(16,7)|f(0,5)
        if rng.random()<.5:
            o2,b7=rng.choice([(0,0),(0,1),(1,0),(1,1),(4,0),(4,1),(5,1),(5,0)])
            w=0x0EB00040|x|o2<<16|b7<<7|f(12,22)|(0 if o2==5 else f(0,5))
            return [0xE0000000|w,(0xE if rng.random()<.6 else cond())<<28|0x0EF1FA10] if o2>=4 and rng.random()<.6 else c|w
        t=rng.randrange(3)
        if t==0: return c|0x0EB80040|x|rng.getrandbits(1)<<7|f(12,22)|s(0,5)
        if t==1: return c|0x0EBC0040|x|rng.getrandbits(1)<<16|rng.getrandbits(1)<<7|s(12,22)|f(0,5)
        return c|0x0EB700C0|x|(s(12,22)|f(0,5) if dbl else rng.randrange(16)<<12|s(0,5))
    items=[]
    def flg():
        c=cond()<<28; t=rng.randrange(12)
        if t<=2:   # partial definers
            op=rng.choice([0,1,8,9,12,13,14,15]); rd=0 if op in(8,9) else dst(); rn=0 if op in(13,15) else src()
            m=rng.randrange(5)
            o=[1<<25|rng.getrandbits(8),1<<25|rng.getrandbits(12),src(),rng.getrandbits(5)<<7|rng.getrandbits(2)<<5|src(),src()<<8|rng.getrandbits(2)<<5|16|src()][m]
            return c|op<<21|1<<20|rn<<16|rd<<12|o
        if t==3: return c|rng.choice([10,11])<<21|1<<20|src()<<16|src()
        if t==4: return c|rng.choice([5,6,7])<<21|rng.getrandbits(1)<<20|src()<<16|dst()<<12|src()
        if t==5: return c|13<<21|rng.getrandbits(1)<<20|dst()<<12|0x60|src()
        if t in(6,7,8): return rng.randrange(14)<<28|0x03A00000|dst()<<12|rng.getrandbits(8)
        if t==9: return c|rng.choice([0,0x00200000|src()<<12])|1<<20|dst()<<16|src()<<8|0x90|src()
        if t==10:
            f=lambda h,l:(lambda v:(v>>1)<<h|(v&1)<<l)(rng.randrange(32))
            return [c|0x0EB40A40|f(12,22)|f(0,5)]+([(0xE if rng.random()<.7 else cond())<<28|0x0EF1FA10] if rng.random()<.8 else [])
        return c|0x0128F000|src() if rng.random()<.5 else c|0x06A00010|rng.getrandbits(5)<<16|dst()<<12|src()
    for _ in range(rng.randrange(6,14) if KIND=="memory" else rng.randrange(14,40)):
        q=rng.random()
        if KIND=="flags":
            if q<.72: w=flg()
            else: w=("br",rng.choice(["b"]*7+["bl","bx","addpc"]),cond(),rng.randrange(1,7),dst())
        elif q<.33: w=mem()
        elif q<.6: w=dp()
        elif q<.7: w=sysr()
        elif q<.8: w=vfp()
        else: w=("br",rng.choice(["b","b","b","b","bl","bx","ldrpc","addpc","popc","movpc","blx"]),cond(),rng.randrange(1,4),dst())
        if isinstance(w,tuple) and 14 in (A,A2,U,X1,X2) and w[1] in("bl","blx"): w=("br","b")+w[2:]
        items.append(w if isinstance(w,list) else [w])
    if rng.random()<.3: items.append([mem(True)])
    # setup
    words=[]
    mode=0x03000000 if rng.random()<.4 else rng.getrandbits(4)<<22
    setup=[("li",0,VFPD),("vd",0),("li",0,mode),0xEEE10A10,("li",0,rng.getrandbits(4)<<28|rng.getrandbits(4)<<16|rng.getrandbits(1)<<27),0xE12CF000]
    base={A:BUF+4*rng.randrange(-32,32),A2:BUF+4*rng.randrange(-32,32),U:BUF+rng.randrange(-128,128),X1:rng.randrange(128),X2:rng.randrange(128)}
    for r in range(15): setup.append(("li",r,base.get(r,0) if r in base else val()))
    return setup,items,(A,A2,U,X1,X2)
meta=[]
def put(w,fix):
    if isinstance(w,tuple) and w[0]=="li": li(w[1],w[2])
    elif isinstance(w,tuple) and w[0]=="vd": emit(0xECB00A20)  # vldmia r0!,{s0-s31}
    else: emit(w)
def here(): return 0x100000+4*len(out)
def block(t):
    setup,items,roles=blk()
    for w in setup: put(w,None)
    start=here(); pos=[]; fixes=[]
    for it in items:
        pos.append(len(out))
        for w in it:
            if isinstance(w,tuple) and w[0]=="br":
                _,k,c,n,r=w; i=len(pos)-1
                if k in("b","bl"): fixes.append((len(out),"b",i+1+n)); emit(c<<28|(0x0B000000 if k=="bl" else 0x0A000000))
                elif k in("bx","movpc","blx"):
                    emit(0xE59F0000|r<<12); emit(0xEA000000); fixes.append((len(out),"a",i+1+n)); emit(0)
                    emit(c<<28|{"bx":0x012FFF10,"blx":0x012FFF30,"movpc":0x01A0F000}[k]|r)
                elif k=="ldrpc": fixes.append((len(out)+2,"a",i+1+n)); emit(c<<28|0x059FF000); emit(0xEA000000); emit(0)
                elif k=="addpc": fixes.append((len(out),"p",i+1+n)); emit(c<<28|0x028FF000)
                elif k=="popc":  # adr r,lit ; ldm r,{r,pc} ; b ; lits
                    emit(0xE28F0004|r<<12); emit(c<<28|0x08900000|r<<16|1<<r|0x8000); emit(0xEA000001); emit(val()); fixes.append((len(out),"a",i+1+n)); emit(0)
            else: put(w,None)
    end=len(out); pos+= [end]*9
    for at,k,i in fixes:
        tg=pos[i]
        if k=="b": out[at]|=(tg-at-2)&0xffffff
        elif k=="a": out[at]=0x100000+4*tg
        else:
            d=4*(tg-at-2)
            if d<0: out[at]=(out[at]&0xf0000000)|0x024FF000|-d
            else: out[at]|=d
            assert abs(d)<256
    meta.append("%08x-%08x roles %s: "%(start,here(),roles)+" ".join("%08x"%x for x in out[(start-0x100000)//4:]))
    # dump: r14 and r13 by pc-relative stores into words never read pc-relative
    emit(0xE58FE008); emit(0xE58FD008); emit(0xE58FC008); emit(0xEA000002)
    sl=here(); emit(0);emit(0);emit(0)
    assert sl==0x100000+4*(len(out)-3)
    li(14,SLOT); emit(0xE88E0FFF)     # stmia r14,{r0-r11}
    li(12,sl); emit(0xE89C000E); emit(0xE28E0030); emit(0xE880000E) # r1-r3 = r14 r13 r12
    emit(0xE10F1000); emit(0xE3C110FF); emit(0xE3C11C07); emit(0xE58E103C)  # cpsr, low 11 bits out
    emit(0xE28E0040); emit(0xECA00A20); emit(0xEEF11A10); emit(0xE5801000)
    li(13,0x0FFFFF00)
    # checksum of memory BUF-0x2800..+0x2800
    li(5,BUF-0x2800); li(6,BUF+0x2800); emit(0xE3A07000)
    emit(0xE4958004); emit(0xE0287267) ; emit(0xE0877187); emit(0xE1550006); emit(0x3AFFFFFA)
    emit(0xE5807004); 
    for o in range(0,0xC8+8,20):
        li(14,SLOT+o); emit(0xE89E001F); emit(0xEF000028)
n=int(sys.argv[2])
emit(0xE3A00000)
# VFPD and BUF filled from a word table
vt=[fval() for _ in range(32)]
for t in range(n):
    li(1,VFPD); 
    for i in range(0,32,4):
        for j in range(4): li(2+j,fval())
        emit(0xE8A1003C)
    block(t)
emit(0xEF000003)
while len(out)%1024>700 or len(out)%1024==0: emit(0)
code=b"".join(struct.pack("<I",w) for w in out)
assert len(code)<0x7f000,len(code)
eh=b"\x7fELF\x01\x01\x01"+bytes(9)+struct.pack("<HHIIIIIHHHHHH",2,40,1,0x100000,52,0,0x05000000,52,32,2,40,0,0)
ph=struct.pack("<8I",1,0x1000,0x100000,0x100000,len(code),0x100000,7,0x1000)+struct.pack("<8I",0x6474e551,0,0,0,0,0x4000,6,16)
open(sys.argv[3],"wb").write((eh+ph).ljust(0x1000,b"\0")+code)
open(sys.argv[3]+".txt","w").write("\n".join(meta))
