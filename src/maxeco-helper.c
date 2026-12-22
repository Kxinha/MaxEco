/* maxeco-helper: applies and undoes the MaxEco levels. Runs as root from
 * maxeco.service, maxeco-level@.service and maxeco-resume.service.
 *
 *   maxeco-helper save         save the current settings once (0 %, Normal)
 *   maxeco-helper level cCPU.GPU.DDR.NVME.FANS   independent profile
 *   maxeco-helper level N      apply N % (1 to 100), saving first when nothing is saved
 *   maxeco-helper level eco    same as 50 (MaxEco 1.3 and older)
 *   maxeco-helper level max    same as 100
 *   maxeco-helper off          put back exactly what was saved (0 %)
 *   maxeco-helper resume       apply the current level again after a suspend
 *   maxeco-helper status       print the level and the saved settings
 *   maxeco-helper on           same as "level 100" (MaxEco 1.1 and older)
 *
 * N % is how far each limit goes from where it was (0 %) to the lowest the
 * hardware accepts (100 %):
 *
 *   CPU            governor powersave (schedutil below 100 % on drivers that
 *                  have no energy preference), energy preference
 *                  balance_performance up to 33 %, balance_power up to 66 %,
 *                  power above; highest frequency N % of the way from the
 *                  highest to the lowest one
 *   AMD GPU        power cap N % of the way from its default to its minimum;
 *                  performance level low at 100 %, and from 1 % on cards with
 *                  no screen and no power cap (an unused integrated GPU)
 *   NVIDIA GPU     power limit N % of the way from its default to its minimum,
 *                  graphics and memory clocks capped N % of the way down (to
 *                  the next step the card has, never further); at 100 % all
 *                  of them sit at their lowest values
 *   board fans     the motherboard fans (nct67xx) follow a quiet curve kept in
 *                  the chip, at every level from 1 %
 *   NVIDIA fans    left as they were. A fixed low speed is not safe (on an
 *                  RTX 3060 Ti 30 %, the lowest NVML reports, does not spin the
 *                  fans at all) and the card's automatic curve can be louder
 *                  than what the user had.
 *
 * A level never raises a limit: when a setting already was below the level's
 * value, it stays where it was. Everything that is changed is first written to
 * /run/maxeco/state, so "off" restores the previous values and a reboot
 * always starts clean. The current level is in /run/maxeco/level.
 */
/* _DEFAULT_SOURCE and not _GNU_SOURCE: with _GNU_SOURCE, glibc 2.38 headers
 * turn strtol and sscanf into the C23 versions, and the binary would then
 * refuse to start on a distro older than glibc 2.38. */
#define _DEFAULT_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "profile.h"

/* a GNU extension, declared here because _GNU_SOURCE is off (see above) */
int versionsort(const struct dirent **, const struct dirent **);

#define MAX_ITEMS 1024
#define MAX_GPUS 8

static const char *sysroot = "";        /* test hook, ignored for root */
static const char *rundir = "/run/maxeco";
static int no_nvml;
static int failures;
static int probing;
static int writable(const char *path)
{
    if (!probing) return access(path, W_OK) == 0;
    struct stat st;
    return stat(path, &st) == 0 && (st.st_mode & S_IWUSR);
}

/* the level in percent: 1 to 100 (0 = Normal, nothing changed) */
#define LEVEL_ECO 50  /* "eco" of MaxEco 1.3 and older */
#define LEVEL_MAX 100

/* N % of the way from top down to bottom */
static long toward(long top, long bottom, int pct)
{
    return top - (top - bottom) * pct / 100;
}

struct item { char path[256]; char value[128]; };
static struct item items[MAX_ITEMS];
static int nitems;
static unsigned nv_saved_mw[MAX_GPUS];
static int nv_saved[MAX_GPUS];

/* ------------------------------------------------------------ sysfs io */
static int read_value(const char *path, char *out, size_t cap)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, out, cap - 1);
    close(fd);
    if (n < 0) return -1;
    out[n] = 0;
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == ' ')) out[--n] = 0;
    return 0;
}

static int write_value(const char *path, const char *value)
{
    char buf[160];
    int n = snprintf(buf, sizeof buf, "%s\n", value);
    int fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t w = write(fd, buf, (size_t)n);
    int e = errno;
    close(fd);
    errno = e;
    return w == n ? 0 : -1;
}

static int has_word(const char *list, const char *word)
{
    size_t n = strlen(word);
    for (const char *p = list; (p = strstr(p, word)); p += n)
        if ((p == list || p[-1] == ' ') && (p[n] == 0 || p[n] == ' ' || p[n] == '\n')) return 1;
    return 0;
}

/* path = sysroot + rel (sysroot is empty outside of tests) */
static int sys_path(char *out, size_t cap, const char *rel)
{
    int n = snprintf(out, cap, "%s%s", sysroot, rel);
    return n < 0 || (size_t)n >= cap ? -1 : 0;
}

/* path = a/b/c; returns -1 when it does not fit */
static int join3(char *out, size_t cap, const char *a, const char *b, const char *c)
{
    int n = snprintf(out, cap, "%s/%s/%s", a, b, c);
    return n < 0 || (size_t)n >= cap ? -1 : 0;
}

/* ---------------------------------------------------- what a level means */
/* One setting: the value for each level ("" = the saved original). Fan
 * channels are written as a group (grp > 0); "steady" marks the entries that
 * stay in place once the curve runs, used to skip a group already set. */
struct change { char path[256]; char val[128]; int grp, steady; };
static struct change plan[MAX_ITEMS];
static int nplan;

/* Every setting any level may change is added at every level, so the saved
 * state always lists the same files; val "" = keep the saved original. */
static int plan_add(const char *path, const char *val)
{
    char cur[128];
    if (nplan >= MAX_ITEMS || strlen(path) >= sizeof plan[0].path || strlen(val) >= sizeof plan[0].val ||
        !writable(path) || read_value(path, cur, sizeof cur) < 0)
        return -1;
    struct change *c = &plan[nplan++];
    snprintf(c->path, sizeof c->path, "%s", path);
    snprintf(c->val, sizeof c->val, "%s", val);
    c->grp = c->steady = 0;
    return 0;
}

/* the value before MaxEco changed anything: the saved one once saved,
 * otherwise the current one */
static const char *saved_value(const char *path)
{
    for (int i = 0; i < nitems; i++)
        if (strcmp(items[i].path, path) == 0) return items[i].value;
    return NULL;
}

