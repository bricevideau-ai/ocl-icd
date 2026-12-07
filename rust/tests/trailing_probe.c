/* trailing_probe.c -- other half of the trailing-arg gate.
 *
 * Links against the built libOpenCL, drives the six wide entry points against
 * the record ICD with unique sentinels, then diffs EVERY recorded argument
 * against what was sent. Against the old 10-register trampoline the args past
 * the 10th are unwritten-stack garbage and this FAILS; against the typed slot
 * calls it must PASS. The first-ten args are checked too, so an argument-order
 * regression in the typed calls cannot slip through either.
 *
 * Self-contained on purpose: explicit prototypes for everything used
 * (implicit declarations truncate pointers -- learned the hard way once).
 * Exit codes: 0 = PASS, 1 = argument mismatch, 2 = setup/environment failure.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

typedef int cl_int;
typedef unsigned int cl_uint;
typedef unsigned int cl_bool;
typedef intptr_t cl_context_properties;
typedef uint64_t cl_map_flags;
typedef uint64_t cl_command_queue_properties;
typedef void *cl_platform_id;
typedef void *cl_device_id;
typedef void *cl_context;
typedef void *cl_command_queue;
typedef void *cl_mem;
typedef void *cl_event;

extern cl_int clGetPlatformIDs(cl_uint num_entries, cl_platform_id *platforms,
                               cl_uint *num_platforms);
extern cl_context clCreateContext(const cl_context_properties *props, cl_uint n,
                                  const cl_device_id *devs, void *cb, void *ud,
                                  cl_int *err);
extern cl_command_queue clCreateCommandQueue(cl_context ctx, cl_device_id dev,
                                             cl_command_queue_properties props,
                                             cl_int *err);
extern cl_int clEnqueueReadImage(cl_command_queue, cl_mem, cl_bool,
                                 const size_t *, const size_t *, size_t, size_t,
                                 void *, cl_uint, const cl_event *, cl_event *);
extern cl_int clEnqueueWriteImage(cl_command_queue, cl_mem, cl_bool,
                                  const size_t *, const size_t *, size_t, size_t,
                                  const void *, cl_uint, const cl_event *, cl_event *);
extern void *clEnqueueMapImage(cl_command_queue, cl_mem, cl_bool, cl_map_flags,
                               const size_t *, const size_t *, size_t *, size_t *,
                               cl_uint, const cl_event *, cl_event *, cl_int *);
extern cl_int clEnqueueReadBufferRect(cl_command_queue, cl_mem, cl_bool,
                                      const size_t *, const size_t *, const size_t *,
                                      size_t, size_t, size_t, size_t, void *,
                                      cl_uint, const cl_event *, cl_event *);
extern cl_int clEnqueueWriteBufferRect(cl_command_queue, cl_mem, cl_bool,
                                       const size_t *, const size_t *, const size_t *,
                                       size_t, size_t, size_t, size_t, const void *,
                                       cl_uint, const cl_event *, cl_event *);
extern cl_int clEnqueueCopyBufferRect(cl_command_queue, cl_mem, cl_mem,
                                      const size_t *, const size_t *, const size_t *,
                                      size_t, size_t, size_t, size_t,
                                      cl_uint, const cl_event *, cl_event *);

#define CL_CONTEXT_PLATFORM 0x1084

/* Sentinels: unique, non-zero, individually identifiable. */
#define MEM_IMG  ((cl_mem)(uintptr_t)0xAAAA000011112222ULL)
#define MEM_IMG2 ((cl_mem)(uintptr_t)0xAAAA000055556666ULL)
#define MEM_SRC  ((cl_mem)(uintptr_t)0xBBBB000077778888ULL)
#define MEM_DST  ((cl_mem)(uintptr_t)0xBBBB00009999AAAAULL)
#define MEM_RBR  ((cl_mem)(uintptr_t)0xCCCC000012123434ULL)
#define MEM_WBR  ((cl_mem)(uintptr_t)0xCCCC000056567878ULL)
#define MEM_MAP  ((cl_mem)(uintptr_t)0xCCCC00009A9ABCBCULL)
#define DATA_PTR ((void *)(uintptr_t)0xDEADBEEFCAFE1234ULL)
#define WL_SENT  ((const cl_event *)(uintptr_t)0x0123456789ABCDEFULL)
#define NE_VAL   0x5151u
#define RP_VAL   ((size_t)0x1000)
#define SP_VAL   ((size_t)0x2000)
#define HRP_VAL  ((size_t)0x3000)
#define HSP_VAL  ((size_t)0x4000)
#define FLAGS_VAL 0x1FULL
#define MAP_RET  ((void *)(uintptr_t)0xFEEDFACEDEADBEEFULL)

