// Exercise the production sampler with deterministic top-p boundaries.
#define main engine_main
#include "main.c"
#undef main
#include <assert.h>

int main(void) {
    pool_init(1,NULL);
    uint64_t rng = 42;
    int hist[257] = {0};
    const float logits[] = {3, 2.9f, -1, 0};
    assert(nord_sample_row(logits,4,0,1,4,hist,1,1.5f,2,&rng)==0);
    assert(rng==42);
    assert(nord_sample_row(logits,4,1,0.01f,4,hist,1,1.5f,0,&rng)==1);
    assert(nord_sample_row(logits,4,1,0.01f,4,hist,1,1,1,&rng)==1);
    assert(nord_sample_row(logits,4,1,1,1,hist,1,1,1,&rng)==0);
    for(int i=1;i<257;i++) hist[i]=2;
    assert(nord_sample_row(logits,4,1,0.01f,4,hist,257,1.5f,2,&rng)==0);
    for(int i=0;i<500;i++) {
        int t=nord_sample_row(logits,4,1,1,2,NULL,0,1,0,&rng);
        assert(t==0 || t==1);
    }
    puts("PASS greedy, top-k, top-p, repeat and presence penalties, history window");
}