static int base_value(const char *path, char *out, size_t cap)
{
    const char *v = saved_value(path);
    if (v) {
        snprintf(out, cap, "%s", v);
        return 0;
    }
    return read_value(path, out, cap);
}

static long read_long(const char *path)
{
    char v[64], *end;
    if (read_value(path, v, sizeof v) < 0) return -1;
    long n = strtol(v, &end, 10);
    return end == v || n < 0 ? -1 : n;
}

static int policy_filter(const struct dirent *d)
{
    return strncmp(d->d_name, "policy", 6) == 0;
}

static int card_filter(const struct dirent *d)
{
    const char *p = d->d_name;
    if (strncmp(p, "card", 4) != 0 || !p[4]) return 0;
    for (p += 4; *p; p++)
        if (*p < '0' || *p > '9') return 0;
    return 1;
}

static void plan_fans(void);
static int level_pct; /* the level being planned */

/* true when one of the card's connectors has a screen plugged in */
static int card_has_screen(const char *drm, const char *card)
{
    char path[400], val[32];
    size_t n = strlen(card);
    DIR *d = opendir(drm);
    struct dirent *e;
    int found = 0;
    if (!d) return 0;
    while (!found && (e = readdir(d)))
        if (strncmp(e->d_name, card, n) == 0 && e->d_name[n] == '-' &&
            join3(path, sizeof path, drm, e->d_name, "status") == 0 && read_value(path, val, sizeof val) == 0 &&
            strcmp(val, "connected") == 0)
            found = 1;
    closedir(d);
    return found;
}

/* the hwmon directory of an AMD card that has a power cap, or "" */
static void amd_cap_dir(const char *dev, char *out, size_t cap)
{
    char base[400], path[400];
    struct dirent *e;
    DIR *d;
    out[0] = 0;
    if (snprintf(base, sizeof base, "%s/hwmon", dev) >= (int)sizeof base || !(d = opendir(base))) return;
    while ((e = readdir(d))) {
        if (strncmp(e->d_name, "hwmon", 5) != 0 || join3(path, sizeof path, base, e->d_name, "power1_cap") != 0 ||
            !writable(path))
            continue;
        if (snprintf(out, cap, "%s/%s", base, e->d_name) >= (int)cap) out[0] = 0;
        break;
    }
    closedir(d);
}

static void plan_amd(const char *drm, const char *card)
{
    char dev[400], path[460], hw[460], val[64];
    if (snprintf(dev, sizeof dev, "%s/%s/device", drm, card) >= (int)sizeof dev ||
        snprintf(path, sizeof path, "%s/vendor", dev) >= (int)sizeof path ||
        read_value(path, val, sizeof val) < 0 || strcmp(val, "0x1002") != 0)
        return;
    amd_cap_dir(dev, hw, sizeof hw);
    /* below 100 % the card stays free to clock up, but a card with no screen
     * and no power cap (an unused integrated GPU) can stay at its lowest level */
    int idle = !hw[0] && !card_has_screen(drm, card);
    if (snprintf(path, sizeof path, "%s/power_dpm_force_performance_level", dev) < (int)sizeof path)
        plan_add(path, level_pct >= LEVEL_MAX || idle ? "low" : "");
    if (!hw[0]) return;
    /* power cap in microwatts: N % of the way from the default to the
     * minimum (half the default when the card tells no minimum), never above
     * the current one */
    long def, lo, hi, cur, want;
    if (snprintf(path, sizeof path, "%s/power1_cap_default", hw) >= (int)sizeof path || (def = read_long(path)) <= 0)
        return;
    lo = snprintf(path, sizeof path, "%s/power1_cap_min", hw) < (int)sizeof path ? read_long(path) : -1;
    hi = snprintf(path, sizeof path, "%s/power1_cap_max", hw) < (int)sizeof path ? read_long(path) : -1;
    if (snprintf(path, sizeof path, "%s/power1_cap", hw) >= (int)sizeof path || base_value(path, val, sizeof val) < 0)
        return;
    cur = strtol(val, NULL, 10);
    want = toward(def, lo > 0 && lo < def ? lo : def / 2, level_pct);
    if (lo > 0 && want < lo) want = lo;
    if (hi > 0 && want > hi) want = hi;
    if (cur > 0 && want > cur) want = cur;
    snprintf(val, sizeof val, "%ld", want);
    plan_add(path, val);
}

/* energy preferences from the most to the least eager */
static int epp_rank(const char *v)
{
    static const char *const order[] = {"performance", "balance_performance", "balance_power", "power"};
    for (int i = 0; i < 4; i++)
        if (strcmp(v, order[i]) == 0) return i;
    return 1; /* "default" and anything unknown: about balance_performance */
}

/* Builds the list for level pct, in the order it must be applied (and
 * restored): governor before EPP, then the frequency limit. */
