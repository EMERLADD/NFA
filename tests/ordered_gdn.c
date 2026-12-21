// Compare ordered verification with repeated unmodified single-row calls.
// Use the same GDN state width as the phone, two heads sharing one key.
#include "forward.c"
enum { S = 128, K = 1, V = 2, C = (2*K+V)*S, B = C+2*V, M = V*S*S };
static float states[GT_MAX+1][M], state[M], y[GT_MAX][V*S], expected[GT_MAX][V*S];
static float conv[GT_MAX][C], ba[GT_MAX][2*V], pend[GT_MAX][B];
static float dt[V]={.01f,-.21f}, A[V]={-.02f,-.79f};
static unsigned rng=12345678;
static float random_value(void){
    rng=1664525u*rng+1013904223u;
    return ((int)(rng>>8)-8388608)/67108864.f;
}
static void kernel(GdnCtx *ctx,int ordered) {
    for(int h=0;h<V;h++)gdn_gram_unit(ctx,h,0);
    for(int u=0;u<V*GDN_JB;u++)
        if(ordered)ordered_unit(ctx,u,0);
        else gdn_chunk_unit(ctx,u,0);
}
int main(void){
    Model model={.ssm_d_state=S,.ssm_n_group=K,.ssm_dt_rank=V};
    int checked=0;
    for(int seed=0;seed<3;seed++){
        for(int i=0;i<M;i++) states[0][i]=random_value();
        for(int t=0;t<GT_MAX;t++){
            for(int i=0;i<C;i++) pend[t][i]=conv[t][i]=random_value();
            for(int i=0;i<2*V;i++) pend[t][C+i]=ba[t][i]=random_value()*24;
            memcpy(states[t+1],states[t],sizeof state);
            GdnCtx ref={.m=&model,.state=states[t+1],.N=1,.conv=conv[t],.ba=ba[t],
                        .dt=dt,.A=A,.out=expected[t]};
            kernel(&ref,0);
        }
        for(int np=0;np<=NORD_MAXV;np++)
            for(int n=1;n<=NORD_MAXV;n++)
                for(int spec=0;spec<=1;spec++){
                    memcpy(state,states[0],sizeof state);
                    memset(y,0xff,sizeof y);
                    GdnCtx check={.m=&model,.state=state,.N=n,.conv=conv[np],
                        .ba=ba[np],.dt=dt,.A=A,.out=y[0],
                        .spec=spec,.pend=pend[0],.np=np};
                    kernel(&check,1);
                    if(memcmp(state,states[spec?np:np+n],sizeof state) ||
                       memcmp(y,expected[np],n*sizeof y[0])){
                        fprintf(stderr,"Mismatch seed=%d np=%d n=%d spec=%d\n",seed,np,n,spec);
                        return 1;
                    }
                    checked++;
                }
    }
    printf("PASS %d ordered GDN output and commit tests\n",checked);
}
