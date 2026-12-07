/* record_icd.c -- minimal ICD1-style recording vendor for the trailing-arg gate.
 *
 * Purpose: prove the loader forwards EVERY argument of the wide entry points
 * (clEnqueueReadImage/WriteImage/MapImage, clEnqueue{Read,Write,Copy}BufferRect)
 * to the vendor. The 10-register usize trampoline this test was written against
 * silently dropped arguments beyond the 10th; the recorders below log every
 * argument BY VALUE and never dereference a pointer argument -- pre-fix, the
 * trailing args are garbage and dereferencing them would crash the gate
 * instead of failing it cleanly.
 *
 * ICD1 style on purpose: no ICD2 tag, so the loader dispatches through this
 * table directly via the object headers' first field. Slot indices come from
 * ocl_interface.yaml (the same database the loader's compile-time
 * slot_of() assertions are generated from); they must stay in sync.
 *
 * Build:  librecord_icd.la (-module) in the top-level Makefile.am, same
 *         pattern as libdummycl; standalone: cc -shared -fPIC -O2 -o
 *         record_icd.so record_icd.c
 * Run:    shared test suite -- tests/testsuite-trailing-args.at sets
 *         OCL_ICD_VENDORS + RECORD_ARGS_FILE. Loader-agnostic: the C loader
 *         is the fidelity baseline and passes by construction; the gate
 *         exists because the Rust port's old 10-register trampoline did not.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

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

/* Slot indices per ocl_interface.yaml / DISPATCH_SLOT_NAMES. */
#define SLOT_CREATE_CONTEXT 4
#define SLOT_CREATE_CQ      9
#define SLOT_READ_IMAGE     51
#define SLOT_WRITE_IMAGE    52
#define SLOT_MAP_IMAGE      57
#define SLOT_READ_BUFRECT   86
#define SLOT_WRITE_BUFRECT  87
#define SLOT_COPY_BUFRECT   88
#define NUM_SLOTS           150

static void *vendor_table[NUM_SLOTS];

/* Khronos object header: dispatch pointer first, disp_data second.
 * ICD1: dispatch points at vendor_table; disp_data stays NULL. */
typedef struct { void *dispatch; void *disp_data; } obj_hdr;
static obj_hdr platform_obj, ctx_obj, cq_obj;

static FILE *open_log(void)
{
    const char *f = getenv("RECORD_ARGS_FILE");
    return f ? fopen(f, "a") : NULL;
}

/* Slot 0 placeholder: any value that is NOT the ICD2 tag keeps the platform
 * on the ICD1 dispatch path (object_dispatch compares slot 0 against the tag). */
static cl_int dummy_slot0(cl_uint a, cl_platform_id *b, cl_uint *c)
{
    (void)a; (void)b; (void)c;
    return 0;
}

/* --- vendor API the loader dlsym's during discovery (must stay non-static) --- */

cl_int clGetPlatformInfo(cl_platform_id p, cl_uint param, size_t size,
                         void *value, size_t *size_ret)
{
    const char *s;
    (void)p;
    switch (param) {
    case 0x0904: s = "cl_khr_icd";         break; /* CL_PLATFORM_EXTENSIONS */
    case 0x0920: s = "RECORD0";            break; /* CL_PLATFORM_ICD_SUFFIX_KHR */
    case 0x0901: s = "OpenCL 3.0";         break; /* CL_PLATFORM_VERSION */
    case 0x0902: s = "Record ICD";         break; /* CL_PLATFORM_NAME */
    case 0x0903: s = "Trailing-Arg Gate";  break; /* CL_PLATFORM_VENDOR */
    default:     return -30;               /* CL_INVALID_VALUE */
    }
    {
        size_t need = strlen(s) + 1;
        if (size_ret) *size_ret = need;
        if (!value) return 0;
        if (size < need) return -30;
        memcpy(value, s, need);
        return 0;
    }
}

cl_int clIcdGetPlatformIDsKHR(cl_uint num_entries, cl_platform_id *platforms,
                              cl_uint *num_platforms)
{
    if (num_platforms) *num_platforms = 1;
    if (num_entries > 0 && platforms) platforms[0] = &platform_obj;
    return 0;
}

