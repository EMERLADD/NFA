#include "forward.c"
#include "ref.inc"
#include "mode.h"
#include "window.h"
#include <assert.h>
Probe52 probe52;
enum { C=32800, D=128, H=4, K=2, B=128 };
static float q[B*H*2*D], out[B*H*D], dense[B*H*D];
static uint16_t k[C*K*D], v[C*K*D];
static Model model={.n_head=H,.head_dim=D,.n_head_kv=K,.n_layer=40};
static State state={.kc=k,.vc=v,.max_ctx=C};
static double worst;
static int exact, sparse;
static float val(void){return (rand()%2049-1024)/1024.f;}
static void run(int start,int n,int s,int r,int drafting,int il){
    AttCtx raw={&model,&state,0,n,start}, ac=raw;
    probe52=(Probe52){.sink=s,.recent=r,.drafting=drafting};
    W.q=q; W.att=out;
    window52(&ac,il);
    int changed=0;
    for(int t=0;t<n;t++){
        int L=start+t+1;
        int use=s && r && L>s+r && drafting && il==40;
        assert((ac.cells && ac.ncell[t]>=0)==use);
        if(use){
            changed++;
            assert(ac.ncell[t]==s+r);
            for(int j=0;j<s+r;j++) assert(ac.cells[t*ac.cstride+j]==(j<s?j:L-r+j-s));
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
                if(p>=s && p<L-r) continue;
                double z=0;
                for(int i=0;i<D;i++) z+=(double)q[2*u*D+i]*fp16_to_f32(k[(p*K+h/(H/K))*D+i]);
                score[p]=z/sqrt((double)D);
                mx=fmax(mx,score[p]);
            }
            for(int p=0;p<L;p++){
                if(p>=s && p<L-r) continue;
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
    assert(changed==probe52.sparse_rows && !!ac.cells==!!changed);
}
int main(void){
    unsetenv("NFA_M52C_SEQUENCE"); unsetenv("NFA_M52C_SINK"); unsetenv("NFA_M52C_RECENT");
    mode52(); assert(probe52.sink==64 && probe52.recent==2048);
    setenv("NFA_M52C_SINK","0",1); setenv("NFA_M52C_RECENT","999999999999999999999",1);
    mode52(); assert(!probe52.sink && !probe52.recent);
    for(int i=0;i<C*K*D;i++){k[i]=f32_to_fp16(val());v[i]=f32_to_fp16(val());}
    for(int i=0;i<B*H*2*D;i++) q[i]=val()*2;
    for(nord_hc_scalar=0;nord_hc_scalar<2;nord_hc_scalar++){
        run(0,5,64,2048,1,40); run(2110,2,64,2048,1,40);
        run(2107,11,64,2048,1,40); run(32640,128,64,2048,1,40);
        run(0,16,3,4,1,40); run(32767,1,0,2048,1,40);
        run(32767,1,64,0,1,40); run(32767,1,64,2048,0,40);
        run(32767,1,64,2048,1,39);
        AttCtx c={&model,&state,0,1,32767,(int[]){1},(int[]){1},1};
        window52(&c,40); assert(c.cstride==1 && *c.cells==1);
    }
    printf("PASS dense bit-exact heads=%d sparse heads=%d max_abs=%.12g\n",exact,sparse,worst);
}
