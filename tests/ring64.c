#include "forward.c"
#include "ref.inc"
#include "snap.h"
#include "budget.h"
#include "old.inc"
Probe52 probe52;
#include <assert.h>
#include <unistd.h>
enum {E=2048,D=128,H=4,C=65568,A=10};
static float q[D*H*E],k[D*E],norm[D],x[NORD_MAXT*E];
static Layer layers[A];
static Model m={.L=layers,.n_layer=A,.idx_dim=D,.idx_heads=H,.idx_topk=2048,.qsa=4,
    .n_embd=E,.n_head_kv=1,.head_dim=8,.hc=1,.eps=1e-6f,.rope_dims=64,.rope_base=10000,.ple_conv_k=1,.ssm_d_conv=1};
static Layer l={.iq_w=q,.ik_w=k,.idx_k_norm=norm,.idx_q_norm=norm};
static float val(void){return ((int)(rand()%1024)-512)*0.0001f;}
static int checked,sparse,reject,copies;
static void same(State *ref,State *live,int ai,int past) {
    uint16_t *a=ref->ikp+(size_t)ai*(ref->max_ctx/4+1)*D;
    uint16_t *b=live->ikp+(size_t)ai*(live->max_ctx/4+1)*D;
    assert(!memcmp(a,b,(size_t)(past/4)*D*2));
    for(int j=past/4*4;j<past;j++)
        assert(!memcmp(ref->ik+((size_t)ai*ref->max_ctx+j)*D,
                       live->ik+((size_t)ai*stride52(live)+row52(live,j))*D,D*2));
}
static void step(State *ref,State *live,int ai,int pos,int n,int commit) {
    int *a,*b,*ac,*bc,as,bs;
    ref->n_past=live->n_past=pos;
    for(int i=0;i<n*E;i++)x[i]=val();
    int r=qsa_reference(&m,&l,ref,ai,n,x,&a,&ac,&as);
    int t=qsa_select(&m,&l,live,ai,n,x,&b,&bc,&bs);
    assert(r==t);
    Model full=m;
    full.n_layer=40;
    AttCtx ctx={&full,live,ai,n,pos,t?b:NULL,t?bc:NULL,t?bs:0};
    if(ai==9)capture52d(&ctx);
    if(r)for(int j=0;j<n;j++){
        assert(ac[j]==bc[j]);
        if(ac[j]>0){
            assert(!memcmp(a+j*as,b+j*bs,ac[j]*sizeof(int)));
            sparse++;
        }
    }
    same(ref,live,ai,pos+n);

    assert(commit<=n && (commit==n || n<=NORD_MAXV));
    ref->n_past=pos+commit;
    live->n_past=pos+n;
    if(commit<n){
        reject++;
        live->spec_N=n;
        spec_commit(&m,live,commit);
        assert(live->n_past==ref->n_past && live->pending==commit);
        live->pending=0; // synthetic model has no recurrent layers
    }
    if(ai==9){
        publish52d(pos,n,commit,live->n_past);
        for(int j=commit>16?commit-16:0;j<commit;j++){
            int p=pos+j;
            Selection52 *row=&cache52.committed[p%16];
            assert(row->valid==(r && ac[j]>=0));
            if(!row->valid)continue;
            assert(row->pos==p && row->epoch==cache52.epoch);
            for(int i=0;i<512;i++)assert(4*row->block[i]==a[j*as+4*i]);
            if(p+1>=C) continue;
            int dst[2368],z=merge52d(dst,p+1,p+1);
            unsigned char mask[C]={0};
            for(int i=0;i<2048;i++)mask[a[j*as+i]]=1;
            for(int i=0;i<64;i++)mask[i]=1;
            for(int i=p+2-256;i<=p+1;i++)mask[i]=1;
            int expected=0;
            for(int i=0;i<=p+1;i++)if(mask[i]){
                if(z>=0)assert(expected<z && dst[expected]==i);
                expected++;
            }
            assert(z==(expected==p+2?-1:expected));
        }
    }
    same(ref,live,ai,pos+commit);
    checked++;
}
static void roundtrip(State *ref,State *live,State *snap,int ai) {
    int p=live->n_past;
    assert(p<=snap->max_ctx);
    qsa_copy(&m,snap,live,A);snap->n_past=p;
    memset(live->ik,0xaa,live->bytes.ik);
    memset(live->ikp,0xbb,live->bytes.ikp);
    qsa_copy(&m,live,snap,A);
    reset52d();
    same(ref,live,ai,p);
    copies++;
}