static int failures = 0;

/* Locate the line whose first token is `tag`; copy it to `out`. */
static int find_tag_line(const char *path, const char *tag, char *out, size_t outsz)
{
    FILE *f = fopen(path, "r");
    char line[1024];
    int found = 0;
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        size_t tl = strlen(tag);
        if (!strncmp(line, tag, tl) && line[tl] == ' ') {
            snprintf(out, outsz, "%s", line);
            found = 1;
            break;
        }
    }
    fclose(f);
    return found;
}

/* Token-level key=value check (no substring traps: "sp=" never matches "bsp=").
 * Prints the recorded value on mismatch. Returns 1 on match. */
static int check_kv(const char *tag, const char *line, const char *key,
                    const char *expect)
{
    const char *p = line;
    size_t klen = strlen(key);
    while (*p && *p != '\n') {
        const char *tok, *eq;
        size_t tlen;
        while (*p == ' ') p++;
        if (!*p || *p == '\n') break;
        tok = p;
        while (*p && *p != ' ' && *p != '\n') p++;
        tlen = (size_t)(p - tok);
        eq = memchr(tok, '=', tlen);
        if (eq && (size_t)(eq - tok) == klen && !strncmp(tok, key, klen)) {
            size_t vlen = tlen - klen - 1;
            if (vlen == strlen(expect) && !strncmp(eq + 1, expect, vlen))
                return 1;
            {
                char actual[80];
                if (vlen >= sizeof actual) vlen = sizeof actual - 1;
                memcpy(actual, eq + 1, vlen);
                actual[vlen] = 0;
                printf("FAIL: %s %s: recorded '%s', expected '%s'\n",
                       tag, key, actual, expect);
            }
            return 0;
        }
    }
    printf("FAIL: %s %s: key absent from recorded line\n", tag, key);
    return 0;
}

#define CHK(tag, key, expstr) \
    do { if (!check_kv((tag), line, (key), (expstr))) failures++; } while (0)

