/* Loaded only inside the unprivileged helper test. */
#include <stdio.h>
#include <stdlib.h>

static int record(const char *action, unsigned value)
{
    FILE *f = fopen(getenv("FAKE_NV_LOG"), "a");
    if (!f) return 1;
    fprintf(f, "%s %u\n", action, value);
    fclose(f);
    return 0;
}
int nvmlInit_v2(void) { return record("init", 0); }
int nvmlShutdown(void) { return 0; }
const char *nvmlErrorString(int e) { return "test driver rejected setting"; }
int nvmlDeviceGetCount_v2(unsigned *n) { *n = 1; return 0; }
int nvmlDeviceGetHandleByIndex_v2(unsigned index, void **gpu) { *gpu = NULL; return index; }
int nvmlDeviceGetPowerManagementLimit(void *gpu, unsigned *mw) { *mw = 190000; return 0; }
int nvmlDeviceGetPowerManagementLimitConstraints(void *gpu, unsigned *lo, unsigned *hi)
{ *lo = 100000; *hi = 200000; return 0; }
int nvmlDeviceSetPowerManagementLimit(void *gpu, unsigned mw) { return record("limit", mw); }
int nvmlDeviceGetSupportedMemoryClocks(void *gpu, unsigned *n, unsigned *v)
{ *n = 2; v[0] = 6000; v[1] = 400; return 0; }
int nvmlDeviceGetSupportedGraphicsClocks(void *gpu, unsigned mem, unsigned *n, unsigned *v)
{ *n = 2; v[0] = 1800; v[1] = 300; return 0; }
int nvmlDeviceSetGpuLockedClocks(void *gpu, unsigned lo, unsigned hi) { return record("gpu", hi); }
int nvmlDeviceSetMemoryLockedClocks(void *gpu, unsigned lo, unsigned hi)
{ return getenv("FAKE_NO_MEM") ? 3 : record("mem", hi); }
int nvmlDeviceResetGpuLockedClocks(void *gpu) { return record("reset_gpu", 0); }
int nvmlDeviceResetMemoryLockedClocks(void *gpu) { return record("reset_mem", 0); }
