#ifndef MAXECO_PROFILE_H
#define MAXECO_PROFILE_H

/* Keep legacy levels 0..100. A custom profile is a single value in the
 * tray's queue. Only the canonical plain text form crosses process boundaries:
 * cCPU.GPU.DDR.NVME.FANS, e.g. c0.80.0.0.0 for GPU only. */
enum component { CPU, GPU, DDR, NVME, FANS, COMPONENTS };
struct profile { int v[COMPONENTS]; };

static inline int pack_profile(struct profile p)
{
    int n = 0;
    for (int i = 0; i < COMPONENTS; i++)
        n = n * (i < NVME ? 101 : 2) + p.v[i];
    return n ? n + 100 : 0;
}

static inline struct profile unpack_profile(int n)
{
    struct profile p = {{n, n, 0, 0, n > 0}};
    if (n > 100) {
        n -= 100;
        for (int i = COMPONENTS - 1; i >= 0; i--) {
            int base = i < NVME ? 101 : 2;
            p.v[i] = n % base;
            n /= base;
        }
    }
    return p;
}

static inline int parse_profile(const char *s)
{
    struct profile p;
    if (*s++ != 'c') return -1;
    for (int i = 0; i < COMPONENTS; i++) {
        if (i && *s++ != '.') return -1;
        if (*s < '0' || *s > '9' || (*s == '0' && s[1] >= '0' && s[1] <= '9')) return -1;
        int n = 0;
        while (*s >= '0' && *s <= '9') {
            n = n * 10 + (*s++ - '0');
            if (n > (i < NVME ? 100 : 1)) return -1;
        }
        p.v[i] = n;
    }
    if (*s == '\n') s++;
    return *s ? -1 : pack_profile(p);
}

/* Caller provides at least 17 bytes. */
static inline void format_profile(char *out, int n)
{
    struct profile p = unpack_profile(n);
    if (n > 100) *out++ = 'c';
    for (int i = 0; i < (n > 100 ? COMPONENTS : 1); i++) {
        int v = p.v[i];
        if (i) *out++ = '.';
        if (v >= 100) *out++ = '1';
        if (v >= 10) *out++ = '0' + v / 10 % 10;
        *out++ = '0' + v % 10;
    }
    *out = 0;
}
#endif