void *drafter_mtp_snap_new(Drafter *d,int cap){
    State *s=mtp_state_new(&m,cap);
    s->h_out=calloc(E,sizeof(float));
    return s;
}
static void disk(State *a,State *b,int reverse){
    char dir[]="snap-XXXXXX";
    assert(mkdtemp(dir));
    int n=a->n_past;
    Snap src={.cap=128},dst={.cap=128};
    Drafter dm={0};
    snap_alloc(&m,&src,0);
    src.len=n;
    for(int i=0;i<n;i++) src.tok[i]=i+1;
    state_copy_prefix(&m,src.st,reverse?b:a,0);
    src.mt=drafter_mtp_snap_new(&dm,128);
    src.mt->n_past=n;
    memset(src.mt->kc,57,n*16);
    memset(src.mt->vc,72,n*16);
    memset(src.mt->h_out,37,E*4);
    if(reverse) {
        for(int i=0;i<n/4*4*D;i++)assert(!src.st->ik[i]);
        assert(snap_save(dir,1,&m,&dm,&src));
        assert(old_snap_match(dir,&m,&dm,&dst,NULL,src.tok,n+1)==&dst);
    } else {
        assert(old_snap_save(dir,1,&m,&dm,&src));
        assert(snap_match(dir,&m,&dm,&dst,NULL,src.tok,n+1)==&dst);
    }
    assert(dst.len==n && dst.mt->n_past==n);
    assert(!memcmp(src.mt->h_out,dst.mt->h_out,E*4));
    assert(!memcmp(src.mt->kc,dst.mt->kc,n*16) && !memcmp(src.mt->vc,dst.mt->vc,n*16));
    if(!reverse) {
        memset(b->ik,0xa5,b->bytes.ik);
        state_copy_prefix(&m,b,dst.st,0);
    }
    State *r=reverse?dst.st:b;
    same(a,r,0,n);
    for(int i=0;i<A;i++){
        assert(!memcmp(a->kc+i*C*8,r->kc+i*r->max_ctx*8,n*16));
        assert(!memcmp(a->vc+i*C*8,r->vc+i*r->max_ctx*8,n*16));
    }
    snap_free(&src);snap_free(&dst);snap_trim(dir,0);
    assert(!rmdir(dir));
}
static void boundaries(State *a,State *b,State *snap) {
    unsetenv("NFA_P4_MAX_SLOTS");
    assert(ceiling52(16383,1024)==1024 && ceiling52(16384,1024)==512 &&
           ceiling52(24576,1024)==512 && ceiling52(24577,1024)==256 && ceiling52(32768,1024)==256 &&
           ceiling52(32769,1024)==0 && ceiling52(C,128)==0);
    setenv("NFA_P4_MAX_SLOTS","128",1);
    assert(ceiling52(C,128)==128);
    unsetenv("NFA_P4_MAX_SLOTS");
    unsetenv("NFA_PS_MAX_POS");
    Snap cold={.cap=ps_capacity(C)};
    assert(cold.cap==16384 && ps_point(16385,0,cold.cap)==16384);
    for(int n=16401;n<=65551;n++){
        int ap=ps_point(n,0,cold.cap);
        if(ap>=0){snap_alloc(&m,&cold,1);cold.mt=drafter_mtp_snap_new(NULL,cold.cap);}
        assert(ap==-1 && !cold.st && !cold.mt && !cold.tok);
    }
    setenv("NFA_PS_MAX_POS","272",1);
    assert(ps_point(281,0,ps_capacity(C))==272 && ps_point(289,0,ps_capacity(C))==-1);
    setenv("NFA_PS_MAX_POS","0",1);
    assert(ps_point(281,0,ps_capacity(C))==-1);
    puts("PASS p4 32768/32769, override; ps 16384, no long allocation, override");
    step(a,b,0,0,67,67);
    for(int i=0;i<A;i++) {
        memset(a->kc+i*C*8,i+1,67*16);
        memset(a->vc+i*C*8,i+11,67*16);
    }
    disk(a,b,0);disk(a,b,1);
    step(a,b,0,67,16,3);
    step(a,b,0,70,16,16);
    Snap ps={.cap=C};
    snap_alloc(&m,&ps,1);
    assert(ps.st->max_ctx==1);
    memset(ps.st->ik,0xab,ps.st->bytes.ik);
    for(int n=31;n<=35;n++){
        b->n_past=n;
        assert(state_copy_nokv(&m,ps.st,b)==(n==32));
        assert(ps.st->n_past==(n<32?0:32));
    }
    for(int i=0;i<ps.st->bytes.ik/2;i++)assert(ps.st->ik[i]==0xabab);
    ps.st->n_past=33;
    assert(!state_copy_nokv(&m,b,ps.st) && b->n_past==35);
    ps.st->n_past=32;
    assert(state_copy_nokv(&m,b,ps.st) && b->n_past==32);
    b->pending=1;
    assert(!state_copy_nokv(&m,ps.st,b));
    b->pending=0;
    snap_free(&ps);
    nord_nimg=2;
    nord_img[0]=(NordImg){.start=29,.nx=3,.ny=2,.key=7};
    nord_img[1]=(NordImg){.start=63,.nx=2,.ny=4,.key=9};
    NordImg other[2]; memcpy(other,nord_img,sizeof other);
    other[1].key++;
    assert(img_same(other,2,nord_img,2,63) && !img_same(other,2,nord_img,2,64));
    other[1]=nord_img[1];other[0].nx=2;other[0].ny=3;
    assert(!img_same(other,2,nord_img,2,32));
    step(a,b,9,0,31,31);
    step(a,b,9,31,16,2);
    roundtrip(a,b,snap,9);
    step(a,b,9,33,31,31);
    Snap image={.cap=128};
    snap_alloc(&m,&image,1);
    assert(state_copy_nokv(&m,image.st,b));
    step(a,b,9,64,64,64);
    assert(state_copy_nokv(&m,b,image.st));
    step(a,b,9,64,16,5);
    step(a,b,9,69,16,16);
    snap_free(&image);
    printf("PASS NRDSNP01 old->ring ring->old KV/H, nokv miss+restore, 2 images, p4 limits\n");
}
int main(void){

    setenv("NFA_M52D","1",1);
    reset52d();
    pool_init(4,NULL);
    for(int i=0;i<D*H*E;i++)q[i]=val();
    for(int i=0;i<D*E;i++)k[i]=val();
    for(int i=0;i<D;i++)norm[i]=1+val();
    State *a=state_new(&m,C), *b=state_live52(&m,C), *snap=state_new(&m,2048),*ring=state_live52(&m,C);
    assert(a->bytes.ik==(size_t)A*C*D*2 && b->bytes.ik==81920);
    boundaries(a,b,snap);
    for(nord_nimg=0;nord_nimg<=2;nord_nimg+=2){
        int ai=nord_nimg?9:0;
        int p=0;
        while(p+128<=2044){step(a,b,ai,p,128,128);p+=128;}
        step(a,b,ai,p,2044-p,2044-p);
        for(p=2044;p<=2048;p++){
            roundtrip(a,b,snap,ai);
            step(a,b,ai,p,16,1);
        }
        for(p=2049;p<2241;){
            int n=1+rand()%16, commit=1+rand()%n;
            if(p%3==0)roundtrip(a,b,ring,ai);
            step(a,b,ai,p,n,commit);
            p+=commit;
        }
        step(a,b,ai,p,128,128);
        // Return to an aligned, still-clean prompt prefix with no raw tail.
        step(a,b,ai,2048,16,3);
        step(a,b,ai,2051,16,16);
        // Exercise the highest possible indices using identical synthetic pooled history.
        for(int j=2064/4;j<(C-48)/4;j++)
            for(int i=0;i<D;i++)a->ikp[(ai*(C/4+1)+j)*D+i]=b->ikp[(ai*(C/4+1)+j)*D+i]=f32_to_fp16(val());
        step(a,b,ai,32752,16,15);
        step(a,b,ai,32767,16,1);
        step(a,b,ai,32768,16,16);
        step(a,b,ai,C-128,128,128);
        step(a,b,ai,65520,16,15);
        step(a,b,ai,65535,16,1);
        step(a,b,ai,65536,16,15);
        step(a,b,ai,65551,16,1);
        step(a,b,ai,C-16,16,1);
        step(a,b,ai,C-15,15,15);
    }
    printf("PASS comparisons=%d sparse_rows=%d partial_commits=%d snapshot_roundtrips=%d\n",checked,sparse,reject,copies);
    state_free(a);state_free(b);state_free(snap);state_free(ring);
}
