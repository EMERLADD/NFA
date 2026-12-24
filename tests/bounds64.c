#include <assert.h>
#include <stdio.h>
#include <limits.h>
#include "budget.h"
int retry47;
int main(void){
    int lim=65568-NORD_MAXV-1;
    assert(lim==65551 && !reply_budget(lim,lim,1) && !reply_budget(lim,lim+1,1));
    assert(!reply_budget(lim,281,0) && reply_budget(lim,lim-1,128)==1);
    assert(reply_budget(lim,65408,128)==128 && reply_budget(lim,65535,1)==1);
    int bad[][2]={{-1,1},{INT_MAX,1},{0,0},{0,-1},{0,129},{65568,1},{65567,2},{65441,128}};
    for(int i=0;i<8;i++){
        int pos=bad[i][0],n=bad[i][1];
        State s={.max_ctx=65568,.n_past=pos};
        float z=17;
        assert(forward(NULL,&s,NULL,n,&z,0)==-1);
        assert(mtp_forward(NULL,&s,NULL,NULL,n,pos,NULL,1,&z)==MTP_BOUNDS);
        assert(s.n_past==pos && z==17);
    }
    puts("PASS n==lim=65551 rejected, 65535+1, 65408+128, forward & mtp_forward 8 invalid ranges untouched");
}
