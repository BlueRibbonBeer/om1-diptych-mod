/* ============================================================================
 * OM-1 Mark II (E14P) Cortex-A53 64-bit Full-Resolution Diptych Engine
 *
 * Input:  Two unmodified camera JPEGs (up to 16 MiB each) staged in upper DDR
 *         (or local files via --files <left.jpg> <right.jpg> <out.jpg>)
 * Output: 5184x3456 (3:2) Baseline 4:2:0 DCF 2.0 JPEG (<= 15 MiB)
 *         [96px white | 2448x3264 left (90° CW) | 96px white | 2448x3264 right (90° CW) | 96px white]
 *         with 96px top/bottom white borders, copied EXIF metadata (Orientation=1),
 *         and 160x120 embedded IFD1 thumbnail.
 *
 * DDR Pool Layout (48 MiB = 0x03000000):
 *   +0x00000000  L_JPG    (up to 16 MiB)
 *   +0x01000000  R_JPG    (up to 16 MiB)
 *   +0x02000000  OUT_JPG  (up to 15 MiB)
 *   +0x02FF0000  CTRL     (256 B: "DIP1", 0xcafebabe, left_len, right_len, flags)
 *                         output: u0[8]="JPG1", u0[9]=total_jpg, u0[10]=jpg_chk
 * ============================================================================ */
#include <stdint.h>
#include <stddef.h>

#ifdef HOST_BUILD
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#define HOT_O3
#else
#include <arm_neon.h>
#define HOT_O3 __attribute__((optimize("O3"), noinline))
void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
#endif

#define L_OFF         0x00000000ULL
#define R_OFF         0x01000000ULL
#define JPG_OFF       0x02000000ULL
#define PREV_OFF      0x02f00000ULL
#define CTRL_OFF      0x02ff0000ULL
#define PREV_W        448
#define PREV_H        600
#define PREV_BYTES    ((size_t)PREV_W * PREV_H * 2u) /* 537,600 B, stride 896 B (7*128 B) */
#define REV_W         768
#define REV_H         512
#define REV_BYTES     ((size_t)REV_W * REV_H * 2u)   /* 786,432 B, stride 1536 B (12*128 B) */
#define IN_MAX_B      (16u * 1024u * 1024u)
#define JPG_MAX_B     (15u * 1024u * 1024u)
#define POOL_SZ_MIN   0x03000000ULL

#define DIPT_MAGIC_IN      0x44495031u /* "DIP1" full L+R stitch */
#define DIPT_MAGIC_PRE_IN  0x44495050u /* "DIPP" pre-decode L -> /tmp/dp/left.yuv */
#define DIPT_MAGIC_FAST_IN 0x44495032u /* "DIP2" fast stitch cached L + R */
#define DIPT_MAGIC_PRE_OUT 0x50524531u /* "PRE1" pre-decode OK */
#define DIPT_MAGIC_OUT     0x4a504731u /* "JPG1" */
#define DIPT_MAGIC_ERR     0x45525231u /* "ERR1" */
#define LYUV_MAGIC         0x4c595556u /* "LYUV" */
#define LYUV_PATH          "/tmp/dp/left.yuv"
#define CVAC_CACHE_PATH    "/tmp/dp/cvac_ok"

#define OUT_W         5184
#define OUT_H         3456
#define BORDER        96
#define PANEL_W       2448
#define PANEL_H       3264
#define PANEL_CW      (PANEL_W / 2)
#define PANEL_CH      (PANEL_H / 2)
#define PANEL_Y_SZ    ((size_t)PANEL_W * PANEL_H)
#define PANEL_C_SZ    ((size_t)PANEL_CW * PANEL_CH)
#define PANEL_TOT_SZ  (PANEL_Y_SZ + 2u * PANEL_C_SZ)

#define MCU_W         (OUT_W / 16) /* 324 */
#define MCU_H         (OUT_H / 16) /* 216 */
#define MCU_SPLIT     (MCU_H / 2)  /* 108 */
#define HDR_RSV       16384u

#define TH_W          160
#define TH_H          120

/* ---- Platform abstraction: bare-metal AArch64 vs host GCC ---- */
#ifdef HOST_BUILD
static inline uint64_t now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000);
}
static inline void *plat_alloc(size_t len) { return calloc(1, len); }
static inline void  plat_free(void *p, size_t len) { (void)len; free(p); }
static void ddr_read_aligned(void *dst, const void *src, size_t len) { memcpy(dst, src, len); }
static void ddr_write_aligned(void *dst, const void *src, size_t len) { memcpy(dst, src, len); }
static inline void plat_write_stdout(const char *s, size_t n) { (void)fwrite(s, 1, n, stdout); }
static inline int bit_cat(int v) { int a = v < 0 ? -v : v, c = 0; while (a) { a >>= 1; c++; } return c; }
static inline float my_rintf(float x) { return (float)(x >= 0.0f ? (int)(x + 0.5f) : (int)(x - 0.5f)); }
#else
#define SYS_openat        56
#define SYS_close         57
#define SYS_read          63
#define SYS_write         64
#define SYS_futex         98
#define SYS_clock_gettime 113
#define SYS_munmap        215
#define SYS_clone         220
#define SYS_mmap          222
#define SYS_wait4         260
#define SYS_exit          93
#define SYS_exit_group    94

#define AT_FDCWD          (-100)
#define O_RDONLY          0
#define O_WRONLY          1
#define O_RDWR            2
#define O_CREAT           0x40
#define O_TRUNC           0x200
#define O_SYNC            0x101000
#define PROT_READ         1
#define PROT_WRITE        2
#define MAP_SHARED        1
#define MAP_PRIVATE       2
#define MAP_ANONYMOUS     0x20
#define CLOCK_MONOTONIC   1
#define FUTEX_WAIT        0
#define FUTEX_WAKE        1
#define SIGCHLD           17

struct timespec_a64 { int64_t tv_sec; int64_t tv_nsec; };

static inline int64_t sc1(int64_t n, int64_t a0) {
    register int64_t x8 __asm__("x8") = n, x0 __asm__("x0") = a0;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8) : "memory", "cc");
    return x0;
}
static inline int64_t sc2(int64_t n, int64_t a0, int64_t a1) {
    register int64_t x8 __asm__("x8") = n, x0 __asm__("x0") = a0, x1 __asm__("x1") = a1;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1) : "memory", "cc");
    return x0;
}
static inline int64_t sc3(int64_t n, int64_t a0, int64_t a1, int64_t a2) {
    register int64_t x8 __asm__("x8") = n, x0 __asm__("x0") = a0, x1 __asm__("x1") = a1, x2 __asm__("x2") = a2;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory", "cc");
    return x0;
}
static inline int64_t sc4(int64_t n, int64_t a0, int64_t a1, int64_t a2, int64_t a3) {
    register int64_t x8 __asm__("x8") = n, x0 __asm__("x0") = a0, x1 __asm__("x1") = a1, x2 __asm__("x2") = a2, x3 __asm__("x3") = a3;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory", "cc");
    return x0;
}
static inline int64_t sc6(int64_t n, int64_t a0, int64_t a1, int64_t a2, int64_t a3, int64_t a4, int64_t a5) {
    register int64_t x8 __asm__("x8") = n, x0 __asm__("x0") = a0, x1 __asm__("x1") = a1, x2 __asm__("x2") = a2;
    register int64_t x3 __asm__("x3") = a3, x4 __asm__("x4") = a4, x5 __asm__("x5") = a5;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory", "cc");
    return x0;
}
static inline int64_t sys_openat(const char *p, int flags, int mode) { return sc4(SYS_openat, AT_FDCWD, (int64_t)p, flags, mode); }
static inline int64_t sys_close(int fd) { return sc1(SYS_close, fd); }
static inline int64_t sys_read(int fd, void *b, size_t n) { return sc3(SYS_read, fd, (int64_t)b, (int64_t)n); }
static inline int64_t sys_write(int fd, const void *b, size_t n) { return sc3(SYS_write, fd, (int64_t)b, (int64_t)n); }
static inline void *sys_mmap(void *addr, size_t len, int prot, int flags, int fd, int64_t off) {
    return (void *)sc6(SYS_mmap, (int64_t)addr, (int64_t)len, prot, flags, fd, off);
}
static inline int64_t sys_munmap(void *addr, size_t len) { return sc2(SYS_munmap, (int64_t)addr, (int64_t)len); }
static inline uint64_t now_us(void) {
    struct timespec_a64 ts;
    sc2(SYS_clock_gettime, CLOCK_MONOTONIC, (int64_t)&ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000);
}
static inline void *plat_alloc(size_t len) {
    size_t sz = (len + 4095ULL) & ~4095ULL;
    void *p = sys_mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return ((int64_t)p < 0 && (int64_t)p > -4096) ? NULL : p;
}
static inline void plat_free(void *p, size_t len) {
    if (p) sys_munmap(p, (len + 4095ULL) & ~4095ULL);
}
static inline void plat_write_stdout(const char *s, size_t n) { sys_write(1, s, n); }

void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst; const uint8_t *s = (const uint8_t *)src;
    if ((((uintptr_t)d ^ (uintptr_t)s) & 7u) == 0 && n >= 16) {
        while (((uintptr_t)d & 7u) && n) { *d++ = *s++; n--; }
        uint64_t *d8 = (uint64_t *)d; const uint64_t *s8 = (const uint64_t *)s;
        while (n >= 32) { d8[0]=s8[0]; d8[1]=s8[1]; d8[2]=s8[2]; d8[3]=s8[3]; d8+=4; s8+=4; n-=32; }
        while (n >= 8) { *d8++ = *s8++; n -= 8; }
        d = (uint8_t *)d8; s = (const uint8_t *)s8;
    }
    while (n--) *d++ = *s++;
    return dst;
}
void *memset(void *dst, int c, size_t n) {
    uint8_t *d = (uint8_t *)dst; uint8_t b = (uint8_t)c;
    if (n >= 16) {
        while (((uintptr_t)d & 7u) && n) { *d++ = b; n--; }
        uint64_t v = (uint64_t)b * 0x0101010101010101ULL;
        uint64_t *d8 = (uint64_t *)d;
        while (n >= 32) { d8[0]=v; d8[1]=v; d8[2]=v; d8[3]=v; d8+=4; n-=32; }
        while (n >= 8) { *d8++ = v; n -= 8; }
        d = (uint8_t *)d8;
    }
    while (n--) *d++ = b;
    return dst;
}

static HOT_O3 void ddr_read_aligned(void *restrict ram_dst, const void *restrict ddr_src, size_t len) {
    uint8_t *d = (uint8_t *)ram_dst; const uint8_t *s = (const uint8_t *)ddr_src;
    while (len > 0 && ((uintptr_t)s & 15u)) { *d++ = *s++; len--; }
    while (len >= 64) {
        uint8x16_t a = vld1q_u8(s+0), b = vld1q_u8(s+16), c = vld1q_u8(s+32), e = vld1q_u8(s+48);
        vst1q_u8(d+0, a); vst1q_u8(d+16, b); vst1q_u8(d+32, c); vst1q_u8(d+48, e);
        s += 64; d += 64; len -= 64;
    }
    while (len >= 16) { vst1q_u8(d, vld1q_u8(s)); s += 16; d += 16; len -= 16; }
    while (len--) *d++ = *s++;
}
static HOT_O3 void ddr_write_aligned(void *restrict ddr_dst, const void *restrict ram_src, size_t len) {
    uint8_t *d = (uint8_t *)ddr_dst; const uint8_t *s = (const uint8_t *)ram_src;
    while (len > 0 && ((uintptr_t)d & 15u)) { *d++ = *s++; len--; }
    while (len >= 64) {
        uint8x16_t a = vld1q_u8(s+0), b = vld1q_u8(s+16), c = vld1q_u8(s+32), e = vld1q_u8(s+48);
        vst1q_u8(d+0, a); vst1q_u8(d+16, b); vst1q_u8(d+32, c); vst1q_u8(d+48, e);
        s += 64; d += 64; len -= 64;
    }
    while (len >= 16) { vst1q_u8(d, vld1q_u8(s)); s += 16; d += 16; len -= 16; }
    while (len--) *d++ = *s++;
}

typedef void (*thr_fn_t)(void *);
int64_t a64_spawn(thr_fn_t fn, void *arg, void *stack_top, volatile int32_t *done);
__asm__(
".text\n"
".global a64_spawn\n"
".type a64_spawn, %function\n"
"a64_spawn:\n"
"  and x2, x2, #-16\n"
"  sub x2, x2, #32\n"
"  stp x0, x1, [x2]\n"
"  str x3, [x2, #16]\n"
"  movz x0, #0x0f00\n"
"  movk x0, #0x0005, lsl #16\n"
"  mov x1, x2\n"
"  mov x2, #0\n"
"  mov x3, #0\n"
"  mov x4, #0\n"
"  mov x8, #220\n"
"  svc #0\n"
"  cbnz x0, 1f\n"
"  ldp x19, x0, [sp]\n"
"  ldr x20, [sp, #16]\n"
"  add sp, sp, #32\n"
"  blr x19\n"
"  mov w1, #1\n"
"  stlr w1, [x20]\n"
"  mov x0, x20\n"
"  mov x1, #1\n"
"  mov x2, #1\n"
"  mov x3, #0\n"
"  mov x4, #0\n"
"  mov x5, #0\n"
"  mov x8, #98\n"
"  svc #0\n"
"  mov x0, #0\n"
"  mov x8, #93\n"
"  svc #0\n"
"1:\n"
"  ret\n"
);
static inline void a64_join(volatile int32_t *done) {
    while (__atomic_load_n(done, __ATOMIC_ACQUIRE) == 0)
        sc6(SYS_futex, (int64_t)done, FUTEX_WAIT, 0, 0, 0, 0);
}
static inline void dcache_clean_range_el0(const void *addr, size_t len) {
    uintptr_t p = (uintptr_t)addr & ~(uintptr_t)63;
    uintptr_t e = (uintptr_t)addr + len;
    while (p < e) { __asm__ volatile("dc cvac, %0" :: "r"(p) : "memory"); p += 64; }
    __asm__ volatile("dsb sy" ::: "memory");
}
static int test_dc_cvac_safe(volatile uint32_t *cached_slot) {
    int64_t pid = sc6(SYS_clone, SIGCHLD, 0, 0, 0, 0, 0);
    if (pid == 0) {
        if (cached_slot) { *cached_slot = 0x4b435643u; dcache_clean_range_el0((const void *)cached_slot, 64); }
        else { volatile uint32_t d = 1; dcache_clean_range_el0((const void *)&d, 64); }
        sc1(SYS_exit_group, 0);
    }
    if (pid < 0) return 0;
    int32_t status = -1;
    sc4(SYS_wait4, pid, (int64_t)&status, 0, 0);
    return (status == 0) ? 1 : 0;
}
static inline int bit_cat(int v) {
    unsigned int a = (unsigned int)(v < 0 ? -v : v);
    return a ? (32 - __builtin_clz(a)) : 0;
}
static inline float my_rintf(float x) { return (float)(x >= 0.0f ? (int)(x + 0.5f) : (int)(x - 0.5f)); }
#endif

