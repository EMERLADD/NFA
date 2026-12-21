// Included after AttCtx. Single producer, read-only while pool_run is active.
static void window52(AttCtx *c, int il) {
    int s=probe52.sink, r=probe52.recent, width=s+r;
    if (!probe52.drafting || il!=c->m->n_layer || c->cells ||
        !s || !r || c->pos0+c->N<=width) return;
    static int counts[NORD_MAXT], *indices;
    static size_t capacity;
    size_t needed=(size_t)c->N*width;
    if (needed>capacity) {
        int *p=realloc(indices,needed*sizeof(int));
        if (!p) { probe52.failed++; return; }
        indices=p;
        capacity=needed;
    }
    for (int t=0;t<c->N;t++) {
        int end=c->pos0+t+1;
        counts[t]=-1;
        if (end<=width) continue;
        int *row=indices+(size_t)t*width;
        for (int j=0;j<s;j++) row[j]=j;
        for (int j=0;j<r;j++) row[s+j]=end-r+j;
        counts[t]=width;
        probe52.sparse_rows++;
    }
    c->cells=indices;
    c->ncell=counts;
    c->cstride=width;
}