/* The C loader skips an ICD outright when clGetExtensionFunctionAddress is
 * missing (ocl_icd_loader.c: "Missing symbols in ICD, skipping it"), so a
 * well-formed minimal ICD must export it. Returning NULL for every name is
 * what an ICD with no extensions does; the loader then resolves all its
 * symbols by dlsym alone. */
void *clGetExtensionFunctionAddress(const char *func_name)
{
    (void)func_name;
    return NULL;
}

/* --- dispatch-table implementations: record everything by value --- */

static cl_context rec_create_context(const cl_context_properties *props, cl_uint ndev,
                                     const cl_device_id *devs, void *notify, void *ud,
                                     cl_int *errcode_ret)
{
    (void)props; (void)ndev; (void)devs; (void)notify; (void)ud;
    if (errcode_ret) *errcode_ret = 0;
    return &ctx_obj;
}

static cl_command_queue rec_create_command_queue(cl_context ctx, cl_device_id dev,
                                                 cl_command_queue_properties props,
                                                 cl_int *errcode_ret)
{
    (void)ctx; (void)dev; (void)props;
    if (errcode_ret) *errcode_ret = 0;
    return &cq_obj;
}

static cl_int rec_read_image(cl_command_queue q, cl_mem m, cl_bool blocking,
                             const size_t *origin, const size_t *region,
                             size_t row_pitch, size_t slice_pitch, void *ptr,
                             cl_uint num_events, const cl_event *wait_list,
                             cl_event *event)
{
    FILE *f = open_log();
    if (f) {
        fprintf(f, "READIMAGE q=%p m=%p b=%u o=%p r=%p rp=%zu sp=%zu ptr=%p ne=%u wl=%p ev=%p\n",
                (void *)q, (void *)m, blocking, (void *)origin, (void *)region,
                row_pitch, slice_pitch, ptr, num_events,
                (void *)wait_list, (void *)event);
        fclose(f);
    }
    return 0;
}

static cl_int rec_write_image(cl_command_queue q, cl_mem m, cl_bool blocking,
                              const size_t *origin, const size_t *region,
                              size_t row_pitch, size_t slice_pitch, const void *ptr,
                              cl_uint num_events, const cl_event *wait_list,
                              cl_event *event)
{
    FILE *f = open_log();
    if (f) {
        fprintf(f, "WRITEIMAGE q=%p m=%p b=%u o=%p r=%p rp=%zu sp=%zu ptr=%p ne=%u wl=%p ev=%p\n",
                (void *)q, (void *)m, blocking, (void *)origin, (void *)region,
                row_pitch, slice_pitch, (void *)ptr, num_events,
                (void *)wait_list, (void *)event);
        fclose(f);
    }
    return 0;
}

/* Slot 57 per ocl_interface.yaml: row/slice pitch are size_t * and the LAST
 * param is errcode_ret -- both beyond the old trampoline's 10 registers.
 * errcode_ret is recorded, never written (pre-fix it is garbage). */
static void *rec_map_image(cl_command_queue q, cl_mem m, cl_bool blocking,
                           cl_map_flags flags, const size_t *origin,
                           const size_t *region, size_t *row_pitch,
                           size_t *slice_pitch, cl_uint num_events,
                           const cl_event *wait_list, cl_event *event,
                           cl_int *errcode_ret)
{
    FILE *f = open_log();
    if (f) {
        fprintf(f, "MAPIMAGE q=%p m=%p b=%u fl=%llu o=%p r=%p rp=%p sp=%p ne=%u wl=%p ev=%p err=%p\n",
                (void *)q, (void *)m, blocking, (unsigned long long)flags,
                (void *)origin, (void *)region, (void *)row_pitch,
                (void *)slice_pitch, num_events, (void *)wait_list,
                (void *)event, (void *)errcode_ret);
        fclose(f);
    }
    return (void *)(uintptr_t)0xFEEDFACEDEADBEEFULL; /* sentinel mapped pointer */
}

