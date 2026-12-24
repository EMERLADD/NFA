// Compile against the actual static helpers, with bounds sentinels.
#define main gateway_main
#include "nordchat.c"
#undef main
#include <assert.h>

int main(int argc, char **argv) {
    if (argc==2) {
        dir = argv[1];
        tok_init();
        dir = "/dev/null";
        focus.effort = "off";

        const char *p = "[{\"role\":\"tool\",\"content\":\"Error: a\"},"
                        "{\"role\":\"tool\",\"content\":\"exit code 1\"}]";
        J *msgs = jparse(&p);
        int ref[512], count;
        Img img[MAXIMG];
        char err[128];
        int n = build_prompt(msgs, NULL, ref, 512, img, &count, err, sizeof err);
        assert(n > 8 && ref[n-8] == 198 && ref[n-7] == IM_END);
        for (int cap = n-1; cap <= n; ++cap) {
            int *ids = malloc((cap+1) * sizeof *ids);
            ids[cap] = -12345;
            int got = build_prompt(msgs, NULL, ids, cap, img, &count, err, sizeof err);
            assert(ids[cap] == -12345);
            if (cap < n) assert(got == -1 && strstr(err,"m7guard"));
            else assert(got == n && !memcmp(ids,ref,n * sizeof *ids));
            free(ids);
        }
        jfree(msgs);
        puts("PASS tokenizer and M7 nudge capacity");
    }
    int ids[260];
    for (int len = 16; len <= 64; ++len) {
        for (int i = 0; i < 4*len; ++i) {
            ids[i] = i % len;
            assert(m7_repeat(ids, i+1) == (i+1 == 4*len ? len : 0));
        }
        for (int i = 0; i < 4*len; ++i) {
            ids[i] += 100;
            assert(!m7_repeat(ids, 4*len));
            ids[i] -= 100;
        }
    }
    // Truncate at each byte including UTF-8, escapes, exponent and surrogate pair.
    const char *raw = "{\"name\":\"read\",\"arguments\":{\"s\":\"你好\\uD834\\uDD1E\",\"a\":[1.2e-3,true,false,null]}}";
    for (size_t i = 0; i <= strlen(raw); ++i) {
        char *s = strndup(raw,i);
        char name[256];
        int repaired = 0;
        Sb args = {0};
        int ok = m7_json(s,name,&args,&repaired);
        assert(ok == (i+1 >= strlen(raw)));
        assert(repaired == (i+1 == strlen(raw)));
        free(args.s);
        free(s);
    }
    puts("PASS M7 49 periods and single-ID mutations, every JSON truncation");
}
