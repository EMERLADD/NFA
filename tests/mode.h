static int length52(const char *key,int fallback) {
    const char *v=getenv(key);
    if (!v) return fallback;
    char *end;
    long n=strtol(v,&end,10);
    return *end || n<1 || n>32800 ? 0 : (int)n;
}
static void mode52(void) {
    static size_t request;
    const char *seq=getenv("NFA_M52C_SEQUENCE");
    int enabled=!seq || (request<strlen(seq) && seq[request]=='B');
    request++;
    probe52.sink=enabled ? length52("NFA_M52C_SINK",64) : 0;
    probe52.recent=enabled ? length52("NFA_M52C_RECENT",2048) : 0;
}
