#define _GNU_SOURCE
#include "nord.h"
#include "c1.h"
#include <stdatomic.h>
#include <sys/mman.h>
typedef struct {int8_t *q; float *d;} Scratch;
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAXN = 128, MiB = 1024 * 1024, RING = 2 * MiB };
_Static_assert(NORD_MAXT >= MAXN, "Act capacity");
static const struct Shape {
    const char *name;
    int fmt, K, M;
} shapes[] = {{"IQ4X4", NF_IQ4X4, 2048, 512},  {"Q4X4", NF_Q4X4, 4096, 512}, {"gate/up", NF_NVQ2, 2048, 60},
              {"gate/up", NF_NVQ2, 2048, 512}, {"down", NF_NVQ2, 512, 236},  {"down", NF_NVQ2, 512, 2048}};
static uint32_t state = 0xc090f00d;
static uint32_t random32(void) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}
static float randomf(void) { return (int32_t)random32() * 0x1p-30f; }
static void *allocate(size_t n) {
    void *p;
    if (posix_memalign(&p, 64, n))
        abort();
    memset(p, 0, n);
    return p;
}
typedef struct {
    Mat m;
    Act x;
    Scratch z;
    size_t pitch, slots, cursor, step;
    uint8_t *ring;
    float *input, *y, *expected;
    ActBuf *tokens;
} Job;
static size_t gcd(size_t a, size_t b) {
    while (b) {
        size_t rem = a % b;
        a = b;
        b = rem;
    }
    return a;
}
static void init(Job *j, struct Shape h, int cold) {
    int K = h.K, M = h.M, nv = h.fmt == NF_NVQ2;
    Mat *m = &j->m;
    *m = (Mat){.K = K, .M = M, .fmt = h.fmt, .stride = nv ? 2 + K / 64 + K / 4 : K / 32 * 72};
    // Pad beyond the final matrix for the original software prefetches.
    size_t bytes = nv ? nvq_blob_bytes(m) : M / 4 * m->stride;
    j->pitch = (bytes + 63) & ~(size_t)63;
    j->slots = cold ? 1 + (RING + j->pitch - 1) / j->pitch : 1;
    // A full permutation with non-adjacent strides avoids prefetch into the next slot.
    if (cold) {
        size_t count = j->slots - 1;
        j->step = count * 618 / 1000;
        while (gcd(j->step, count) != 1)
            j->step++;
    }
    j->ring = allocate(j->slots * j->pitch + 4096);
    for (size_t i = 0; i < j->slots; i++) {
        uint8_t *w = j->ring + i * j->pitch;
        for (size_t k = 0; k + 4 <= j->pitch; k += 4) {
            uint32_t u = random32() ^ (h.fmt == NF_Q4X4 ? 0x88888888u : 0);
            memcpy(w + k, &u, 4);
        }
        for (int r = 0; r < M; r++)
            for (int b = 0; b < (nv ? 1 : K / 32); b++) {
                uint16_t d = f32_to_fp16(randomf() * (nv ? 0.00031f : 0.031f));
                size_t off = nv ? 512 + r * m->stride : (r / 4) * m->stride + b * 72 + 2 * (r % 4);
                memcpy(w + off, &d, 2);
            }
    }
    m->data = j->ring;
    j->x = (Act){.K = K, .type = nv ? ACT_Q8K : ACT_Q8};
    j->tokens = allocate(MAXN * sizeof(ActBuf));
    j->input = allocate(MAXN * K * sizeof(float));
    j->z = (Scratch){allocate(MAXN * K), allocate(MAXN * K / 32 * sizeof(float))};
    j->y = allocate(((M+7) * MAXN + 16) * sizeof(float));
    j->expected = allocate(((M+7) * MAXN + 16) * sizeof(float));
    for (int t = 0; t < MAXN; t++) {
        ActBuf *a = j->tokens + t;
        *a = (ActBuf){.K = K, .q = allocate(K), .d = allocate(K / 32 * 4), .s = allocate(K / 32 * 4)};
        j->x.q[t] = a->q;
        j->x.d[t] = a->d;
        j->x.s[t] = a->s;
    }
}
static void inputs(Job *j, int edge) {
    int K = j->m.K;
    for (int t = 0; t < MAXN; t++) {
        float *a = j->input + K * t;
        for (int k = 0; k < K; k++)
            a[k] = randomf();
        if (edge) {
            memset(a, 0, 256 * sizeof(float));
            a[256] = (t % 2 ? 127.f : -127.f);
            a[257] = -a[256];
            a[258] = 4.5f;
            a[259] = -3.5f;
        }
        act_quant(j->x.type, a, K, j->tokens + t);
        for (int u = 0; u < t; u++)
            assert(memcmp(j->x.q[u], j->x.q[t], K) != 0);
    }
}
static void finish(Job *j) {
    for (int t = 0; t < MAXN; t++) {
        ActBuf a = j->tokens[t];
        free(a.q);
        free(a.d);
        free(a.s);
    }
    free(j->tokens);
    free(j->input);
    free(j->ring);
    free(j->z.q);
    free(j->z.d);
    free(j->y);
    free(j->expected);
}
typedef struct { void *addr; size_t bytes; } NfaRead;
static void nfa_read(void *opaque, int i, int tid) {
    (void)tid;
    const NfaRead *r = (const NfaRead *)opaque + i;
    madvise(r->addr, r->bytes, MADV_WILLNEED);
}
void b6(const Mat*,const Act*,float*,int,float,int,int);
static _Atomic unsigned mask;
typedef struct { Job *j; int ld; float scale; int end; } Work;
static void worker(void *arg,int u,int tid) {
    Work *w=arg; Job *j=w->j;
    int first=4*u, last=first+4;
    atomic_fetch_or(&mask,1u<<tid);
    mat_mul_rows(&j->m,&j->x,j->y,w->ld,w->scale,first,last>w->end?w->end:last);
}
int main(void) {
    c1_prefill=1;
    pool_init(4,NULL);
    int cpus[]={0,1,2,3};
    pool_add_extra(4,cpus);
    pool_wide=1;
    unsetenv("NORD_NVQ_OLD");
    unsetenv("NFA_LIVE_PAR_MIN");
    assert(c1_parallel(0,1)&&!c1_parallel(512,575)&&c1_parallel(512,576));
    NfaRead read[64];
    for(int i=0;i<6;i++){
        Job j={0};
        init(&j,shapes[i],0);
        int m=j.m.M,ld=m+7;
        uintptr_t page=(uintptr_t)j.ring&~4095UL;
        for(int u=0;u<64;u++)read[u]=(NfaRead){(void*)(page+(u*4096%j.pitch&~4095UL)),4096};
        int cases=0;
        for(int edge=0;edge<2;edge++) {
            inputs(&j,edge);
            for(int n=1;n<=128;n++) {
                if(edge && n>11 && n!=16 && n<127)continue;
                j.x.N=n;
                size_t bytes=((size_t)n*ld+16)*4;
                Work w={&j,ld,edge?-0.73125f:1.f,m-(edge&&j.m.fmt==NF_NVQ2)};
                memset(j.expected,0xa5,bytes);
                b6(&j.m,&j.x,j.expected,ld,w.scale,0,w.end);
                for(int opt=0;opt<8;opt++) {
                    setenv("NFA_DENSE_I8MM",opt&1?"1":"0",1);
                    setenv("NFA_NVQB_I8MM",opt&2?"1":"0",1);
                    setenv("NFA_LIVE_PAR_MIN",opt&4?"64":"0",1);
                    c1_init();
                    int par=c1_parallel(4599,4599+n);
                    assert(par==((opt&4)&&n>=64));
                    if(par)pool_run(nfa_read,read,64);
                    else for(int k=0;k<64;k++)nfa_read(read,k,0);
                    memset(j.y,0xa5,bytes);
                    for(int k=0;k<n;k++)memset(j.y+k*ld,0xff,4*w.end);
                    pool_run(worker,&w,(w.end+3)/4);
                    if(memcmp(j.expected,j.y,bytes)) {
                        fprintf(stderr,"FAIL %d n=%d edge=%d opt=%d\n",i,n,edge,opt);
                        return 1;
                    }
                    cases++;
                }
            }
        }
        printf("%s %d x %d N=1..128 + edges modes=8 checks=%d mask=%x memcmp=0\n",shapes[i].name,m,j.m.K,cases,atomic_load(&mask));
        fflush(stdout);
        finish(&j);
    }
    assert(atomic_load(&mask));
}
