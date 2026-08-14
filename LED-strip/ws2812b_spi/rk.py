from fractions import Fraction as F
SPEC={'T0H':(F(40,100),F(15,100)),'T0L':(F(85,100),F(15,100)),
      'T1H':(F(80,100),F(15,100)),'T1L':(F(45,100),F(15,100))}
def win(n): a,b=SPEC[n]; return a-b,a+b
SCH=[(3,1,2),(4,1,3),(6,2,4),(8,2,5)]
def okwin(N,p0,p1):
    lo,hi=F(0),F(10**9)
    for nm,k in [('T0H',p0),('T0L',N-p0),('T1H',p1),('T1L',N-p1)]:
        a,b=win(nm); lo=max(lo,a/k); hi=min(hi,b/k)
    return 1/hi,1/lo          # SCLK MHz 区间
def margins(N,p0,p1,f_mhz):
    t=1/F(f_mhz)              # us
    out=[]
    for nm,k in [('T0H',p0),('T0L',N-p0),('T1H',p1),('T1L',N-p1)]:
        v=k*t; a,b=win(nm); out.append((nm,float(v)*1000,float(min(v-a,b-v))*1000,a<=v<=b))
    return out

for parent,pname in [(198_000_000,'198MHz (默认 sel=0)'),(24_000_000,'24MHz (xin24m, sel=3)')]:
    print(f"\n{'='*74}\n父时钟 {pname}   SCLK = parent/BAUDR, BAUDR 偶数\n{'='*74}")
    for N,p0,p1 in SCH:
        lo,hi=okwin(N,p0,p1)
        # 枚举落在窗口内的偶数 BAUDR
        cands=[]
        for b in range(2,200,2):
            f=F(parent,b)/1_000_000
            if lo<=f<=hi: cands.append((b,f))
        tag=f"N={N}"
        if not cands:
            print(f"{tag:5s} 窗口 {float(lo):6.3f}-{float(hi):6.3f} MHz  -> 无可用 BAUDR  ✗")
            continue
        # 选余量最大的
        best=max(cands,key=lambda c:min(m[2] for m in margins(N,p0,p1,c[1])))
        ms=margins(N,p0,p1,best[1])
        mm=min(m[2] for m in ms)
        print(f"{tag:5s} 窗口 {float(lo):6.3f}-{float(hi):6.3f} MHz  可用 BAUDR {len(cands)} 个  "
              f"最佳 BAUDR={best[0]} -> {float(best[1]):.6f} MHz  最小余量 {mm:5.1f}ns")
        print(f"      {'  '.join(f'{m[0]}={m[1]:.1f}ns' for m in ms)}")
        if len(cands)<=6:
            print(f"      全部候选: {', '.join(f'BAUDR={b}->{float(f):.4f}MHz' for b,f in cands)}")
