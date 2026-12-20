#ifndef MAXECO_PROFILE_H
#define MAXECO_PROFILE_H

/* One profile per packet, with a one-byte reply from the tray. */
enum control_reply { APPLIED = 'A', UNCHANGED = 'U', APPLY_FAILED = 'F', TRAY_PRESET = 'T' };

/* Keep presets 0..100. A custom profile fits in one signed 64-bit queue
 * entry. The storage field is zero or a specific 12-digit device identity.
 * Never accept the old experimental "1 = all drives" value. */
enum component { CPU, GPU, DDR, NVME, FANS, COMPONENTS };
typedef long long level_t;
struct profile { level_t v[COMPONENTS]; };

static inline level_t radix(int i)
{
    return i < NVME ? 101 : i == NVME ? 1000000000000LL : 2;
}

static inline level_t pack_profile(struct profile p)
{
    level_t n = 0;
    for (int i = 0; i < COMPONENTS; i++) n = n * radix(i) + p.v[i];
    return n ? n + 100 : 0;
}

static inline struct profile unpack_profile(level_t n)
{
    struct profile p = {{n, n, 0, 0, n > 0}};
    if (n > 100) {
        n -= 100;
        for (int i = COMPONENTS - 1; i >= 0; i--) {
            p.v[i] = n % radix(i);
            n /= radix(i);
        }
    }
    return p;
}

static inline level_t parse_profile(const char *s)
{
    struct profile p;
    if (*s++ != 'c') return -1;
    for (int i = 0; i < COMPONENTS; i++) {
        if (i && *s++ != '.') return -1;
        if (*s < '0' || *s > '9' || (*s == '0' && s[1] >= '0' && s[1] <= '9')) return -1;
        level_t n = 0;
        while (*s >= '0' && *s <= '9') {
            n = n * 10 + (*s++ - '0');
            if (n >= radix(i)) return -1;
        }
        if (i == NVME && n && n < 100000000000LL) return -1;
        p.v[i] = n;
    }
    if (*s == '\n') s++;
    return *s ? -1 : pack_profile(p);
}

/* Caller provides at least 32 bytes. */
static inline void format_profile(char *out, level_t n)
{
    struct profile p = unpack_profile(n);
    if (n > 100) *out++ = 'c';
    for (int i = 0; i < (n > 100 ? COMPONENTS : 1); i++) {
        level_t v = p.v[i];
        if (i) *out++ = '.';
        char digits[12];
        int k = 0;
        do { digits[k++] = '0' + v % 10; } while ((v /= 10));
        while (k) *out++ = digits[--k];
    }
    *out = 0;
}
#endif