static cl_int rec_read_buffer_rect(cl_command_queue q, cl_mem m, cl_bool blocking,
                                   const size_t *bo, const size_t *ho,
                                   const size_t *rg, size_t brp, size_t bsp,
                                   size_t hrp, size_t hsp, void *ptr,
                                   cl_uint num_events, const cl_event *wl,
                                   cl_event *ev)
{
    FILE *f = open_log();
    if (f) {
        fprintf(f, "READBUFRECT q=%p m=%p b=%u bo=%p ho=%p rg=%p brp=%zu bsp=%zu hrp=%zu hsp=%zu ptr=%p ne=%u wl=%p ev=%p\n",
                (void *)q, (void *)m, blocking, (void *)bo, (void *)ho,
                (void *)rg, brp, bsp, hrp, hsp, ptr, num_events,
                (void *)wl, (void *)ev);
        fclose(f);
    }
    return 0;
}

static cl_int rec_write_buffer_rect(cl_command_queue q, cl_mem m, cl_bool blocking,
                                    const size_t *bo, const size_t *ho,
                                    const size_t *rg, size_t brp, size_t bsp,
                                    size_t hrp, size_t hsp, const void *ptr,
                                    cl_uint num_events, const cl_event *wl,
                                    cl_event *ev)
{
    FILE *f = open_log();
    if (f) {
        fprintf(f, "WRITEBUFRECT q=%p m=%p b=%u bo=%p ho=%p rg=%p brp=%zu bsp=%zu hrp=%zu hsp=%zu ptr=%p ne=%u wl=%p ev=%p\n",
                (void *)q, (void *)m, blocking, (void *)bo, (void *)ho,
                (void *)rg, brp, bsp, hrp, hsp, (void *)ptr, num_events,
                (void *)wl, (void *)ev);
        fclose(f);
    }
    return 0;
}

static cl_int rec_copy_buffer_rect(cl_command_queue q, cl_mem src, cl_mem dst,
                                   const size_t *so, const size_t *dso,
                                   const size_t *rg, size_t srp, size_t ssp,
                                   size_t drp, size_t dsp, cl_uint num_events,
                                   const cl_event *wl, cl_event *ev)
{
    FILE *f = open_log();
    if (f) {
        fprintf(f, "COPYBUFRECT q=%p src=%p dst=%p so=%p dso=%p rg=%p srp=%zu ssp=%zu drp=%zu dsp=%zu ne=%u wl=%p ev=%p\n",
                (void *)q, (void *)src, (void *)dst, (void *)so, (void *)dso,
                (void *)rg, srp, ssp, drp, dsp, num_events,
                (void *)wl, (void *)ev);
        fclose(f);
    }
    return 0;
}

__attribute__((constructor))
static void init_recorder(void)
{
    size_t i;
    for (i = 0; i < NUM_SLOTS; i++) vendor_table[i] = NULL;
    vendor_table[SLOT_CREATE_CONTEXT] = (void *)(uintptr_t)&rec_create_context;
    vendor_table[SLOT_CREATE_CQ]      = (void *)(uintptr_t)&rec_create_command_queue;
    vendor_table[SLOT_READ_IMAGE]     = (void *)(uintptr_t)&rec_read_image;
    vendor_table[SLOT_WRITE_IMAGE]    = (void *)(uintptr_t)&rec_write_image;
    vendor_table[SLOT_MAP_IMAGE]      = (void *)(uintptr_t)&rec_map_image;
    vendor_table[SLOT_READ_BUFRECT]   = (void *)(uintptr_t)&rec_read_buffer_rect;
    vendor_table[SLOT_WRITE_BUFRECT]  = (void *)(uintptr_t)&rec_write_buffer_rect;
    vendor_table[SLOT_COPY_BUFRECT]   = (void *)(uintptr_t)&rec_copy_buffer_rect;
    /* slot 0: a real function address (never the ICD2 tag value) */
    vendor_table[0] = (void *)(uintptr_t)&dummy_slot0;
    platform_obj.dispatch = vendor_table; platform_obj.disp_data = NULL;
    ctx_obj.dispatch      = vendor_table; ctx_obj.disp_data      = NULL;
    cq_obj.dispatch       = vendor_table; cq_obj.disp_data       = NULL;
}
