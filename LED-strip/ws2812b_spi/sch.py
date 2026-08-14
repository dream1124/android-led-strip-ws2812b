from fractions import Fraction as F

# WS2812B 数据手册: 典型值 +/- 0.15us
SPEC = {  # name: (nominal_us, tol_us)
 'T0H': (F(40,100), F(15,100)),
 'T0L': (F(85,100), F(15,100)),
 'T1H': (F(80,100), F(15,100)),
 'T1L': (F(45,100), F(15,100)),
}
def win(name):
    n,t = SPEC[name]; return (n-t, n+t)

def analyze(N, p0, p1):
    """p0/p1 = 高电平占的 SPI bit 数. 返回 t(单bit周期,us) 的可行区间"""
    lo, hi = F(0), F(10**6)
    cons = [('T0H', p0), ('T0L', N-p0), ('T1H', p1), ('T1L', N-p1)]
    for name, k in cons:
        a,b = win(name)
        lo = max(lo, a/k); hi = min(hi, b/k)
    return lo, hi, cons

SCHEMES = [
 (3, 1, 2, '100', '110'),
 (4, 1, 3, '1000', '1110'),
 (6, 2, 4, '110000', '111100'),
 (8, 2, 5, '11000000', '11111000'),
]
print(f"{'N':>2} {'0码':>9} {'1码':>9} | {'SCLK 可用区间 (MHz)':>26} | {'标称SCLK':>9} | 字节/像素")
print('-'*88)
rows=[]
for N,p0,p1,s0,s1 in SCHEMES:
    lo,hi,cons = analyze(N,p0,p1)
    if lo>hi:
        print(f"{N:>2} {s0:>9} {s1:>9} |  无解"); continue
    f_lo, f_hi = 1/hi, 1/lo           # MHz
    nom = F(N)*F(800,1000)            # N * 0.8 MHz
    bpp = N*24//8
    rows.append((N,s0,s1,float(f_lo),float(f_hi),float(nom),bpp))
    print(f"{N:>2} {s0:>9} {s1:>9} | {float(f_lo):8.3f} .. {float(f_hi):8.3f}  ({float(f_hi-f_lo):5.2f} 宽) | {float(nom):8.2f} | {bpp:>2}")
print()
print("各方案在标称 SCLK 下的实际脉宽 (us) 及余量:")
for N,p0,p1,s0,s1 in SCHEMES:
    nom = F(N)*F(800,1000); t = 1/nom
    print(f"\n  N={N}  SCLK={float(nom):.2f}MHz  t={float(t)*1000:.1f}ns")
    for name,k in [('T0H',p0),('T0L',N-p0),('T1H',p1),('T1L',N-p1)]:
        v=k*t; a,b=win(name)
        m=min(v-a,b-v)
        print(f"    {name}={float(v)*1000:7.1f}ns  区间[{float(a)*1000:6.1f},{float(b)*1000:6.1f}]  "
              f"最小余量 {float(m)*1000:6.1f}ns  {'OK' if a<=v<=b else 'FAIL'}")
