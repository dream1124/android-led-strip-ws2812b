#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static uint8_t LUT3[256][3];
static void lut3_init(void){
    for (int v = 0; v < 256; v++) {
        uint32_t acc = 0;
        for (int i = 7; i >= 0; i--) {
            uint32_t sym = ((v >> i) & 1) ? 0x6 : 0x4;
            acc = (acc << 3) | sym;
        }
        LUT3[v][0] = (uint8_t)(acc >> 16);
        LUT3[v][1] = (uint8_t)(acc >>  8);
        LUT3[v][2] = (uint8_t)(acc      );
    }
}
static size_t ws2812b_encode(const uint8_t *rgb, size_t n_led, uint8_t *out){
    size_t o = 0;
    for (size_t i = 0; i < n_led; i++) {
        const uint8_t ord[3] = { rgb[i*3 + 1], rgb[i*3 + 0], rgb[i*3 + 2] };
        for (int c = 0; c < 3; c++) { memcpy(out + o, LUT3[ord[c]], 3); o += 3; }
    }
    return o;
}
/* 反解自检: SPI 位串 -> 原字节 */
static int decode_byte(const uint8_t *p, int *out){
    uint32_t acc = ((uint32_t)p[0]<<16)|((uint32_t)p[1]<<8)|p[2];
    int v=0;
    for (int i=7;i>=0;i--){
        uint32_t sym=(acc>>(i*3))&7;
        if(sym==0x6) v=(v<<1)|1; else if(sym==0x4) v=(v<<1); else return -1;
    }
    *out=v; return 0;
}
int main(void){
    lut3_init();
    /* 1. 文档里声明的三个样例 */
    struct { int v; const char*hex; } S[] = {{0x00,"924924"},{0xFF,"DB6DB6"},{0xA6,"D349B4"}};
    for (int i=0;i<3;i++){
        char buf[7]; snprintf(buf,sizeof buf,"%02X%02X%02X",LUT3[S[i].v][0],LUT3[S[i].v][1],LUT3[S[i].v][2]);
        printf("  0x%02X -> %s  期望 %s  %s\n",S[i].v,buf,S[i].hex,strcmp(buf,S[i].hex)?"FAIL":"OK");
        if(strcmp(buf,S[i].hex)) return 1;
    }
    /* 2. 256 项往返 */
    for (int v=0;v<256;v++){ int r; if(decode_byte(LUT3[v],&r)||r!=v){printf("  往返 FAIL v=%d\n",v);return 1;} }
    printf("  查表往返 256/256 OK\n");
    /* 3. 编码长度与通道顺序: 第一颗纯红 FF0000 应展开成 G=00,R=FF,B=00 */
    uint8_t rgb[6]={0xFF,0x00,0x00, 0x00,0x00,0xFF};
    uint8_t out[64]; size_t n=ws2812b_encode(rgb,2,out);
    printf("  2 像素 -> %zu 字节 (期望 18) %s\n",n,n==18?"OK":"FAIL");
    printf("  像素0(纯红) 前3字节=%02X%02X%02X (应为 G=0x00 的 924924) %s\n",
        out[0],out[1],out[2], (out[0]==0x92&&out[1]==0x49&&out[2]==0x24)?"OK":"FAIL");
    printf("  像素0 次3字节=%02X%02X%02X (应为 R=0xFF 的 DB6DB6) %s\n",
        out[3],out[4],out[5], (out[3]==0xDB&&out[4]==0x6D&&out[5]==0xB6)?"OK":"FAIL");
    if(n!=18||out[0]!=0x92||out[3]!=0xDB) return 1;
    /* 4. 一帧总长。本文件测的是 WS2812B_SPI.md 那份平台无关的 N=3 参考实现,
     *    基准是**标称** 2.4 MHz -> V5 补零 ceil(280us*2.4MHz/8) = 84 字节。
     *    RK3576 上 n3 走的是 2.750000 MHz -> 97 字节, 见 enc_test.c 的 [3]。 */
    printf("  30 灯整帧(标称 2.4MHz, 前后各一份 84B RESET) = 84+9*30+84 = %d 字节\n", 84+9*30+84);
    printf("  10 灯整帧 = 84+9*10+84 = %d 字节\n", 84+9*10+84);
    printf("ALL OK\n");
    return 0;
}