/* ---- Tiny report formatter ---- */
static char g_rep[2048];
static size_t g_rep_len = 0;
static void r_ch(char c) { if (g_rep_len + 1 < sizeof(g_rep)) g_rep[g_rep_len++] = c; }
static void r_str(const char *s) { while (*s) r_ch(*s++); }
static void r_u64(uint64_t v) {
    char t[24]; int n = 0;
    if (!v) { r_ch('0'); return; }
    while (v) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n--) r_ch(t[n]);
}
static void r_hex(uint64_t v, int digits) {
    static const char hx[] = "0123456789abcdef";
    for (int i = digits - 1; i >= 0; i--) r_ch(hx[(v >> (i * 4)) & 0xf]);
}
static void r_ms1(uint64_t us) {
    r_u64(us / 1000); r_ch('.'); r_ch((char)('0' + (us / 100) % 10));
}
static int str_eq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static uint64_t parse_hex(const char *s) {
    uint64_t v = 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    for (; *s; s++) {
        char c = *s;
        if (c >= '0' && c <= '9') v = (v << 4) | (uint64_t)(c - '0');
        else if (c >= 'a' && c <= 'f') v = (v << 4) | (uint64_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v = (v << 4) | (uint64_t)(c - 'A' + 10);
        else break;
    }
    return v;
}

/* ---- Standard JPEG tables ---- */
static const uint8_t ZIGZAG[64] = {
     0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};
/* Q94 quality tables (crisp detail at 5184x3456 while staying well below 15 MiB) */
static const uint8_t QY_HIGH[64] = {
     2,  1,  1,  2,  3,  5,  6,  7,  1,  1,  2,  2,  3,  7,  7,  7,
     2,  2,  2,  3,  5,  7,  8,  7,  2,  2,  3,  3,  6, 10, 10,  7,
     2,  3,  4,  7,  8, 13, 12,  9,  3,  4,  7,  8, 10, 12, 14, 11,
     6,  8,  9, 10, 12, 15, 14, 12,  9, 11, 11, 12, 13, 12, 12, 12
};
static const uint8_t QC_HIGH[64] = {
     2,  2,  3,  6, 12, 12, 12, 12,  2,  3,  3,  8, 12, 12, 12, 12,
     3,  3,  7, 12, 12, 12, 12, 12,  6,  8, 12, 12, 12, 12, 12, 12,
    12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12,
    12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12
};
/* Q86 safe fallback tables */
static const uint8_t QY_SAFE[64] = {
     4,  3,  3,  4,  7, 11, 14, 17,  3,  3,  4,  5,  7, 16, 17, 15,
     4,  4,  4,  7, 11, 16, 19, 16,  4,  5,  6,  8, 14, 24, 22, 17,
     5,  6, 10, 16, 19, 31, 29, 22,  7, 10, 15, 18, 23, 29, 32, 26,
    14, 18, 22, 24, 29, 34, 34, 28, 20, 26, 27, 27, 31, 28, 29, 28
};
static const uint8_t QC_SAFE[64] = {
     5,  5,  7, 13, 28, 28, 28, 28,  5,  6,  7, 18, 28, 28, 28, 28,
     7,  7, 16, 28, 28, 28, 28, 28, 13, 18, 28, 28, 28, 28, 28, 28,
    28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28,
    28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28
};
static const uint8_t BITS_Y_DC[16]  = {0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0};
static const uint8_t VALS_Y_DC[12]  = {0,1,2,3,4,5,6,7,8,9,10,11};
static const uint8_t BITS_C_DC[16]  = {0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0};
static const uint8_t VALS_C_DC[12]  = {0,1,2,3,4,5,6,7,8,9,10,11};
static const uint8_t BITS_Y_AC[16]  = {0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,125};
static const uint8_t VALS_Y_AC[162] = {
    0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,
    0x22,0x71,0x14,0x32,0x81,0x91,0xa1,0x08,0x23,0x42,0xb1,0xc1,0x15,0x52,0xd1,0xf0,
    0x24,0x33,0x62,0x72,0x82,0x09,0x0a,0x16,0x17,0x18,0x19,0x1a,0x25,0x26,0x27,0x28,
    0x29,0x2a,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,
    0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,
    0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x83,0x84,0x85,0x86,0x87,0x88,0x89,
    0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,
    0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,
    0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe1,0xe2,
    0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf1,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
    0xf9,0xfa
};
static const uint8_t BITS_C_AC[16]  = {0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,119};
static const uint8_t VALS_C_AC[162] = {
    0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,
    0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xa1,0xb1,0xc1,0x09,0x23,0x33,0x52,0xf0,
    0x15,0x62,0x72,0xd1,0x0a,0x16,0x24,0x34,0xe1,0x25,0xf1,0x17,0x18,0x19,0x1a,0x26,
    0x27,0x28,0x29,0x2a,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,
    0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,
    0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x82,0x83,0x84,0x85,0x86,0x87,
    0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,
    0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,
    0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,
    0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
    0xf9,0xfa
};

/* ---- EXIF metadata extracted from Left/Right JPEGs ---- */
struct exif_meta {
    uint32_t exp_n, exp_d;
    uint32_t fn_n, fn_d;
    uint32_t fl_n, fl_d;
    uint16_t iso;
    uint16_t orientation;
    char dt[20];
    char lens[32];
};
static struct exif_meta g_meta;

static inline uint16_t rd_u16_be(const uint8_t *p) { return (uint16_t)(((uint16_t)p[0] << 8) | p[1]); }
static inline uint16_t rd_u16_en(const uint8_t *p, int le) {
    return le ? (uint16_t)(p[0] | ((uint16_t)p[1] << 8)) : rd_u16_be(p);
}
static inline uint32_t rd_u32_en(const uint8_t *p, int le) {
    return le ? ((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24))
              : (((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3]);
}
static void parse_exif_ifd(const uint8_t *t, size_t tlen, uint32_t off, int le, struct exif_meta *m, int depth) {
    if (depth > 2 || (size_t)off + 2 > tlen) return;
    uint16_t n = rd_u16_en(t + off, le);
    size_t pos = (size_t)off + 2;
    for (uint16_t i = 0; i < n && pos + 12 <= tlen; i++, pos += 12) {
        uint16_t tag = rd_u16_en(t + pos, le);
        uint16_t typ = rd_u16_en(t + pos + 2, le);
        uint32_t cnt = rd_u32_en(t + pos + 4, le);
        uint32_t val = rd_u32_en(t + pos + 8, le);
        if (tag == 0x8769 && typ == 4 && cnt == 1) {
            parse_exif_ifd(t, tlen, val, le, m, depth + 1);
        } else if (tag == 0x0112 && typ == 3 && cnt >= 1) {
            uint16_t ori = rd_u16_en(t + pos + 8, le);
            if (ori >= 1 && ori <= 8) m->orientation = ori;
        } else if (tag == 0x829a && typ == 5 && cnt == 1 && (size_t)val + 8 <= tlen) {
            m->exp_n = rd_u32_en(t + val, le); m->exp_d = rd_u32_en(t + val + 4, le);
        } else if (tag == 0x829d && typ == 5 && cnt == 1 && (size_t)val + 8 <= tlen) {
            m->fn_n = rd_u32_en(t + val, le); m->fn_d = rd_u32_en(t + val + 4, le);
        } else if (tag == 0x920a && typ == 5 && cnt == 1 && (size_t)val + 8 <= tlen) {
            m->fl_n = rd_u32_en(t + val, le); m->fl_d = rd_u32_en(t + val + 4, le);
        } else if (tag == 0x8827 && typ == 3 && cnt >= 1) {
            m->iso = rd_u16_en(t + pos + 8, le);
        } else if ((tag == 0x9003 || tag == 0x0132) && typ == 2 && cnt >= 19 && (size_t)val + 19 <= tlen) {
            if (tag == 0x9003 || m->dt[0] == 0) {
                memcpy(m->dt, t + val, 19); m->dt[19] = '\0';
            }
        } else if (tag == 0xa434 && typ == 2 && cnt >= 1 && (size_t)val < tlen) {
            size_t copy = cnt < 31 ? cnt : 31;
            if ((size_t)val + copy > tlen) copy = tlen - val;
            memcpy(m->lens, t + val, copy); m->lens[copy] = '\0';
        }
    }
}
static void parse_exif_app1(const uint8_t *seg, size_t len, struct exif_meta *m) {
    if (len < 14 || seg[0] != 'E' || seg[1] != 'x' || seg[2] != 'i' || seg[3] != 'f' || seg[4] != 0 || seg[5] != 0) return;
    const uint8_t *t = seg + 6; size_t tlen = len - 6;
    int le = -1;
    if (t[0] == 'I' && t[1] == 'I') le = 1;
    else if (t[0] == 'M' && t[1] == 'M') le = 0;
    if (le < 0 || rd_u16_en(t + 2, le) != 42) return;
    uint32_t ifd0 = rd_u32_en(t + 4, le);
    parse_exif_ifd(t, tlen, ifd0, le, m, 0);
}

/* ---- Buffered byte reader over DDR (device-memory safe) or file buffer ---- */
#define RBUF_SZ 65536u
struct jsrc {
    const uint8_t *ddr;   /* base of JPEG in DDR (or RAM) */
    size_t len;           /* total JPEG length */
    size_t pos;           /* file offset of buf[0] */
    size_t cur;           /* read index inside buf */
    size_t avail;         /* valid bytes in buf */
    int eof;
    uint8_t buf[RBUF_SZ] __attribute__((aligned(64)));
    /* 64-bit bit reader state for entropy scan */
    uint64_t bitbuf;
    int nbits;
    int hit_marker;       /* -1 if none, else 0..255 */
};

static void jsrc_init(struct jsrc *s, const uint8_t *ddr, size_t len) {
    s->ddr = ddr; s->len = len; s->pos = 0; s->cur = 0; s->avail = 0; s->eof = 0;
    s->bitbuf = 0; s->nbits = 0; s->hit_marker = -1;
}
static int jsrc_refill(struct jsrc *s) {
    if (s->eof) return 0;
    size_t next = s->pos + s->avail;
    if (next >= s->len) { s->eof = 1; s->pos = s->len; s->cur = 0; s->avail = 0; return 0; }
    size_t n = s->len - next;
    if (n > RBUF_SZ) n = RBUF_SZ;
    ddr_read_aligned(s->buf, s->ddr + next, n);
    s->pos = next; s->cur = 0; s->avail = n;
    return 1;
}
static inline int jsrc_byte(struct jsrc *s) {
    if (s->cur >= s->avail && !jsrc_refill(s)) return -1;
    return s->buf[s->cur++];
}
static void jsrc_seek(struct jsrc *s, size_t off) {
    if (off >= s->pos && off < s->pos + s->avail) { s->cur = off - s->pos; return; }
    s->pos = off; s->cur = 0; s->avail = 0; s->eof = (off >= s->len);
}
static inline size_t jsrc_tell(const struct jsrc *s) { return s->pos + s->cur; }
static int jsrc_read_bytes(struct jsrc *s, uint8_t *dst, size_t n) {
    while (n > 0) {
        if (s->cur >= s->avail && !jsrc_refill(s)) return 0;
        size_t take = s->avail - s->cur;
        if (take > n) take = n;
        memcpy(dst, s->buf + s->cur, take);
        s->cur += take; dst += take; n -= take;
    }
    return 1;
}

/* ---- Baseline JPEG Huffman decoder (10-bit fast LUT) ---- */
#define HUFF_FAST_BITS 10
#define HUFF_FAST_SZ   (1 << HUFF_FAST_BITS)
struct dhuff {
    uint16_t fast[HUFF_FAST_SZ]; /* (len << 8) | sym; 0 = slow path */
    int32_t  mincode[17];
    int32_t  maxcode[17];
    int32_t  valptr[17];
    uint8_t  vals[256];
    int      valid;
};

static int dhuff_build(struct dhuff *h, const uint8_t bits[16], const uint8_t *vals, int nvals) {
    memset(h, 0, sizeof(*h));
    if (nvals > 256) return 0;
    memcpy(h->vals, vals, (size_t)nvals);
    int code = 0, k = 0;
    for (int l = 1; l <= 16; l++) {
        int cnt = bits[l - 1];
        if (k + cnt > nvals) return 0;
        if (cnt == 0) {
            h->mincode[l] = 0;
            h->maxcode[l] = -1;
        } else {
            h->mincode[l] = code;
            h->valptr[l] = k;
            if (l <= HUFF_FAST_BITS) {
                int shift = HUFF_FAST_BITS - l;
                int span = 1 << shift;
                uint16_t len_hi = (uint16_t)(l << 8);
                for (int i = 0; i < cnt; i++) {
                    int base = (code + i) << shift;
                    if (base + span > HUFF_FAST_SZ) return 0;
                    uint16_t ent = (uint16_t)(len_hi | vals[k + i]);
                    for (int j = 0; j < span; j++) h->fast[base + j] = ent;
                }
            }
            code += cnt;
            h->maxcode[l] = code - 1;
            k += cnt;
        }
        code <<= 1;
    }
    h->valid = 1;
    return 1;
}

static inline int jsrc_fill_bits(struct jsrc *s) {
    /* Fast path: pull 4 bytes at once when no 0xFF marker byte is present */
    while (s->nbits <= 32 && s->hit_marker < 0 && s->cur + 4 <= s->avail) {
        const uint8_t *p = s->buf + s->cur;
        uint8_t b0 = p[0], b1 = p[1], b2 = p[2], b3 = p[3];
        if (((b0 == 0xff) | (b1 == 0xff) | (b2 == 0xff) | (b3 == 0xff)) == 0) {
            s->bitbuf = (s->bitbuf << 32) | ((uint64_t)b0 << 24) | ((uint64_t)b1 << 16) | ((uint64_t)b2 << 8) | (uint64_t)b3;
            s->nbits += 32;
            s->cur += 4;
            continue;
        }
        break;
    }
    while (s->nbits <= 48 && s->hit_marker < 0) {
        int b = jsrc_byte(s);
        if (b < 0) return 0;
        if (b == 0xff) {
            int b2;
            do { b2 = jsrc_byte(s); } while (b2 == 0xff);
            if (b2 < 0) { s->hit_marker = 0xd9; break; }
            if (b2 != 0x00) { s->hit_marker = b2; break; }
        }
        s->bitbuf = (s->bitbuf << 8) | (uint64_t)(uint8_t)b;
        s->nbits += 8;
    }
    return 1;
}

static inline int jdec_huff(struct jsrc *s, const struct dhuff *h) {
    if (__builtin_expect(s->nbits < 16, 0)) jsrc_fill_bits(s);
    if (__builtin_expect(s->nbits >= HUFF_FAST_BITS, 1)) {
        uint32_t idx = (uint32_t)((s->bitbuf >> (s->nbits - HUFF_FAST_BITS)) & (HUFF_FAST_SZ - 1u));
        uint16_t ent = h->fast[idx];
        if (__builtin_expect(ent != 0, 1)) {
            s->nbits -= (ent >> 8);
            return (int)(ent & 0xffu);
        }
    }
    int code = 0;
    for (int l = 1; l <= 16; l++) {
        if (s->nbits < 1) {
            if (!jsrc_fill_bits(s) || s->nbits < 1) return -1;
        }
        s->nbits--;
        code = (code << 1) | (int)((s->bitbuf >> s->nbits) & 1u);
        if (code <= h->maxcode[l]) {
            int p = h->valptr[l] + (code - h->mincode[l]);
            if (p < 0 || p >= 256) return -1;
            return h->vals[p];
        }
    }
    return -1;
}

static inline int jdec_extend(struct jsrc *s, int n) {
    if (n == 0) return 0;
    if (__builtin_expect(s->nbits < n, 0)) jsrc_fill_bits(s);
    if (__builtin_expect(s->nbits < n, 0)) return 0;
    s->nbits -= n;
    int v = (int)((s->bitbuf >> s->nbits) & ((1u << n) - 1u));
    if (v < (1 << (n - 1))) v -= (1 << n) - 1;
    return v;
}

/* ---- Exact IJG islow 13-bit fixed-point 8x8 IDCT (scalar + AArch64 NEON) ---- */
#define IDCT_CONST_BITS  13
#define IDCT_PASS1_BITS  2
#define FIX_0_298631336  2446
#define FIX_0_390180644  3196
#define FIX_0_541196100  4433
#define FIX_0_765366865  6270
#define FIX_0_899976223  7373
#define FIX_1_175875602  9633
#define FIX_1_501321110  12299
#define FIX_1_847759065  15137
#define FIX_1_961570560  16069
#define FIX_2_053119869  16819
#define FIX_2_562915447  20995
#define FIX_3_072711026  25172

static inline uint8_t clamp_u8_int(int v) {
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static inline void idct_dc_fill_u8(int16_t dc_coef, uint8_t out[64]) {
    uint8_t v = clamp_u8_int((((int)dc_coef + 4) >> 3) + 128);
    memset(out, v, 64);
}

#ifndef HOST_BUILD
static inline void idct_pass_s32_neon(
    int16x8_t r0, int16x8_t r1, int16x8_t r2, int16x8_t r3,
    int16x8_t r4, int16x8_t r5, int16x8_t r6, int16x8_t r7,
    int shift_lo, int shift_hi, int is_out,
    int16x8_t *o0, int16x8_t *o1, int16x8_t *o2, int16x8_t *o3,
    int16x8_t *o4, int16x8_t *o5, int16x8_t *o6, int16x8_t *o7)
{
    (void)shift_hi;
    /* Split into low 4 and high 4 lanes as int32x4_t */
    int16x4_t lo[8] = { vget_low_s16(r0), vget_low_s16(r1), vget_low_s16(r2), vget_low_s16(r3),
                        vget_low_s16(r4), vget_low_s16(r5), vget_low_s16(r6), vget_low_s16(r7) };
    int16x4_t hi[8] = { vget_high_s16(r0), vget_high_s16(r1), vget_high_s16(r2), vget_high_s16(r3),
                        vget_high_s16(r4), vget_high_s16(r5), vget_high_s16(r6), vget_high_s16(r7) };
    int16x4_t res_lo[8], res_hi[8];
    const int32_t rnd = 1 << (shift_lo - 1);
    const int32x4_t vrnd = vdupq_n_s32(rnd);
    const int32x4_t vshift = vdupq_n_s32(-shift_lo);
    const int16x4_t v128 = vdup_n_s16(128);

    for (int half = 0; half < 2; half++) {
        int16x4_t *d = half ? hi : lo;
        int16x4_t *dst = half ? res_hi : res_lo;
        /* Even part */
        int32x4_t z2 = vmovl_s16(d[2]);
        int32x4_t z3 = vmovl_s16(d[6]);
        int32x4_t z1 = vmulq_n_s32(vaddq_s32(z2, z3), FIX_0_541196100);
        int32x4_t tmp2 = vmlaq_n_s32(z1, z3, -FIX_1_847759065);
        int32x4_t tmp3 = vmlaq_n_s32(z1, z2, FIX_0_765366865);
        int32x4_t d0 = vmovl_s16(d[0]), d4 = vmovl_s16(d[4]);
        int32x4_t tmp0 = vshlq_n_s32(vaddq_s32(d0, d4), IDCT_CONST_BITS);
        int32x4_t tmp1 = vshlq_n_s32(vsubq_s32(d0, d4), IDCT_CONST_BITS);
        int32x4_t tmp10 = vaddq_s32(tmp0, tmp3);
        int32x4_t tmp13 = vsubq_s32(tmp0, tmp3);
        int32x4_t tmp11 = vaddq_s32(tmp1, tmp2);
        int32x4_t tmp12 = vsubq_s32(tmp1, tmp2);
        /* Odd part */
        int32x4_t t0 = vmovl_s16(d[7]);
        int32x4_t t1 = vmovl_s16(d[5]);
        int32x4_t t2 = vmovl_s16(d[3]);
        int32x4_t t3 = vmovl_s16(d[1]);
        int32x4_t oz1 = vaddq_s32(t0, t3);
        int32x4_t oz2 = vaddq_s32(t1, t2);
        int32x4_t oz3 = vaddq_s32(t0, t2);
        int32x4_t oz4 = vaddq_s32(t1, t3);
        int32x4_t oz5 = vmulq_n_s32(vaddq_s32(oz3, oz4), FIX_1_175875602);
        t0 = vmulq_n_s32(t0, FIX_0_298631336);
        t1 = vmulq_n_s32(t1, FIX_2_053119869);
        t2 = vmulq_n_s32(t2, FIX_3_072711026);
        t3 = vmulq_n_s32(t3, FIX_1_501321110);
        oz1 = vmulq_n_s32(oz1, -FIX_0_899976223);
        oz2 = vmulq_n_s32(oz2, -FIX_2_562915447);
        oz3 = vmlaq_n_s32(oz5, oz3, -FIX_1_961570560);
        oz4 = vmlaq_n_s32(oz5, oz4, -FIX_0_390180644);
        t0 = vaddq_s32(t0, vaddq_s32(oz1, oz3));
        t1 = vaddq_s32(t1, vaddq_s32(oz2, oz4));
        t2 = vaddq_s32(t2, vaddq_s32(oz2, oz3));
        t3 = vaddq_s32(t3, vaddq_s32(oz1, oz4));

        int32x4_t s0 = vshlq_s32(vaddq_s32(vaddq_s32(tmp10, t3), vrnd), vshift);
        int32x4_t s7 = vshlq_s32(vaddq_s32(vsubq_s32(tmp10, t3), vrnd), vshift);
        int32x4_t s1 = vshlq_s32(vaddq_s32(vaddq_s32(tmp11, t2), vrnd), vshift);
        int32x4_t s6 = vshlq_s32(vaddq_s32(vsubq_s32(tmp11, t2), vrnd), vshift);
        int32x4_t s2 = vshlq_s32(vaddq_s32(vaddq_s32(tmp12, t1), vrnd), vshift);
        int32x4_t s5 = vshlq_s32(vaddq_s32(vsubq_s32(tmp12, t1), vrnd), vshift);
        int32x4_t s3 = vshlq_s32(vaddq_s32(vaddq_s32(tmp13, t0), vrnd), vshift);
        int32x4_t s4 = vshlq_s32(vaddq_s32(vsubq_s32(tmp13, t0), vrnd), vshift);
        if (is_out) {
            dst[0] = vadd_s16(vqmovn_s32(s0), v128); dst[1] = vadd_s16(vqmovn_s32(s1), v128);
            dst[2] = vadd_s16(vqmovn_s32(s2), v128); dst[3] = vadd_s16(vqmovn_s32(s3), v128);
            dst[4] = vadd_s16(vqmovn_s32(s4), v128); dst[5] = vadd_s16(vqmovn_s32(s5), v128);
            dst[6] = vadd_s16(vqmovn_s32(s6), v128); dst[7] = vadd_s16(vqmovn_s32(s7), v128);
        } else {
            dst[0] = vqmovn_s32(s0); dst[1] = vqmovn_s32(s1);
            dst[2] = vqmovn_s32(s2); dst[3] = vqmovn_s32(s3);
            dst[4] = vqmovn_s32(s4); dst[5] = vqmovn_s32(s5);
            dst[6] = vqmovn_s32(s6); dst[7] = vqmovn_s32(s7);
        }
    }
    *o0 = vcombine_s16(res_lo[0], res_hi[0]); *o1 = vcombine_s16(res_lo[1], res_hi[1]);
    *o2 = vcombine_s16(res_lo[2], res_hi[2]); *o3 = vcombine_s16(res_lo[3], res_hi[3]);
    *o4 = vcombine_s16(res_lo[4], res_hi[4]); *o5 = vcombine_s16(res_lo[5], res_hi[5]);
    *o6 = vcombine_s16(res_lo[6], res_hi[6]); *o7 = vcombine_s16(res_lo[7], res_hi[7]);
}

static inline void transpose_8x8_s16(
    int16x8_t *r0, int16x8_t *r1, int16x8_t *r2, int16x8_t *r3,
    int16x8_t *r4, int16x8_t *r5, int16x8_t *r6, int16x8_t *r7)
{
    int16x8_t t0 = vtrn1q_s16(*r0, *r1), t1 = vtrn2q_s16(*r0, *r1);
    int16x8_t t2 = vtrn1q_s16(*r2, *r3), t3 = vtrn2q_s16(*r2, *r3);
    int16x8_t t4 = vtrn1q_s16(*r4, *r5), t5 = vtrn2q_s16(*r4, *r5);
    int16x8_t t6 = vtrn1q_s16(*r6, *r7), t7 = vtrn2q_s16(*r6, *r7);

    int32x4_t u0 = vtrn1q_s32(vreinterpretq_s32_s16(t0), vreinterpretq_s32_s16(t2));
    int32x4_t u2 = vtrn2q_s32(vreinterpretq_s32_s16(t0), vreinterpretq_s32_s16(t2));
    int32x4_t u1 = vtrn1q_s32(vreinterpretq_s32_s16(t1), vreinterpretq_s32_s16(t3));
    int32x4_t u3 = vtrn2q_s32(vreinterpretq_s32_s16(t1), vreinterpretq_s32_s16(t3));
    int32x4_t u4 = vtrn1q_s32(vreinterpretq_s32_s16(t4), vreinterpretq_s32_s16(t6));
    int32x4_t u6 = vtrn2q_s32(vreinterpretq_s32_s16(t4), vreinterpretq_s32_s16(t6));
    int32x4_t u5 = vtrn1q_s32(vreinterpretq_s32_s16(t5), vreinterpretq_s32_s16(t7));
    int32x4_t u7 = vtrn2q_s32(vreinterpretq_s32_s16(t5), vreinterpretq_s32_s16(t7));

    *r0 = vreinterpretq_s16_s64(vtrn1q_s64(vreinterpretq_s64_s32(u0), vreinterpretq_s64_s32(u4)));
    *r4 = vreinterpretq_s16_s64(vtrn2q_s64(vreinterpretq_s64_s32(u0), vreinterpretq_s64_s32(u4)));
    *r1 = vreinterpretq_s16_s64(vtrn1q_s64(vreinterpretq_s64_s32(u1), vreinterpretq_s64_s32(u5)));
    *r5 = vreinterpretq_s16_s64(vtrn2q_s64(vreinterpretq_s64_s32(u1), vreinterpretq_s64_s32(u5)));
    *r2 = vreinterpretq_s16_s64(vtrn1q_s64(vreinterpretq_s64_s32(u2), vreinterpretq_s64_s32(u6)));
    *r6 = vreinterpretq_s16_s64(vtrn2q_s64(vreinterpretq_s64_s32(u2), vreinterpretq_s64_s32(u6)));
    *r3 = vreinterpretq_s16_s64(vtrn1q_s64(vreinterpretq_s64_s32(u3), vreinterpretq_s64_s32(u7)));
    *r7 = vreinterpretq_s16_s64(vtrn2q_s64(vreinterpretq_s64_s32(u3), vreinterpretq_s64_s32(u7)));
}

static HOT_O3 void idct_8x8_u8(const int16_t coef[64], uint8_t out[64]) {
    int16x8_t r0 = vld1q_s16(coef +  0), r1 = vld1q_s16(coef +  8);
    int16x8_t r2 = vld1q_s16(coef + 16), r3 = vld1q_s16(coef + 24);
    int16x8_t r4 = vld1q_s16(coef + 32), r5 = vld1q_s16(coef + 40);
    int16x8_t r6 = vld1q_s16(coef + 48), r7 = vld1q_s16(coef + 56);
    /* Pass 1: columns (shift = CONST_BITS - PASS1_BITS = 11) */
    idct_pass_s32_neon(r0, r1, r2, r3, r4, r5, r6, r7, IDCT_CONST_BITS - IDCT_PASS1_BITS, 0, 0,
                       &r0, &r1, &r2, &r3, &r4, &r5, &r6, &r7);
    transpose_8x8_s16(&r0, &r1, &r2, &r3, &r4, &r5, &r6, &r7);
    /* Pass 2: rows (shift = CONST_BITS + PASS1_BITS + 3 = 18), +128 */
    idct_pass_s32_neon(r0, r1, r2, r3, r4, r5, r6, r7, IDCT_CONST_BITS + IDCT_PASS1_BITS + 3, 0, 1,
                       &r0, &r1, &r2, &r3, &r4, &r5, &r6, &r7);
    transpose_8x8_s16(&r0, &r1, &r2, &r3, &r4, &r5, &r6, &r7);
    /* Pack 8x8 int16 (already +128) -> uint8x8 clamped [0,255] */
    vst1_u8(out +  0, vqmovun_s16(r0)); vst1_u8(out +  8, vqmovun_s16(r1));
    vst1_u8(out + 16, vqmovun_s16(r2)); vst1_u8(out + 24, vqmovun_s16(r3));
    vst1_u8(out + 32, vqmovun_s16(r4)); vst1_u8(out + 40, vqmovun_s16(r5));
    vst1_u8(out + 48, vqmovun_s16(r6)); vst1_u8(out + 56, vqmovun_s16(r7));
}
#else
static HOT_O3 void idct_8x8_u8(const int16_t coef[64], uint8_t out[64]) {
    int32_t ws[64];
    /* Pass 1: columns */
    for (int c = 0; c < 8; c++) {
        int32_t d0 = coef[c], d1 = coef[8+c], d2 = coef[16+c], d3 = coef[24+c];
        int32_t d4 = coef[32+c], d5 = coef[40+c], d6 = coef[48+c], d7 = coef[56+c];
        if ((d1 | d2 | d3 | d4 | d5 | d6 | d7) == 0) {
            int32_t dc = (int32_t)((uint32_t)d0 << IDCT_PASS1_BITS);
            ws[c]=ws[8+c]=ws[16+c]=ws[24+c]=ws[32+c]=ws[40+c]=ws[48+c]=ws[56+c]=dc;
            continue;
        }
        int32_t z1 = (d2 + d6) * FIX_0_541196100;
        int32_t tmp2 = z1 + d6 * (-FIX_1_847759065);
        int32_t tmp3 = z1 + d2 * FIX_0_765366865;
        int32_t tmp0 = (int32_t)((uint32_t)(d0 + d4) << IDCT_CONST_BITS);
        int32_t tmp1 = (int32_t)((uint32_t)(d0 - d4) << IDCT_CONST_BITS);
        int32_t tmp10 = tmp0 + tmp3, tmp13 = tmp0 - tmp3;
        int32_t tmp11 = tmp1 + tmp2, tmp12 = tmp1 - tmp2;
        int32_t t0 = d7, t1 = d5, t2 = d3, t3 = d1;
        int32_t oz1 = t0 + t3, oz2 = t1 + t2, oz3 = t0 + t2, oz4 = t1 + t3;
        int32_t oz5 = (oz3 + oz4) * FIX_1_175875602;
        t0 *= FIX_0_298631336; t1 *= FIX_2_053119869; t2 *= FIX_3_072711026; t3 *= FIX_1_501321110;
        oz1 *= -FIX_0_899976223; oz2 *= -FIX_2_562915447;
        oz3 = oz5 + oz3 * (-FIX_1_961570560); oz4 = oz5 + oz4 * (-FIX_0_390180644);
        t0 += oz1 + oz3; t1 += oz2 + oz4; t2 += oz2 + oz3; t3 += oz1 + oz4;
        const int sh = IDCT_CONST_BITS - IDCT_PASS1_BITS;
        const int rnd = 1 << (sh - 1);
        ws[ 0+c] = (tmp10 + t3 + rnd) >> sh; ws[56+c] = (tmp10 - t3 + rnd) >> sh;
        ws[ 8+c] = (tmp11 + t2 + rnd) >> sh; ws[48+c] = (tmp11 - t2 + rnd) >> sh;
        ws[16+c] = (tmp12 + t1 + rnd) >> sh; ws[40+c] = (tmp12 - t1 + rnd) >> sh;
        ws[24+c] = (tmp13 + t0 + rnd) >> sh; ws[32+c] = (tmp13 - t0 + rnd) >> sh;
    }
    /* Pass 2: rows */
    const int sh2 = IDCT_CONST_BITS + IDCT_PASS1_BITS + 3;
    const int rnd2 = 1 << (sh2 - 1);
    for (int r = 0; r < 8; r++) {
        const int32_t *w = ws + r * 8;
        int32_t d0=w[0], d1=w[1], d2=w[2], d3=w[3], d4=w[4], d5=w[5], d6=w[6], d7=w[7];
        int32_t z1 = (d2 + d6) * FIX_0_541196100;
        int32_t tmp2 = z1 + d6 * (-FIX_1_847759065);
        int32_t tmp3 = z1 + d2 * FIX_0_765366865;
        int32_t tmp0 = (int32_t)((uint32_t)(d0 + d4) << IDCT_CONST_BITS);
        int32_t tmp1 = (int32_t)((uint32_t)(d0 - d4) << IDCT_CONST_BITS);
        int32_t tmp10 = tmp0 + tmp3, tmp13 = tmp0 - tmp3;
        int32_t tmp11 = tmp1 + tmp2, tmp12 = tmp1 - tmp2;
        int32_t t0 = d7, t1 = d5, t2 = d3, t3 = d1;
        int32_t oz1 = t0 + t3, oz2 = t1 + t2, oz3 = t0 + t2, oz4 = t1 + t3;
        int32_t oz5 = (oz3 + oz4) * FIX_1_175875602;
        t0 *= FIX_0_298631336; t1 *= FIX_2_053119869; t2 *= FIX_3_072711026; t3 *= FIX_1_501321110;
        oz1 *= -FIX_0_899976223; oz2 *= -FIX_2_562915447;
        oz3 = oz5 + oz3 * (-FIX_1_961570560); oz4 = oz5 + oz4 * (-FIX_0_390180644);
        t0 += oz1 + oz3; t1 += oz2 + oz4; t2 += oz2 + oz3; t3 += oz1 + oz4;
        uint8_t *o = out + r * 8;
        o[0] = clamp_u8_int(((tmp10 + t3 + rnd2) >> sh2) + 128);
        o[7] = clamp_u8_int(((tmp10 - t3 + rnd2) >> sh2) + 128);
        o[1] = clamp_u8_int(((tmp11 + t2 + rnd2) >> sh2) + 128);
        o[6] = clamp_u8_int(((tmp11 - t2 + rnd2) >> sh2) + 128);
        o[2] = clamp_u8_int(((tmp12 + t1 + rnd2) >> sh2) + 128);
        o[5] = clamp_u8_int(((tmp12 - t1 + rnd2) >> sh2) + 128);
        o[3] = clamp_u8_int(((tmp13 + t0 + rnd2) >> sh2) + 128);
        o[4] = clamp_u8_int(((tmp13 - t0 + rnd2) >> sh2) + 128);
    }
}
#endif

/* ---- Streaming JPEG decoder -> Smart Adaptive crop/rotate -> 4:2:0 panel ---- */
#define MAX_SRC_W 8192
#define MAX_TW    PANEL_H        /* 3264 (max pre-rotate target width) */
#define MAX_TWC   (MAX_TW / 2)   /* 1632 */
#define HTAP_Q    1024

struct htap {
    uint16_t x0;
    uint16_t n;    /* 1..4; 0 = fallback */
    uint16_t w[4]; /* sum == HTAP_Q (1024) */
};

struct dec_comp {
    int id, h, v, qsel, dc_sel, ac_sel, dc_pred;
};
struct dec_job {
    const uint8_t *ddr;
    size_t len;
    int parse_exif;
    struct exif_meta meta;
    uint8_t *dst_y;
    uint8_t *dst_cb;
    uint8_t *dst_cr;
    int err;
    int src_w, src_h;
    int sub_mode; /* 422, 420, 444 */
    int rot_mode; /* 0=0°, 1=90° CW, 2=180°, 3=90° CCW */
    int ori_used;
    uint64_t us_elapsed;
    struct jsrc src;
    struct dhuff hdc[4], hac[4];
    int16_t dqt[4][64];
    int dqt_ok[4];
    uint8_t app1_buf[65536];
    /* Native-width strip row buffers (max 16 rows Y, 8 rows chroma) */
    uint8_t strip_y[16 * MAX_SRC_W];
    uint8_t strip_cb[8 * MAX_SRC_W];
    uint8_t strip_cr[8 * MAX_SRC_W];
    /* Precomputed horizontal area-downscale filter taps */
    struct htap htap_y[MAX_TW];
    struct htap htap_c[MAX_TWC];
    /* Horizontal resampled row staging (scaled by 16: range 0..4080) */
    uint16_t row_y[MAX_TW];
    uint16_t row_cb[MAX_TWC];
    uint16_t row_cr[MAX_TWC];
    /* Vertical area accumulators (row * w_v where w_v is in 0..1024) */
    uint32_t acc_y[MAX_TW] __attribute__((aligned(16)));
    uint32_t acc_cb[MAX_TWC] __attribute__((aligned(16)));
    uint32_t acc_cr[MAX_TWC] __attribute__((aligned(16)));
    /* 16-row (8-row chroma) cache-friendly tile buffers for 90° CW / CCW transpose */
    uint8_t tile_y[16 * PANEL_H] __attribute__((aligned(16)));
    uint8_t tile_cb[8 * PANEL_CH] __attribute__((aligned(16)));
    uint8_t tile_cr[8 * PANEL_CH] __attribute__((aligned(16)));
};

/* Returns: 0=error, 1=normal block, 2=DC-only block */
static inline int decode_block_deq(
    struct jsrc *s, const struct dhuff *hdc, const struct dhuff *hac,
    const int16_t qt[64], int *dc_pred, int16_t coef[64])
{
    int sym = jdec_huff(s, hdc);
    if (__builtin_expect(sym < 0 || sym > 11, 0)) return 0;
    int diff = jdec_extend(s, sym);
    *dc_pred += diff;
    int rs0 = jdec_huff(s, hac);
    if (__builtin_expect(rs0 < 0, 0)) return 0;
    if (rs0 == 0x00) {
        coef[0] = (int16_t)(*dc_pred * qt[0]);
        return 2; /* DC-only fast path! */
    }
    memset(coef, 0, 64 * sizeof(int16_t));
    coef[0] = (int16_t)(*dc_pred * qt[0]);
    int k = 1;
    int rs = rs0;
    for (;;) {
        int run = rs >> 4;
        int cat = rs & 0x0f;
        if (cat == 0) {
            if (run == 15) { k += 16; }
            else return 0;
        } else {
            k += run;
            if (__builtin_expect(k >= 64 || cat > 11, 0)) return 0;
            int v = jdec_extend(s, cat);
            int zi = ZIGZAG[k];
            coef[zi] = (int16_t)(v * qt[zi]);
            k++;
        }
        if (k >= 64) break;
        rs = jdec_huff(s, hac);
        if (__builtin_expect(rs < 0, 0)) return 0;
        if (rs == 0x00) break;
    }
    return 1;
}

/* Skip entropy bits for out-of-crop MCUs (updates DC predictor, skips dequant & IDCT) */
static inline int decode_block_skip(
    struct jsrc *s, const struct dhuff *hdc, const struct dhuff *hac, int *dc_pred)
{
    int sym = jdec_huff(s, hdc);
    if (__builtin_expect(sym < 0 || sym > 11, 0)) return 0;
    *dc_pred += jdec_extend(s, sym);
    int k = 1;
    while (k < 64) {
        int rs = jdec_huff(s, hac);
        if (__builtin_expect(rs < 0, 0)) return 0;
        if (rs == 0x00) break;
        int run = rs >> 4;
        int cat = rs & 0x0f;
        if (cat == 0) {
            if (run == 15) { k += 16; continue; }
            return 0;
        }
        k += run;
        if (__builtin_expect(k >= 64 || cat > 11, 0)) return 0;
        if (__builtin_expect(s->nbits < cat, 0)) jsrc_fill_bits(s);
        if (__builtin_expect(s->nbits < cat, 0)) return 0;
        s->nbits -= cat;
        k++;
    }
    return 1;
}

static int build_htaps(struct htap *taps, int cw, int out_n) {
    float scale = (float)cw / (float)out_n;
    if (scale > 3.0f) return 0; /* >4 taps: use general scalar fallback */
    for (int i = 0; i < out_n; i++) {
        float x0 = (float)i * scale;
        float x1 = x0 + scale;
        int ix0 = (int)x0;
        int ix1 = (int)x1;
        if (ix0 >= cw) ix0 = cw - 1;
        if (ix1 >= cw) ix1 = cw - 1;
        int cnt = ix1 - ix0 + 1;
        if (cnt > 4) { ix1 = ix0 + 3; cnt = 4; }
        taps[i].x0 = (uint16_t)ix0;
        taps[i].n = (uint16_t)cnt;
        float fw[4] = {0, 0, 0, 0}, wt = 0.0f;
        if (cnt == 1) {
            fw[0] = 1.0f; wt = 1.0f;
        } else {
            fw[0] = (float)(ix0 + 1) - x0;
            if (fw[0] < 0.0f) fw[0] = 0.0f;
            wt += fw[0];
            for (int k = 1; k < cnt - 1; k++) { fw[k] = 1.0f; wt += 1.0f; }
            float rem = x1 - (float)ix1;
            if (rem < 0.0f) rem = 0.0f;
            if (rem > 1.0f) rem = 1.0f;
            fw[cnt - 1] = rem;
            wt += rem;
        }
        int sumq = 0;
        for (int k = 0; k < cnt; k++) {
            int q = (wt > 0.0f) ? (int)(fw[k] * (float)HTAP_Q / wt + 0.5f) : (k == 0 ? HTAP_Q : 0);
            if (q < 0) q = 0;
            taps[i].w[k] = (uint16_t)q;
            sumq += q;
        }
        taps[i].w[0] = (uint16_t)((int)taps[i].w[0] + (HTAP_Q - sumq));
        for (int k = cnt; k < 4; k++) taps[i].w[k] = 0;
    }
    return 1;
}

/* Horizontal area resample: outputs uint16_t scaled by 16 (range 0..4080) */
static HOT_O3 void h_area_down_u16(const uint8_t *src, int cw, const struct htap *taps, int use_lut, uint16_t *dst, int out_n) {
    if (__builtin_expect(use_lut, 1)) {
        for (int i = 0; i < out_n; i++) {
            const uint8_t *p = src + taps[i].x0;
            const uint16_t *w = taps[i].w;
            uint32_t acc;
            switch (taps[i].n) {
                case 1:  acc = (uint32_t)p[0] << 4; break;
                case 2:  acc = ((uint32_t)p[0] * w[0] + (uint32_t)p[1] * w[1] + 32u) >> 6; break;
                case 3:  acc = ((uint32_t)p[0] * w[0] + (uint32_t)p[1] * w[1] + (uint32_t)p[2] * w[2] + 32u) >> 6; break;
                default: acc = ((uint32_t)p[0] * w[0] + (uint32_t)p[1] * w[1] + (uint32_t)p[2] * w[2] + (uint32_t)p[3] * w[3] + 32u) >> 6; break;
            }
            dst[i] = (uint16_t)acc;
        }
        return;
    }
    float scale = (float)cw / (float)out_n;
    for (int i = 0; i < out_n; i++) {
        float x0 = (float)i * scale, x1 = x0 + scale;
        int ix0 = (int)x0, ix1 = (int)x1;
        if (ix0 >= cw) ix0 = cw - 1;
        if (ix1 >= cw) ix1 = cw - 1;
        if (ix0 == ix1) {
            dst[i] = (uint16_t)((uint32_t)src[ix0] << 4);
        } else {
            float wt = (float)(ix0 + 1) - x0;
            float sum = wt * (float)src[ix0];
            for (int x = ix0 + 1; x < ix1; x++) { sum += (float)src[x]; wt += 1.0f; }
            float rem = x1 - (float)ix1;
            if (rem > 0.0f) { sum += rem * (float)src[ix1]; wt += rem; }
            int v = (int)((sum / wt) * 16.0f + 0.5f);
            dst[i] = (uint16_t)(v < 0 ? 0 : (v > 4080 ? 4080 : v));
        }
    }
}

/* Vectorized vertical accumulation: acc[k] += row[k] * wv */
static HOT_O3 void v_acc_add(uint32_t *acc, const uint16_t *row, uint32_t wv, int n) {
#ifndef HOST_BUILD
    int i = 0;
    for (; i + 7 < n; i += 8) {
        uint16x8_t rv = vld1q_u16(row + i);
        uint32x4_t a0 = vld1q_u32(acc + i);
        uint32x4_t a1 = vld1q_u32(acc + i + 4);
        a0 = vmlaq_n_u32(a0, vmovl_u16(vget_low_u16(rv)), wv);
        a1 = vmlaq_n_u32(a1, vmovl_u16(vget_high_u16(rv)), wv);
        vst1q_u32(acc + i, a0);
        vst1q_u32(acc + i + 4, a1);
    }
    for (; i < n; i++) acc[i] += (uint32_t)row[i] * wv;
#else
    for (int i = 0; i < n; i++) acc[i] += (uint32_t)row[i] * wv;
#endif
}

/* Commit one vertical accumulator row -> dst[0..n-1] (0..255), optionally reversed */
static HOT_O3 void v_acc_commit(uint32_t *acc, uint32_t wsum, uint8_t *dst, int n, int rev) {
    float inv = (wsum > 0) ? (1.0f / (float)(wsum * 16u)) : (1.0f / 16.0f);
    if (!rev) {
#ifndef HOST_BUILD
        const float32x4_t vinv = vdupq_n_f32(inv);
        const float32x4_t vhalf = vdupq_n_f32(0.5f);
        int i = 0;
        for (; i + 7 < n; i += 8) {
            uint32x4_t a0 = vld1q_u32(acc + i);
            uint32x4_t a1 = vld1q_u32(acc + i + 4);
            vst1q_u32(acc + i, vdupq_n_u32(0));
            vst1q_u32(acc + i + 4, vdupq_n_u32(0));
            uint32x4_t r0 = vcvtq_u32_f32(vfmaq_f32(vhalf, vcvtq_f32_u32(a0), vinv));
            uint32x4_t r1 = vcvtq_u32_f32(vfmaq_f32(vhalf, vcvtq_f32_u32(a1), vinv));
            uint16x8_t p16 = vcombine_u16(vqmovn_u32(r0), vqmovn_u32(r1));
            vst1_u8(dst + i, vqmovn_u16(p16));
        }
        for (; i < n; i++) {
            int v = (int)((float)acc[i] * inv + 0.5f);
            dst[i] = clamp_u8_int(v);
            acc[i] = 0;
        }
#else
        for (int i = 0; i < n; i++) {
            int v = (int)((float)acc[i] * inv + 0.5f);
            dst[i] = clamp_u8_int(v);
            acc[i] = 0;
        }
#endif
    } else {
        for (int i = 0; i < n; i++) {
            int v = (int)((float)acc[i] * inv + 0.5f);
            dst[n - 1 - i] = clamp_u8_int(v);
            acc[i] = 0;
        }
    }
}

/* Flush up to 16 buffered rows (tw = 3264) into panel (2448 x 3264) transposed 90° CW or 90° CCW */
static HOT_O3 void flush_tile_plane(
    const uint8_t *tile, int stride, int tile_rows, int oy_base,
    uint8_t *dst, int dst_w, int dst_h, int rot_mode)
{
    if (tile_rows <= 0) return;
    const int bsz = (stride == PANEL_H) ? 16 : 8;
    if (rot_mode == 1) { /* 90° CW: (ox, oy) -> (dx = dst_w - 1 - oy, dy = ox) */
        for (int x0 = 0; x0 < stride; x0 += bsz) {
            int bw = (stride - x0 < bsz) ? (stride - x0) : bsz;
            for (int ty = 0; ty < tile_rows; ty++) {
                int dx = dst_w - 1 - (oy_base + ty);
                const uint8_t *src = tile + (size_t)ty * stride + x0;
                for (int tx = 0; tx < bw; tx++) {
                    dst[(size_t)(x0 + tx) * dst_w + dx] = src[tx];
                }
            }
        }
    } else { /* 90° CCW: (ox, oy) -> (dx = oy, dy = dst_h - 1 - ox) */
        for (int x0 = 0; x0 < stride; x0 += bsz) {
            int bw = (stride - x0 < bsz) ? (stride - x0) : bsz;
            for (int ty = 0; ty < tile_rows; ty++) {
                int dx = oy_base + ty;
                const uint8_t *src = tile + (size_t)ty * stride + x0;
                for (int tx = 0; tx < bw; tx++) {
                    dst[(size_t)(dst_h - 1 - (x0 + tx)) * dst_w + dx] = src[tx];
                }
            }
        }
    }
}

static void decode_panel_worker(void *arg) {
    struct dec_job *j = (struct dec_job *)arg;
    uint64_t t0 = now_us();
    j->err = 0;
    j->ori_used = 1;
    memset(&j->meta, 0, sizeof(j->meta));
    j->meta.orientation = 1;
    if (!j->ddr || j->len < 64 || !j->dst_y || !j->dst_cb || !j->dst_cr) { j->err = -1; return; }

    struct jsrc *s = &j->src;
    jsrc_init(s, j->ddr, j->len);
    int b0 = jsrc_byte(s), b1 = jsrc_byte(s);
    if (b0 != 0xff || b1 != 0xd8) { j->err = -2; return; }

    struct dec_comp comp[3];
    memset(comp, 0, sizeof(comp));
    memset(j->hdc, 0, sizeof(j->hdc));
    memset(j->hac, 0, sizeof(j->hac));
    memset(j->dqt_ok, 0, sizeof(j->dqt_ok));
    int w = 0, h = 0, ncomp = 0, dri = 0, sof_ok = 0, sos_ok = 0;

    while (!sos_ok) {
        int m = jsrc_byte(s);
        while (m == 0xff) m = jsrc_byte(s);
        if (m < 0) { j->err = -3; return; }
        if (m == 0x01 || (m >= 0xd0 && m <= 0xd8)) continue;
        if (m == 0xd9) { j->err = -4; return; }
        int hi = jsrc_byte(s), lo = jsrc_byte(s);
        if (hi < 0 || lo < 0) { j->err = -5; return; }
        int seglen = (hi << 8) | lo;
        if (seglen < 2) { j->err = -6; return; }
        size_t pay_len = (size_t)(seglen - 2);
        size_t next_pos = jsrc_tell(s) + pay_len;
        if (next_pos > s->len) { j->err = -7; return; }

        if (m == 0xe1 && j->parse_exif && pay_len >= 14 && pay_len <= sizeof(j->app1_buf)) {
            if (jsrc_read_bytes(s, j->app1_buf, pay_len)) parse_exif_app1(j->app1_buf, pay_len, &j->meta);
        } else if (m == 0xdb) { /* DQT */
            while (jsrc_tell(s) < next_pos) {
                int pq = jsrc_byte(s);
                if (pq < 0) { j->err = -8; return; }
                int prec = pq >> 4, tid = pq & 0x0f;
                if (prec != 0 || tid > 3 || jsrc_tell(s) + 64 > next_pos) { j->err = -9; return; }
                uint8_t raw[64];
                if (!jsrc_read_bytes(s, raw, 64)) { j->err = -10; return; }
                for (int i = 0; i < 64; i++) j->dqt[tid][ZIGZAG[i]] = (int16_t)raw[i];
                j->dqt_ok[tid] = 1;
            }
        } else if (m == 0xc4) { /* DHT */
            while (jsrc_tell(s) < next_pos) {
                int tc = jsrc_byte(s);
                if (tc < 0) { j->err = -11; return; }
                int cls = tc >> 4, tid = tc & 0x0f;
                if (cls > 1 || tid > 3 || jsrc_tell(s) + 16 > next_pos) { j->err = -12; return; }
                uint8_t bits[16], vals[256];
                if (!jsrc_read_bytes(s, bits, 16)) { j->err = -13; return; }
                int nv = 0; for (int i = 0; i < 16; i++) nv += bits[i];
                if (nv > 256 || jsrc_tell(s) + (size_t)nv > next_pos) { j->err = -14; return; }
                if (!jsrc_read_bytes(s, vals, (size_t)nv)) { j->err = -15; return; }
                if (!dhuff_build(cls ? &j->hac[tid] : &j->hdc[tid], bits, vals, nv)) { j->err = -16; return; }
            }
        } else if (m == 0xdd) { /* DRI */
            if (pay_len != 2) { j->err = -17; return; }
            int dh = jsrc_byte(s), dl = jsrc_byte(s);
            dri = (dh << 8) | dl;
        } else if (m == 0xc0) { /* Baseline SOF0 */
            int p = jsrc_byte(s);
            int hh = jsrc_byte(s), hl = jsrc_byte(s);
            int wh = jsrc_byte(s), wl = jsrc_byte(s);
            ncomp = jsrc_byte(s);
            h = (hh << 8) | hl; w = (wh << 8) | wl;
            if (p != 8 || ncomp != 3 || w < 16 || h < 16 || w > MAX_SRC_W || h > 8192 || pay_len != 6 + 3 * 3) {
                j->err = -18; return;
            }
            for (int i = 0; i < 3; i++) {
                comp[i].id = jsrc_byte(s);
                int hv = jsrc_byte(s);
                comp[i].h = hv >> 4; comp[i].v = hv & 0x0f;
                comp[i].qsel = jsrc_byte(s);
                if (comp[i].qsel > 3) { j->err = -19; return; }
            }
            sof_ok = 1;
        } else if (m == 0xc1 || m == 0xc2 || m == 0xc3) {
            j->err = -20; return;
        } else if (m == 0xda) { /* SOS */
            if (!sof_ok) { j->err = -21; return; }
            int ns = jsrc_byte(s);
            if (ns != 3 || pay_len != 1 + 3 * 2 + 3) { j->err = -22; return; }
            for (int i = 0; i < 3; i++) {
                int cid = jsrc_byte(s);
                int td = jsrc_byte(s);
                int found = -1;
                for (int c = 0; c < 3; c++) if (comp[c].id == cid) found = c;
                if (found < 0 || (td >> 4) > 3 || (td & 0xf) > 3) { j->err = -23; return; }
                comp[found].dc_sel = td >> 4; comp[found].ac_sel = td & 0x0f;
            }
            int ss = jsrc_byte(s), se = jsrc_byte(s), ah = jsrc_byte(s);
            if (ss != 0 || se != 63 || ah != 0) { j->err = -24; return; }
            sos_ok = 1;
        }
        jsrc_seek(s, next_pos);
    }

    int hmax = comp[0].h, vmax = comp[0].v;
    int sub_h = 2, sub_v = 1;
    if (hmax == 2 && vmax == 1 && comp[1].h == 1 && comp[1].v == 1 && comp[2].h == 1 && comp[2].v == 1) {
        j->sub_mode = 422; sub_h = 2; sub_v = 1;
    } else if (hmax == 2 && vmax == 2 && comp[1].h == 1 && comp[1].v == 1 && comp[2].h == 1 && comp[2].v == 1) {
        j->sub_mode = 420; sub_h = 2; sub_v = 2;
    } else if (hmax == 1 && vmax == 1 && comp[1].h == 1 && comp[1].v == 1 && comp[2].h == 1 && comp[2].v == 1) {
        j->sub_mode = 444; sub_h = 1; sub_v = 1;
    } else { j->err = -25; return; }
    for (int i = 0; i < 3; i++) {
        if (!j->dqt_ok[comp[i].qsel] || !j->hdc[comp[i].dc_sel].valid || !j->hac[comp[i].ac_sel].valid) {
            j->err = -26; return;
        }
    }
    j->src_w = w; j->src_h = h;

    /* Smart Adaptive Orientation:
     *   ori=1 (horizontal):      rot_mode=0 (0°),      center-crop 3:4 -> 2448x3264
     *   ori=3 (horizontal 180°): rot_mode=2 (180°),    center-crop 3:4 -> 2448x3264
     *   ori=6 (vertical right):  rot_mode=1 (90° CW),  crop 4:3 -> 3264x2448 -> rot 90° CW
     *   ori=8 (vertical left):   rot_mode=3 (90° CCW), crop 4:3 -> 3264x2448 -> rot 90° CCW */
    uint16_t ori = j->meta.orientation;
    j->ori_used = (int)ori;
    int tw, th;
    int cw = w, ch = h, cx0 = 0, cy0 = 0;
    if (ori == 6 || ori == 8) {
        j->rot_mode = (ori == 6) ? 1 : 3;
        tw = PANEL_H; th = PANEL_W; /* 3264 x 2448 pre-rotate */
        if ((int64_t)w * 3 > (int64_t)h * 4) { cw = (h * 4) / 3; cx0 = (w - cw) / 2; }
        else if ((int64_t)w * 3 < (int64_t)h * 4) { ch = (w * 3) / 4; cy0 = (h - ch) / 2; }
    } else {
        j->rot_mode = (ori == 3) ? 2 : 0;
        tw = PANEL_W; th = PANEL_H; /* 2448 x 3264 upright */
        if ((int64_t)w * 4 > (int64_t)h * 3) { cw = (h * 3) / 4; cx0 = (w - cw) / 2; }
        else if ((int64_t)w * 4 < (int64_t)h * 3) { ch = (w * 4) / 3; cy0 = (h - ch) / 2; }
    }
    int tw_c = tw >> 1, th_c = th >> 1;
    int w_c = (w + sub_h - 1) / sub_h;
    int h_c = (h + sub_v - 1) / sub_v;
    int cx0_c = cx0 / sub_h, cw_c = cw / sub_h;
    int cy0_c = cy0 / sub_v, ch_c = ch / sub_v;
    if (cw_c < 1) cw_c = 1;
    if (cx0_c + cw_c > w_c) cw_c = w_c - cx0_c;
    if (ch_c < 1) ch_c = 1;
    if (cy0_c + ch_c > h_c) ch_c = h_c - cy0_c;

    int lut_y = build_htaps(j->htap_y, cw, tw);
    int lut_c = build_htaps(j->htap_c, cw_c, tw_c);

    int mcu_w = hmax * 8;
    int mcu_h = vmax * 8;
    int mcu_w_c = mcu_w / sub_h;
    int mcu_h_c = 8;
    int n_mcu_x = (w + mcu_w - 1) / mcu_w;
    int n_mcu_y = (h + mcu_h - 1) / mcu_h;
    int mcu_x0 = cx0 / mcu_w;
    int mcu_x1 = (cx0 + cw + mcu_w - 1) / mcu_w;
    int mcu_y0 = cy0 / mcu_h;
    int mcu_y1 = (cy0 + ch + mcu_h - 1) / mcu_h;
    if (mcu_x1 > n_mcu_x) mcu_x1 = n_mcu_x;
    if (mcu_y1 > n_mcu_y) mcu_y1 = n_mcu_y;

    float yscale_y = (float)th / (float)ch;
    float yscale_c = (float)th_c / (float)ch_c;

    memset(j->acc_y, 0, sizeof(j->acc_y));
    memset(j->acc_cb, 0, sizeof(j->acc_cb));
    memset(j->acc_cr, 0, sizeof(j->acc_cr));
    int cur_oy = 0, cur_oy_c = 0;
    uint32_t cur_wt_y = 0, cur_wt_c = 0;
    int tile_base_y = 0, tile_cnt_y = 0;
    int tile_base_c = 0, tile_cnt_c = 0;

    int16_t coef[64] __attribute__((aligned(16)));
    uint8_t blk[64] __attribute__((aligned(16)));
    int mcu_idx = 0;

    for (int my = 0; my < n_mcu_y; my++) {
        int active_y = (my >= mcu_y0 && my < mcu_y1);
        for (int mx = 0; mx < n_mcu_x; mx++) {
            if (dri > 0 && mcu_idx > 0 && (mcu_idx % dri) == 0) {
                s->bitbuf = 0; s->nbits = 0;
                if (s->hit_marker < 0) {
                    int b = jsrc_byte(s);
                    while (b >= 0 && b != 0xff) b = jsrc_byte(s);
                    while (b == 0xff) b = jsrc_byte(s);
                    s->hit_marker = b;
                }
                if (s->hit_marker < 0xd0 || s->hit_marker > 0xd7) { j->err = -27; return; }
                s->hit_marker = -1;
                comp[0].dc_pred = comp[1].dc_pred = comp[2].dc_pred = 0;
            }
            int active = active_y && (mx >= mcu_x0 && mx < mcu_x1);
            if (!active) {
                for (int bi = 0; bi < comp[0].v * comp[0].h; bi++) {
                    if (!decode_block_skip(s, &j->hdc[comp[0].dc_sel], &j->hac[comp[0].ac_sel], &comp[0].dc_pred)) { j->err = -28; return; }
                }
                for (int ci = 1; ci <= 2; ci++) {
                    if (!decode_block_skip(s, &j->hdc[comp[ci].dc_sel], &j->hac[comp[ci].ac_sel], &comp[ci].dc_pred)) { j->err = -29; return; }
                }
                mcu_idx++;
                continue;
            }
            /* Decode Y blocks */
            for (int by = 0; by < comp[0].v; by++) {
                for (int bx = 0; bx < comp[0].h; bx++) {
                    int rc = decode_block_deq(s, &j->hdc[comp[0].dc_sel], &j->hac[comp[0].ac_sel],
                                              j->dqt[comp[0].qsel], &comp[0].dc_pred, coef);
                    if (!rc) { j->err = -28; return; }
                    if (rc == 2) idct_dc_fill_u8(coef[0], blk);
                    else idct_8x8_u8(coef, blk);
                    int ox = mx * mcu_w + bx * 8;
                    if (ox < w) {
                        int cp = (w - ox < 8) ? (w - ox) : 8;
                        for (int r = 0; r < 8; r++) {
                            memcpy(j->strip_y + (size_t)(by * 8 + r) * w + ox, blk + r * 8, (size_t)cp);
                        }
                    }
                }
            }
            /* Decode Cb and Cr directly into native-width strip buffers */
            int ox_c = mx * mcu_w_c;
            int cp_c = (w_c - ox_c < 8) ? (w_c - ox_c) : 8;
            for (int ci = 1; ci <= 2; ci++) {
                int rc = decode_block_deq(s, &j->hdc[comp[ci].dc_sel], &j->hac[comp[ci].ac_sel],
                                          j->dqt[comp[ci].qsel], &comp[ci].dc_pred, coef);
                if (!rc) { j->err = -29; return; }
                if (rc == 2) idct_dc_fill_u8(coef[0], blk);
                else idct_8x8_u8(coef, blk);
                if (cp_c > 0) {
                    uint8_t *dst_s = (ci == 1) ? j->strip_cb : j->strip_cr;
                    for (int r = 0; r < 8; r++) {
                        memcpy(dst_s + (size_t)r * w_c + ox_c, blk + r * 8, (size_t)cp_c);
                    }
                }
            }
            mcu_idx++;
        }

        if (!active_y) continue;

        /* Resample Y rows inside [cy0, cy0 + ch) */
        for (int r = 0; r < mcu_h; r++) {
            int sy = my * mcu_h + r;
            if (sy < cy0 || sy >= cy0 + ch) continue;
            int ry = sy - cy0;
            h_area_down_u16(j->strip_y + (size_t)r * w + cx0, cw, j->htap_y, lut_y, j->row_y, tw);
            float y0 = (float)ry * yscale_y;
            float y1 = (float)(ry + 1) * yscale_y;
            while (y0 < y1 - 1e-6f && cur_oy < th) {
                float edge = (float)(cur_oy + 1);
                float seg = (y1 < edge ? y1 : edge) - y0;
                uint32_t wv = (uint32_t)(seg * 1024.0f + 0.5f);
                if (wv > 0) { v_acc_add(j->acc_y, j->row_y, wv, tw); cur_wt_y += wv; }
                y0 += seg;
                if (y0 >= edge - 1e-5f || (ry == ch - 1 && cur_oy == th - 1)) {
                    if (j->rot_mode == 0) {
                        v_acc_commit(j->acc_y, cur_wt_y, j->dst_y + (size_t)cur_oy * PANEL_W, tw, 0);
                    } else if (j->rot_mode == 2) {
                        v_acc_commit(j->acc_y, cur_wt_y, j->dst_y + (size_t)(PANEL_H - 1 - cur_oy) * PANEL_W, tw, 1);
                    } else {
                        v_acc_commit(j->acc_y, cur_wt_y, j->tile_y + (size_t)tile_cnt_y * PANEL_H, tw, 0);
                        if (++tile_cnt_y == 16) {
                            flush_tile_plane(j->tile_y, PANEL_H, 16, tile_base_y, j->dst_y, PANEL_W, PANEL_H, j->rot_mode);
                            tile_base_y += 16; tile_cnt_y = 0;
                        }
                    }
                    cur_oy++; cur_wt_y = 0;
                }
            }
        }

        /* Resample native-width Cb/Cr rows inside [cy0_c, cy0_c + ch_c) */
        for (int r = 0; r < mcu_h_c; r++) {
            int sy_c = my * mcu_h_c + r;
            if (sy_c < cy0_c || sy_c >= cy0_c + ch_c) continue;
            int ry_c = sy_c - cy0_c;
            h_area_down_u16(j->strip_cb + (size_t)r * w_c + cx0_c, cw_c, j->htap_c, lut_c, j->row_cb, tw_c);
            h_area_down_u16(j->strip_cr + (size_t)r * w_c + cx0_c, cw_c, j->htap_c, lut_c, j->row_cr, tw_c);
            float y0 = (float)ry_c * yscale_c;
            float y1 = (float)(ry_c + 1) * yscale_c;
            while (y0 < y1 - 1e-6f && cur_oy_c < th_c) {
                float edge = (float)(cur_oy_c + 1);
                float seg = (y1 < edge ? y1 : edge) - y0;
                uint32_t wv = (uint32_t)(seg * 1024.0f + 0.5f);
                if (wv > 0) {
                    v_acc_add(j->acc_cb, j->row_cb, wv, tw_c);
                    v_acc_add(j->acc_cr, j->row_cr, wv, tw_c);
                    cur_wt_c += wv;
                }
                y0 += seg;
                if (y0 >= edge - 1e-5f || (ry_c == ch_c - 1 && cur_oy_c == th_c - 1)) {
                    if (j->rot_mode == 0) {
                        v_acc_commit(j->acc_cb, cur_wt_c, j->dst_cb + (size_t)cur_oy_c * PANEL_CW, tw_c, 0);
                        v_acc_commit(j->acc_cr, cur_wt_c, j->dst_cr + (size_t)cur_oy_c * PANEL_CW, tw_c, 0);
                    } else if (j->rot_mode == 2) {
                        v_acc_commit(j->acc_cb, cur_wt_c, j->dst_cb + (size_t)(PANEL_CH - 1 - cur_oy_c) * PANEL_CW, tw_c, 1);
                        v_acc_commit(j->acc_cr, cur_wt_c, j->dst_cr + (size_t)(PANEL_CH - 1 - cur_oy_c) * PANEL_CW, tw_c, 1);
                    } else {
                        v_acc_commit(j->acc_cb, cur_wt_c, j->tile_cb + (size_t)tile_cnt_c * PANEL_CH, tw_c, 0);
                        v_acc_commit(j->acc_cr, cur_wt_c, j->tile_cr + (size_t)tile_cnt_c * PANEL_CH, tw_c, 0);
                        if (++tile_cnt_c == 8) {
                            flush_tile_plane(j->tile_cb, PANEL_CH, 8, tile_base_c, j->dst_cb, PANEL_CW, PANEL_CH, j->rot_mode);
                            flush_tile_plane(j->tile_cr, PANEL_CH, 8, tile_base_c, j->dst_cr, PANEL_CW, PANEL_CH, j->rot_mode);
                            tile_base_c += 8; tile_cnt_c = 0;
                        }
                    }
                    cur_oy_c++; cur_wt_c = 0;
                }
            }
        }
    }

    while (cur_oy < th) {
        if (j->rot_mode == 0) v_acc_commit(j->acc_y, cur_wt_y, j->dst_y + (size_t)cur_oy * PANEL_W, tw, 0);
        else if (j->rot_mode == 2) v_acc_commit(j->acc_y, cur_wt_y, j->dst_y + (size_t)(PANEL_H - 1 - cur_oy) * PANEL_W, tw, 1);
        else {
            v_acc_commit(j->acc_y, cur_wt_y, j->tile_y + (size_t)tile_cnt_y * PANEL_H, tw, 0);
            if (++tile_cnt_y == 16) {
                flush_tile_plane(j->tile_y, PANEL_H, 16, tile_base_y, j->dst_y, PANEL_W, PANEL_H, j->rot_mode);
                tile_base_y += 16; tile_cnt_y = 0;
            }
        }
        cur_oy++; cur_wt_y = 0;
    }
    while (cur_oy_c < th_c) {
        if (j->rot_mode == 0) {
            v_acc_commit(j->acc_cb, cur_wt_c, j->dst_cb + (size_t)cur_oy_c * PANEL_CW, tw_c, 0);
            v_acc_commit(j->acc_cr, cur_wt_c, j->dst_cr + (size_t)cur_oy_c * PANEL_CW, tw_c, 0);
        } else if (j->rot_mode == 2) {
            v_acc_commit(j->acc_cb, cur_wt_c, j->dst_cb + (size_t)(PANEL_CH - 1 - cur_oy_c) * PANEL_CW, tw_c, 1);
            v_acc_commit(j->acc_cr, cur_wt_c, j->dst_cr + (size_t)(PANEL_CH - 1 - cur_oy_c) * PANEL_CW, tw_c, 1);
        } else {
            v_acc_commit(j->acc_cb, cur_wt_c, j->tile_cb + (size_t)tile_cnt_c * PANEL_CH, tw_c, 0);
            v_acc_commit(j->acc_cr, cur_wt_c, j->tile_cr + (size_t)tile_cnt_c * PANEL_CH, tw_c, 0);
            if (++tile_cnt_c == 8) {
                flush_tile_plane(j->tile_cb, PANEL_CH, 8, tile_base_c, j->dst_cb, PANEL_CW, PANEL_CH, j->rot_mode);
                flush_tile_plane(j->tile_cr, PANEL_CH, 8, tile_base_c, j->dst_cr, PANEL_CW, PANEL_CH, j->rot_mode);
                tile_base_c += 8; tile_cnt_c = 0;
            }
        }
        cur_oy_c++; cur_wt_c = 0;
    }
    if (j->rot_mode == 1 || j->rot_mode == 3) {
        if (tile_cnt_y > 0) flush_tile_plane(j->tile_y, PANEL_H, tile_cnt_y, tile_base_y, j->dst_y, PANEL_W, PANEL_H, j->rot_mode);
        if (tile_cnt_c > 0) {
            flush_tile_plane(j->tile_cb, PANEL_CH, tile_cnt_c, tile_base_c, j->dst_cb, PANEL_CW, PANEL_CH, j->rot_mode);
            flush_tile_plane(j->tile_cr, PANEL_CH, tile_cnt_c, tile_base_c, j->dst_cr, PANEL_CW, PANEL_CH, j->rot_mode);
        }
    }
    j->us_elapsed = now_us() - t0;
}

/* ---- JPEG Encoder (2-core NEON AAN DCT, DRI=324, 5184x3456 4:2:0) ---- */
struct huff_lut { uint16_t code[256]; uint8_t len[256]; };
static struct huff_lut g_hy_dc, g_hc_dc, g_hy_ac, g_hc_ac;
static float g_qy_inv[64], g_qc_inv[64];
static const uint8_t *g_qy_cur = QY_HIGH;
static const uint8_t *g_qc_cur = QC_HIGH;

static void build_huff_enc(const uint8_t bits[16], const uint8_t *vals, struct huff_lut *t) {
    memset(t, 0, sizeof(*t));
    uint32_t code = 0; int k = 0;
    for (int l = 1; l <= 16; l++) {
        for (int i = 0; i < bits[l - 1]; i++) {
            uint8_t sym = vals[k++]; t->code[sym] = (uint16_t)code; t->len[sym] = (uint8_t)l; code++;
        }
        code <<= 1;
    }
}
static void init_enc_tables(const uint8_t *qy, const uint8_t *qc) {
    g_qy_cur = qy; g_qc_cur = qc;
    build_huff_enc(BITS_Y_DC, VALS_Y_DC, &g_hy_dc); build_huff_enc(BITS_C_DC, VALS_C_DC, &g_hc_dc);
    build_huff_enc(BITS_Y_AC, VALS_Y_AC, &g_hy_ac); build_huff_enc(BITS_C_AC, VALS_C_AC, &g_hc_ac);
    static const float aan[8] = { 1.0f, 1.387039845f, 1.306562965f, 1.175875602f, 1.0f, 0.785694958f, 0.541196100f, 0.275899379f };
    for (int r = 0; r < 8; r++) for (int c = 0; c < 8; c++) {
        float sc = 1.0f / (8.0f * aan[r] * aan[c]);
        g_qy_inv[r*8+c] = sc / (float)qy[r*8+c];
        g_qc_inv[r*8+c] = sc / (float)qc[r*8+c];
    }
}

struct jbit {
    uint8_t *buf; size_t pos, cap;
    uint64_t bits; int nbits;
    uint32_t chk;
    uint8_t  l1[4096]; size_t l1_pos;
    int      overflow;
};
static inline void j_flush_l1(struct jbit *jb) {
    if (jb->l1_pos > 0) {
        size_t n = jb->l1_pos;
        if (jb->pos + n > jb->cap) { jb->overflow = 1; n = (jb->cap > jb->pos) ? (jb->cap - jb->pos) : 0; }
        if (n > 0) ddr_write_aligned(jb->buf + jb->pos, jb->l1, n);
        jb->pos += n; jb->l1_pos = 0;
    }
}
static inline void j_put_byte(struct jbit *jb, uint8_t b) {
    jb->l1[jb->l1_pos++] = b; jb->chk += b;
    if (jb->l1_pos == sizeof(jb->l1)) j_flush_l1(jb);
}
static inline void j_put_bits(struct jbit *jb, uint32_t val, int len) {
    jb->bits = (jb->bits << len) | (uint64_t)(val & ((1u << len) - 1u));
    jb->nbits += len;
    while (jb->nbits >= 8) {
        jb->nbits -= 8;
        uint8_t b = (uint8_t)((jb->bits >> jb->nbits) & 0xffu);
        j_put_byte(jb, b);
        if (b == 0xff) j_put_byte(jb, 0x00);
    }
}
static inline void j_flush_rst(struct jbit *jb, int rst_idx) {
    if (jb->nbits > 0) { int pad = 8 - jb->nbits; j_put_bits(jb, (1u << pad) - 1u, pad); }
    j_put_byte(jb, 0xff); j_put_byte(jb, (uint8_t)(0xd0 + (rst_idx & 7)));
}

static HOT_O3 void encode_block_aan(
    float blk[64], const float *restrict qinv,
    const struct huff_lut *hdc, const struct huff_lut *hac, int *prev_dc, struct jbit *jb)
{
    for (int r = 0; r < 8; r++) {
        float *d = blk + r * 8;
        float t0=d[0]+d[7], t7=d[0]-d[7], t1=d[1]+d[6], t6=d[1]-d[6];
        float t2=d[2]+d[5], t5=d[2]-d[5], t3=d[3]+d[4], t4=d[3]-d[4];
        float t10=t0+t3, t13=t0-t3, t11=t1+t2, t12=t1-t2;
        d[0]=t10+t11; d[4]=t10-t11;
        float z1=(t12+t13)*0.707106781f; d[2]=t13+z1; d[6]=t13-z1;
        t10=t4+t5; t11=t5+t6; t12=t6+t7;
        float z5=(t10-t12)*0.382683433f, z2=0.541196100f*t10+z5, z4=1.306562965f*t12+z5;
        float z3=t11*0.707106781f, z11=t7+z3, z13=t7-z3;
        d[5]=z13+z2; d[3]=z13-z2; d[1]=z11+z4; d[7]=z11-z4;
    }
#ifndef HOST_BUILD
    const float32x4_t c707 = vdupq_n_f32(0.707106781f);
    const float32x4_t c382 = vdupq_n_f32(0.382683433f);
    const float32x4_t c541 = vdupq_n_f32(0.541196100f);
    const float32x4_t c130 = vdupq_n_f32(1.306562965f);
    for (int c = 0; c < 8; c += 4) {
        float32x4_t r0=vld1q_f32(blk+0+c), r1=vld1q_f32(blk+8+c), r2=vld1q_f32(blk+16+c), r3=vld1q_f32(blk+24+c);
        float32x4_t r4=vld1q_f32(blk+32+c), r5=vld1q_f32(blk+40+c), r6=vld1q_f32(blk+48+c), r7=vld1q_f32(blk+56+c);
        float32x4_t t0=vaddq_f32(r0,r7), t7=vsubq_f32(r0,r7), t1=vaddq_f32(r1,r6), t6=vsubq_f32(r1,r6);
        float32x4_t t2=vaddq_f32(r2,r5), t5=vsubq_f32(r2,r5), t3=vaddq_f32(r3,r4), t4=vsubq_f32(r3,r4);
        float32x4_t t10=vaddq_f32(t0,t3), t13=vsubq_f32(t0,t3), t11=vaddq_f32(t1,t2), t12=vsubq_f32(t1,t2);
        vst1q_f32(blk+0+c, vaddq_f32(t10,t11)); vst1q_f32(blk+32+c, vsubq_f32(t10,t11));
        float32x4_t z1=vmulq_f32(vaddq_f32(t12,t13), c707);
        vst1q_f32(blk+16+c, vaddq_f32(t13,z1)); vst1q_f32(blk+48+c, vsubq_f32(t13,z1));
        t10=vaddq_f32(t4,t5); t11=vaddq_f32(t5,t6); t12=vaddq_f32(t6,t7);
        float32x4_t z5=vmulq_f32(vsubq_f32(t10,t12), c382);
        float32x4_t z2=vfmaq_f32(z5,c541,t10), z4=vfmaq_f32(z5,c130,t12), z3=vmulq_f32(t11,c707);
        float32x4_t z11=vaddq_f32(t7,z3), z13=vsubq_f32(t7,z3);
        vst1q_f32(blk+40+c, vaddq_f32(z13,z2)); vst1q_f32(blk+24+c, vsubq_f32(z13,z2));
        vst1q_f32(blk+8+c, vaddq_f32(z11,z4)); vst1q_f32(blk+56+c, vsubq_f32(z11,z4));
    }
    int32_t qb[64];
    for (int i = 0; i < 64; i += 4)
        vst1q_s32(qb + i, vcvtaq_s32_f32(vmulq_f32(vld1q_f32(blk + i), vld1q_f32(qinv + i))));
#else
    for (int c = 0; c < 8; c++) {
        float *d = blk + c;
        float t0=d[0]+d[56], t7=d[0]-d[56], t1=d[8]+d[48], t6=d[8]-d[48];
        float t2=d[16]+d[40], t5=d[16]-d[40], t3=d[24]+d[32], t4=d[24]-d[32];
        float t10=t0+t3, t13=t0-t3, t11=t1+t2, t12=t1-t2;
        d[0]=t10+t11; d[32]=t10-t11;
        float z1=(t12+t13)*0.707106781f; d[16]=t13+z1; d[48]=t13-z1;
        t10=t4+t5; t11=t5+t6; t12=t6+t7;
        float z5=(t10-t12)*0.382683433f, z2=0.541196100f*t10+z5, z4=1.306562965f*t12+z5;
        float z3=t11*0.707106781f, z11=t7+z3, z13=t7-z3;
        d[40]=z13+z2; d[24]=z13-z2; d[8]=z11+z4; d[56]=z11-z4;
    }
    int32_t qb[64];
    for (int i = 0; i < 64; i++) qb[i] = (int32_t)my_rintf(blk[i] * qinv[i]);
#endif
    int diff = qb[0] - *prev_dc; *prev_dc = qb[0];
    int cat = bit_cat(diff);
    j_put_bits(jb, hdc->code[cat], hdc->len[cat]);
    if (cat) j_put_bits(jb, (uint32_t)(diff < 0 ? (diff - 1) : diff), cat);
    int run = 0;
    for (int i = 1; i < 64; i++) {
        int v = qb[ZIGZAG[i]];
        if (v == 0) run++;
        else {
            while (run >= 16) { j_put_bits(jb, hac->code[0xf0], hac->len[0xf0]); run -= 16; }
            int c = bit_cat(v); uint8_t sym = (uint8_t)((run << 4) | c);
            j_put_bits(jb, hac->code[sym], hac->len[sym]);
            j_put_bits(jb, (uint32_t)(v < 0 ? (v - 1) : v), c);
            run = 0;
        }
    }
    if (run > 0) j_put_bits(jb, hac->code[0x00], hac->len[0x00]);
}

/* Sample a 16x16 MCU directly from pure-white border or panel[0]/panel[1] (exact 16-px aligned!) */
static inline void put_le16(uint8_t *p, uint16_t v) { p[0]=(uint8_t)(v&0xff); p[1]=(uint8_t)(v>>8); }
static inline void put_le32(uint8_t *p, uint32_t v) {
    p[0]=(uint8_t)(v&0xff); p[1]=(uint8_t)((v>>8)&0xff); p[2]=(uint8_t)((v>>16)&0xff); p[3]=(uint8_t)(v>>24);
}
static inline void put_ifd(uint8_t *p, uint16_t tag, uint16_t typ, uint32_t cnt, uint32_t val) {
    put_le16(p, tag); put_le16(p+2, typ); put_le32(p+4, cnt); put_le32(p+8, val);
}

static size_t write_exif_app1(uint8_t *out, int w, int h, const uint8_t *th, size_t th_len) {
    static const char s_desc[20] = "OM1 DIPTYCH 3:4";
    static const char s_make[21] = "OM Digital Solutions";
    static const char s_mod[11]  = "OM-1MarkII";
    static const char s_sw[16]   = "OM1 Diptych A53";
    const char *dt = (g_meta.dt[0] >= '1' && g_meta.dt[0] <= '9') ? g_meta.dt : "2026:12:27 00:00:00";

    uint8_t *t = out + 10;
    t[0] = 'I'; t[1] = 'I'; put_le16(t + 2, 42); put_le32(t + 4, 8);
    const uint32_t off_desc = 146, off_make = 166, off_mod = 188, off_xres = 200, off_yres = 208;
    const uint32_t off_sw = 216, off_dt = 232, off_exif = 252;
    const uint32_t off_exp = 378, off_fn = 386, off_fl = 394, off_lens = 402;
    const uint32_t off_ifd1 = 434, off_th = 512;
    memset(t + 8, 0, off_th - 8);

    put_le16(t + 8, 11);
    uint8_t *e = t + 10;
    put_ifd(e, 0x010e, 2, 20, off_desc); e += 12;
    put_ifd(e, 0x010f, 2, 21, off_make); e += 12;
    put_ifd(e, 0x0110, 2, 11, off_mod);  e += 12;
    put_ifd(e, 0x0112, 3,  1, 1);        e += 12; /* Orientation = 1 (upright) */
    put_ifd(e, 0x011a, 5,  1, off_xres); e += 12;
    put_ifd(e, 0x011b, 5,  1, off_yres); e += 12;
    put_ifd(e, 0x0128, 3,  1, 2);        e += 12;
    put_ifd(e, 0x0131, 2, 16, off_sw);   e += 12;
    put_ifd(e, 0x0132, 2, 20, off_dt);   e += 12;
    put_ifd(e, 0x0213, 3,  1, 2);        e += 12;
    put_ifd(e, 0x8769, 4,  1, off_exif); e += 12;
    put_le32(e, (th && th_len > 0) ? off_ifd1 : 0);

    memcpy(t + off_desc, s_desc, 20);
    memcpy(t + off_make, s_make, 21);
    memcpy(t + off_mod,  s_mod,  11);
    put_le32(t + off_xres, 72); put_le32(t + off_xres + 4, 1);
    put_le32(t + off_yres, 72); put_le32(t + off_yres + 4, 1);
    memcpy(t + off_sw, s_sw, 16);
    memcpy(t + off_dt, dt, 20);

    put_le16(t + off_exif, 10);
    e = t + off_exif + 2;
    put_ifd(e, 0x829a, 5,  1, off_exp);    e += 12;
    put_ifd(e, 0x829d, 5,  1, off_fn);     e += 12;
    put_ifd(e, 0x8827, 3,  1, (uint32_t)(g_meta.iso ? g_meta.iso : 200u)); e += 12;
    put_ifd(e, 0x9000, 7,  4, 0x32333230u); e += 12;
    put_ifd(e, 0x9003, 2, 20, off_dt);     e += 12;
    put_ifd(e, 0x920a, 5,  1, off_fl);     e += 12;
    put_ifd(e, 0xa001, 3,  1, 1);          e += 12;
    put_ifd(e, 0xa002, 4,  1, (uint32_t)w); e += 12;
    put_ifd(e, 0xa003, 4,  1, (uint32_t)h); e += 12;
    put_ifd(e, 0xa434, 2, 32, off_lens);   e += 12;
    put_le32(e, 0);

    put_le32(t + off_exp, g_meta.exp_d ? g_meta.exp_n : 1u); put_le32(t + off_exp + 4, g_meta.exp_d ? g_meta.exp_d : 60u);
    put_le32(t + off_fn,  g_meta.fn_d  ? g_meta.fn_n  : 28u); put_le32(t + off_fn  + 4, g_meta.fn_d  ? g_meta.fn_d  : 10u);
    put_le32(t + off_fl,  g_meta.fl_d  ? g_meta.fl_n  : 25u); put_le32(t + off_fl  + 4, g_meta.fl_d  ? g_meta.fl_d  : 1u);
    memcpy(t + off_lens, g_meta.lens, 32);

    size_t tiff_len = off_ifd1;
    if (th && th_len > 0) {
        put_le16(t + off_ifd1, 6);
        e = t + off_ifd1 + 2;
        put_ifd(e, 0x0103, 3, 1, 6);                e += 12;
        put_ifd(e, 0x011a, 5, 1, off_xres);         e += 12;
        put_ifd(e, 0x011b, 5, 1, off_yres);         e += 12;
        put_ifd(e, 0x0128, 3, 1, 2);                e += 12;
        put_ifd(e, 0x0201, 4, 1, off_th);           e += 12;
        put_ifd(e, 0x0202, 4, 1, (uint32_t)th_len); e += 12;
        put_le32(e, 0);
        memcpy(t + off_th, th, th_len);
        tiff_len = off_th + th_len;
    }
    size_t app1_len_field = 2 + 6 + tiff_len;
    out[0] = 0xff; out[1] = 0xe1;
    out[2] = (uint8_t)(app1_len_field >> 8); out[3] = (uint8_t)(app1_len_field & 0xff);
    out[4] = 'E'; out[5] = 'x'; out[6] = 'i'; out[7] = 'f'; out[8] = 0; out[9] = 0;
    return 2 + app1_len_field;
}

static size_t write_jpeg_header(uint8_t *out, int w, int h, int dri, const uint8_t *th, size_t th_len) {
    uint8_t *p = out;
    *p++ = 0xff; *p++ = 0xd8;
    if (dri > 0) p += write_exif_app1(p, w, h, th, th_len);
    *p++ = 0xff; *p++ = 0xdb; *p++ = 0x00; *p++ = 67; *p++ = 0;
    for (int i = 0; i < 64; i++) *p++ = g_qy_cur[ZIGZAG[i]];
    *p++ = 0xff; *p++ = 0xdb; *p++ = 0x00; *p++ = 67; *p++ = 1;
    for (int i = 0; i < 64; i++) *p++ = g_qc_cur[ZIGZAG[i]];
    *p++ = 0xff; *p++ = 0xc0; *p++ = 0x00; *p++ = 17; *p++ = 8;
    *p++ = (uint8_t)(h >> 8); *p++ = (uint8_t)(h & 0xff);
    *p++ = (uint8_t)(w >> 8); *p++ = (uint8_t)(w & 0xff);
    *p++ = 3; *p++ = 1; *p++ = 0x22; *p++ = 0; *p++ = 2; *p++ = 0x11; *p++ = 1; *p++ = 3; *p++ = 0x11; *p++ = 1;
    if (dri > 0) { *p++ = 0xff; *p++ = 0xdd; *p++ = 0x00; *p++ = 4; *p++ = (uint8_t)(dri >> 8); *p++ = (uint8_t)(dri & 0xff); }
    const uint8_t ids[4] = { 0x00, 0x10, 0x01, 0x11 };
    const uint8_t *bs[4] = { BITS_Y_DC, BITS_Y_AC, BITS_C_DC, BITS_C_AC };
    const uint8_t *vs[4] = { VALS_Y_DC, VALS_Y_AC, VALS_C_DC, VALS_C_AC };
    const int nvs[4] = { 12, 162, 12, 162 };
    for (int t = 0; t < 4; t++) {
        int len = 19 + nvs[t];
        *p++ = 0xff; *p++ = 0xc4; *p++ = (uint8_t)(len >> 8); *p++ = (uint8_t)(len & 0xff); *p++ = ids[t];
        memcpy(p, bs[t], 16); p += 16; memcpy(p, vs[t], (size_t)nvs[t]); p += nvs[t];
    }
    static const uint8_t sos[] = { 0xff,0xda,0x00,0x0c,0x03, 1,0x00, 2,0x11, 3,0x11, 0,63,0 };
    memcpy(p, sos, sizeof(sos)); p += sizeof(sos);
    return (size_t)(p - out);
}

struct enc_job {
    const uint8_t *ly, *lcb, *lcr;
    const uint8_t *ry, *rcb, *rcr;
    uint8_t *out;
    size_t cap, len;
    uint32_t chk;
    int overflow;
    int my0, my1;
};

static inline void encode_dc_only(
    int qb0, const struct huff_lut *hdc, const struct huff_lut *hac, int *prev_dc, struct jbit *jb)
{
    int diff = qb0 - *prev_dc; *prev_dc = qb0;
    int cat = bit_cat(diff);
    j_put_bits(jb, hdc->code[cat], hdc->len[cat]);
    if (cat) j_put_bits(jb, (uint32_t)(diff < 0 ? (diff - 1) : diff), cat);
    j_put_bits(jb, hac->code[0x00], hac->len[0x00]);
}

static void encode_half_worker(void *arg) {
    struct enc_job *e = (struct enc_job *)arg;
    struct jbit jb;
    jb.buf = e->out; jb.pos = 0; jb.cap = e->cap;
    jb.bits = 0; jb.nbits = 0; jb.chk = 0; jb.l1_pos = 0; jb.overflow = 0;
    float blk[64];
    const int white_dc_y = (int)my_rintf(8128.0f * g_qy_inv[0]);

    for (int my = e->my0; my < e->my1; my++) {
        int dcY = 0, dcCb = 0, dcCr = 0;
        int y_base = my * 16;
        int in_y = (y_base >= BORDER && y_base < BORDER + PANEL_H);
        int py0 = y_base - BORDER;
        int pc0 = py0 >> 1;

        for (int mx = 0; mx < MCU_W; mx++) {
            int x_base = mx * 16;
            const uint8_t *sy = NULL, *scb = NULL, *scr = NULL;
            int px0 = 0, pxc0 = 0;
            if (in_y) {
                if (x_base >= BORDER && x_base < BORDER + PANEL_W) {
                    sy = e->ly; scb = e->lcb; scr = e->lcr;
                    px0 = x_base - BORDER; pxc0 = px0 >> 1;
                } else if (x_base >= 2 * BORDER + PANEL_W && x_base < 2 * BORDER + 2 * PANEL_W) {
                    sy = e->ry; scb = e->rcb; scr = e->rcr;
                    px0 = x_base - (2 * BORDER + PANEL_W); pxc0 = px0 >> 1;
                }
            }
            if (!sy) {
                /* Pure white border/gap MCU fast path: Y=255 (+127), Cb=128 (0), Cr=128 (0) */
                encode_dc_only(white_dc_y, &g_hy_dc, &g_hy_ac, &dcY, &jb);
                encode_dc_only(white_dc_y, &g_hy_dc, &g_hy_ac, &dcY, &jb);
                encode_dc_only(white_dc_y, &g_hy_dc, &g_hy_ac, &dcY, &jb);
                encode_dc_only(white_dc_y, &g_hy_dc, &g_hy_ac, &dcY, &jb);
                encode_dc_only(0,          &g_hc_dc, &g_hc_ac, &dcCb, &jb);
                encode_dc_only(0,          &g_hc_dc, &g_hc_ac, &dcCr, &jb);
            } else {
                for (int by = 0; by < 2; by++) {
                    for (int bx = 0; bx < 2; bx++) {
                        const uint8_t *p = sy + (size_t)(py0 + by * 8) * PANEL_W + px0 + bx * 8;
                        for (int r = 0; r < 8; r++) {
                            const uint8_t *row = p + (size_t)r * PANEL_W;
                            float *d = blk + r * 8;
                            for (int c = 0; c < 8; c++) d[c] = (float)((int)row[c] - 128);
                        }
                        encode_block_aan(blk, g_qy_inv, &g_hy_dc, &g_hy_ac, &dcY, &jb);
                    }
                }
                const uint8_t *pb = scb + (size_t)pc0 * PANEL_CW + pxc0;
                for (int r = 0; r < 8; r++) {
                    const uint8_t *row = pb + (size_t)r * PANEL_CW;
                    float *d = blk + r * 8;
                    for (int c = 0; c < 8; c++) d[c] = (float)((int)row[c] - 128);
                }
                encode_block_aan(blk, g_qc_inv, &g_hc_dc, &g_hc_ac, &dcCb, &jb);
                const uint8_t *pr = scr + (size_t)pc0 * PANEL_CW + pxc0;
                for (int r = 0; r < 8; r++) {
                    const uint8_t *row = pr + (size_t)r * PANEL_CW;
                    float *d = blk + r * 8;
                    for (int c = 0; c < 8; c++) d[c] = (float)((int)row[c] - 128);
                }
                encode_block_aan(blk, g_qc_inv, &g_hc_dc, &g_hc_ac, &dcCr, &jb);
            }
        }
        if (my < MCU_H - 1) j_flush_rst(&jb, my & 7);
        else if (jb.nbits > 0) { int pad = 8 - jb.nbits; j_put_bits(&jb, (1u << pad) - 1u, pad); }
    }
    j_flush_l1(&jb);
    e->len = jb.pos; e->chk = jb.chk; e->overflow = jb.overflow;
}

static size_t encode_thumb_160x120(
    const uint8_t *ly, const uint8_t *lcb, const uint8_t *lcr,
    const uint8_t *ry, const uint8_t *rcb, const uint8_t *rcr,
    uint8_t *out, size_t cap)
{
    static uint8_t ty[TH_W * TH_H], tcb[(TH_W/2)*(TH_H/2)], tcr[(TH_W/2)*(TH_H/2)];
    for (int y = 0; y < TH_H; y++) {
        int sy = (y * OUT_H) / TH_H;
        for (int x = 0; x < TH_W; x++) {
            int sx = (x * OUT_W) / TH_W;
            uint8_t yv = 255;
            if (sy >= BORDER && sy < BORDER + PANEL_H) {
                if (sx >= BORDER && sx < BORDER + PANEL_W)
                    yv = ly[(size_t)(sy - BORDER) * PANEL_W + (sx - BORDER)];
                else if (sx >= 2 * BORDER + PANEL_W && sx < 2 * BORDER + 2 * PANEL_W)
                    yv = ry[(size_t)(sy - BORDER) * PANEL_W + (sx - 2 * BORDER - PANEL_W)];
            }
            ty[y * TH_W + x] = yv;
        }
    }
    for (int cy = 0; cy < TH_H / 2; cy++) {
        int sy = (cy * 2 * OUT_H) / TH_H;
        for (int cx = 0; cx < TH_W / 2; cx++) {
            int sx = (cx * 2 * OUT_W) / TH_W;
            uint8_t cb = 128, cr = 128;
            if (sy >= BORDER && sy < BORDER + PANEL_H) {
                int pyc = (sy - BORDER) >> 1;
                if (sx >= BORDER && sx < BORDER + PANEL_W) {
                    int pxc = (sx - BORDER) >> 1;
                    cb = lcb[(size_t)pyc * PANEL_CW + pxc];
                    cr = lcr[(size_t)pyc * PANEL_CW + pxc];
                } else if (sx >= 2 * BORDER + PANEL_W && sx < 2 * BORDER + 2 * PANEL_W) {
                    int pxc = (sx - 2 * BORDER - PANEL_W) >> 1;
                    cb = rcb[(size_t)pyc * PANEL_CW + pxc];
                    cr = rcr[(size_t)pyc * PANEL_CW + pxc];
                }
            }
            tcb[cy * (TH_W / 2) + cx] = cb;
            tcr[cy * (TH_W / 2) + cx] = cr;
        }
    }
    size_t hlen = write_jpeg_header(out, TH_W, TH_H, 0, NULL, 0);
    struct jbit jb;
    jb.buf = out + hlen; jb.pos = 0; jb.cap = (cap > hlen + 2) ? (cap - hlen - 2) : 0;
    jb.bits = 0; jb.nbits = 0; jb.chk = 0; jb.l1_pos = 0; jb.overflow = 0;
    int dcY = 0, dcCb = 0, dcCr = 0;
    float blk[64];
    for (int my = 0; my < (TH_H + 15) / 16; my++) {
        for (int mx = 0; mx < TH_W / 16; mx++) {
            for (int by = 0; by < 2; by++) for (int bx = 0; bx < 2; bx++) {
                for (int r = 0; r < 8; r++) {
                    int yy = my * 16 + by * 8 + r; if (yy >= TH_H) yy = TH_H - 1;
                    for (int c = 0; c < 8; c++) blk[r * 8 + c] = (float)((int)ty[yy * TH_W + mx * 16 + bx * 8 + c] - 128);
                }
                encode_block_aan(blk, g_qy_inv, &g_hy_dc, &g_hy_ac, &dcY, &jb);
            }
            for (int r = 0; r < 8; r++) {
                int yy = my * 8 + r; if (yy >= TH_H / 2) yy = TH_H / 2 - 1;
                for (int c = 0; c < 8; c++) blk[r * 8 + c] = (float)((int)tcb[yy * (TH_W/2) + mx * 8 + c] - 128);
            }
            encode_block_aan(blk, g_qc_inv, &g_hc_dc, &g_hc_ac, &dcCb, &jb);
            for (int r = 0; r < 8; r++) {
                int yy = my * 8 + r; if (yy >= TH_H / 2) yy = TH_H / 2 - 1;
                for (int c = 0; c < 8; c++) blk[r * 8 + c] = (float)((int)tcr[yy * (TH_W/2) + mx * 8 + c] - 128);
            }
            encode_block_aan(blk, g_qc_inv, &g_hc_dc, &g_hc_ac, &dcCr, &jb);
        }
    }
    if (jb.nbits > 0) { int pad = 8 - jb.nbits; j_put_bits(&jb, (1u << pad) - 1u, pad); }
    j_flush_l1(&jb);
    size_t tot = hlen + jb.pos;
    if (jb.overflow || tot + 2 > cap) return 0;
    out[tot] = 0xff; out[tot + 1] = 0xd9;
    return tot + 2;
}

static size_t read_file_all(const char *path, uint8_t *dst, size_t cap) {
#ifdef HOST_BUILD
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(dst, 1, cap, f);
    fclose(f);
    return n;
#else
    int fd = (int)sys_openat(path, O_RDONLY, 0);
    if (fd < 0) return 0;
    size_t got = 0;
    while (got < cap) {
        int64_t n = sys_read(fd, dst + got, cap - got);
        if (n <= 0) break;
        got += (size_t)n;
    }
    sys_close(fd);
    return got;
#endif
}

static int write_file_all(const char *path, const uint8_t *src, size_t len) {
#ifdef HOST_BUILD
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t w = fwrite(src, 1, len, f);
    fclose(f);
    return (w == len) ? 0 : -1;
#else
    int fd = (int)sys_openat(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    size_t sent = 0;
    while (sent < len) {
        int64_t n = sys_write(fd, src + sent, len - sent);
        if (n <= 0) { sys_close(fd); return -1; }
        sent += (size_t)n;
    }
    sys_close(fd);
    return 0;
#endif
}

/* ============================================================================
 * v3 Fast DRI-Indexed Dual-Core Single-Image Band Decoder + Zero-Decode Skip
 * ============================================================================ */
struct lyuv_hdr {
    uint32_t magic;
    uint32_t seq_id;
    int32_t  src_w, src_h;
    int32_t  sub_mode, ori_used;
    struct exif_meta meta;
};

struct fbits {
    const uint8_t *p;
    const uint8_t *end;
    uint64_t bitbuf;
    int nbits;
};

static inline void fb_fill(struct fbits *fb) {
    while (fb->nbits <= 32 && fb->p + 4 <= fb->end) {
        const uint8_t *p = fb->p;
        uint32_t w = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
        uint32_t nw = ~w;
        if (((nw - 0x01010101u) & w & 0x80808080u) == 0) {
            fb->bitbuf = (fb->bitbuf << 32) | (uint64_t)w;
            fb->nbits += 32;
            fb->p += 4;
            continue;
        }
        break;
    }
    while (fb->nbits <= 48 && fb->p < fb->end) {
        uint8_t b = *fb->p++;
        if (b == 0xff) {
            if (fb->p >= fb->end) break;
            uint8_t b2 = *fb->p++;
            if (b2 != 0x00) {
                /* Hit padding/marker at end of restart interval */
                fb->p = fb->end;
                break;
            }
        }
        fb->bitbuf = (fb->bitbuf << 8) | (uint64_t)b;
        fb->nbits += 8;
    }
}

static inline int fb_huff(struct fbits *fb, const struct dhuff *h) {
    if (__builtin_expect(fb->nbits < 16, 0)) fb_fill(fb);
    if (__builtin_expect(fb->nbits >= HUFF_FAST_BITS, 1)) {
        uint32_t idx = (uint32_t)((fb->bitbuf >> (fb->nbits - HUFF_FAST_BITS)) & (HUFF_FAST_SZ - 1u));
        uint16_t ent = h->fast[idx];
        if (__builtin_expect(ent != 0, 1)) {
            fb->nbits -= (ent >> 8);
            return (int)(ent & 0xffu);
        }
    }
    int code = 0;
    for (int l = 1; l <= 16; l++) {
        if (fb->nbits < 1) {
            fb_fill(fb);
            if (fb->nbits < 1) return -1;
        }
        fb->nbits--;
        code = (code << 1) | (int)((fb->bitbuf >> fb->nbits) & 1u);
        if (code <= h->maxcode[l]) {
            int p = h->valptr[l] + (code - h->mincode[l]);
            if (p < 0 || p >= 256) return -1;
            return h->vals[p];
        }
    }
    return -1;
}

static inline int fb_extend(struct fbits *fb, int n) {
    if (n == 0) return 0;
    if (__builtin_expect(fb->nbits < n, 0)) fb_fill(fb);
    if (__builtin_expect(fb->nbits < n, 0)) return 0;
    fb->nbits -= n;
    int v = (int)((fb->bitbuf >> fb->nbits) & ((1u << n) - 1u));
    if (v < (1 << (n - 1))) v -= (1 << n) - 1;
    return v;
}

static inline int fb_decode_block_deq(
    struct fbits *fb, const struct dhuff *hdc, const struct dhuff *hac,
    const int16_t qt[64], int *dc_pred, int16_t coef[64])
{
    int sym = fb_huff(fb, hdc);
    if (__builtin_expect(sym < 0 || sym > 11, 0)) return 0;
    int diff = fb_extend(fb, sym);
    *dc_pred += diff;
    int rs0 = fb_huff(fb, hac);
    if (__builtin_expect(rs0 < 0, 0)) return 0;
    if (rs0 == 0x00) {
        coef[0] = (int16_t)(*dc_pred * qt[0]);
        return 2;
    }
    memset(coef, 0, 64 * sizeof(int16_t));
    coef[0] = (int16_t)(*dc_pred * qt[0]);
    int k = 1, rs = rs0;
    for (;;) {
        int run = rs >> 4;
        int cat = rs & 0x0f;
        if (cat == 0) {
            if (run == 15) k += 16;
            else return 0;
        } else {
            k += run;
            if (__builtin_expect(k >= 64 || cat > 11, 0)) return 0;
            int v = fb_extend(fb, cat);
            int zi = ZIGZAG[k];
            coef[zi] = (int16_t)(v * qt[zi]);
            k++;
        }
        if (k >= 64) break;
        rs = fb_huff(fb, hac);
        if (__builtin_expect(rs < 0, 0)) return 0;
        if (rs == 0x00) break;
    }
    return 1;
}

struct jpeg_info {
    int w, h, sub_mode, sub_h, sub_v, dri;
    int hmax, vmax, mcu_w, mcu_h, mcu_w_c, mcu_h_c;
    int n_mcu_x, n_mcu_y;
    int w_c, h_c;
    int cx0, cy0, cw, ch;
    int cx0_c, cy0_c, cw_c, ch_c;
    int tw, th, tw_c, th_c;
    int rot_mode, ori_used;
    int mcu_x0, mcu_x1;
    int lut_y, lut_c;
    float yscale_y, yscale_c;
    size_t sos_off;
    struct dec_comp comp[3];
    struct dhuff hdc[4], hac[4];
    int16_t dqt[4][64];
    int dqt_ok[4];
    struct htap htap_y[MAX_TW];
    struct htap htap_c[MAX_TWC];
    struct exif_meta meta;
    uint8_t app1_buf[65536];
    int err;
};

static int parse_jpeg_header_info(const uint8_t *ddr, size_t len, struct jpeg_info *info) {
    memset(info, 0, sizeof(*info));
    info->meta.orientation = 1;
    if (!ddr || len < 64) { info->err = -1; return 0; }
    static struct jsrc s;
    jsrc_init(&s, ddr, len);
    int b0 = jsrc_byte(&s), b1 = jsrc_byte(&s);
    if (b0 != 0xff || b1 != 0xd8) { info->err = -2; return 0; }
    int sof_ok = 0, sos_ok = 0, ncomp = 0;
    while (!sos_ok) {
        int m = jsrc_byte(&s);
        while (m == 0xff) m = jsrc_byte(&s);
        if (m < 0) { info->err = -3; return 0; }
        if (m == 0x01 || (m >= 0xd0 && m <= 0xd8)) continue;
        if (m == 0xd9) { info->err = -4; return 0; }
        int hi = jsrc_byte(&s), lo = jsrc_byte(&s);
        if (hi < 0 || lo < 0) { info->err = -5; return 0; }
        int seglen = (hi << 8) | lo;
        if (seglen < 2) { info->err = -6; return 0; }
        size_t pay_len = (size_t)(seglen - 2);
        size_t next_pos = jsrc_tell(&s) + pay_len;
        if (next_pos > s.len) { info->err = -7; return 0; }
        if (m == 0xe1 && pay_len >= 14 && pay_len <= sizeof(info->app1_buf)) {
            if (jsrc_read_bytes(&s, info->app1_buf, pay_len)) parse_exif_app1(info->app1_buf, pay_len, &info->meta);
        } else if (m == 0xdb) {
            while (jsrc_tell(&s) < next_pos) {
                int pq = jsrc_byte(&s); if (pq < 0) { info->err = -8; return 0; }
                int prec = pq >> 4, tid = pq & 0x0f;
                if (prec != 0 || tid > 3 || jsrc_tell(&s) + 64 > next_pos) { info->err = -9; return 0; }
                uint8_t raw[64];
                if (!jsrc_read_bytes(&s, raw, 64)) { info->err = -10; return 0; }
                for (int i = 0; i < 64; i++) info->dqt[tid][ZIGZAG[i]] = (int16_t)raw[i];
                info->dqt_ok[tid] = 1;
            }
        } else if (m == 0xc4) {
            while (jsrc_tell(&s) < next_pos) {
                int tc = jsrc_byte(&s); if (tc < 0) { info->err = -11; return 0; }
                int cls = tc >> 4, tid = tc & 0x0f;
                if (cls > 1 || tid > 3 || jsrc_tell(&s) + 16 > next_pos) { info->err = -12; return 0; }
                uint8_t bits[16], vals[256];
                if (!jsrc_read_bytes(&s, bits, 16)) { info->err = -13; return 0; }
                int nv = 0; for (int i = 0; i < 16; i++) nv += bits[i];
                if (nv > 256 || jsrc_tell(&s) + (size_t)nv > next_pos) { info->err = -14; return 0; }
                if (!jsrc_read_bytes(&s, vals, (size_t)nv)) { info->err = -15; return 0; }
                if (!dhuff_build(cls ? &info->hac[tid] : &info->hdc[tid], bits, vals, nv)) { info->err = -16; return 0; }
            }
        } else if (m == 0xdd) {
            if (pay_len != 2) { info->err = -17; return 0; }
            int dh = jsrc_byte(&s), dl = jsrc_byte(&s);
            info->dri = (dh << 8) | dl;
        } else if (m == 0xc0) {
            int p = jsrc_byte(&s);
            int hh = jsrc_byte(&s), hl = jsrc_byte(&s);
            int wh = jsrc_byte(&s), wl = jsrc_byte(&s);
            ncomp = jsrc_byte(&s);
            info->h = (hh << 8) | hl; info->w = (wh << 8) | wl;
            if (p != 8 || ncomp != 3 || info->w < 16 || info->h < 16 || info->w > MAX_SRC_W || info->h > 8192 || pay_len != 15) {
                info->err = -18; return 0;
            }
            for (int i = 0; i < 3; i++) {
                info->comp[i].id = jsrc_byte(&s);
                int hv = jsrc_byte(&s);
                info->comp[i].h = hv >> 4; info->comp[i].v = hv & 0x0f;
                info->comp[i].qsel = jsrc_byte(&s);
                if (info->comp[i].qsel > 3) { info->err = -19; return 0; }
            }
            sof_ok = 1;
        } else if (m == 0xc1 || m == 0xc2 || m == 0xc3) {
            info->err = -20; return 0;
        } else if (m == 0xda) {
            if (!sof_ok) { info->err = -21; return 0; }
            int ns = jsrc_byte(&s);
            if (ns != 3 || pay_len != 10) { info->err = -22; return 0; }
            for (int i = 0; i < 3; i++) {
                int cid = jsrc_byte(&s), td = jsrc_byte(&s), found = -1;
                for (int c = 0; c < 3; c++) if (info->comp[c].id == cid) found = c;
                if (found < 0 || (td >> 4) > 3 || (td & 0xf) > 3) { info->err = -23; return 0; }
                info->comp[found].dc_sel = td >> 4; info->comp[found].ac_sel = td & 0x0f;
            }
            int ss = jsrc_byte(&s), se = jsrc_byte(&s), ah = jsrc_byte(&s);
            if (ss != 0 || se != 63 || ah != 0) { info->err = -24; return 0; }
            sos_ok = 1;
        }
        jsrc_seek(&s, next_pos);
    }
    info->sos_off = jsrc_tell(&s);
    int hmax = info->comp[0].h, vmax = info->comp[0].v;
    if (hmax == 2 && vmax == 1 && info->comp[1].h == 1 && info->comp[1].v == 1 && info->comp[2].h == 1 && info->comp[2].v == 1) {
        info->sub_mode = 422; info->sub_h = 2; info->sub_v = 1;
    } else if (hmax == 2 && vmax == 2 && info->comp[1].h == 1 && info->comp[1].v == 1 && info->comp[2].h == 1 && info->comp[2].v == 1) {
        info->sub_mode = 420; info->sub_h = 2; info->sub_v = 2;
    } else if (hmax == 1 && vmax == 1 && info->comp[1].h == 1 && info->comp[1].v == 1 && info->comp[2].h == 1 && info->comp[2].v == 1) {
        info->sub_mode = 444; info->sub_h = 1; info->sub_v = 1;
    } else { info->err = -25; return 0; }
    for (int i = 0; i < 3; i++) {
        if (!info->dqt_ok[info->comp[i].qsel] || !info->hdc[info->comp[i].dc_sel].valid || !info->hac[info->comp[i].ac_sel].valid) {
            info->err = -26; return 0;
        }
    }
    info->hmax = hmax; info->vmax = vmax;
    info->mcu_w = hmax * 8; info->mcu_h = vmax * 8;
    info->mcu_w_c = info->mcu_w / info->sub_h; info->mcu_h_c = 8;
    info->n_mcu_x = (info->w + info->mcu_w - 1) / info->mcu_w;
    info->n_mcu_y = (info->h + info->mcu_h - 1) / info->mcu_h;

    uint16_t ori = info->meta.orientation;
    info->ori_used = (int)ori;
    int w = info->w, h = info->h;
    int cw = w, ch = h, cx0 = 0, cy0 = 0, tw, th;
    if (ori == 6 || ori == 8) {
        info->rot_mode = (ori == 6) ? 1 : 3;
        tw = PANEL_H; th = PANEL_W;
        if ((int64_t)w * 3 > (int64_t)h * 4) { cw = (h * 4) / 3; cx0 = (w - cw) / 2; }
        else if ((int64_t)w * 3 < (int64_t)h * 4) { ch = (w * 3) / 4; cy0 = (h - ch) / 2; }
    } else {
        info->rot_mode = (ori == 3) ? 2 : 0;
        tw = PANEL_W; th = PANEL_H;
        if ((int64_t)w * 4 > (int64_t)h * 3) { cw = (h * 3) / 4; cx0 = (w - cw) / 2; }
        else if ((int64_t)w * 4 < (int64_t)h * 3) { ch = (w * 4) / 3; cy0 = (h - ch) / 2; }
    }
    info->cx0 = cx0; info->cy0 = cy0; info->cw = cw; info->ch = ch;
    info->tw = tw; info->th = th; info->tw_c = tw >> 1; info->th_c = th >> 1;
    info->w_c = (w + info->sub_h - 1) / info->sub_h;
    info->h_c = (h + info->sub_v - 1) / info->sub_v;
    info->cx0_c = cx0 / info->sub_h; info->cw_c = cw / info->sub_h;
    info->cy0_c = cy0 / info->sub_v; info->ch_c = ch / info->sub_v;
    if (info->cw_c < 1) info->cw_c = 1;
    if (info->cx0_c + info->cw_c > info->w_c) info->cw_c = info->w_c - info->cx0_c;
    if (info->ch_c < 1) info->ch_c = 1;
    if (info->cy0_c + info->ch_c > info->h_c) info->ch_c = info->h_c - info->cy0_c;

    info->lut_y = build_htaps(info->htap_y, info->cw, info->tw);
    info->lut_c = build_htaps(info->htap_c, info->cw_c, info->tw_c);
    info->yscale_y = (float)info->th / (float)info->ch;
    info->yscale_c = (float)info->th_c / (float)info->ch_c;
    info->mcu_x0 = info->cx0 / info->mcu_w;
    info->mcu_x1 = (info->cx0 + info->cw + info->mcu_w - 1) / info->mcu_w;
    if (info->mcu_x1 > info->n_mcu_x) info->mcu_x1 = info->n_mcu_x;
    return 1;
}

static HOT_O3 int scan_rst_offsets(
    const uint8_t *scan, size_t scan_len, int n_intervals,
    uint32_t *iv_start, uint32_t *iv_end)
{
    int found = 0;
    size_t i = 0;
    iv_start[0] = 0;
    while (i < scan_len) {
        while (i + 8 <= scan_len) {
            uint64_t v;
            memcpy(&v, scan + i, 8);
            uint64_t nv = ~v;
            if (((nv - 0x0101010101010101ULL) & v & 0x8080808080808080ULL) == 0) {
                i += 8;
                continue;
            }
            break;
        }
        if (i >= scan_len) break;
        if (scan[i] != 0xff) { i++; continue; }
        size_t ff_pos = i;
        while (i < scan_len && scan[i] == 0xff) i++;
        if (i >= scan_len) { iv_end[found] = (uint32_t)ff_pos; break; }
        uint8_t m = scan[i++];
        if (m == 0x00) continue;
        if (m >= 0xd0 && m <= 0xd7) {
            if ((int)(m - 0xd0) != (found & 7)) return 0;
            if (found + 1 >= n_intervals) return 0;
            iv_end[found] = (uint32_t)ff_pos;
            found++;
            iv_start[found] = (uint32_t)i;
            continue;
        }
        if (m == 0xd9) {
            iv_end[found] = (uint32_t)ff_pos;
            break;
        }
        return 0;
    }
    if (found != n_intervals - 1) return 0;
    if (iv_end[found] == 0) iv_end[found] = (uint32_t)scan_len;
    return 1;
}

struct band_work {
    const struct jpeg_info *info;
    const uint8_t *scan;
    const uint32_t *iv_start;
    const uint32_t *iv_end;
    int iv_per_row, iv_x0, iv_x1;
    uint8_t *dst_y, *dst_cb, *dst_cr;
    int oy_start, oy_end;     /* Y pre-rotate output rows [start, end) */
    int oy_c_start, oy_c_end; /* C pre-rotate output rows [start, end) */
    int err;
    uint8_t strip_y[16 * MAX_SRC_W];
    uint8_t strip_cb[8 * MAX_SRC_W];
    uint8_t strip_cr[8 * MAX_SRC_W];
    uint16_t row_y[MAX_TW];
    uint16_t row_cb[MAX_TWC];
    uint16_t row_cr[MAX_TWC];
    uint32_t acc_y[MAX_TW] __attribute__((aligned(16)));
    uint32_t acc_cb[MAX_TWC] __attribute__((aligned(16)));
    uint32_t acc_cr[MAX_TWC] __attribute__((aligned(16)));
    uint8_t tile_y[16 * PANEL_H] __attribute__((aligned(16)));
    uint8_t tile_cb[8 * PANEL_CH] __attribute__((aligned(16)));
    uint8_t tile_cr[8 * PANEL_CH] __attribute__((aligned(16)));
};

static HOT_O3 void decode_band_worker(void *arg) {
    struct band_work *bw = (struct band_work *)arg;
    const struct jpeg_info *in = bw->info;
    bw->err = 0;

    int w = in->w, w_c = in->w_c;
    int mcu_w = in->mcu_w, mcu_h = in->mcu_h;
    int mcu_w_c = in->mcu_w_c, mcu_h_c = in->mcu_h_c;
    int cy0 = in->cy0, ch = in->ch, cx0 = in->cx0, cw = in->cw;
    int cy0_c = in->cy0_c, ch_c = in->ch_c, cx0_c = in->cx0_c, cw_c = in->cw_c;
    int tw = in->tw, tw_c = in->tw_c;
    int rot = in->rot_mode;

    /* Compute union of source MCU rows needed for Y [oy_start,oy_end) and C [oy_c_start,oy_c_end) */
    int ry_lo = (int)((float)bw->oy_start / in->yscale_y) - 1;
    int ry_hi = (int)((float)bw->oy_end / in->yscale_y) + 2;
    if (ry_lo < 0) ry_lo = 0;
    if (ry_hi > ch) ry_hi = ch;
    int sy_lo = cy0 + ry_lo;
    int sy_hi = cy0 + ry_hi;

    int ryc_lo = (int)((float)bw->oy_c_start / in->yscale_c) - 1;
    int ryc_hi = (int)((float)bw->oy_c_end / in->yscale_c) + 2;
    if (ryc_lo < 0) ryc_lo = 0;
    if (ryc_hi > ch_c) ryc_hi = ch_c;
    int syc_lo = (cy0_c + ryc_lo) * in->sub_v;
    int syc_hi = (cy0_c + ryc_hi) * in->sub_v;
    if (syc_lo < sy_lo) sy_lo = syc_lo;
    if (syc_hi > sy_hi) sy_hi = syc_hi;

    int my0 = sy_lo / mcu_h;
    int my1 = (sy_hi + mcu_h - 1) / mcu_h;
    if (my0 < 0) my0 = 0;
    if (my1 > in->n_mcu_y) my1 = in->n_mcu_y;

    memset(bw->acc_y, 0, sizeof(bw->acc_y));
    memset(bw->acc_cb, 0, sizeof(bw->acc_cb));
    memset(bw->acc_cr, 0, sizeof(bw->acc_cr));

    int cur_oy = bw->oy_start, cur_oy_c = bw->oy_c_start;
    uint32_t cur_wt_y = 0, cur_wt_c = 0;
    int tile_base_y = bw->oy_start, tile_cnt_y = 0;
    int tile_base_c = bw->oy_c_start, tile_cnt_c = 0;

    int16_t coef[64] __attribute__((aligned(16)));
    uint8_t blk[64] __attribute__((aligned(16)));

    for (int my = my0; my < my1; my++) {
        int row_iv = my * bw->iv_per_row;
        for (int ivx = bw->iv_x0; ivx < bw->iv_x1; ivx++) {
            int iv = row_iv + ivx;
            struct fbits fb;
            fb.p = bw->scan + bw->iv_start[iv];
            fb.end = bw->scan + bw->iv_end[iv];
            fb.bitbuf = 0; fb.nbits = 0;
            int dc0 = 0, dc1 = 0, dc2 = 0;
            int mx_base = ivx * in->dri;
            for (int m = 0; m < in->dri; m++) {
                int mx = mx_base + m;
                /* Y blocks */
                for (int by = 0; by < in->comp[0].v; by++) {
                    for (int bx = 0; bx < in->comp[0].h; bx++) {
                        int rc = fb_decode_block_deq(&fb, &in->hdc[in->comp[0].dc_sel], &in->hac[in->comp[0].ac_sel],
                                                     in->dqt[in->comp[0].qsel], &dc0, coef);
                        if (!rc) { bw->err = -28; return; }
                        if (rc == 2) idct_dc_fill_u8(coef[0], blk);
                        else idct_8x8_u8(coef, blk);
                        int ox = mx * mcu_w + bx * 8;
                        if (ox < w) {
                            int cp = (w - ox < 8) ? (w - ox) : 8;
                            for (int r = 0; r < 8; r++)
                                memcpy(bw->strip_y + (size_t)(by * 8 + r) * w + ox, blk + r * 8, (size_t)cp);
                        }
                    }
                }
                /* Cb / Cr blocks */
                int ox_c = mx * mcu_w_c;
                int cp_c = (w_c - ox_c < 8) ? (w_c - ox_c) : 8;
                for (int ci = 1; ci <= 2; ci++) {
                    int rc = fb_decode_block_deq(&fb, &in->hdc[in->comp[ci].dc_sel], &in->hac[in->comp[ci].ac_sel],
                                                 in->dqt[in->comp[ci].qsel], ci == 1 ? &dc1 : &dc2, coef);
                    if (!rc) { bw->err = -29; return; }
                    if (rc == 2) idct_dc_fill_u8(coef[0], blk);
                    else idct_8x8_u8(coef, blk);
                    if (cp_c > 0) {
                        uint8_t *ds = (ci == 1) ? bw->strip_cb : bw->strip_cr;
                        for (int r = 0; r < 8; r++)
                            memcpy(ds + (size_t)r * w_c + ox_c, blk + r * 8, (size_t)cp_c);
                    }
                }
            }
        }

        /* Resample Y rows inside this band */
        if (cur_oy < bw->oy_end) {
            for (int r = 0; r < mcu_h; r++) {
                int sy = my * mcu_h + r;
                if (sy < cy0 || sy >= cy0 + ch) continue;
                int ry = sy - cy0;
                float ry0 = (float)ry * in->yscale_y;
                float ry1 = (float)(ry + 1) * in->yscale_y;
                if (ry1 <= (float)bw->oy_start + 1e-6f || ry0 >= (float)bw->oy_end - 1e-6f) continue;
                h_area_down_u16(bw->strip_y + (size_t)r * w + cx0, cw, in->htap_y, in->lut_y, bw->row_y, tw);
                float y0 = ry0 < (float)bw->oy_start ? (float)bw->oy_start : ry0;
                float y1 = ry1 > (float)bw->oy_end   ? (float)bw->oy_end   : ry1;
                while (y0 < y1 - 1e-6f && cur_oy < bw->oy_end) {
                    float edge = (float)(cur_oy + 1);
                    float seg = (y1 < edge ? y1 : edge) - y0;
                    uint32_t wv = (uint32_t)(seg * 1024.0f + 0.5f);
                    if (wv > 0) { v_acc_add(bw->acc_y, bw->row_y, wv, tw); cur_wt_y += wv; }
                    y0 += seg;
                    if (y0 >= edge - 1e-5f || (ry == ch - 1 && cur_oy == bw->oy_end - 1)) {
                        if (rot == 0) v_acc_commit(bw->acc_y, cur_wt_y, bw->dst_y + (size_t)cur_oy * PANEL_W, tw, 0);
                        else if (rot == 2) v_acc_commit(bw->acc_y, cur_wt_y, bw->dst_y + (size_t)(PANEL_H - 1 - cur_oy) * PANEL_W, tw, 1);
                        else {
                            v_acc_commit(bw->acc_y, cur_wt_y, bw->tile_y + (size_t)tile_cnt_y * PANEL_H, tw, 0);
                            if (++tile_cnt_y == 16) {
                                flush_tile_plane(bw->tile_y, PANEL_H, 16, tile_base_y, bw->dst_y, PANEL_W, PANEL_H, rot);
                                tile_base_y += 16; tile_cnt_y = 0;
                            }
                        }
                        cur_oy++; cur_wt_y = 0;
                    }
                }
            }
        }

        /* Resample C rows inside this band */
        if (cur_oy_c < bw->oy_c_end) {
            for (int r = 0; r < mcu_h_c; r++) {
                int sy_c = my * mcu_h_c + r;
                if (sy_c < cy0_c || sy_c >= cy0_c + ch_c) continue;
                int ry_c = sy_c - cy0_c;
                float ry0 = (float)ry_c * in->yscale_c;
                float ry1 = (float)(ry_c + 1) * in->yscale_c;
                if (ry1 <= (float)bw->oy_c_start + 1e-6f || ry0 >= (float)bw->oy_c_end - 1e-6f) continue;
                h_area_down_u16(bw->strip_cb + (size_t)r * w_c + cx0_c, cw_c, in->htap_c, in->lut_c, bw->row_cb, tw_c);
                h_area_down_u16(bw->strip_cr + (size_t)r * w_c + cx0_c, cw_c, in->htap_c, in->lut_c, bw->row_cr, tw_c);
                float y0 = ry0 < (float)bw->oy_c_start ? (float)bw->oy_c_start : ry0;
                float y1 = ry1 > (float)bw->oy_c_end   ? (float)bw->oy_c_end   : ry1;
                while (y0 < y1 - 1e-6f && cur_oy_c < bw->oy_c_end) {
                    float edge = (float)(cur_oy_c + 1);
                    float seg = (y1 < edge ? y1 : edge) - y0;
                    uint32_t wv = (uint32_t)(seg * 1024.0f + 0.5f);
                    if (wv > 0) {
                        v_acc_add(bw->acc_cb, bw->row_cb, wv, tw_c);
                        v_acc_add(bw->acc_cr, bw->row_cr, wv, tw_c);
                        cur_wt_c += wv;
                    }
                    y0 += seg;
                    if (y0 >= edge - 1e-5f || (ry_c == ch_c - 1 && cur_oy_c == bw->oy_c_end - 1)) {
                        if (rot == 0) {
                            v_acc_commit(bw->acc_cb, cur_wt_c, bw->dst_cb + (size_t)cur_oy_c * PANEL_CW, tw_c, 0);
                            v_acc_commit(bw->acc_cr, cur_wt_c, bw->dst_cr + (size_t)cur_oy_c * PANEL_CW, tw_c, 0);
                        } else if (rot == 2) {
                            v_acc_commit(bw->acc_cb, cur_wt_c, bw->dst_cb + (size_t)(PANEL_CH - 1 - cur_oy_c) * PANEL_CW, tw_c, 1);
                            v_acc_commit(bw->acc_cr, cur_wt_c, bw->dst_cr + (size_t)(PANEL_CH - 1 - cur_oy_c) * PANEL_CW, tw_c, 1);
                        } else {
                            v_acc_commit(bw->acc_cb, cur_wt_c, bw->tile_cb + (size_t)tile_cnt_c * PANEL_CH, tw_c, 0);
                            v_acc_commit(bw->acc_cr, cur_wt_c, bw->tile_cr + (size_t)tile_cnt_c * PANEL_CH, tw_c, 0);
                            if (++tile_cnt_c == 8) {
                                flush_tile_plane(bw->tile_cb, PANEL_CH, 8, tile_base_c, bw->dst_cb, PANEL_CW, PANEL_CH, rot);
                                flush_tile_plane(bw->tile_cr, PANEL_CH, 8, tile_base_c, bw->dst_cr, PANEL_CW, PANEL_CH, rot);
                                tile_base_c += 8; tile_cnt_c = 0;
                            }
                        }
                        cur_oy_c++; cur_wt_c = 0;
                    }
                }
            }
        }
    }

    while (cur_oy < bw->oy_end) {
        if (rot == 0) v_acc_commit(bw->acc_y, cur_wt_y, bw->dst_y + (size_t)cur_oy * PANEL_W, tw, 0);
        else if (rot == 2) v_acc_commit(bw->acc_y, cur_wt_y, bw->dst_y + (size_t)(PANEL_H - 1 - cur_oy) * PANEL_W, tw, 1);
        else {
            v_acc_commit(bw->acc_y, cur_wt_y, bw->tile_y + (size_t)tile_cnt_y * PANEL_H, tw, 0);
            if (++tile_cnt_y == 16) {
                flush_tile_plane(bw->tile_y, PANEL_H, 16, tile_base_y, bw->dst_y, PANEL_W, PANEL_H, rot);
                tile_base_y += 16; tile_cnt_y = 0;
            }
        }
        cur_oy++; cur_wt_y = 0;
    }
    while (cur_oy_c < bw->oy_c_end) {
        if (rot == 0) {
            v_acc_commit(bw->acc_cb, cur_wt_c, bw->dst_cb + (size_t)cur_oy_c * PANEL_CW, tw_c, 0);
            v_acc_commit(bw->acc_cr, cur_wt_c, bw->dst_cr + (size_t)cur_oy_c * PANEL_CW, tw_c, 0);
        } else if (rot == 2) {
            v_acc_commit(bw->acc_cb, cur_wt_c, bw->dst_cb + (size_t)(PANEL_CH - 1 - cur_oy_c) * PANEL_CW, tw_c, 1);
            v_acc_commit(bw->acc_cr, cur_wt_c, bw->dst_cr + (size_t)(PANEL_CH - 1 - cur_oy_c) * PANEL_CW, tw_c, 1);
        } else {
            v_acc_commit(bw->acc_cb, cur_wt_c, bw->tile_cb + (size_t)tile_cnt_c * PANEL_CH, tw_c, 0);
            v_acc_commit(bw->acc_cr, cur_wt_c, bw->tile_cr + (size_t)tile_cnt_c * PANEL_CH, tw_c, 0);
            if (++tile_cnt_c == 8) {
                flush_tile_plane(bw->tile_cb, PANEL_CH, 8, tile_base_c, bw->dst_cb, PANEL_CW, PANEL_CH, rot);
                flush_tile_plane(bw->tile_cr, PANEL_CH, 8, tile_base_c, bw->dst_cr, PANEL_CW, PANEL_CH, rot);
                tile_base_c += 8; tile_cnt_c = 0;
            }
        }
        cur_oy_c++; cur_wt_c = 0;
    }
    if (rot == 1 || rot == 3) {
        if (tile_cnt_y > 0) flush_tile_plane(bw->tile_y, PANEL_H, tile_cnt_y, tile_base_y, bw->dst_y, PANEL_W, PANEL_H, rot);
        if (tile_cnt_c > 0) {
            flush_tile_plane(bw->tile_cb, PANEL_CH, tile_cnt_c, tile_base_c, bw->dst_cb, PANEL_CW, PANEL_CH, rot);
            flush_tile_plane(bw->tile_cr, PANEL_CH, tile_cnt_c, tile_base_c, bw->dst_cr, PANEL_CW, PANEL_CH, rot);
        }
    }
}

/* Decode one JPEG into panel (using DRI-indexed 2-core skip-margin path when available) */
static int decode_single_2core(
    const uint8_t *ddr, size_t len, uint8_t *panel_dst,
    void *thr_stack, struct exif_meta *meta_out,
    int *w_out, int *h_out, int *sub_out, int *ori_out, int *fast_used)
{
    if (fast_used) *fast_used = 0;
    struct jpeg_info *info = (struct jpeg_info *)plat_alloc(sizeof(struct jpeg_info));
    if (!info) return -1;
    if (!parse_jpeg_header_info(ddr, len, info)) {
        int e = info->err ? info->err : -1;
        plat_free(info, sizeof(struct jpeg_info));
        return e;
    }

    int can_fast = (info->dri > 0) && ((info->n_mcu_x % info->dri) == 0) && (info->sos_off < len);
    int n_intervals = 0;
    size_t scan_len = (info->sos_off < len) ? (len - info->sos_off) : 0;
    uint8_t *scan_buf = NULL;
    uint32_t *iv_start = NULL, *iv_end = NULL;

    if (can_fast) {
        n_intervals = (info->n_mcu_x / info->dri) * info->n_mcu_y;
        scan_buf = (uint8_t *)plat_alloc(scan_len);
        iv_start = (uint32_t *)plat_alloc((size_t)n_intervals * sizeof(uint32_t));
        iv_end   = (uint32_t *)plat_alloc((size_t)n_intervals * sizeof(uint32_t));
        if (scan_buf && iv_start && iv_end) {
            ddr_read_aligned(scan_buf, ddr + info->sos_off, scan_len);
            if (!scan_rst_offsets(scan_buf, scan_len, n_intervals, iv_start, iv_end)) {
                can_fast = 0;
            }
        } else {
            can_fast = 0;
        }
    }

    if (can_fast) {
        int iv_per_row = info->n_mcu_x / info->dri;
        int iv_x0 = info->mcu_x0 / info->dri;
        int iv_x1 = (info->mcu_x1 + info->dri - 1) / info->dri;
        if (iv_x1 > iv_per_row) iv_x1 = iv_per_row;
        int oy_mid = (info->th / 2) & ~15;
        int oyc_mid = oy_mid >> 1;

        struct band_work *b0 = (struct band_work *)plat_alloc(sizeof(struct band_work));
        struct band_work *b1 = (struct band_work *)plat_alloc(sizeof(struct band_work));
        if (!b0 || !b1) {
            if (b0) plat_free(b0, sizeof(struct band_work));
            if (b1) plat_free(b1, sizeof(struct band_work));
            can_fast = 0;
        } else {
            b0->info = info; b0->scan = scan_buf; b0->iv_start = iv_start; b0->iv_end = iv_end;
            b0->iv_per_row = iv_per_row; b0->iv_x0 = iv_x0; b0->iv_x1 = iv_x1;
            b0->dst_y = panel_dst; b0->dst_cb = panel_dst + PANEL_Y_SZ; b0->dst_cr = panel_dst + PANEL_Y_SZ + PANEL_C_SZ;
            b0->oy_start = 0; b0->oy_end = oy_mid; b0->oy_c_start = 0; b0->oy_c_end = oyc_mid;

            b1->info = info; b1->scan = scan_buf; b1->iv_start = iv_start; b1->iv_end = iv_end;
            b1->iv_per_row = iv_per_row; b1->iv_x0 = iv_x0; b1->iv_x1 = iv_x1;
            b1->dst_y = panel_dst; b1->dst_cb = panel_dst + PANEL_Y_SZ; b1->dst_cr = panel_dst + PANEL_Y_SZ + PANEL_C_SZ;
            b1->oy_start = oy_mid; b1->oy_end = info->th; b1->oy_c_start = oyc_mid; b1->oy_c_end = info->th_c;

#ifndef HOST_BUILD
            volatile int32_t done = 0;
            int64_t tid = thr_stack ? a64_spawn(decode_band_worker, b1, (uint8_t *)thr_stack + 128 * 1024, &done) : -1;
            decode_band_worker(b0);
            if (tid > 0) a64_join(&done);
            else decode_band_worker(b1);
#else
            (void)thr_stack;
            decode_band_worker(b0);
            decode_band_worker(b1);
#endif
            int err = b0->err ? b0->err : b1->err;
            plat_free(b0, sizeof(struct band_work));
            plat_free(b1, sizeof(struct band_work));
            if (scan_buf) plat_free(scan_buf, scan_len);
            if (iv_start) plat_free(iv_start, (size_t)n_intervals * sizeof(uint32_t));
            if (iv_end)   plat_free(iv_end,   (size_t)n_intervals * sizeof(uint32_t));
            if (err) {
                plat_free(info, sizeof(struct jpeg_info));
                return err;
            }
            if (meta_out) *meta_out = info->meta;
            if (w_out) *w_out = info->w;
            if (h_out) *h_out = info->h;
            if (sub_out) *sub_out = info->sub_mode;
            if (ori_out) *ori_out = info->ori_used;
            if (fast_used) *fast_used = 1;
            plat_free(info, sizeof(struct jpeg_info));
            return 0;
        }
    }

    if (scan_buf) plat_free(scan_buf, scan_len);
    if (iv_start) plat_free(iv_start, (size_t)n_intervals * sizeof(uint32_t));
    if (iv_end)   plat_free(iv_end,   (size_t)n_intervals * sizeof(uint32_t));
    plat_free(info, sizeof(struct jpeg_info));

    /* Fallback: sequential single-core decoder (handles DRI=0 or irregular restart markers) */
    struct dec_job *dj = (struct dec_job *)plat_alloc(sizeof(struct dec_job));
    if (!dj) return -6;
    dj->ddr = ddr; dj->len = len; dj->parse_exif = 1;
    dj->dst_y = panel_dst;
    dj->dst_cb = panel_dst + PANEL_Y_SZ;
    dj->dst_cr = panel_dst + PANEL_Y_SZ + PANEL_C_SZ;
    decode_panel_worker(dj);
    int err = dj->err;
    if (!err) {
        if (meta_out) *meta_out = dj->meta;
        if (w_out) *w_out = dj->src_w;
        if (h_out) *h_out = dj->src_h;
        if (sub_out) *sub_out = dj->sub_mode;
        if (ori_out) *ori_out = dj->ori_used;
    }
    plat_free(dj, sizeof(struct dec_job));
    return err;
}

static int save_lyuv_cache(const char *path, const struct lyuv_hdr *hdr, const uint8_t *panel) {
#ifdef HOST_BUILD
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t w1 = fwrite(hdr, 1, sizeof(*hdr), f);
    size_t w2 = fwrite(panel, 1, PANEL_TOT_SZ, f);
    fclose(f);
    return (w1 == sizeof(*hdr) && w2 == PANEL_TOT_SZ) ? 0 : -1;
#else
    int fd = (int)sys_openat(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    size_t sent = 0;
    const uint8_t *p = (const uint8_t *)hdr;
    while (sent < sizeof(*hdr)) {
        int64_t n = sys_write(fd, p + sent, sizeof(*hdr) - sent);
        if (n <= 0) { sys_close(fd); return -1; }
        sent += (size_t)n;
    }
    sent = 0;
    while (sent < PANEL_TOT_SZ) {
        int64_t n = sys_write(fd, panel + sent, PANEL_TOT_SZ - sent);
        if (n <= 0) { sys_close(fd); return -1; }
        sent += (size_t)n;
    }
    sys_close(fd);
    return 0;
#endif
}

/* Downsample 2448x3264 YUV420 panel0 into 448x600 packed YUV422 (Y0 Cb Y1 Cr)
 * using 4x4 area-averaged anti-aliased Y and 2x2 area-averaged Cb/Cr,
 * with a crisp 2px white divider on the right edge (x = 446..447). */
static void emit_left_preview_yuv422(const uint8_t *panel0, uint8_t *ddr_dst) {
    const uint8_t *py  = panel0;
    const uint8_t *pcb = panel0 + PANEL_Y_SZ;
    const uint8_t *pcr = panel0 + PANEL_Y_SZ + PANEL_C_SZ;
    uint8_t row[PREV_W * 2] __attribute__((aligned(64)));
    for (int y = 0; y < PREV_H; y++) {
        int sy0 = (y * PANEL_H) / PREV_H;
        int sy1 = ((y + 1) * PANEL_H) / PREV_H;
        if (sy1 >= PANEL_H) sy1 = PANEL_H - 1;
        if (sy1 <= sy0) sy1 = (sy0 + 1 < PANEL_H) ? sy0 + 1 : sy0;
        int dy = sy1 - sy0;
        int ry0 = sy0;
        int ry1 = sy0 + (dy * 1) / 4; if (ry1 >= PANEL_H) ry1 = PANEL_H - 1;
        int ry2 = sy0 + (dy * 2) / 4; if (ry2 >= PANEL_H) ry2 = PANEL_H - 1;
        int ry3 = sy0 + (dy * 3) / 4; if (ry3 >= PANEL_H) ry3 = PANEL_H - 1;
        int cy0 = ry0 >> 1; if (cy0 >= PANEL_CH) cy0 = PANEL_CH - 1;
        int cy1 = ry2 >> 1; if (cy1 >= PANEL_CH) cy1 = PANEL_CH - 1;
        const uint8_t *yr0 = py + (size_t)ry0 * PANEL_W;
        const uint8_t *yr1 = py + (size_t)ry1 * PANEL_W;
        const uint8_t *yr2 = py + (size_t)ry2 * PANEL_W;
        const uint8_t *yr3 = py + (size_t)ry3 * PANEL_W;
        const uint8_t *cbr0 = pcb + (size_t)cy0 * PANEL_CW;
        const uint8_t *cbr1 = pcb + (size_t)cy1 * PANEL_CW;
        const uint8_t *crr0 = pcr + (size_t)cy0 * PANEL_CW;
        const uint8_t *crr1 = pcr + (size_t)cy1 * PANEL_CW;
        for (int x = 0; x < PREV_W; x += 2) {
            if (x == PREV_W - 2) {
                row[x * 2 + 0] = 235;
                row[x * 2 + 1] = 128;
                row[x * 2 + 2] = 235;
                row[x * 2 + 3] = 128;
            } else {
                int sx0_l = (x * PANEL_W) / PREV_W;
                int sx1_l = ((x + 1) * PANEL_W) / PREV_W;
                if (sx1_l >= PANEL_W) sx1_l = PANEL_W - 1;
                if (sx1_l <= sx0_l) sx1_l = (sx0_l + 1 < PANEL_W) ? sx0_l + 1 : sx0_l;
                int dxl = sx1_l - sx0_l;
                int lx0 = sx0_l;
                int lx1 = sx0_l + (dxl * 1) / 4; if (lx1 >= PANEL_W) lx1 = PANEL_W - 1;
                int lx2 = sx0_l + (dxl * 2) / 4; if (lx2 >= PANEL_W) lx2 = PANEL_W - 1;
                int lx3 = sx0_l + (dxl * 3) / 4; if (lx3 >= PANEL_W) lx3 = PANEL_W - 1;
                uint32_t sum0 =
                    (uint32_t)yr0[lx0] + yr0[lx1] + yr0[lx2] + yr0[lx3] +
                    (uint32_t)yr1[lx0] + yr1[lx1] + yr1[lx2] + yr1[lx3] +
                    (uint32_t)yr2[lx0] + yr2[lx1] + yr2[lx2] + yr2[lx3] +
                    (uint32_t)yr3[lx0] + yr3[lx1] + yr3[lx2] + yr3[lx3];

                int sx0_r = ((x + 1) * PANEL_W) / PREV_W;
                int sx1_r = ((x + 2) * PANEL_W) / PREV_W;
                if (sx1_r >= PANEL_W) sx1_r = PANEL_W - 1;
                if (sx1_r <= sx0_r) sx1_r = (sx0_r + 1 < PANEL_W) ? sx0_r + 1 : sx0_r;
                int dxr = sx1_r - sx0_r;
                int rx0 = sx0_r;
                int rx1 = sx0_r + (dxr * 1) / 4; if (rx1 >= PANEL_W) rx1 = PANEL_W - 1;
                int rx2 = sx0_r + (dxr * 2) / 4; if (rx2 >= PANEL_W) rx2 = PANEL_W - 1;
                int rx3 = sx0_r + (dxr * 3) / 4; if (rx3 >= PANEL_W) rx3 = PANEL_W - 1;
                uint32_t sum1 =
                    (uint32_t)yr0[rx0] + yr0[rx1] + yr0[rx2] + yr0[rx3] +
                    (uint32_t)yr1[rx0] + yr1[rx1] + yr1[rx2] + yr1[rx3] +
                    (uint32_t)yr2[rx0] + yr2[rx1] + yr2[rx2] + yr2[rx3] +
                    (uint32_t)yr3[rx0] + yr3[rx1] + yr3[rx2] + yr3[rx3];

                int cx0 = sx0_l >> 1; if (cx0 >= PANEL_CW) cx0 = PANEL_CW - 1;
                int cx1 = sx0_r >> 1; if (cx1 >= PANEL_CW) cx1 = PANEL_CW - 1;
                uint32_t cb_sum = (uint32_t)cbr0[cx0] + cbr0[cx1] + cbr1[cx0] + cbr1[cx1];
                uint32_t cr_sum = (uint32_t)crr0[cx0] + crr0[cx1] + crr1[cx0] + crr1[cx1];

                row[x * 2 + 0] = (uint8_t)((sum0 + 8u) >> 4);
                row[x * 2 + 1] = (uint8_t)((cb_sum + 2u) >> 2);
                row[x * 2 + 2] = (uint8_t)((sum1 + 8u) >> 4);
                row[x * 2 + 3] = (uint8_t)((cr_sum + 2u) >> 2);
            }
        }
        if (ddr_dst) ddr_write_aligned(ddr_dst + (size_t)y * (PREV_W * 2), row, sizeof(row));
    }
}

/* Downsample stitched 2-panel diptych into 768x512 packed YUV422 (exact 3:2)
 * using 4x4 area-averaged anti-aliased Y and 2x2 area-averaged Cb/Cr,
 * matching 5184x3456 with proportional white borders:
 *   X: 14px border | 362px L | 16px gap | 362px R | 14px border  (768 px)
 *   Y: 14px border | 484px panels | 14px border                  (512 px) */
static void emit_stitched_review_yuv422(const uint8_t *panel0, const uint8_t *panel1, uint8_t *ddr_dst) {
    if (!ddr_dst) return;
    uint8_t row[REV_W * 2] __attribute__((aligned(64)));
    for (int y = 0; y < REV_H; y++) {
        if (y < 14 || y >= 498) {
            for (int x = 0; x < REV_W; x += 2) {
                row[x * 2 + 0] = 248;
                row[x * 2 + 1] = 128;
                row[x * 2 + 2] = 248;
                row[x * 2 + 3] = 128;
            }
        } else {
            int py_i = y - 14;
            int sy0 = (py_i * PANEL_H) / 484;
            int sy1 = ((py_i + 1) * PANEL_H) / 484;
            if (sy1 >= PANEL_H) sy1 = PANEL_H - 1;
            if (sy1 <= sy0) sy1 = (sy0 + 1 < PANEL_H) ? sy0 + 1 : sy0;
            int dy = sy1 - sy0;
            int ry0 = sy0;
            int ry1 = sy0 + (dy * 1) / 4; if (ry1 >= PANEL_H) ry1 = PANEL_H - 1;
            int ry2 = sy0 + (dy * 2) / 4; if (ry2 >= PANEL_H) ry2 = PANEL_H - 1;
            int ry3 = sy0 + (dy * 3) / 4; if (ry3 >= PANEL_H) ry3 = PANEL_H - 1;
            int cy0 = ry0 >> 1; if (cy0 >= PANEL_CH) cy0 = PANEL_CH - 1;
            int cy1 = ry2 >> 1; if (cy1 >= PANEL_CH) cy1 = PANEL_CH - 1;
            for (int x = 0; x < REV_W; x += 2) {
                const uint8_t *src = NULL;
                int px = 0;
                if (x >= 14 && x < 376) {
                    src = panel0;
                    px = x - 14;
                } else if (x >= 392 && x < 754) {
                    src = panel1;
                    px = x - 392;
                }
                if (!src) {
                    row[x * 2 + 0] = 248;
                    row[x * 2 + 1] = 128;
                    row[x * 2 + 2] = 248;
                    row[x * 2 + 3] = 128;
                } else {
                    const uint8_t *yr0 = src + (size_t)ry0 * PANEL_W;
                    const uint8_t *yr1 = src + (size_t)ry1 * PANEL_W;
                    const uint8_t *yr2 = src + (size_t)ry2 * PANEL_W;
                    const uint8_t *yr3 = src + (size_t)ry3 * PANEL_W;
                    const uint8_t *cbr0 = src + PANEL_Y_SZ + (size_t)cy0 * PANEL_CW;
                    const uint8_t *cbr1 = src + PANEL_Y_SZ + (size_t)cy1 * PANEL_CW;
                    const uint8_t *crr0 = src + PANEL_Y_SZ + PANEL_C_SZ + (size_t)cy0 * PANEL_CW;
                    const uint8_t *crr1 = src + PANEL_Y_SZ + PANEL_C_SZ + (size_t)cy1 * PANEL_CW;

                    int sx0_l = (px * PANEL_W) / 362;
                    int sx1_l = ((px + 1) * PANEL_W) / 362;
                    if (sx1_l >= PANEL_W) sx1_l = PANEL_W - 1;
                    if (sx1_l <= sx0_l) sx1_l = (sx0_l + 1 < PANEL_W) ? sx0_l + 1 : sx0_l;
                    int dxl = sx1_l - sx0_l;
                    int lx0 = sx0_l;
                    int lx1 = sx0_l + (dxl * 1) / 4; if (lx1 >= PANEL_W) lx1 = PANEL_W - 1;
                    int lx2 = sx0_l + (dxl * 2) / 4; if (lx2 >= PANEL_W) lx2 = PANEL_W - 1;
                    int lx3 = sx0_l + (dxl * 3) / 4; if (lx3 >= PANEL_W) lx3 = PANEL_W - 1;
                    uint32_t sum0 =
                        (uint32_t)yr0[lx0] + yr0[lx1] + yr0[lx2] + yr0[lx3] +
                        (uint32_t)yr1[lx0] + yr1[lx1] + yr1[lx2] + yr1[lx3] +
                        (uint32_t)yr2[lx0] + yr2[lx1] + yr2[lx2] + yr2[lx3] +
                        (uint32_t)yr3[lx0] + yr3[lx1] + yr3[lx2] + yr3[lx3];

                    int sx0_r = ((px + 1) * PANEL_W) / 362;
                    int sx1_r = ((px + 2) * PANEL_W) / 362;
                    if (sx1_r >= PANEL_W) sx1_r = PANEL_W - 1;
                    if (sx1_r <= sx0_r) sx1_r = (sx0_r + 1 < PANEL_W) ? sx0_r + 1 : sx0_r;
                    int dxr = sx1_r - sx0_r;
                    int rx0 = sx0_r;
                    int rx1 = sx0_r + (dxr * 1) / 4; if (rx1 >= PANEL_W) rx1 = PANEL_W - 1;
                    int rx2 = sx0_r + (dxr * 2) / 4; if (rx2 >= PANEL_W) rx2 = PANEL_W - 1;
                    int rx3 = sx0_r + (dxr * 3) / 4; if (rx3 >= PANEL_W) rx3 = PANEL_W - 1;
                    uint32_t sum1 =
                        (uint32_t)yr0[rx0] + yr0[rx1] + yr0[rx2] + yr0[rx3] +
                        (uint32_t)yr1[rx0] + yr1[rx1] + yr1[rx2] + yr1[rx3] +
                        (uint32_t)yr2[rx0] + yr2[rx1] + yr2[rx2] + yr2[rx3] +
                        (uint32_t)yr3[rx0] + yr3[rx1] + yr3[rx2] + yr3[rx3];

                    int cx0 = sx0_l >> 1; if (cx0 >= PANEL_CW) cx0 = PANEL_CW - 1;
                    int cx1 = sx0_r >> 1; if (cx1 >= PANEL_CW) cx1 = PANEL_CW - 1;
                    uint32_t cb_sum = (uint32_t)cbr0[cx0] + cbr0[cx1] + cbr1[cx0] + cbr1[cx1];
                    uint32_t cr_sum = (uint32_t)crr0[cx0] + crr0[cx1] + crr1[cx0] + crr1[cx1];

                    row[x * 2 + 0] = (uint8_t)((sum0 + 8u) >> 4);
                    row[x * 2 + 1] = (uint8_t)((cb_sum + 2u) >> 2);
                    row[x * 2 + 2] = (uint8_t)((sum1 + 8u) >> 4);
                    row[x * 2 + 3] = (uint8_t)((cr_sum + 2u) >> 2);
                }
            }
        }
        ddr_write_aligned(ddr_dst + (size_t)y * (REV_W * 2), row, sizeof(row));
    }
}

static int load_lyuv_cache(const char *path, struct lyuv_hdr *hdr, uint8_t *panel) {
#ifdef HOST_BUILD
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t r1 = fread(hdr, 1, sizeof(*hdr), f);
    size_t r2 = fread(panel, 1, PANEL_TOT_SZ, f);
    fclose(f);
    return (r1 == sizeof(*hdr) && r2 == PANEL_TOT_SZ && hdr->magic == LYUV_MAGIC) ? 0 : -1;
#else
    int fd = (int)sys_openat(path, O_RDONLY, 0);
    if (fd < 0) return -1;
    size_t got = 0;
    uint8_t *p = (uint8_t *)hdr;
    while (got < sizeof(*hdr)) {
        int64_t n = sys_read(fd, p + got, sizeof(*hdr) - got);
        if (n <= 0) { sys_close(fd); return -1; }
        got += (size_t)n;
    }
    if (hdr->magic != LYUV_MAGIC) { sys_close(fd); return -1; }
    got = 0;
    while (got < PANEL_TOT_SZ) {
        int64_t n = sys_read(fd, panel + got, PANEL_TOT_SZ - got);
        if (n <= 0) { sys_close(fd); return -1; }
        got += (size_t)n;
    }
    sys_close(fd);
    return 0;
#endif
}

static void merge_meta(const struct exif_meta *ml, const struct exif_meta *mr) {
    g_meta = *mr;
    if (!g_meta.exp_d && ml->exp_d) { g_meta.exp_n = ml->exp_n; g_meta.exp_d = ml->exp_d; }
    if (!g_meta.fn_d  && ml->fn_d)  { g_meta.fn_n  = ml->fn_n;  g_meta.fn_d  = ml->fn_d;  }
    if (!g_meta.fl_d  && ml->fl_d)  { g_meta.fl_n  = ml->fl_n;  g_meta.fl_d  = ml->fl_d;  }
    if (!g_meta.iso) g_meta.iso = ml->iso;
    if (g_meta.dt[0] == 0) memcpy(g_meta.dt, ml->dt, sizeof(g_meta.dt));
    if (g_meta.lens[0] == 0) memcpy(g_meta.lens, ml->lens, sizeof(g_meta.lens));
    g_meta.orientation = 1;
}

#ifndef HOST_BUILD
static int get_cached_cvac_ok(volatile uint32_t *cached_slot) {
    int fd = (int)sys_openat(CVAC_CACHE_PATH, O_RDONLY, 0);
    if (fd >= 0) {
        char c = 0;
        int64_t n = sys_read(fd, &c, 1);
        sys_close(fd);
        if (n == 1 && (c == '0' || c == '1')) return (c == '1');
    }
    int ok = test_dc_cvac_safe(cached_slot);
    fd = (int)sys_openat(CVAC_CACHE_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        char c = ok ? '1' : '0';
        sys_write(fd, &c, 1);
        sys_close(fd);
    }
    return ok;
}
#endif

int c_main(int argc, char **argv) {
    uint64_t t_all = now_us();
    memset(&g_meta, 0, sizeof(g_meta));

    uint8_t *ddr = NULL, *ddr_sync_ctrl = NULL;
    uint8_t *left_src = NULL, *right_src = NULL;
    size_t left_len = 0, right_len = 0;
    uint32_t seq_id = 0, req_magic = DIPT_MAGIC_IN;
    int file_mode = 0, predec_mode = 0, stitch2_mode = 0;
    int ddr_zc = 0, cvac_ok = 0;
    const char *out_path = NULL, *lyuv_path = LYUV_PATH;
    uint8_t *file_l = NULL, *file_r = NULL, *file_out = NULL;
    uint64_t phys_used = 0;
    void *thr_stack = NULL;
#ifndef HOST_BUILD
    thr_stack = plat_alloc(128 * 1024);
#endif

    if (argc >= 2 && str_eq(argv[1], "--warm")) {
#ifndef HOST_BUILD
        static volatile uint32_t warm_slot[16] __attribute__((aligned(64)));
        cvac_ok = get_cached_cvac_ok(warm_slot);
#else
        cvac_ok = 1;
#endif
        r_str("WARM_OK cvac=");
        r_u64((uint64_t)cvac_ok);
        r_ch('\n');
        plat_write_stdout(g_rep, g_rep_len);
        if (thr_stack) plat_free(thr_stack, 128 * 1024);
        return 0;
    }

    if (argc >= 4 && str_eq(argv[1], "--predec")) {
        file_mode = 1; predec_mode = 1; lyuv_path = argv[3];
        file_l = (uint8_t *)plat_alloc(IN_MAX_B);
        if (!file_l) { r_str("ERR: OOM\n"); plat_write_stdout(g_rep, g_rep_len); return 2; }
        left_len = read_file_all(argv[2], file_l, IN_MAX_B);
        left_src = file_l;
        seq_id = 1;
        if (left_len < 64) { r_str("ERR: bad input\n"); plat_write_stdout(g_rep, g_rep_len); plat_free(file_l, IN_MAX_B); return 3; }
    } else if (argc >= 5 && str_eq(argv[1], "--stitch2")) {
        file_mode = 1; stitch2_mode = 1; lyuv_path = argv[2]; out_path = argv[4];
        file_r = (uint8_t *)plat_alloc(IN_MAX_B);
        file_out = (uint8_t *)plat_alloc(JPG_MAX_B);
        if (!file_r || !file_out) { r_str("ERR: OOM\n"); plat_write_stdout(g_rep, g_rep_len); return 2; }
        right_len = read_file_all(argv[3], file_r, IN_MAX_B);
        right_src = file_r; ddr = file_out;
        seq_id = 1;
        if (right_len < 64) { r_str("ERR: bad input\n"); plat_write_stdout(g_rep, g_rep_len); plat_free(file_r, IN_MAX_B); plat_free(file_out, JPG_MAX_B); return 3; }
    } else if (argc >= 5 && str_eq(argv[1], "--files")) {
        file_mode = 1; out_path = argv[4];
        file_l = (uint8_t *)plat_alloc(IN_MAX_B);
        file_r = (uint8_t *)plat_alloc(IN_MAX_B);
        file_out = (uint8_t *)plat_alloc(JPG_MAX_B);
        if (!file_l || !file_r || !file_out) { r_str("ERR: OOM file buffers\n"); plat_write_stdout(g_rep, g_rep_len); return 2; }
        left_len = read_file_all(argv[2], file_l, IN_MAX_B);
        right_len = read_file_all(argv[3], file_r, IN_MAX_B);
        left_src = file_l; right_src = file_r; ddr = file_out;
        if (left_len < 64 || right_len < 64) {
            r_str("ERR: bad input file sizes\n");
            plat_write_stdout(g_rep, g_rep_len);
            plat_free(file_l, IN_MAX_B); plat_free(file_r, IN_MAX_B); plat_free(file_out, JPG_MAX_B);
            return 3;
        }
    } else {
#ifndef HOST_BUILD
        uint64_t mn_addr = (argc >= 2) ? parse_hex(argv[1]) : 0;
        uint64_t buf_sz  = (argc >= 3) ? parse_hex(argv[2]) : POOL_SZ_MIN;
        if (!mn_addr || buf_sz < POOL_SZ_MIN) {
            r_str("ERR: invalid DDR args\n");
            plat_write_stdout(g_rep, g_rep_len);
            return 1;
        }
        uint64_t mn_uc = (mn_addr < 0x80000000ULL) ? (mn_addr + 0x40000000ULL) : mn_addr;
        uint64_t cands[3] = {
            0x200000000ULL + mn_uc,
            0x200000000ULL + (mn_addr & 0x3fffffffULL),
            0x200000000ULL + (mn_uc - 0x40000000ULL)
        };
        int fd_sync = (int)sys_openat("/dev/mem", O_RDWR | O_SYNC, 0);
        int fd_cached = (int)sys_openat("/dev/mem", O_RDWR, 0);
        if (fd_sync < 0 || fd_cached < 0) {
            r_str("ERR: /dev/mem open failed\n");
            plat_write_stdout(g_rep, g_rep_len);
            return 4;
        }
        for (int ci = 0; ci < 3; ci++) {
            uint64_t ctrl_phys = cands[ci] + CTRL_OFF;
            uint64_t pbase = ctrl_phys & ~0xfffULL, poff = ctrl_phys & 0xfffULL;
            void *m0 = sys_mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd_sync, (int64_t)pbase);
            if ((int64_t)m0 < 0 && (int64_t)m0 > -4096) continue;
            volatile uint32_t *u0 = (volatile uint32_t *)((uint8_t *)m0 + poff);
            uint32_t mg = u0[0];
            if ((mg == DIPT_MAGIC_IN || mg == DIPT_MAGIC_PRE_IN || mg == DIPT_MAGIC_FAST_IN) && u0[1] == 0xcafebabeu) {
                ddr_sync_ctrl = (uint8_t *)m0 + poff;
                phys_used = cands[ci];
                req_magic = mg;
                left_len = u0[2];
                right_len = u0[3];
                seq_id = u0[4];
                predec_mode  = (mg == DIPT_MAGIC_PRE_IN);
                stitch2_mode = (mg == DIPT_MAGIC_FAST_IN);
                uint64_t mbase = cands[ci] & ~0xfffULL, moff = cands[ci] & 0xfffULL;
                size_t mlen = (size_t)((buf_sz + moff + 4095ULL) & ~4095ULL);
                void *mc = sys_mmap(NULL, mlen, PROT_READ | PROT_WRITE, MAP_SHARED, fd_cached, (int64_t)mbase);
                if (!((int64_t)mc < 0 && (int64_t)mc > -4096)) {
                    ddr = (uint8_t *)mc + moff;
                    left_src = ddr + L_OFF;
                    right_src = ddr + R_OFF;
                    ddr_zc = 1;
                }
                break;
            }
            sys_munmap(m0, 4096);
        }
        int bad = !ddr_zc;
        if (!bad && (predec_mode || req_magic == DIPT_MAGIC_IN) && (left_len < 64 || left_len > IN_MAX_B)) bad = 1;
        if (!bad && (stitch2_mode || req_magic == DIPT_MAGIC_IN) && (right_len < 64 || right_len > IN_MAX_B)) bad = 1;
        if (bad) {
            r_str("ERR: ctrl invalid\n");
            if (ddr_sync_ctrl) {
                volatile uint32_t *u0 = (volatile uint32_t *)ddr_sync_ctrl;
                u0[9] = 0; u0[8] = DIPT_MAGIC_ERR;
                __asm__ volatile("dsb sy" ::: "memory");
            }
            plat_write_stdout(g_rep, g_rep_len);
            return 5;
        }
        cvac_ok = get_cached_cvac_ok((volatile uint32_t *)(ddr + CTRL_OFF + 44));
        r_str(predec_mode ? "PRE1_ZC phys=0x" : (stitch2_mode ? "DIP2_ZC phys=0x" : "DIP1_ZC phys=0x"));
        r_hex(phys_used, 9);
        r_str(" L="); r_u64(left_len); r_str(" R="); r_u64(right_len);
        r_str(" cvac="); r_u64((uint64_t)cvac_ok); r_ch('\n');
#else
        r_str("Usage: a53dipt64 --files <L> <R> <out> | --predec <L> <lyuv> | --stitch2 <lyuv> <R> <out>\n");
        plat_write_stdout(g_rep, g_rep_len);
        return 1;
#endif
    }

    /* ---- MODE: PRE-DECODE LEFT (DIPP / --predec) ---- */
    if (predec_mode) {
        uint8_t *panel0 = (uint8_t *)plat_alloc(PANEL_TOT_SZ);
        if (!panel0) { r_str("ERR: OOM panel0\n"); plat_write_stdout(g_rep, g_rep_len); return 6; }
        struct lyuv_hdr hdr;
        memset(&hdr, 0, sizeof(hdr));
        int fast_l = 0;
        uint64_t td0 = now_us();
        int err = decode_single_2core(left_src, left_len, panel0, thr_stack, &hdr.meta,
                                      &hdr.src_w, &hdr.src_h, &hdr.sub_mode, &hdr.ori_used, &fast_l);
        uint64_t us_dec = now_us() - td0;
        if (err) {
            r_str("ERR: predec L="); r_u64((uint64_t)(-err)); r_ch('\n');
            if (ddr_sync_ctrl) {
                volatile uint32_t *u0 = (volatile uint32_t *)ddr_sync_ctrl;
                u0[9] = 0; u0[8] = DIPT_MAGIC_ERR;
#ifndef HOST_BUILD
                __asm__ volatile("dsb sy" ::: "memory");
#endif
            }
            plat_write_stdout(g_rep, g_rep_len);
            plat_free(panel0, PANEL_TOT_SZ);
            if (thr_stack) plat_free(thr_stack, 128 * 1024);
            if (file_l) plat_free(file_l, IN_MAX_B);
            return 7;
        }
        hdr.magic = LYUV_MAGIC;
        hdr.seq_id = seq_id;
        uint64_t ts0 = now_us();
        int wrc = save_lyuv_cache(lyuv_path, &hdr, panel0);
        uint64_t us_save = now_us() - ts0;
        if (wrc != 0) {
            r_str("ERR: save lyuv failed\n");
            if (ddr_sync_ctrl) {
                volatile uint32_t *u0 = (volatile uint32_t *)ddr_sync_ctrl;
                u0[9] = 0; u0[8] = DIPT_MAGIC_ERR;
#ifndef HOST_BUILD
                __asm__ volatile("dsb sy" ::: "memory");
#endif
            }
            plat_write_stdout(g_rep, g_rep_len);
            plat_free(panel0, PANEL_TOT_SZ);
            if (thr_stack) plat_free(thr_stack, 128 * 1024);
            if (file_l) plat_free(file_l, IN_MAX_B);
            return 9;
        }
        r_str("DEC_L: "); r_ms1(us_dec); r_str("ms ");
        r_u64((uint64_t)hdr.src_w); r_ch('x'); r_u64((uint64_t)hdr.src_h);
        r_ch('/'); r_u64((uint64_t)hdr.sub_mode); r_str("/o"); r_u64((uint64_t)hdr.ori_used);
        r_str(fast_l ? "/DRI" : "/SEQ");
        r_str(" SAVE_L: "); r_ms1(us_save); r_str("ms");
        if (!file_mode && ddr_zc) {
            uint64_t tp0 = now_us();
            emit_left_preview_yuv422(panel0, ddr + PREV_OFF);
#ifndef HOST_BUILD
            if (cvac_ok) dcache_clean_range_el0(ddr + PREV_OFF, PREV_BYTES);
#endif
            r_str(" PREV: "); r_ms1(now_us() - tp0); r_str("ms");
        } else {
            emit_left_preview_yuv422(panel0, NULL);
        }
        r_str(" TOTAL="); r_ms1(now_us() - t_all); r_str("ms\n");
        if (ddr_sync_ctrl) {
#ifndef HOST_BUILD
            volatile uint32_t *u0 = (volatile uint32_t *)ddr_sync_ctrl;
            u0[9] = seq_id;
            u0[10] = ddr_zc ? (uint32_t)PREV_BYTES : 0u;
            __asm__ volatile("dsb sy" ::: "memory");
            u0[8] = DIPT_MAGIC_PRE_OUT;
            __asm__ volatile("dsb sy" ::: "memory");
#endif
        }
        plat_free(panel0, PANEL_TOT_SZ);
        if (thr_stack) plat_free(thr_stack, 128 * 1024);
        if (file_l) plat_free(file_l, IN_MAX_B);
        plat_write_stdout(g_rep, g_rep_len);
        return 0;
    }

    uint8_t *panel[2] = { (uint8_t *)plat_alloc(PANEL_TOT_SZ), (uint8_t *)plat_alloc(PANEL_TOT_SZ) };
    if (!panel[0] || !panel[1]) {
        r_str("ERR: OOM panels\n");
        plat_write_stdout(g_rep, g_rep_len);
        return 6;
    }

    struct exif_meta ml, mr;
    memset(&ml, 0, sizeof(ml)); memset(&mr, 0, sizeof(mr));
    int lw = 0, lh = 0, lsub = 0, lori = 1, lfast = 0;
    int rw = 0, rh = 0, rsub = 0, rori = 1, rfast = 0;
    int err_l = 0, err_r = 0;
    uint64_t us_load_l = 0, us_dec = 0;

    if (stitch2_mode) {
        struct lyuv_hdr hdr;
        uint64_t tl0 = now_us();
        if (load_lyuv_cache(lyuv_path, &hdr, panel[0]) != 0 || hdr.seq_id != seq_id) {
            r_str("ERR: lyuv miss/seq mismatch\n");
            if (ddr_sync_ctrl) {
                volatile uint32_t *u0 = (volatile uint32_t *)ddr_sync_ctrl;
                u0[9] = 0; u0[8] = DIPT_MAGIC_ERR;
#ifndef HOST_BUILD
                __asm__ volatile("dsb sy" ::: "memory");
#endif
            }
            plat_write_stdout(g_rep, g_rep_len);
            plat_free(panel[0], PANEL_TOT_SZ); plat_free(panel[1], PANEL_TOT_SZ);
            if (thr_stack) plat_free(thr_stack, 128 * 1024);
            if (file_r) plat_free(file_r, IN_MAX_B);
            if (file_out) plat_free(file_out, JPG_MAX_B);
            return 10;
        }
        us_load_l = now_us() - tl0;
        ml = hdr.meta; lw = hdr.src_w; lh = hdr.src_h; lsub = hdr.sub_mode; lori = hdr.ori_used;

        uint64_t td0 = now_us();
        err_r = decode_single_2core(right_src, right_len, panel[1], thr_stack, &mr, &rw, &rh, &rsub, &rori, &rfast);
        us_dec = now_us() - td0;
    } else {
        uint64_t td0 = now_us();
        err_l = decode_single_2core(left_src,  left_len,  panel[0], thr_stack, &ml, &lw, &lh, &lsub, &lori, &lfast);
        if (!err_l)
            err_r = decode_single_2core(right_src, right_len, panel[1], thr_stack, &mr, &rw, &rh, &rsub, &rori, &rfast);
        us_dec = now_us() - td0;
    }

    if (err_l || err_r) {
        r_str("ERR: decode L="); r_u64((uint64_t)(-err_l));
        r_str(" R="); r_u64((uint64_t)(-err_r)); r_ch('\n');
        if (ddr_sync_ctrl) {
            volatile uint32_t *u0 = (volatile uint32_t *)ddr_sync_ctrl;
            u0[9] = 0; u0[8] = DIPT_MAGIC_ERR;
#ifndef HOST_BUILD
            __asm__ volatile("dsb sy" ::: "memory");
#endif
        }
        plat_write_stdout(g_rep, g_rep_len);
        plat_free(panel[0], PANEL_TOT_SZ); plat_free(panel[1], PANEL_TOT_SZ);
        if (thr_stack) plat_free(thr_stack, 128 * 1024);
        if (file_mode) {
            if (file_l) plat_free(file_l, IN_MAX_B);
            if (file_r) plat_free(file_r, IN_MAX_B);
            if (file_out) plat_free(file_out, JPG_MAX_B);
        }
        return 7;
    }

    merge_meta(&ml, &mr);
    if (stitch2_mode) { r_str("LOAD_L: "); r_ms1(us_load_l); r_str("ms DEC_R: "); }
    else r_str("DEC: ");
    r_ms1(us_dec);
    r_str("ms L="); r_u64((uint64_t)lw); r_ch('x'); r_u64((uint64_t)lh);
    r_ch('/'); r_u64((uint64_t)lsub); r_str("/o"); r_u64((uint64_t)lori);
    if (!stitch2_mode) r_str(lfast ? "/DRI" : "/SEQ");
    r_str(" R="); r_u64((uint64_t)rw); r_ch('x'); r_u64((uint64_t)rh);
    r_ch('/'); r_u64((uint64_t)rsub); r_str("/o"); r_u64((uint64_t)rori);
    r_str(rfast ? "/DRI" : "/SEQ"); r_ch('\n');

    /* Encode 5184x3456 JPEG (Q94, fallback Q86 if > JPG_MAX_B) */
    uint8_t *dst_jpg = file_mode ? file_out : (ddr + JPG_OFF);
    uint8_t *jpg_top = dst_jpg + HDR_RSV;
    uint8_t *jpg_bot = dst_jpg + 0x00780000ULL;
    size_t cap_top = 0x00780000ULL - HDR_RSV;
    size_t cap_bot = JPG_MAX_B - 0x00780000ULL;

    struct enc_job e0, e1;
    uint64_t te0 = now_us();
    size_t total_jpg = 0;
    uint32_t jpg_chk = 0;
    static uint8_t th_jpg[14336];
    static uint8_t jhdr[HDR_RSV];

    for (int attempt = 0; attempt < 2; attempt++) {
        init_enc_tables(attempt == 0 ? QY_HIGH : QY_SAFE, attempt == 0 ? QC_HIGH : QC_SAFE);
        e0.ly = panel[0]; e0.lcb = panel[0] + PANEL_Y_SZ; e0.lcr = panel[0] + PANEL_Y_SZ + PANEL_C_SZ;
        e0.ry = panel[1]; e0.rcb = panel[1] + PANEL_Y_SZ; e0.rcr = panel[1] + PANEL_Y_SZ + PANEL_C_SZ;
        e0.out = jpg_top; e0.cap = cap_top; e0.len = 0; e0.chk = 0; e0.overflow = 0;
        e0.my0 = 0; e0.my1 = MCU_SPLIT;
        e1 = e0;
        e1.out = jpg_bot; e1.cap = cap_bot;
        e1.my0 = MCU_SPLIT; e1.my1 = MCU_H;
#ifndef HOST_BUILD
        volatile int32_t edone = 0;
        int64_t etid = thr_stack ? a64_spawn(encode_half_worker, &e1, (uint8_t *)thr_stack + 128 * 1024, &edone) : -1;
        encode_half_worker(&e0);
        if (etid > 0) a64_join(&edone);
        else encode_half_worker(&e1);
#else
        encode_half_worker(&e0);
        encode_half_worker(&e1);
#endif
        size_t th_len = encode_thumb_160x120(e0.ly, e0.lcb, e0.lcr, e0.ry, e0.rcb, e0.rcr, th_jpg, sizeof(th_jpg));
        if (th_len > 14000) th_len = 0;
        size_t hlen = write_jpeg_header(jhdr, OUT_W, OUT_H, MCU_W, th_jpg, th_len);
        if (hlen > HDR_RSV) { th_len = 0; hlen = write_jpeg_header(jhdr, OUT_W, OUT_H, MCU_W, NULL, 0); }

        if (!e0.overflow && !e1.overflow && hlen + e0.len + e1.len + 2 <= JPG_MAX_B) {
            total_jpg = hlen + e0.len + e1.len + 2;
            static uint8_t mv_buf[65536] __attribute__((aligned(64)));
            ddr_write_aligned(dst_jpg, jhdr, hlen);
            for (size_t i = 0; i < hlen; i++) jpg_chk += jhdr[i];
            uint8_t *top_dst = dst_jpg + hlen;
            if (top_dst != jpg_top) {
                for (size_t off = 0; off < e0.len; ) {
                    size_t ch = e0.len - off; if (ch > sizeof(mv_buf)) ch = sizeof(mv_buf);
                    ddr_read_aligned(mv_buf, jpg_top + off, ch);
                    ddr_write_aligned(top_dst + off, mv_buf, ch);
                    off += ch;
                }
            }
            uint8_t *bot_dst = dst_jpg + hlen + e0.len;
            if (bot_dst != jpg_bot) {
                for (size_t off = 0; off < e1.len; ) {
                    size_t ch = e1.len - off; if (ch > sizeof(mv_buf)) ch = sizeof(mv_buf);
                    ddr_read_aligned(mv_buf, jpg_bot + off, ch);
                    ddr_write_aligned(bot_dst + off, mv_buf, ch);
                    off += ch;
                }
            }
            dst_jpg[total_jpg - 2] = 0xff;
            dst_jpg[total_jpg - 1] = 0xd9;
            jpg_chk += e0.chk + e1.chk + 0xffu + 0xd9u;
            r_str(attempt == 0 ? "ENC_Q94: " : "ENC_Q86: ");
            break;
        }
        r_str("ENC_RETRY_Q86\n");
    }
    uint64_t us_enc = now_us() - te0;
    r_ms1(us_enc); r_str("ms JPG="); r_u64(total_jpg); r_str("B TOTAL="); r_ms1(now_us() - t_all); r_str("ms\n");

    if (total_jpg == 0) {
        if (ddr_sync_ctrl) {
            volatile uint32_t *u0 = (volatile uint32_t *)ddr_sync_ctrl;
            u0[9] = 0; u0[8] = DIPT_MAGIC_ERR;
#ifndef HOST_BUILD
            __asm__ volatile("dsb sy" ::: "memory");
#endif
        }
        plat_write_stdout(g_rep, g_rep_len);
        return 8;
    }

    if (file_mode) {
        if (write_file_all(out_path, dst_jpg, total_jpg) != 0) {
            r_str("ERR: write out failed\n");
            plat_write_stdout(g_rep, g_rep_len);
            return 9;
        }
    } else if (ddr_zc) {
#ifndef HOST_BUILD
        emit_stitched_review_yuv422(panel[0], panel[1], ddr + PREV_OFF);
        if (cvac_ok) {
            dcache_clean_range_el0(dst_jpg, total_jpg);
            dcache_clean_range_el0(ddr + PREV_OFF, REV_BYTES);
        }
        volatile uint32_t *u0 = (volatile uint32_t *)ddr_sync_ctrl;
        u0[9] = (uint32_t)total_jpg;
        u0[10] = jpg_chk;
        u0[11] = (uint32_t)REV_BYTES;
        __asm__ volatile("dsb sy" ::: "memory");
        u0[8] = DIPT_MAGIC_OUT;
        __asm__ volatile("dsb sy" ::: "memory");
#endif
    }

    if (thr_stack) plat_free(thr_stack, 128 * 1024);
    plat_free(panel[0], PANEL_TOT_SZ); plat_free(panel[1], PANEL_TOT_SZ);
    if (file_mode) {
        if (file_l) plat_free(file_l, IN_MAX_B);
        if (file_r) plat_free(file_r, IN_MAX_B);
        if (file_out) plat_free(file_out, JPG_MAX_B);
    }

    plat_write_stdout(g_rep, g_rep_len);
    return 0;
}

#ifdef HOST_BUILD
int main(int argc, char **argv) { return c_main(argc, argv); }
#else
__asm__(
".section .text.startup,\"ax\",@progbits\n"
".global _start\n"
".type _start, %function\n"
"_start:\n"
"  ldr x0, [sp]\n"
"  add x1, sp, #8\n"
"  mov x2, sp\n"
"  and x2, x2, #-16\n"
"  mov sp, x2\n"
"  bl c_main\n"
"  mov x8, #94\n"
"  svc #0\n"
);
#endif
