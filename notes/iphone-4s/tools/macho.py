"""macho.py PROGRAM x REGEX | FROM TO : a stripped armv7 program (launchd, dyld, SpringBoard...) disassembled, with the strings and
imported functions it uses named: the lines that match, or an address range in hex."""
import struct,sys,re
from capstone import *
b=open(sys.argv[1],"rb").read(); segs=[];secs=[];o=28;sym=None
for _ in range(struct.unpack_from("<I",b,16)[0]):
    c,s=struct.unpack_from("<II",b,o)
    if c==1:
        va,vs,fo,fs=struct.unpack_from("<4I",b,o+24); segs.append((va,vs,fo,fs))
        for i in range(struct.unpack_from("<I",b,o+48)[0]):
            q=o+56+68*i; secs.append((b[q:q+16].rstrip(b"\0").decode(),)+struct.unpack_from("<3I",b,q+32)+struct.unpack_from("<2I",b,q+60))
    if c==2: sym=struct.unpack_from("<4I",b,o+8)
    if c==11: dys=struct.unpack_from("<18I",b,o+8)
    o+=s
def off(v):
    for va,vs,fo,fs in segs:
        if va<=v<va+fs and fs: return v-va+fo
def w(v):
    x=off(v); return struct.unpack_from("<I",b,x)[0] if x is not None else None
def cs(v):
    x=off(v)
    if x is None: return None
    q=b[x:x+160].split(b"\0")[0]
    return q.decode() if len(q)>2 and all(9<=c<127 for c in q) else None
names={}
def sn(i): st=struct.unpack_from("<I",b,sym[0]+12*i)[0]; return b[sym[2]+st:sym[2]+st+80].split(b"\0")[0].decode()
for n,a,z,f,r1,r2 in secs:
    if n.startswith("__symbolstub") or n=="__picsymbolstub4":
        for i in range(z//r2): names[a+i*r2]=sn(struct.unpack_from("<I",b,dys[12]+4*(r1+i))[0])
t=[s for s in secs if s[0]=="__text"][0]
md=Cs(CS_ARCH_ARM,CS_MODE_THUMB); md.skipdata=True
out=[];regs={}
for i in md.disasm(b[t[3]:t[3]+t[2]],t[1]):
    ops=i.op_str.split(", "); note=""
    try:
        if i.mnemonic=="movw": regs[ops[0]]=int(ops[1][1:],0)
        elif i.mnemonic=="movt": regs[ops[0]]=regs.get(ops[0],0)&0xffff|int(ops[1][1:],0)<<16
        elif i.mnemonic=="add" and ops[-1]=="pc":
            v=regs[ops[0]]+i.address+4&0xffffffff; regs[ops[0]]=v; x=cs(v); y=w(v); note=repr(x) if x else "%x"%v+(" -> "+repr(cs(y)) if y and cs(y) else "")
        elif i.mnemonic in("bl","blx") and ops[0][0]=="#": note=names.get(int(ops[0][1:],0),"")
    except Exception: pass
    out.append((i.address,"%06x: %-7s %-28s %s"%(i.address,i.mnemonic,i.op_str,"; "+note if note else "")))
if sys.argv[2]=="x":
    for a,l in out:
        if re.search(sys.argv[3],l): print(l)
else:
    lo,hi=int(sys.argv[2],16),int(sys.argv[3],16)
    print("\n".join(l for a,l in out if lo<=a<=hi))