int main(void)
{
    const char *logfile = getenv("RECORD_ARGS_FILE");
    cl_uint n = 0;
    cl_platform_id pid = NULL;
    cl_context ctx;
    cl_command_queue cq;
    cl_int err = 0, err2 = 0, r;
    size_t origin[3] = { 11, 22, 33 };
    size_t host_origin[3] = { 44, 55, 66 };
    size_t region[3] = { 77, 88, 99 };
    size_t rp_var = RP_VAL, sp_var = SP_VAL;
    cl_event ev1, ev2, ev3, ev4, ev5, ev6;
    void *mapped;
    char line[1024], exp[80];

    if (!logfile) { fprintf(stderr, "RECORD_ARGS_FILE not set\n"); return 2; }

    if (clGetPlatformIDs(0, NULL, &n) != 0 || n != 1) {
        printf("SETUP FAIL: expected exactly 1 platform (isolation broken?), got %u\n", n);
        return 2;
    }
    if (clGetPlatformIDs(1, &pid, NULL) != 0 || !pid) {
        puts("SETUP FAIL: no platform id");
        return 2;
    }
    {
        cl_context_properties props[3] = {
            CL_CONTEXT_PLATFORM, (cl_context_properties)(intptr_t)pid, 0
        };
        ctx = clCreateContext(props, 0, NULL, NULL, NULL, &err);
    }
    if (!ctx || err) { printf("SETUP FAIL: clCreateContext err=%d\n", err); return 2; }
    cq = clCreateCommandQueue(ctx, NULL, 0, &err);
    if (!cq || err) { printf("SETUP FAIL: clCreateCommandQueue err=%d\n", err); return 2; }

    memset(&ev1, 0, sizeof ev1); memset(&ev2, 0, sizeof ev2);
    memset(&ev3, 0, sizeof ev3); memset(&ev4, 0, sizeof ev4);
    memset(&ev5, 0, sizeof ev5); memset(&ev6, 0, sizeof ev6);

    r  = clEnqueueReadImage(cq, MEM_IMG, 0, origin, region, RP_VAL, SP_VAL,
                            DATA_PTR, NE_VAL, WL_SENT, &ev1);
    r |= clEnqueueWriteImage(cq, MEM_IMG2, 1, origin, region, RP_VAL, SP_VAL,
                             DATA_PTR, NE_VAL, WL_SENT, &ev2);
    mapped = clEnqueueMapImage(cq, MEM_MAP, 0, FLAGS_VAL, origin, region,
                               &rp_var, &sp_var, NE_VAL, WL_SENT, &ev3, &err2);
    r |= clEnqueueReadBufferRect(cq, MEM_RBR, 0, origin, host_origin, region,
                                 RP_VAL, SP_VAL, HRP_VAL, HSP_VAL,
                                 DATA_PTR, NE_VAL, WL_SENT, &ev4);
    r |= clEnqueueWriteBufferRect(cq, MEM_WBR, 1, origin, host_origin, region,
                                  RP_VAL, SP_VAL, HRP_VAL, HSP_VAL,
                                  DATA_PTR, NE_VAL, WL_SENT, &ev5);
    r |= clEnqueueCopyBufferRect(cq, MEM_SRC, MEM_DST, origin, host_origin,
                                 region, RP_VAL, SP_VAL, HRP_VAL, HSP_VAL,
                                 NE_VAL, WL_SENT, &ev6);
    if (r) { printf("SETUP FAIL: enqueue returned %d\n", r); return 2; }
    if (mapped != MAP_RET) {
        printf("SETUP FAIL: clEnqueueMapImage returned %p, sentinel %p\n",
               mapped, MAP_RET);
        return 2;
    }

    /* ---- READIMAGE ---- */
    if (find_tag_line(logfile, "READIMAGE", line, sizeof line)) {
        snprintf(exp, sizeof exp, "%p", (void *)cq);        CHK("READIMAGE", "q", exp);
        snprintf(exp, sizeof exp, "%p", (void *)MEM_IMG);   CHK("READIMAGE", "m", exp);
        snprintf(exp, sizeof exp, "%u", 0u);                CHK("READIMAGE", "b", exp);
        snprintf(exp, sizeof exp, "%p", (void *)origin);    CHK("READIMAGE", "o", exp);
        snprintf(exp, sizeof exp, "%p", (void *)region);    CHK("READIMAGE", "r", exp);
        snprintf(exp, sizeof exp, "%zu", RP_VAL);           CHK("READIMAGE", "rp", exp);
        snprintf(exp, sizeof exp, "%zu", SP_VAL);           CHK("READIMAGE", "sp", exp);
        snprintf(exp, sizeof exp, "%p", DATA_PTR);          CHK("READIMAGE", "ptr", exp);
        snprintf(exp, sizeof exp, "%u", NE_VAL);            CHK("READIMAGE", "ne", exp);
        snprintf(exp, sizeof exp, "%p", (void *)WL_SENT);   CHK("READIMAGE", "wl", exp);
        snprintf(exp, sizeof exp, "%p", (void *)&ev1);      CHK("READIMAGE", "ev", exp);
    } else { printf("FAIL: READIMAGE line absent\n"); failures++; }

    /* ---- WRITEIMAGE ---- */
    if (find_tag_line(logfile, "WRITEIMAGE", line, sizeof line)) {
        snprintf(exp, sizeof exp, "%p", (void *)cq);         CHK("WRITEIMAGE", "q", exp);
        snprintf(exp, sizeof exp, "%p", (void *)MEM_IMG2);   CHK("WRITEIMAGE", "m", exp);
        snprintf(exp, sizeof exp, "%u", 1u);                 CHK("WRITEIMAGE", "b", exp);
        snprintf(exp, sizeof exp, "%p", (void *)origin);     CHK("WRITEIMAGE", "o", exp);
        snprintf(exp, sizeof exp, "%p", (void *)region);     CHK("WRITEIMAGE", "r", exp);
        snprintf(exp, sizeof exp, "%zu", RP_VAL);            CHK("WRITEIMAGE", "rp", exp);
        snprintf(exp, sizeof exp, "%zu", SP_VAL);            CHK("WRITEIMAGE", "sp", exp);
        snprintf(exp, sizeof exp, "%p", DATA_PTR);           CHK("WRITEIMAGE", "ptr", exp);
        snprintf(exp, sizeof exp, "%u", NE_VAL);             CHK("WRITEIMAGE", "ne", exp);
        snprintf(exp, sizeof exp, "%p", (void *)WL_SENT);    CHK("WRITEIMAGE", "wl", exp);
        snprintf(exp, sizeof exp, "%p", (void *)&ev2);       CHK("WRITEIMAGE", "ev", exp);
    } else { printf("FAIL: WRITEIMAGE line absent\n"); failures++; }

    /* ---- MAPIMAGE (12 args: rp/sp are size_t*, trailing errcode ptr) ---- */
    if (find_tag_line(logfile, "MAPIMAGE", line, sizeof line)) {
        snprintf(exp, sizeof exp, "%p", (void *)cq);         CHK("MAPIMAGE", "q", exp);
        snprintf(exp, sizeof exp, "%p", (void *)MEM_MAP);    CHK("MAPIMAGE", "m", exp);
        snprintf(exp, sizeof exp, "%u", 0u);                 CHK("MAPIMAGE", "b", exp);
        snprintf(exp, sizeof exp, "%llu",
                 (unsigned long long)FLAGS_VAL);             CHK("MAPIMAGE", "fl", exp);
        snprintf(exp, sizeof exp, "%p", (void *)origin);     CHK("MAPIMAGE", "o", exp);
        snprintf(exp, sizeof exp, "%p", (void *)region);     CHK("MAPIMAGE", "r", exp);
        snprintf(exp, sizeof exp, "%p", (void *)&rp_var);    CHK("MAPIMAGE", "rp", exp);
        snprintf(exp, sizeof exp, "%p", (void *)&sp_var);    CHK("MAPIMAGE", "sp", exp);
        snprintf(exp, sizeof exp, "%u", NE_VAL);             CHK("MAPIMAGE", "ne", exp);
        snprintf(exp, sizeof exp, "%p", (void *)WL_SENT);    CHK("MAPIMAGE", "wl", exp);
        snprintf(exp, sizeof exp, "%p", (void *)&ev3);       CHK("MAPIMAGE", "ev", exp);
        snprintf(exp, sizeof exp, "%p", (void *)&err2);      CHK("MAPIMAGE", "err", exp);
    } else { printf("FAIL: MAPIMAGE line absent\n"); failures++; }

    /* ---- READBUFRECT (14 args) ---- */
    if (find_tag_line(logfile, "READBUFRECT", line, sizeof line)) {
        snprintf(exp, sizeof exp, "%p", (void *)cq);         CHK("READBUFRECT", "q", exp);
        snprintf(exp, sizeof exp, "%p", (void *)MEM_RBR);    CHK("READBUFRECT", "m", exp);
        snprintf(exp, sizeof exp, "%u", 0u);                 CHK("READBUFRECT", "b", exp);
        snprintf(exp, sizeof exp, "%p", (void *)origin);     CHK("READBUFRECT", "bo", exp);
        snprintf(exp, sizeof exp, "%p", (void *)host_origin);CHK("READBUFRECT", "ho", exp);
        snprintf(exp, sizeof exp, "%p", (void *)region);     CHK("READBUFRECT", "rg", exp);
        snprintf(exp, sizeof exp, "%zu", RP_VAL);            CHK("READBUFRECT", "brp", exp);
        snprintf(exp, sizeof exp, "%zu", SP_VAL);            CHK("READBUFRECT", "bsp", exp);
        snprintf(exp, sizeof exp, "%zu", HRP_VAL);           CHK("READBUFRECT", "hrp", exp);
        snprintf(exp, sizeof exp, "%zu", HSP_VAL);           CHK("READBUFRECT", "hsp", exp);
        snprintf(exp, sizeof exp, "%p", DATA_PTR);           CHK("READBUFRECT", "ptr", exp);
        snprintf(exp, sizeof exp, "%u", NE_VAL);             CHK("READBUFRECT", "ne", exp);
        snprintf(exp, sizeof exp, "%p", (void *)WL_SENT);    CHK("READBUFRECT", "wl", exp);
        snprintf(exp, sizeof exp, "%p", (void *)&ev4);       CHK("READBUFRECT", "ev", exp);
    } else { printf("FAIL: READBUFRECT line absent\n"); failures++; }

    /* ---- WRITEBUFRECT (14 args) ---- */
    if (find_tag_line(logfile, "WRITEBUFRECT", line, sizeof line)) {
        snprintf(exp, sizeof exp, "%p", (void *)cq);         CHK("WRITEBUFRECT", "q", exp);
        snprintf(exp, sizeof exp, "%p", (void *)MEM_WBR);    CHK("WRITEBUFRECT", "m", exp);
        snprintf(exp, sizeof exp, "%u", 1u);                 CHK("WRITEBUFRECT", "b", exp);
        snprintf(exp, sizeof exp, "%p", (void *)origin);     CHK("WRITEBUFRECT", "bo", exp);
        snprintf(exp, sizeof exp, "%p", (void *)host_origin);CHK("WRITEBUFRECT", "ho", exp);
        snprintf(exp, sizeof exp, "%p", (void *)region);     CHK("WRITEBUFRECT", "rg", exp);
        snprintf(exp, sizeof exp, "%zu", RP_VAL);            CHK("WRITEBUFRECT", "brp", exp);
        snprintf(exp, sizeof exp, "%zu", SP_VAL);            CHK("WRITEBUFRECT", "bsp", exp);
        snprintf(exp, sizeof exp, "%zu", HRP_VAL);           CHK("WRITEBUFRECT", "hrp", exp);
        snprintf(exp, sizeof exp, "%zu", HSP_VAL);           CHK("WRITEBUFRECT", "hsp", exp);
        snprintf(exp, sizeof exp, "%p", DATA_PTR);           CHK("WRITEBUFRECT", "ptr", exp);
        snprintf(exp, sizeof exp, "%u", NE_VAL);             CHK("WRITEBUFRECT", "ne", exp);
        snprintf(exp, sizeof exp, "%p", (void *)WL_SENT);    CHK("WRITEBUFRECT", "wl", exp);
        snprintf(exp, sizeof exp, "%p", (void *)&ev5);       CHK("WRITEBUFRECT", "ev", exp);
    } else { printf("FAIL: WRITEBUFRECT line absent\n"); failures++; }

    /* ---- COPYBUFRECT (13 args) ---- */
    if (find_tag_line(logfile, "COPYBUFRECT", line, sizeof line)) {
        snprintf(exp, sizeof exp, "%p", (void *)cq);         CHK("COPYBUFRECT", "q", exp);
        snprintf(exp, sizeof exp, "%p", (void *)MEM_SRC);    CHK("COPYBUFRECT", "src", exp);
        snprintf(exp, sizeof exp, "%p", (void *)MEM_DST);    CHK("COPYBUFRECT", "dst", exp);
        snprintf(exp, sizeof exp, "%p", (void *)origin);     CHK("COPYBUFRECT", "so", exp);
        snprintf(exp, sizeof exp, "%p", (void *)host_origin);CHK("COPYBUFRECT", "dso", exp);
        snprintf(exp, sizeof exp, "%p", (void *)region);     CHK("COPYBUFRECT", "rg", exp);
        snprintf(exp, sizeof exp, "%zu", RP_VAL);            CHK("COPYBUFRECT", "srp", exp);
        snprintf(exp, sizeof exp, "%zu", SP_VAL);            CHK("COPYBUFRECT", "ssp", exp);
        snprintf(exp, sizeof exp, "%zu", HRP_VAL);           CHK("COPYBUFRECT", "drp", exp);
        snprintf(exp, sizeof exp, "%zu", HSP_VAL);           CHK("COPYBUFRECT", "dsp", exp);
        snprintf(exp, sizeof exp, "%u", NE_VAL);             CHK("COPYBUFRECT", "ne", exp);
        snprintf(exp, sizeof exp, "%p", (void *)WL_SENT);    CHK("COPYBUFRECT", "wl", exp);
        snprintf(exp, sizeof exp, "%p", (void *)&ev6);       CHK("COPYBUFRECT", "ev", exp);
    } else { printf("FAIL: COPYBUFRECT line absent\n"); failures++; }

    if (failures == 0) {
        puts("PASS: all arguments of all six wide entry points arrived intact");
        return 0;
    }
    printf("%d mismatch(es)\n", failures);
    return 1;
}