static void plan_cpu(int pct)
{
    char base[256], path[300], val[256];
    struct dirent **pol = NULL;
    level_pct = pct;
    if (sys_path(base, sizeof base, "/sys/devices/system/cpu/cpufreq") < 0) return;
    int np = scandir(base, &pol, policy_filter, versionsort);
    if (np < 0) np = 0;

    for (int i = 0; i < np; i++) {
        /* With an energy preference (amd-pstate, intel_pstate active) the
         * powersave governor still clocks up on demand. Without one
         * (acpi-cpufreq, passive modes) powersave pins the lowest clock, so
         * below 100 % schedutil is used there. */
        char gov[256], epp[300];
        int has_epp = join3(epp, sizeof epp, base, pol[i]->d_name, "energy_performance_preference") == 0 &&
                      access(epp, F_OK) == 0;
        if (join3(path, sizeof path, base, pol[i]->d_name, "scaling_available_governors") != 0 ||
            read_value(path, gov, sizeof gov) != 0 ||
            join3(path, sizeof path, base, pol[i]->d_name, "scaling_governor") != 0)
            continue;
        const char *want = "";
        if (has_word(gov, "powersave") && (has_epp || level_pct >= LEVEL_MAX))
            want = "powersave";
        else if (has_word(gov, "schedutil") && base_value(path, val, sizeof val) == 0 && strcmp(val, "performance") == 0)
            want = "schedutil"; /* performance would sit at the cap all the time */
        if (has_word(gov, "powersave") || has_word(gov, "schedutil")) plan_add(path, want);
    }
    for (int i = 0; i < np; i++) {
        /* with the performance governor the kernel lists only "performance"
         * as available, so the others can not be checked before the switch */
        static const char *const epp_for[] = {"balance_performance", "balance_power", "power"};
        const char *want = epp_for[level_pct <= 33 ? 0 : level_pct <= 66 ? 1 : 2];
        if (join3(path, sizeof path, base, pol[i]->d_name, "energy_performance_preference") != 0) continue;
        if (base_value(path, val, sizeof val) == 0 && epp_rank(val) >= epp_rank(want)) want = ""; /* already as low */
        plan_add(path, want);
    }
    /* Turbo/boost is left alone: the frequency limit below already keeps the
     * CPU under its turbo clocks, and power-profiles-daemon writes the
     * per-core boost files itself; a global boost=0 makes those writes fail. */
    for (int i = 0; i < np; i++) {
        long lo = -1, hi = -1, was = -1;
        char want[32];
        if (join3(path, sizeof path, base, pol[i]->d_name, "cpuinfo_min_freq") == 0) lo = read_long(path);
        if (join3(path, sizeof path, base, pol[i]->d_name, "cpuinfo_max_freq") == 0) hi = read_long(path);
        if (lo <= 0 || join3(path, sizeof path, base, pol[i]->d_name, "scaling_max_freq") != 0) continue;
        if (base_value(path, val, sizeof val) == 0) was = strtol(val, NULL, 10);
        long e = hi > lo ? toward(hi, lo, level_pct) : lo;
        if (e < lo) e = lo;
        if (was > 0 && was < e) e = was;
        snprintf(want, sizeof want, "%ld", e);
        plan_add(path, want);
    }
    for (int i = 0; i < np; i++) free(pol[i]);
    free(pol);

}

static void plan_gpu(int pct)
{
    char base[256];
    level_pct = pct;
    struct dirent **cards = NULL;
    if (sys_path(base, sizeof base, "/sys/class/drm") < 0) return;
    int nc = scandir(base, &cards, card_filter, versionsort);
    for (int i = 0; i < nc; i++) {
        plan_amd(base, cards[i]->d_name);
        free(cards[i]);
    }
    free(cards);
}

/* Only use the memory controller's own advertised steps. A GPU or fabric
 * devfreq device must never be mistaken for system RAM. */
static int memory_controller(const char *name)
{
    const char *suffix = strrchr(name, '.');
    if (suffix) name = suffix + 1;
    return !strcmp(name, "dmc") || !strcmp(name, "ddr") || !strcmp(name, "dram-controller");
}

static void plan_memory(int pct)
{
    char dir[256], path[340], table[4096], value[64];
    DIR *d;
    if (sys_path(dir, sizeof dir, "/sys/class/devfreq") || !(d = opendir(dir))) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!memory_controller(e->d_name) ||
            join3(path, sizeof path, dir, e->d_name, "min_freq")) continue;
        long floor = read_long(path);
        if (floor < 0 || join3(path, sizeof path, dir, e->d_name, "available_frequencies") ||
            read_value(path, table, sizeof table) || !*table || strlen(table) >= sizeof table - 1 ||
            join3(path, sizeof path, dir, e->d_name, "max_freq") ||
            base_value(path, value, sizeof value)) continue;
        char *end;
        long cap = strtol(value, &end, 10);
        if (end == value || *end || cap < 0) continue;
        long steps[256], lo = 0, hi = 0;
        int count = 0;
        char *s = table;
        while (*s && count < 256) {
            long f = strtol(s, &end, 10);
            if (end == s || f <= 0 || f > 10000000000L) break;
            s = end;
            while (*s == ' ' || *s == '\t') s++;
            if (f < floor || (cap && f > cap)) continue;
            if (!lo || f < lo) lo = f;
            if (f > hi) hi = f;
            steps[count++] = f;
        }
        if (*s || hi <= lo) continue;
        long target = toward(hi, lo, pct), want = lo;
        for (int i = 0; i < count; i++)
            if (steps[i] <= target && steps[i] > want) want = steps[i];
        snprintf(value, sizeof value, "%ld", want);
        plan_add(path, value);
    }
    closedir(d);
}

/* Bind all reads and writes to the same open controller directory. Kernel
 * names (nvme0, nvme1...) can change between boots and after hotplug. */
struct drive {
    level_t key;
    char name[32], model[128], serial[64], mode[16];
    int fd, duplicate;
};
static level_t saved_drive;
static int restore_on;

static int drive_attr(int fd, const char *attr, char *buf, size_t cap)
{
    int f = openat(fd, attr, O_RDONLY | O_CLOEXEC);
    if (f < 0) return -1;
    ssize_t n = read(f, buf, cap - 1);
    close(f);
    if (n <= 0 || n == (ssize_t)cap - 1) return -1;
    while (n && (buf[n-1] == ' ' || buf[n-1] == '\n')) n--;
    buf[n] = 0;
    return !n || strpbrk(buf, "\t\r\n") ? -1 : 0;
}

static level_t drive_key(const char *model, const char *serial)
{
    /* Compact model + serial identifier for systemd. Reject ambiguous keys
     * during enumeration. Do not put full serial numbers in unit names. */
    unsigned long long key = 14695981039346656037ULL;
    for (int i = 0; i < 2; i++) {
        const unsigned char *s = (const unsigned char *)(i ? serial : model);
        do { key = (key ^ *s) * 1099511628211ULL; } while (*s++);
    }
    return 100000000000LL + key % 900000000000ULL;
}

