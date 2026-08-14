def expand(byte, N, p0, p1):
    """一个 WS2812B 数据字节 -> SPI 位串 (MSB first)"""
    bits=''
    for i in range(7,-1,-1):
        one = (byte>>i)&1
        h = p1 if one else p0
        bits += '1'*h + '0'*(N-h)
    return bits

def tobytes(bits):
    assert len(bits)%8==0, len(bits)
    return bytes(int(bits[i:i+8],2) for i in range(0,len(bits),8))

def decode(data, N, p0, p1):
    """反解回原字节，用于自检"""
    bits=''.join(f'{b:08b}' for b in data)
    out=0
    for i in range(0,len(bits),N):
        sym=bits[i:i+N]; h=sym.count('1')
        assert sym == '1'*h+'0'*(N-h), sym
        out=(out<<1)|(1 if h==p1 else 0)
    return out

for N,p0,p1,name in [(3,1,2,'N3'),(6,2,4,'N6')]:
    print(f"=== {name}: 1 数据字节 -> {N*8//8} SPI 字节 ===")
    tbl=[tobytes(expand(b,N,p0,p1)) for b in range(256)]
    # 自检
    for b in range(256):
        assert decode(tbl[b],N,p0,p1)==b, b
    print(f"  自检通过 (256/256 往返一致), 每数据字节 -> {len(tbl[0])} SPI 字节")
    print(f"  样例: 0x00 -> {tbl[0].hex().upper()}   0xFF -> {tbl[255].hex().upper()}   0xA6 -> {tbl[0xA6].hex().upper()}")
    # 生成 C 表
    lines=[]
    for i in range(0,256,8):
        chunk=', '.join('{'+','.join(f'0x{x:02X}' for x in tbl[j])+'}' for j in range(i,i+8))
        lines.append('    '+chunk+',')
    open(f'lut_{name}.c','w').write(
        f'static const uint8_t LUT_{name}[256][{len(tbl[0])}] = {{\n'+'\n'.join(lines)+'\n};\n')
    print(f"  已写 lut_{name}.c")

# N=6 只需 nibble 表也可: 4bit -> 24 SPI bit = 3 字节
print()
print("=== N=6 nibble 表 (4 数据位 -> 3 SPI 字节), 16 项 ===")
n6=[]
for nib in range(16):
    bits=''
    for i in range(3,-1,-1):
        h = 4 if (nib>>i)&1 else 2
        bits += '1'*h+'0'*(6-h)
    n6.append(tobytes(bits))
print('  '+' '.join(b.hex().upper() for b in n6))

print()
print("=== RESET 补零字节数 ===")
print(f"{'方案':>10} {'SCLK':>8} {'>=50us':>8} {'>=280us(V5)':>12}")
import math
for N,sclk in [(3,2.4),(4,3.2),(6,4.8),(8,6.4)]:
    b50 = math.ceil(50e-6*sclk*1e6/8); b280 = math.ceil(280e-6*sclk*1e6/8)
    print(f"{'N='+str(N):>10} {sclk:>6.1f}M {b50:>8} {b280:>12}")
