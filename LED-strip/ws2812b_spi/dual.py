from fractions import Fraction as F
# 经典 (WS2812B/V2/V4): 典型 +/-0.15us
CLASSIC={'T0H':(250,550),'T0L':(700,1000),'T1H':(650,950),'T1L':(300,600)}
# V5 数据手册. 注意 T1L 一行 (580~1000) 与 800kHz 自相矛盾, 按经典处理并标注
V5     ={'T0H':(220,380),'T0L':(580,1000),'T1H':(580,1000),'T1L':(300,600)}
def envelope(*specs):
    out={}
    for k in CLASSIC:
        lo=max(s[k][0] for s in specs); hi=min(s[k][1] for s in specs)
        out[k]=(lo,hi)
    return out
SCH=[(3,1,2,'100','110'),(4,1,3,'1000','1110'),(6,2,4,'110000','111100'),(8,2,5,'11000000','11111000')]
def band(env,N,p0,p1):
    lo,hi=F(0),F(10**9)
    for nm,k in [('T0H',p0),('T0L',N-p0),('T1H',p1),('T1L',N-p1)]:
        a,b=env[nm]; lo=max(lo,F(a,k)); hi=min(hi,F(b,k))
    return lo,hi                      # t 的 ns 区间
def marg(env,N,p0,p1,f):
    t=F(1000)/F(f)                    # ns, f in MHz
    r=[]
    for nm,k in [('T0H',p0),('T0L',N-p0),('T1H',p1),('T1L',N-p1)]:
        v=k*t; a,b=env[nm]; r.append((nm,float(v),float(min(v-a,b-v)),a<=v<=b))
    return r

for ename,env in [('仅经典 (pre-V5)',CLASSIC),('经典 ∩ V5 (双规兼容)',envelope(CLASSIC,V5))]:
    print('='*80); print(f'包络: {ename}   {env}'); print('='*80)
    for parent,pn in [(198,'198MHz 默认'),(24,'24MHz xin24m')]:
        for N,p0,p1,s0,s1 in SCH:
            tlo,thi=band(env,N,p0,p1)
            if tlo>thi: continue
            flo,fhi=F(1000)/thi, F(1000)/tlo
            cands=[]
            for b in range(2,400,2):
                f=F(parent,b)
                if flo<=f<=fhi: cands.append((b,f))
            if not cands: continue
            best=max(cands,key=lambda c:min(m[2] for m in marg(env,N,p0,p1,c[1])))
            ms=marg(env,N,p0,p1,best[1]); mm=min(m[2] for m in ms)
            print(f"  {pn:14s} N={N} 窗口{float(flo):6.3f}-{float(fhi):6.3f}MHz "
                  f"BAUDR={best[0]:<4d}-> {float(best[1]):9.6f}MHz 余量{mm:6.1f}ns  "
                  f"{' '.join(f'{m[0]}={m[1]:6.1f}' for m in ms)}")
    print()
