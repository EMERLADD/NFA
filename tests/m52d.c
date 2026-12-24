#include "forward.c"
#include "attn_ref.inc"
#include <assert.h>
Probe52 probe52;
enum { C=65569,D=256,H=2,K=1,B=128,S=2052 };
static float q[B*H*2*D],out[B*H*D],dense[B*H*D];
static uint16_t k[C*K*D],v[C*K*D];
static Model model={.n_head=H,.head_dim=D,.n_head_kv=K,.n_layer=40,.qsa=4,.idx_topk=2048};
static State state={.kc=k,.vc=v,.max_ctx=C};
static double worst;
static int exact,sparse;
static float val(void){return (rand()%2049-1024)/1024.f;}
static int lists[B*S],counts[B];
// Vary the last block by position. Each row contains both sink and recent collisions.
static void stage(int start,int n,int bad){
    AttCtx c={&model,&state,9,n,start,lists,counts,S};
    for(int i=0;i<n;i++){
        int r=start+i,*row=lists+i*S;
        counts[i]=2048+(r+1)%4;
        for(int j=0;j<512;j++){
            int block=j<509?j:j==509?8000:j==510?(r>=60003?15000:8050):(r+1)/4-1;
            for(int l=0;l<4;l++) row[4*j+l]=4*block+l;
        }
        for(int j=2048;j<counts[i];j++) row[j]=r+1-counts[i]+j;
    }
    if(bad==1) c.cells=NULL,c.ncell=NULL;
    if(bad==2) counts[0]=-1;
    if(bad==3) lists[2044]=C;
    if(bad==4) lists[4]=0;
    if(bad==5) lists[2]++;
    if(bad==6) counts[0]=S+1;
    if(bad==7) c.ai=8;
    capture52d(&c);
    memset(lists,0xff,sizeof lists);
}
static void commit(int start,int n,int a){
    state.n_past=start+n;
    state.spec_N=n;
    if(n<=16) spec_commit(&model,&state,a);
    publish52d(start,n,a,state.n_past);
    assert(state.n_past==start+a);
    probe52.query=probe52.anchor=state.n_past;
    for(int i=0;i<16;i++) assert(!cache52.stage[i].valid);
}
static void run(int start,int n,int first_sparse){
    AttCtx raw={&model,&state,0,n,start},ac=raw;
    W.q=q; W.att=out;
    int old=probe52.sparse_rows,fb=probe52.fallback;
    int hits[3]; memcpy(hits,probe52.sig,sizeof hits);
    table52d(&ac);
    for(int t=0;t<n;t++){
        int L=start+t+1,use=t>=first_sparse;
        int r=(L-1<probe52.anchor?L-1:probe52.anchor)-1;
        if((ac.cells && ac.ncell[t]>=0)!=use)fprintf(stderr,"start=%d t=%d r=%d P=%d expected=%d valid=%d pos=%d\n",start,t,r,probe52.anchor,use,cache52.committed[r&15].valid,cache52.committed[r&15].pos);
        assert((ac.cells && ac.ncell[t]>=0)==use);
        unsigned char mask[C]={0};
        if(use){
            int j=0;
            for(int i=0;i<L;i++){
                int b=i/4;
                mask[i]=i<probe52.sink || i>=L-probe52.recent || b<509 || b==8000 || b==(r>=60003?15000:8050) || b==(r+1)/4-1;
                if(mask[i]) {assert(j<ac.ncell[t]);assert(ac.cells[t*ac.cstride+j++]==i);}
            }
            assert(j==ac.ncell[t]);
        }
        for(int h=0;h<H;h++){
            int u=t*H+h;
            attn_unit(&ac,u,0);
            if(!use){
                W.att=dense; baseline_unit(&raw,u,0); W.att=out;
                assert(!memcmp(out+u*D,dense+u*D,D*sizeof(float)));
                exact++; continue;
            }
            double score[C],mx=-INFINITY,den=0,acc[D]={0};
            for(int p=0;p<L;p++){
                if(!mask[p]) continue;
                double z=0;
                for(int i=0;i<D;i++) z+=(double)q[2*u*D+i]*fp16_to_f32(k[(p*K+h/(H/K))*D+i]);
                score[p]=z/sqrt((double)D);
                mx=fmax(mx,score[p]);
            }
            for(int p=0;p<L;p++){
                if(!mask[p]) continue;
                double w=exp(score[p]-mx);
                den+=w;
                for(int i=0;i<D;i++) acc[i]+=w*fp16_to_f32(v[(p*K+h/(H/K))*D+i]);
            }
            for(int i=0;i<D;i++){
                double ref=acc[i]/den/(1+exp(-(double)q[2*u*D+D+i]));
                double err=fabs(out[u*D+i]-ref);
                assert(err<1e-5); worst=fmax(worst,err);
            }
            sparse++;
        }
    }
    assert(probe52.sparse_rows-old==n-first_sparse);
    assert(probe52.fallback-fb==(probe52.sink?first_sparse:0));
    for(int i=0;i<3;i++) assert(probe52.sig[i]-hits[i]==(i==2 && start<60004 ? 0 : n-first_sparse));
}
int main(void){
    unsetenv("NFA_M52D_SEQUENCE"); unsetenv("NFA_M52D_SINK"); unsetenv("NFA_M52D_RECENT");
    unsetenv("NFA_M52D"); reset52d(); assert(!probe52.sink);
    setenv("NFA_M52D","1",1);
    for(int i=0;i<C*K*D;i++){k[i]=f32_to_fp16(val());v[i]=f32_to_fp16(val());}
    for(int i=0;i<B*H*2*D;i++) q[i]=val()*2;
    for(nord_hc_scalar=0;nord_hc_scalar<2;nord_hc_scalar++){
        reset52d(); assert(probe52.sink==64 && probe52.recent==256);
        run(0,2,2);
        for(int P=32768;P<=65536;P+=32768){
            stage(P-128,128,0);commit(P-128,128,128);
            run(P-17,18,2);
            run(P,10,0);
            int take[]={1,6,16};
            for(int j=0;j<3;j++){
                int a=take[j];
                Selection52 before[16];memcpy(before,cache52.committed,sizeof before);
                stage(P,16,0);
                for(int i=a;i<16;i++)cache52.stage[i].block[0]=12345;
                assert(!memcmp(before,cache52.committed,sizeof before));
                commit(P,16,a);
                for(int i=a;i<16;i++)assert(!memcmp(before+i,cache52.committed+i,sizeof *before));
                run(P+a,10,0);
                stage(P-16,16,0);commit(P-16,16,16);
            }
            for(int i=0;i<12;i++){stage(P+i,1,0);commit(P+i,1,1);}
            run(P+12,1,0);
            stage(P+12,16,0);commit(P+12,16,16);
            run(P+28,1,0);
            assert(cache52.committed[11].block[511]==(P+28)/4-1);
        }
        stage(65566,1,0);commit(65566,1,1);run(65567,1,0);
        state.max_ctx=65568;
        stage(65567,1,0);commit(65567,1,1);
        assert(cache52.committed[15].valid && cache52.committed[15].block[511]==16391);
        // Synthetic extra query only for checking the final block against double.
        state.max_ctx=C;run(65568,1,0);
        reset52d();run(65567,1,1);
        for(int bad=1;bad<=7;bad++){
            stage(32415,2,bad);commit(32415,2,2);run(32416,2,(bad==1 || bad==7)?2:1);
        }
        stage(32416,1,0);commit(32416,1,1);
        Selection52 *x=cache52.committed;
        x->epoch--;run(32417,1,1);x->epoch++;
        x->pos-=16;run(32417,1,1);x->pos+=16;
        probe52.query++;run(32417,1,1);probe52.query--;
        probe52.sink=65;probe52.recent=253;run(32417,2,0);
        probe52.recent=32400;run(32417,1,1);
        probe52.sink=0;run(32417,1,1);
    }
    printf("PASS dense bit-exact heads=%d sparse heads=%d max_abs=%.12g\n",exact,sparse,worst);
    puts("PASS rollback 1/6/16, stage copy, epochs, catch-up, 10-step chain, pause, 32768/65536, last block 16391, signatures");
}