static int drives(level_t selected, struct drive *out, int list)
{
    struct drive all[64];
    int count = 0, available = 0;
    char dir[256];
    DIR *d;
    if (sys_path(dir, sizeof dir, "/sys/class/nvme") || !(d = opendir(dir))) return 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        const char *name = e->d_name;
        if (strncmp(name, "nvme", 4) || !name[4] || name[4 + strspn(name + 4, "0123456789")]) continue;
        if (count == 64) {
            while (count) close(all[--count].fd);
            closedir(d);
            return 0;
        }
        struct drive *disk = &all[count];
        int fd = openat(dirfd(d), name, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd < 0) continue;
        char v[64];
        struct stat st;
        if (strlen(name) >= sizeof disk->name ||
            drive_attr(fd, "transport", v, sizeof v) || strcmp(v, "pcie") ||
            drive_attr(fd, "model", disk->model, sizeof disk->model) ||
            drive_attr(fd, "serial", disk->serial, sizeof disk->serial) ||
            !disk->serial[strspn(disk->serial, "0 ")] ||
            drive_attr(fd, "device/power/runtime_status", v, sizeof v) ||
            (strcmp(v, "active") && strcmp(v, "suspended")) ||
            drive_attr(fd, "device/power/control", disk->mode, sizeof disk->mode) ||
            (strcmp(disk->mode, "on") && strcmp(disk->mode, "auto")) ||
            fstatat(fd, "device/power/control", &st, 0) || !(st.st_mode & S_IWUSR)) {
            close(fd);
            continue;
        }
        disk->fd = fd;
        strcpy(disk->name, name);
        disk->key = drive_key(disk->model, disk->serial);
        disk->duplicate = 0;
        for (int i = 0; i < count; i++)
            if (all[i].key == disk->key) all[i].duplicate = disk->duplicate = 1;
        count++;
    }
    closedir(d);
    for (int i = 0; i < count; i++) {
        struct drive *disk = &all[i];
        if (!disk->duplicate && (!selected || selected == disk->key)) {
            available++;
            if (list) {
                size_t n = strlen(disk->serial);
                printf("%lld\t%s\t%s\t%s\t%s\n", disk->key, disk->name, disk->model,
                       disk->serial + (n > 4 ? n - 4 : 0), disk->mode);
            }
            if (out && selected) { *out = *disk; continue; }
        }
        close(disk->fd);
    }
    return available;
}

static int drive_mode(struct drive *disk, const char *mode)
{
    if (!strcmp(disk->mode, mode)) return 0;
    int fd = openat(disk->fd, "device/power/control", O_WRONLY | O_TRUNC | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = write(fd, mode, strlen(mode));
    close(fd);
    return n == (ssize_t)strlen(mode) ? 0 : -1;
}

/* ------------------------------------------------------ motherboard fans */
/* Nuvoton nct67xx chips (most ASUS, MSI, ASRock and many Gigabyte boards).
 * Every fan that is spinning gets a quiet curve written into the chip itself
 * (Smart Fan IV mode) that follows the processor temperature. The chip runs
 * the curve with no program running, so a fan is never left slow while
 * something heats up: from 70 C it speeds up, from 80 C it is at 100 %. */
static const struct { int temp_c, pct; } eco_curve[5] = {{25, 35}, {55, 35}, {70, 60}, {80, 100}, {90, 100}};
#define MAX_FANS 16
static char fan_pwm[MAX_FANS][256];
static int fan_skipped[MAX_FANS];
static int nfans;

static int hwmon_filter(const struct dirent *d) { return strncmp(d->d_name, "hwmon", 5) == 0; }

/* the chip's temperature input that reads the processor, 0 if none */
static int cpu_temp_input(const char *hw)
{
    char path[300], val[64];
    for (int t = 1; t <= 32; t++) {
        if (snprintf(path, sizeof path, "%s/temp%d_label", hw, t) >= (int)sizeof path) return 0;
        /* AMD shows the processor as SMBUSMASTER 0 (TSI), Intel as PECI Agent 0 */
        if (read_value(path, val, sizeof val) == 0 &&
            (strcmp(val, "SMBUSMASTER 0") == 0 || strcmp(val, "PECI Agent 0") == 0))
            return t;
    }
    return 0;
}

static void plan_fans(void)
{
    char base[256], hw[300], path[320], val[64];
    struct dirent **list = NULL;
    nfans = 0;
    if (sys_path(base, sizeof base, "/sys/class/hwmon") < 0) return;
    int n = scandir(base, &list, hwmon_filter, versionsort);
    for (int i = 0; i < n; i++) {
        int bad = snprintf(hw, sizeof hw, "%s/%s", base, list[i]->d_name) >= (int)sizeof hw;
        free(list[i]);
        bad |= snprintf(path, sizeof path, "%s/name", hw) >= (int)sizeof path;
        if (bad || read_value(path, val, sizeof val) < 0 || strncmp(val, "nct67", 5) != 0) continue;
        int src = cpu_temp_input(hw);
        if (!src) {
            if (!probing) printf("fans on %s: no processor temperature input, left alone\n", val);
            continue;
        }
        for (int c = 1; c <= 7 && nfans < MAX_FANS; c++) {
            /* every file of the channel must be there, or the channel is skipped */
            static const char *const parts[] = {"_enable", "", "_temp_sel", "_auto_point1_temp", "_auto_point1_pwm",
                                                "_auto_point2_temp", "_auto_point2_pwm", "_auto_point3_temp",
                                                "_auto_point3_pwm", "_auto_point4_temp", "_auto_point4_pwm",
                                                "_auto_point5_temp", "_auto_point5_pwm"};
            char pwm[280], files[13][300], eco[13][16];
            int ok = 1;
            if (snprintf(pwm, sizeof pwm, "%s/pwm%d", hw, c) >= (int)sizeof pwm ||
                snprintf(path, sizeof path, "%s/fan%d_input", hw, c) >= (int)sizeof path ||
                read_value(path, val, sizeof val) < 0 || atoi(val) <= 0)
                continue; /* no fan spinning here */
            for (int k = 0; k < 13; k++) {
                char cur[128];
                if (snprintf(files[k], sizeof files[k], "%s%s", pwm, parts[k]) >= (int)sizeof files[k] ||
                    !writable(files[k]) || read_value(files[k], cur, sizeof cur) < 0)
                    ok = 0;
            }
            if (!ok || strlen(pwm) >= sizeof fan_pwm[0]) continue;
            snprintf(eco[0], sizeof eco[0], "1");   /* manual first, so the fan is never without a command */
            snprintf(eco[1], sizeof eco[1], "255"); /* at 100 % while the curve is written */
            snprintf(eco[2], sizeof eco[2], "%d", src);
            for (int k = 0; k < 5; k++) {
                snprintf(eco[3 + 2 * k], sizeof eco[0], "%d", eco_curve[k].temp_c * 1000);
                snprintf(eco[4 + 2 * k], sizeof eco[0], "%d", (eco_curve[k].pct * 255 + 50) / 100);
            }
            /* the same quiet curve at every level */
            int first = nplan;
            for (int k = 0; k < 13; k++) plan_add(files[k], eco[k]);
            plan_add(files[0], "5"); /* 5 = Smart Fan IV, the curve runs inside the chip */
            if (nplan != first + 14) { /* a file went away: do not write half a channel */
                nplan = first;
                continue;
            }
            for (int k = first; k < nplan; k++) {
                plan[k].grp = nfans + 1;
                plan[k].steady = k - first >= 2; /* not the manual 100 % used while writing */
            }
            fan_skipped[nfans] = 0;
            snprintf(fan_pwm[nfans++], sizeof fan_pwm[0], "%s", pwm);
        }
    }
    free(list);
}

/* A chip that did not take the curve gets its fan back at 100 %. */
static void check_fans(void)
{
    for (int i = 0; i < nfans; i++) {
        char path[300], val[16];
        const char *name = strrchr(fan_pwm[i], '/') + 1;
        if (fan_skipped[i]) continue;
        if (snprintf(path, sizeof path, "%s_enable", fan_pwm[i]) >= (int)sizeof path) continue;
        if (read_value(path, val, sizeof val) == 0 && strcmp(val, "5") == 0) {
            printf("fan %s: quiet curve on the processor temperature\n", name);
            continue;
        }
        write_value(path, "1");
        write_value(fan_pwm[i], "255");
        printf("fan %s: the chip did not take the curve, left at 100%%\n", name);
        failures++;
    }
}

/* -------------------------------------------------------------- NVIDIA */
typedef int nvret;
typedef void *nvdev;
static struct {
    void *lib;
    nvret (*init)(void);
    nvret (*shutdown)(void);
    const char *(*error)(nvret);
    nvret (*count)(unsigned *);
    nvret (*handle)(unsigned, nvdev *);
    nvret (*pl_get)(nvdev, unsigned *);
    nvret (*pl_range)(nvdev, unsigned *, unsigned *);
    nvret (*pl_set)(nvdev, unsigned);
    nvret (*pl_default)(nvdev, unsigned *); /* optional */
    nvret (*mem_clocks)(nvdev, unsigned *, unsigned *);
    nvret (*gr_clocks)(nvdev, unsigned, unsigned *, unsigned *);
    nvret (*lock_gr)(nvdev, unsigned, unsigned);
    nvret (*reset_gr)(nvdev);
    nvret (*lock_mem)(nvdev, unsigned, unsigned);
    nvret (*reset_mem)(nvdev);
} nv;
static int nv_active, nv_pending;
enum { NV_POWER = 1, NV_MEMORY = 2, NV_GRAPHICS = 4 };
static unsigned nv_changed[MAX_GPUS];

static int nv_open(void)
{
    if (no_nvml) return 0;
    nv.lib = dlopen("libnvidia-ml.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!nv.lib) return 0;
#define SYM(field, name) if (!(*(void **)&nv.field = dlsym(nv.lib, name))) goto fail
    SYM(init, "nvmlInit_v2");
    SYM(shutdown, "nvmlShutdown");
    SYM(error, "nvmlErrorString");
    SYM(count, "nvmlDeviceGetCount_v2");
    SYM(handle, "nvmlDeviceGetHandleByIndex_v2");
    SYM(pl_get, "nvmlDeviceGetPowerManagementLimit");
    SYM(pl_range, "nvmlDeviceGetPowerManagementLimitConstraints");
    SYM(pl_set, "nvmlDeviceSetPowerManagementLimit");
    SYM(mem_clocks, "nvmlDeviceGetSupportedMemoryClocks");
    SYM(gr_clocks, "nvmlDeviceGetSupportedGraphicsClocks");
    SYM(lock_gr, "nvmlDeviceSetGpuLockedClocks");
    SYM(reset_gr, "nvmlDeviceResetGpuLockedClocks");
    SYM(lock_mem, "nvmlDeviceSetMemoryLockedClocks");
    SYM(reset_mem, "nvmlDeviceResetMemoryLockedClocks");
#undef SYM
    *(void **)&nv.pl_default = dlsym(nv.lib, "nvmlDeviceGetPowerManagementDefaultLimit");
    if (nv.init() != 0) goto fail;
    return 1;
fail:
    dlclose(nv.lib);
    nv.lib = NULL;
    return 0;
}

static void nv_close(void)
{
    if (!nv.lib) return;
    nv.shutdown();
    dlclose(nv.lib);
    nv.lib = NULL;
}

static unsigned nv_count(void)
{
    unsigned n = 0;
    if (!nv.lib || nv.count(&n) != 0) return 0;
    return n > MAX_GPUS ? MAX_GPUS : n;
}

static void nv_check(const char *what, unsigned i, nvret r)
{
    if (r == 0) return;
    printf("nvidia gpu%u: %s failed: %s\n", i, what, nv.error(r));
    failures++;
}

static unsigned min_of(const unsigned *v, unsigned n)
{
    unsigned m = 0;
    for (unsigned i = 0; i < n; i++)
        if (v[i] && (!m || v[i] < m)) m = v[i];
    return m;
}

/* The clock pct % of the way from the highest to the lowest one, rounded up
 * to the next clock the card has, so a level never cuts more than it says. */
static unsigned clock_toward(const unsigned *v, unsigned n, int pct)
{
    unsigned hi = 0, lo = min_of(v, n), best = 0;
    for (unsigned i = 0; i < n; i++)
        if (v[i] > hi) hi = v[i];
    long target = toward(hi, lo, pct);
    for (unsigned i = 0; i < n; i++)
        if (v[i] && (long)v[i] >= target && (!best || v[i] < best)) best = v[i];
    return best ? best : hi;
}

static void nv_save(void)
{
    for (unsigned i = 0; i < nv_count(); i++) {
        nvdev d;
        if (nv.handle(i, &d) != 0) continue;
        if (nv.pl_get(d, &nv_saved_mw[i]) == 0) nv_saved[i] = 1;
        nv_active = 1;
    }
}

static void nv_result(const char *what, unsigned i, nvret r, unsigned field)
{
    if (!r) nv_changed[i] |= field;
    else nv_check(what, i, r);
}

static void nv_level(int pct)
{
    for (unsigned i = 0; i < nv_count(); i++) {
        nvdev d;
        unsigned lo = 0, hi = 0, def = 0, mem[64], gr[512], nm = 64, ng = 512;
        if (nv.handle(i, &d) != 0) continue;
        if (nv_saved[i] && nv.pl_range(d, &lo, &hi) == 0 && lo) {
            unsigned want = lo;
            if (pct < LEVEL_MAX) {
                if (!(nv.pl_default && nv.pl_default(d, &def) == 0 && def)) def = hi;
                if (def > lo) want = (unsigned)toward(def, lo, pct);
                if (want < lo) want = lo;
                if (hi && want > hi) want = hi;
                if (nv_saved[i] && nv_saved_mw[i] >= lo && nv_saved_mw[i] < want) want = nv_saved_mw[i];
            }
            nv_result("power limit", i, nv.pl_set(d, want), NV_POWER);
            printf("nvidia gpu%u: power limit %u W\n", i, want / 1000);
        }
        if (nv.mem_clocks(d, &nm, mem) == 0 && nm) {
            unsigned mlo = min_of(mem, nm), mhi = pct < LEVEL_MAX ? clock_toward(mem, nm, pct) : mlo;
            nv_result("memory clock lock", i, nv.lock_mem(d, mlo, mhi), NV_MEMORY);
            if (nv.gr_clocks(d, mhi, &ng, gr) == 0 && ng) {
                unsigned glo = min_of(gr, ng), ghi = pct < LEVEL_MAX ? clock_toward(gr, ng, pct) : glo;
                nv_result("graphics clock lock", i, nv.lock_gr(d, glo, ghi), NV_GRAPHICS);
                if (pct < LEVEL_MAX)
                    printf("nvidia gpu%u: graphics clock %u to %u MHz, memory %u to %u MHz\n", i, glo, ghi, mlo, mhi);
                else
                    printf("nvidia gpu%u: clocks locked at %u MHz graphics, %u MHz memory\n", i, glo, mlo);
            }
        }
    }
}

static void nv_restore(void)
{
    for (unsigned i = 0; i < nv_count(); i++) {
        nvdev d;
        if (nv.handle(i, &d) != 0) continue;
        if (nv_changed[i] & NV_GRAPHICS) nv_check("graphics clock reset", i, nv.reset_gr(d));
        if (nv_changed[i] & NV_MEMORY) nv_check("memory clock reset", i, nv.reset_mem(d));
        if (nv_saved[i] && (nv_changed[i] & NV_POWER)) {
            nv_check("power limit", i, nv.pl_set(d, nv_saved_mw[i]));
            printf("nvidia gpu%u: clocks unlocked, power limit back to %u W\n", i, nv_saved_mw[i] / 1000);
        }
    }
}

/* --------------------------------------------------------------- state */
static char state_path[300], tmp_path[310], level_path[300];

static int state_exists(void) { return access(state_path, F_OK) == 0; }

static int save_state(void)
{
    mkdir(rundir, 0755);
    FILE *f = fopen(tmp_path, "we");
    if (!f) {
        printf("cannot write %s: %s\n", tmp_path, strerror(errno));
        return -1;
    }
    fchmod(fileno(f), 0644);
    fprintf(f, "# maxeco saved settings, restored by: maxeco-helper off\n");
    for (int i = 0; i < nitems; i++)
        fprintf(f, "file\t%s\t%s\n", items[i].path, items[i].value);
    if (saved_drive) fprintf(f, "drive\t%lld\t%d\n", saved_drive, restore_on);
    if (nv_active) {
        fprintf(f, "nvactive\t0\t1\n");
        /* A process interruption during NVML writes leaves the conservative
         * 1.4 restore policy until the completed mask is committed. */
        if (!nv_pending) {
            for (unsigned i = 0; i < MAX_GPUS; i++)
                fprintf(f, "nvchanged\t%u\t%u\n", i, nv_changed[i]);
        }
    }
    for (unsigned i = 0; i < MAX_GPUS; i++)
        if (nv_saved[i]) fprintf(f, "nvidia\t%u\t%u\n", i, nv_saved_mw[i]);
    if (fclose(f) != 0 || rename(tmp_path, state_path) != 0) {
        printf("cannot write %s: %s\n", state_path, strerror(errno));
        unlink(tmp_path);
        return -1;
    }
    return 0;
}

static int safe_path(const char *p)
{
    char want[300];
    snprintf(want, sizeof want, "%s/sys/", sysroot);
    return strncmp(p, want, strlen(want)) == 0 && !strstr(p, "/../") && !strchr(p, '\t');
}

static int load_state(void)
{
    FILE *f = fopen(state_path, "re");
    char line[512];
    if (!f) return -1;
    nitems = nv_active = 0;
    memset(nv_saved, 0, sizeof nv_saved);
    int legacy_nv = 1;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        char *a = strchr(line, '\t'), *b = a ? strchr(a + 1, '\t') : NULL;
        if (!a || !b) continue;
        *a++ = 0, *b++ = 0;
        if (strcmp(line, "file") == 0 && nitems < MAX_ITEMS && safe_path(a) && !strstr(a, "/class/nvme/")) {
            snprintf(items[nitems].path, sizeof items[nitems].path, "%s", a);
            snprintf(items[nitems].value, sizeof items[nitems].value, "%s", b);
            nitems++;
        } else if (!strcmp(line, "drive")) {
            saved_drive = strtoll(a, NULL, 10);
            restore_on = !strcmp(b, "1");
        } else if (strcmp(line, "nvidia") == 0) {
            unsigned i = (unsigned)strtoul(a, NULL, 10);
            if (i < MAX_GPUS) nv_active = nv_saved[i] = 1, nv_saved_mw[i] = (unsigned)strtoul(b, NULL, 10);
        } else if (!strcmp(line, "nvchanged")) {
            unsigned i = (unsigned)strtoul(a, NULL, 10);
            if (i < MAX_GPUS) nv_changed[i] = (unsigned)strtoul(b, NULL, 10);
            legacy_nv = 0;
        } else if (!strcmp(line, "nvactive") || !strcmp(line, "nvfan")) {
            nv_active = 1;
        }
    }
    fclose(f);
    /* 1.4 tried all three settings without recording individual results. */
    if (nv_active && legacy_nv)
        for (int i = 0; i < MAX_GPUS; i++) nv_changed[i] = NV_POWER | NV_GRAPHICS | NV_MEMORY;
    return 0;
}

/* --------------------------------------------------------------- level */
/* "50", or the names of MaxEco 1.3 and older; -1 when it is none of them */
static level_t parse_level(const char *v)
{
    char *end;
    if (*v == 'c') return parse_profile(v);
    if (strcmp(v, "eco") == 0) return LEVEL_ECO;
    if (strcmp(v, "max") == 0) return LEVEL_MAX;
    if (*v < '0' || *v > '9' || strlen(v) > 3) return -1;
    long n = strtol(v, &end, 10);
    return *end || n < 1 || n > 100 ? -1 : (int)n;
}

static level_t read_level(void)
{
    char v[32];
    level_t n;
    if (read_value(level_path, v, sizeof v) != 0) return LEVEL_MAX; /* MaxEco 1.1 */
    if ((n = parse_level(v)) > 0) return n;
    return -1; /* malformed data must never become maximum savings */
}

static int write_level(level_t level)
{
    char tmp[320];
    snprintf(tmp, sizeof tmp, "%s.tmp", level_path);
    FILE *f = fopen(tmp, "we");
    if (!f) return -1;
    fchmod(fileno(f), 0644);
    char text[32];
    format_profile(text, level);
    fprintf(f, "%s\n", text);
    if (fclose(f) != 0 || rename(tmp, level_path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------ commands */
/* fan channel already running the curve of this level: nothing to write */
static int group_in_place(int from, int to)
{
    for (int i = from; i < to; i++) {
        char cur[128];
        if (plan[i].steady && (read_value(plan[i].path, cur, sizeof cur) < 0 || strcmp(cur, plan[i].val) != 0))
            return 0;
    }
    return 1;
}

static void apply_plan(void)
{
    int ok = 0, same = 0, bad = 0;
    for (int i = 0; i < nplan;) {
        int end = i + 1;
        if (plan[i].grp) {
            int unsaved = 0;
            while (end < nplan && plan[end].grp == plan[i].grp) end++;
            for (int k = i; k < end; k++) unsaved |= !saved_value(plan[k].path);
            if (unsaved) { /* not in the saved settings (a fan that started later): "off" could not undo it */
                fan_skipped[plan[i].grp - 1] = 1;
                i = end;
                continue;
            }
            if (group_in_place(i, end)) {
                same += end - i;
                i = end;
                continue;
            }
        }
        for (; i < end; i++) {
            const char *orig = saved_value(plan[i].path), *want = plan[i].val[0] ? plan[i].val : orig;
            char cur[128];
            if (!orig) continue; /* only what "off" can put back */
            if (!plan[i].grp && read_value(plan[i].path, cur, sizeof cur) == 0 && strcmp(cur, want) == 0) {
                same++;
            } else if (write_value(plan[i].path, want) == 0) {
                ok++;
            } else {
                bad++;
                failures++;
                printf("cannot set %s to %s: %s\n", plan[i].path, want, strerror(errno));
            }
        }
    }
    printf("settings applied: %d, already set: %d, failed: %d\n", ok, same, bad);
}

static int component_of(const char *path)
{
    const char *rel = path + strlen(sysroot);
    if (strstr(rel, "/class/drm/")) return GPU;
    if (strstr(rel, "/class/devfreq/")) return DDR;
    if (strstr(rel, "/class/nvme/")) return NVME;
    if (strstr(rel, "/class/hwmon/")) return FANS;
    return CPU;
}

static void build_plan(struct profile p)
{
    nplan = nfans = 0;
    if (p.v[CPU]) plan_cpu(p.v[CPU]);
    if (p.v[GPU]) plan_gpu(p.v[GPU]);
    if (p.v[DDR]) plan_memory(p.v[DDR]);

    if (p.v[FANS]) plan_fans();
}

static int capabilities(void)
{
    probing = 1;
    for (int i = 0; i < COMPONENTS; i++) {
        struct profile p = {{0}};
        p.v[i] = i < NVME ? 100 : 1;
        build_plan(p);
        int supported = i == NVME ? drives(0, NULL, 0) > 0 : nplan > 0;
        if (i == GPU && !supported && nv_open()) {
            supported = nv_count() > 0;
            nv_close();
        }
        printf("%d\n", supported);
    }
    return 0;
}

/* A component gets a fresh baseline each time it is enabled. Freeze its
 * set of files until disabled, including the two writes to each fan mode. */
static int snapshot(void)
{
    int seen[COMPONENTS] = {0};
    for (int i = 0; i < nitems; i++) seen[component_of(items[i].path)] = 1;
    for (int i = 0; i < nplan; i++) {
        if (seen[component_of(plan[i].path)]) continue;
        if (nitems >= MAX_ITEMS) return -1;
        struct item *item = &items[nitems++];
        strcpy(item->path, plan[i].path);
        if (read_value(item->path, item->value, sizeof item->value)) return -1;
    }
    if (nv.lib && !nv_active) nv_save();
    return save_state();
}

/* Restore only components leaving the profile. Drop their snapshots so
 * a later Off cannot overwrite changes by other tools while disabled. */
static int release_unused(struct profile keep)
{
    int before = failures, count = 0;
    if (saved_drive && keep.v[NVME] != saved_drive) {
        struct drive prev;
        if (restore_on && drives(saved_drive, &prev, 0)) {
            if (drive_mode(&prev, "on")) failures++;
            close(prev.fd);
        }
        saved_drive = 0;
    }
    if (!keep.v[GPU] && nv_active) {
        if (!nv.lib) failures++;
        else nv_restore();
        nv_close();
        nv_active = 0;
        memset(nv_changed, 0, sizeof nv_changed);
        memset(nv_saved, 0, sizeof nv_saved);
    }
    for (int i = 0; i < nitems; i++) {
        struct item *it = &items[i];
        if (keep.v[component_of(it->path)]) {
            items[count++] = *it;
        } else if (write_value(it->path, it->value) && errno != ENOENT && errno != ENODEV) {
            printf("cannot restore %s: %s\n", it->path, strerror(errno));
            failures++;
        }
    }
    nitems = count;
    return failures == before ? 0 : -1;
}

/* PC Panel restores the chip in ExecStopPost. Wait for that before
 * snapshotting, and finish restoring the chip before restarting the daemon.
 * All transitions (including resume) run under the helper's existing lock. */
static const char *systemctl = "/usr/bin/systemctl";
static char panel_path[300];

static int panel_command(const char *verb)
{
    if (!systemctl) return 4; /* unprivileged tests without a fake controller */
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (!pid) {
        execl(systemctl, systemctl, "--no-ask-password", "--quiet", verb,
              "pc-panel-fand.service", (char *)NULL);
        _exit(127);
    }
    int status;
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static int restore_panel(void)
{
    char prior[8];
    if (read_value(panel_path, prior, sizeof prior))
        return errno == ENOENT ? 0 : -1;
    if (!strcmp(prior, "active")) {
        int rc = panel_command("is-active");
        /* Do nothing if already running or uninstalled during this session. */
        if (rc != 0 && rc != 4 && (rc != 3 || panel_command("start"))) {
            fprintf(stderr, "cannot restart pc-panel-fand.service\n");
            return -1; /* keep the marker for off/prepare to retry */
        }
    }
    return unlink(panel_path);
}

/* Remember the initial state just once, even if the daemon reappears on
 * resume. The marker also covers interruptions before the first snapshot. */
static int pause_panel(void)
{
    int rc = panel_command("is-active");
    if (rc == 4) return 0; /* not installed */
    if (rc != 0 && rc != 3) {
        fprintf(stderr, "cannot check pc-panel-fand.service\n");
        return -1;
    }
    int fd = open(panel_path, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
    int fresh = fd >= 0;
    if (fresh) {
        const char *prior = rc == 0 ? "active" : "off";
        ssize_t n = write(fd, prior, strlen(prior));
        if (close(fd) || n != (ssize_t)strlen(prior)) {
            unlink(panel_path);
            return -1;
        }
    } else if (errno != EEXIST) return -1;
    if (rc == 0 && panel_command("stop")) {
        fprintf(stderr, "cannot pause pc-panel-fand.service\n");
        if (fresh) restore_panel();
        return -1;
    }
    return fresh;
}

static int cmd_save(void)
{
    if (state_exists()) return 0;
    build_plan(unpack_profile(100));
    nv_open();
    int r = snapshot();
    nv_close();
    return r != 0;
}

static void print_level(level_t level)
{
    char text[32];
    format_profile(text, level);
    printf("level: %s%s\n", text, level > 100 ? "" : " %");
}

static int cmd_level(level_t level)
{
    if (level <= 0) return 1;
    struct profile p = unpack_profile(level);
    if (state_exists() && load_state() < 0) return 1;
    if (p.v[GPU] || nv_active) nv_open();
    build_plan(p);
    struct drive disk = {0};
    if (level > LEVEL_MAX) {
        int found[COMPONENTS] = {0};
        for (int i = 0; i < nplan; i++)
            if (plan[i].val[0]) found[component_of(plan[i].path)] = 1;
        if (p.v[NVME]) found[NVME] = drives(p.v[NVME], &disk, 0);
        if (p.v[GPU] && nv_count()) found[GPU] = 1;
        for (int i = 0; i < COMPONENTS; i++) {
            if (p.v[i] && !found[i]) {
                printf("no compatible limit for component %d at this level\n", i);
                return 1;
            }
        }
    }
    int paused = nfans ? pause_panel() : 0;
    if (paused < 0) return 1;
    if (release_unused(p)) {
        if (paused) restore_panel();
        return 1;
    }
    if (disk.key && !saved_drive) {
        saved_drive = disk.key;
        restore_on = !strcmp(disk.mode, "on");
    }
    nv_pending = p.v[GPU] && nv.lib;
    if (snapshot() || write_level(level)) {
        if (paused) restore_panel();
        return 1;
    }
    if (!p.v[FANS] && restore_panel()) failures++;
    if (disk.key) {
        if (drive_mode(&disk, "auto")) failures++;
        close(disk.fd);
    }
    apply_plan();
    check_fans();
    if (p.v[GPU] && nv_active && nv.lib) {
        nv_level(p.v[GPU]);
        nv_pending = 0;
        if (save_state()) return 1;
    }
    nv_close();
    print_level(level);
    return failures ? 1 : 0;
}

static int cmd_off(void)
{
    if (load_state() < 0) {
        if (state_exists()) return 1;
        unlink(level_path);
        if (restore_panel()) return 1;
        printf("MaxEco is not on, nothing to restore\n");
        return 0;
    }
    if (nv_active) nv_open();
    struct profile off = {{0}};
    int r = release_unused(off);
    nv_close();
    if (r) return 1;
    unlink(level_path);
    unlink(state_path);
    return restore_panel() != 0;
}

static int cmd_status(void)
{
    FILE *f = fopen(state_path, "re");
    if (!f) {
        printf("level: 0 %% (Normal)\n");
        return 0;
    }
    level_t current = read_level();
    if (current > 0) print_level(current);
    else puts("invalid saved profile");
    puts("saved settings:");
    char line[512];
    while (fgets(line, sizeof line, f))
        if (line[0] != '#') fputs(line, stdout);
    fclose(f);
    return 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (getuid() != 0) { /* test hooks for unprivileged runs against a fake tree */
        const char *v;
        if ((v = getenv("MAXECO_SYSROOT"))) sysroot = v;
        if ((v = getenv("MAXECO_RUNDIR"))) rundir = v;
        systemctl = getenv("MAXECO_SYSTEMCTL");
        no_nvml = getenv("MAXECO_NO_NVML") != NULL;
    }
    snprintf(panel_path, sizeof panel_path, "%s/pc-panel-fand", rundir);
    snprintf(state_path, sizeof state_path, "%s/state", rundir);
    snprintf(tmp_path, sizeof tmp_path, "%s/state.tmp", rundir);
    snprintf(level_path, sizeof level_path, "%s/level", rundir);
    const char *cmd = argc > 1 ? argv[1] : "", *arg = argc > 2 ? argv[2] : "";
    if (!strcmp(cmd, "drives")) { drives(0, NULL, 1); return 0; }
    if (!strcmp(cmd, "capabilities")) {
        if (state_exists()) load_state();
        return capabilities();
    }
    if (strcmp(cmd, "status") != 0) { /* one change at a time */
        char lock[310];
        snprintf(lock, sizeof lock, "%s/lock", rundir);
        mkdir(rundir, 0755);
        int fd = open(lock, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (fd < 0 || flock(fd, LOCK_EX) < 0) return 1;
    }
    /* A previous failed stop may have left a snapshot to restore. */
    if (!strcmp(cmd, "prepare")) return state_exists() ? cmd_off() : restore_panel() != 0;
    if (strcmp(cmd, "save") == 0) return cmd_save();
    if (strcmp(cmd, "level") == 0 && argc == 3 && parse_level(arg) > 0) return cmd_level(parse_level(arg));
    if (strcmp(cmd, "on") == 0) return cmd_level(LEVEL_MAX);
    if (strcmp(cmd, "resume") == 0) return state_exists() ? cmd_level(read_level()) : 0;
    if (strcmp(cmd, "off") == 0) return cmd_off();
    if (strcmp(cmd, "status") == 0) return cmd_status();
    fprintf(stderr, "usage: maxeco-helper save | capabilities | level 1..100 or cCPU.GPU.DDR.NVME.FANS | off | resume | status\n");
    return 2;
}
