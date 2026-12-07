//! Exported loader entry points. Rust port of the dispatch bodies in
//! ocl_icd_loader.c: deinit state first, then layer chain, then per-object
//! ICD dispatch. Generated generic entry points live in gen_forwarders.rs.
use crate::debug::{D_LOG, D_WARN};
use crate::dispatch::{object_dispatch, slot_fn, slot_of, TableCell, NUM_DISPATCH_SLOTS};
use crate::registry::{init, registry};
use crate::types::*;
use core::ffi::c_void;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::OnceLock;

#[allow(unused_imports)]
use crate::debug;

pub static DEINIT: AtomicBool = AtomicBool::new(false);
pub static DEINITING: AtomicBool = AtomicBool::new(false);

/// Entry-point wrapper used by the generated forwarders (same semantics as
/// `entry!`, macro-exported so gen_forwarders.rs can invoke it).
///
/// Typed design: the DEINIT stub and the layer slot are transmuted to the
/// entry's OWN signature and called with the real arguments -- rustc checks
/// arity at every call site, so a too-short call is a build error (proved by
/// rust/tests/compile_fail_arity.rs). The old usize trampoline marshalled
/// args into a 10-element array and silently dropped everything past the
/// 10th; the single D_TRACE emission replaces the old double trace.
#[macro_export]
macro_rules! gen_entry {
    ($name:ident, $slot:expr, $rt:ty, ($($argn:ident : $argt:ty),*), $body:path) => {
        const _: () = assert!(
            $crate::dispatch::slot_of(stringify!($name)) == $slot,
            "gen_entry: slot argument disagrees with DISPATCH_SLOT_NAMES");
        #[no_mangle]
        pub extern "C" fn $name($($argn: $argt),*) -> $rt {
            $crate::debug::dbg($crate::debug::D_TRACE, format_args!("-> {}", stringify!($name)));
            if $crate::exports::DEINIT.load(std::sync::atomic::Ordering::Acquire) {
                let __fp = unsafe { *$crate::exports::deinit_dispatch_table().add($slot) };
                if !__fp.is_null() {
                    type __F = unsafe extern "C" fn($($argt),*) -> $rt;
                    let __f: __F = unsafe { std::mem::transmute(__fp) };
                    return unsafe { __f($($argn),*) };
                }
                return unsafe { std::mem::zeroed::<$rt>() };
            }
            $crate::registry::init();
            if let Some(reg) = $crate::registry::registry() {
                if let Some(layer) = reg.layers.first() {
                    let __fp = layer.table.slots[$slot];
                    if !__fp.is_null() {
                        type __F = unsafe extern "C" fn($($argt),*) -> $rt;
                        let __f: __F = unsafe { std::mem::transmute(__fp) };
                        return unsafe { __f($($argn),*) };
                    }
                }
            }
            unsafe { $body($($argn),*) }
        }
    };
}

/// Shared entry-point trampoline: deinit state -> first layer -> body.
/// Used by the hand-written specials; gen_forwarders.rs defines its own
/// `gen_entry!` with the same semantics for the generated set.
macro_rules! entry {
    ($name:ident, $slot:expr, $rt:ty, ($($argn:ident : $argt:ty),*), $body:path) => {
        const _: () = assert!(
            $crate::dispatch::slot_of(stringify!($name)) == $slot,
            "entry: slot argument disagrees with DISPATCH_SLOT_NAMES");
        #[no_mangle]
        pub extern "C" fn $name($($argn: $argt),*) -> $rt {
            $crate::debug::dbg($crate::debug::D_TRACE, format_args!("-> {}", stringify!($name)));
            if $crate::exports::DEINIT.load(std::sync::atomic::Ordering::Acquire) {
                let __fp = unsafe { *$crate::exports::deinit_dispatch_table().add($slot) };
                if !__fp.is_null() {
                    type __F = unsafe extern "C" fn($($argt),*) -> $rt;
                    let __f: __F = unsafe { std::mem::transmute(__fp) };
                    return unsafe { __f($($argn),*) };
                }
                return unsafe { std::mem::zeroed::<$rt>() };
            }
            $crate::registry::init();
            if let Some(reg) = $crate::registry::registry() {
                if let Some(layer) = reg.layers.first() {
                    let __fp = layer.table.slots[$slot];
                    if !__fp.is_null() {
                        type __F = unsafe extern "C" fn($($argt),*) -> $rt;
                        let __f: __F = unsafe { std::mem::transmute(__fp) };
                        return unsafe { __f($($argn),*) };
                    }
                }
            }
            unsafe { $body($($argn),*) }
        }
    };
}


unsafe fn write_string(s: &str, size: usize, value: *mut c_void, size_ret: *mut usize) -> cl_int {
    let need = s.len() + 1;
    if !value.is_null() {
        if size < need {
            return CL_INVALID_VALUE;
        }
        std::ptr::copy_nonoverlapping(s.as_ptr(), value as *mut u8, s.len());
        (value as *mut u8).add(s.len()).write(0);
    }
    if !size_ret.is_null() {
        *size_ret = need;
    }
    CL_SUCCESS
}

/// The dispatch table for a platform handle. Generated entry points resolve
/// NULL -> default platform id BEFORE this call (selectPlatformID fidelity);
/// a NULL that reaches here (hand-written specials) still maps to default.
pub unsafe fn platform_dispatch_table(pid: cl_platform_id) -> Option<*mut *mut c_void> {
    let reg = registry()?;
    if pid.is_null() {
        return reg.default_platform().map(|p| reg.platform_table(p));
    }
    reg.find_platform(pid).map(|p| reg.platform_table(p))
}

/// getDefaultPlatformID(): the pid a vendor call should see when the app
/// passed NULL (generated entries resolve this before marshalling).
pub fn default_platform_id() -> Option<cl_platform_id> {
    registry().and_then(|r| r.default_platform_id())
}

/// Table handed to layers: the loader's own `_disp` dispatch.
pub fn loader_dispatch_table() -> *const *mut c_void {
    LOADER_TABLE
        .get_or_init(|| {
            let mut t = TableCell::new();
            for i in 0..NUM_DISPATCH_SLOTS {
                t.0[i] = crate::gen::gen_slot_disp(i);
            }
            t
        })
        .0
        .as_ptr() as *const *mut c_void
}

static LOADER_TABLE: OnceLock<TableCell> = OnceLock::new();

/// Post-deinit dispatch (C: `deinit_dispatch`): every slot routes to an
/// `_unsupp` stub.
pub fn deinit_dispatch_table() -> *const *mut c_void {
    DEINIT_TABLE
        .get_or_init(|| {
            let mut t = TableCell::new();
            for i in 0..NUM_DISPATCH_SLOTS {
                t.0[i] = crate::gen::gen_slot_unsupp(i);
            }
            t.0[0] = clGetPlatformIDs_unsupp as *mut c_void;
            t
        })
        .0
        .as_ptr() as *const *mut c_void
}

static DEINIT_TABLE: OnceLock<TableCell> = OnceLock::new();

extern "C" fn clGetPlatformIDs_unsupp(
    _num_entries: cl_uint,
    _platforms: *mut cl_platform_id,
    _num_platforms: *mut cl_uint,
) -> cl_int {
    CL_PLATFORM_NOT_FOUND_KHR
}

// ─────────────────────── loader-specific bodies ───────────────────────

pub unsafe fn clGetPlatformIDs_body(
    num_entries: cl_uint,
    platforms: *mut cl_platform_id,
    num_platforms: *mut cl_uint,
) -> cl_int {
    if platforms.is_null() && num_platforms.is_null() {
        return CL_INVALID_VALUE;
    }
    if num_entries == 0 && !platforms.is_null() {
        return CL_INVALID_VALUE;
    }
    let reg = match registry() {
        Some(r) => r,
        None => {
            if !num_platforms.is_null() {
                *num_platforms = 0;
            }
            return CL_PLATFORM_NOT_FOUND_KHR;
        }
    };
    if reg.platforms.is_empty() {
        if !num_platforms.is_null() {
            *num_platforms = 0;
        }
        return CL_PLATFORM_NOT_FOUND_KHR;
    }
    if !num_platforms.is_null() {
        *num_platforms = reg.platforms.len() as cl_uint;
    }
    if !platforms.is_null() {
        let n = reg.platforms.len().min(num_entries as usize);
        for i in 0..n {
            *platforms.add(i) = reg.platforms[i].pid;
        }
    }
    CL_SUCCESS
}

unsafe fn clGetPlatformInfo_body(
    platform: cl_platform_id,
    param_name: cl_platform_info,
    size: usize,
    value: *mut c_void,
    size_ret: *mut usize,
) -> cl_int {
    // selectPlatformID: the vendor must see the RESOLVED platform, not NULL.
    let platform = if platform.is_null() {
        match default_platform_id() {
            Some(p) => p,
            None => return CL_INVALID_PLATFORM,
        }
    } else {
        platform
    };
    match platform_dispatch_table(platform) {
        Some(t) => {
            let __fp = slot_fn(t, slot_of("clGetPlatformInfo"));
            // NULL slot keeps the zero-shaped return (see crate header note).
            if __fp.is_null() {
                return 0;
            }
            let __f: unsafe extern "C" fn(cl_platform_id, cl_platform_info, usize, *mut c_void, *mut usize) -> cl_int =
                unsafe { std::mem::transmute(__fp) };
            unsafe { __f(platform, param_name, size, value, size_ret) }
        }
        None => CL_INVALID_PLATFORM,
    }
}

/// Find the CL_CONTEXT_PLATFORM property value in a properties array.
unsafe fn platform_from_properties(properties: *const cl_context_properties) -> Option<cl_platform_id> {
    if properties.is_null() {
        return None;
    }
    let mut i = 0usize;
    loop {
        let p = *properties.add(i);
        if p == 0 {
            break;
        }
        if p == CL_CONTEXT_PLATFORM {
            return Some(*properties.add(i + 1) as *mut c_void);
        }
        i += 2;
    }
    None
}

type CreateCtxFn = unsafe extern "C" fn(
    *const cl_context_properties, cl_uint, *const cl_device_id,
    *mut c_void, *mut c_void, *mut cl_int,
) -> cl_context;

unsafe fn clCreateContext_body(
    properties: *const cl_context_properties,
    num_devices: cl_uint,
    devices: *const cl_device_id,
    pfn_notify: *mut c_void,
    user_data: *mut c_void,
    errcode_ret: *mut cl_int,
) -> cl_context {
    if let Some(plat) = platform_from_properties(properties) {
        if plat.is_null() {
            if !errcode_ret.is_null() {
                *errcode_ret = CL_INVALID_PLATFORM;
            }
            return core::ptr::null_mut();
        }
        match platform_dispatch_table(plat) {
            Some(t) => {
                let __fp = slot_fn(t, slot_of("clCreateContext"));
                if __fp.is_null() {
                    return core::ptr::null_mut();
                }
                let __f: CreateCtxFn = unsafe { std::mem::transmute(__fp) };
                unsafe { __f(properties, num_devices, devices, pfn_notify, user_data, errcode_ret) }
            }
            None => {
                if !errcode_ret.is_null() {
                    *errcode_ret = CL_INVALID_PLATFORM;
                }
                core::ptr::null_mut()
            }
        }
    } else if devices.is_null() || num_devices == 0 {
        if !errcode_ret.is_null() {
            *errcode_ret = CL_INVALID_VALUE;
        }
        core::ptr::null_mut()
    } else if (*devices).is_null() {
        if !errcode_ret.is_null() {
            *errcode_ret = CL_INVALID_DEVICE;
        }
        core::ptr::null_mut()
    } else {
        let t = object_dispatch(*devices);
        let __fp = slot_fn(t, slot_of("clCreateContext"));
        if __fp.is_null() {
            return core::ptr::null_mut();
        }
        let __f: CreateCtxFn = unsafe { std::mem::transmute(__fp) };
        unsafe { __f(properties, num_devices, devices, pfn_notify, user_data, errcode_ret) }
    }
}

type CreateCtxFromTypeFn = unsafe extern "C" fn(
    *const cl_context_properties, cl_device_type, *mut c_void, *mut c_void, *mut cl_int,
) -> cl_context;

unsafe fn clCreateContextFromType_body(
    properties: *const cl_context_properties,
    device_type: cl_device_type,
    pfn_notify: *mut c_void,
    user_data: *mut c_void,
    errcode_ret: *mut cl_int,
) -> cl_context {
    let t = match platform_from_properties(properties) {
        Some(plat) => {
            if plat.is_null() {
                if !errcode_ret.is_null() {
                    *errcode_ret = CL_INVALID_PLATFORM;
                }
                return core::ptr::null_mut();
            }
            platform_dispatch_table(plat)
        }
        None => platform_dispatch_table(core::ptr::null_mut()),
    };
    match t {
        Some(t) => {
            let __fp = slot_fn(t, slot_of("clCreateContextFromType"));
            if __fp.is_null() {
                return core::ptr::null_mut();
            }
            let __f: CreateCtxFromTypeFn = unsafe { std::mem::transmute(__fp) };
            unsafe { __f(properties, device_type, pfn_notify, user_data, errcode_ret) }
        }
        None => {
            if !errcode_ret.is_null() {
                *errcode_ret = CL_INVALID_PLATFORM;
            }
            core::ptr::null_mut()
        }
    }
}

unsafe fn clWaitForEvents_body(num_events: cl_uint, event_list: *const cl_event) -> cl_int {
    if event_list.is_null() || num_events == 0 {
        return CL_INVALID_EVENT_WAIT_LIST;
    }
    let e0 = *event_list;
    if e0.is_null() {
        return CL_INVALID_EVENT;
    }
    let t = object_dispatch(e0);
    let __fp = slot_fn(t, slot_of("clWaitForEvents"));
    // NULL slot keeps the zero-shaped return (see crate header note).
    if __fp.is_null() {
        return 0;
    }
    let __f: unsafe extern "C" fn(cl_uint, *const cl_event) -> cl_int =
        unsafe { std::mem::transmute(__fp) };
    unsafe { __f(num_events, event_list) }
}

type GetGLContextInfoFn = unsafe extern "C" fn(
    *const cl_context_properties, u32, usize, *mut c_void, *mut usize,
) -> cl_int;

unsafe fn clGetGLContextInfoKHR_body(
    properties: *const cl_context_properties,
    param_name: u32,
    size: usize,
    value: *mut c_void,
    size_ret: *mut usize,
) -> cl_int {
    match platform_from_properties(properties) {
        Some(plat) if !plat.is_null() => match platform_dispatch_table(plat) {
            Some(t) => {
                let __fp = slot_fn(t, slot_of("clGetGLContextInfoKHR"));
                // NULL slot keeps the zero-shaped return (see crate header note).
                if __fp.is_null() {
                    return 0;
                }
                let __f: GetGLContextInfoFn = unsafe { std::mem::transmute(__fp) };
                unsafe { __f(properties, param_name, size, value, size_ret) }
            }
            None => CL_INVALID_PLATFORM,
        },
        _ => CL_INVALID_PLATFORM,
    }
}


// ─────────────────────── exported specials ───────────────────────

entry!(clGetPlatformIDs, 0, cl_int, (num_entries: cl_uint, platforms: *mut cl_platform_id, num_platforms: *mut cl_uint), clGetPlatformIDs_disp);
entry!(clGetPlatformInfo, 1, cl_int, (platform: cl_platform_id, param_name: cl_platform_info, param_value_size: usize, param_value: *mut c_void, param_value_size_ret: *mut usize), clGetPlatformInfo_disp);
entry!(clCreateContext, 4, cl_context, (properties: *const cl_context_properties, num_devices: cl_uint, devices: *const cl_device_id, pfn_notify: *mut c_void, user_data: *mut c_void, errcode_ret: *mut cl_int), clCreateContext_disp);
entry!(clCreateContextFromType, 5, cl_context, (properties: *const cl_context_properties, device_type: cl_device_type, pfn_notify: *mut c_void, user_data: *mut c_void, errcode_ret: *mut cl_int), clCreateContextFromType_disp);
entry!(clWaitForEvents, 41, cl_int, (num_events: cl_uint, event_list: *const cl_event), clWaitForEvents_disp);
entry!(clGetGLContextInfoKHR, 74, cl_int, (properties: *const cl_context_properties, param_name: u32, param_value_size: usize, param_value: *mut c_void, param_value_size_ret: *mut usize), clGetGLContextInfoKHR_disp);


macro_rules! plain {
    ($name:ident, $body:path, ($($argn:ident : $argt:ty),*) -> $ret:ty) => {
        pub unsafe extern "C" fn $name($($argn: $argt),*) -> $ret { unsafe { $body($($argn),*) } }
    };
}

plain!(clGetPlatformIDs_disp, clGetPlatformIDs_body, (num_entries: cl_uint, platforms: *mut cl_platform_id, num_platforms: *mut cl_uint) -> cl_int);
plain!(clGetPlatformInfo_disp, clGetPlatformInfo_body, (platform: cl_platform_id, param_name: cl_platform_info, param_value_size: usize, param_value: *mut c_void, param_value_size_ret: *mut usize) -> cl_int);
plain!(clCreateContext_disp, clCreateContext_body, (properties: *const cl_context_properties, num_devices: cl_uint, devices: *const cl_device_id, pfn_notify: *mut c_void, user_data: *mut c_void, errcode_ret: *mut cl_int) -> cl_context);
plain!(clCreateContextFromType_disp, clCreateContextFromType_body, (properties: *const cl_context_properties, device_type: cl_device_type, pfn_notify: *mut c_void, user_data: *mut c_void, errcode_ret: *mut cl_int) -> cl_context);
plain!(clWaitForEvents_disp, clWaitForEvents_body, (num_events: cl_uint, event_list: *const cl_event) -> cl_int);
plain!(clGetGLContextInfoKHR_disp, clGetGLContextInfoKHR_body, (properties: *const cl_context_properties, param_name: u32, param_value_size: usize, param_value: *mut c_void, param_value_size_ret: *mut usize) -> cl_int);

/// Not a loader export: in the C loader this is a plain `static`, reachable
/// only through clGetExtensionFunctionAddress. Exporting it PUBLICLY lets a
/// vendor dlsym(RTLD_DEFAULT) find it and branch on our identity strings -
/// the NVIDIA driver visibly changes its CL_DEVICE_LUID_KHR write behaviour
/// when it does (leaves the low half of the buffer untouched). Keep it hidden.
extern "C" fn clGetICDLoaderInfoOCLICD(
    param_name: cl_icdl_info,
    param_value_size: usize,
    param_value: *mut c_void,
    param_value_size_ret: *mut usize,
) -> cl_int {
    // Drop-in identity: byte-identical to the C loader's four strings, which
    // the upstream testsuite pins (tests/testsuite-standard.at "ICD Loader
    // extension"). version follows the packaged ocl-icd VERSION via build.rs
    // (env OCL_ICD_RS_VERSION override), NOT the crate version.
    let s: &str = match param_name {
        CL_ICDL_OCL_VERSION => "OpenCL 3.1",
        CL_ICDL_VERSION => env!("OCL_ICD_VERSION"),
        CL_ICDL_NAME => "OpenCL ICD Loader",
        CL_ICDL_VENDOR => "OCL Icd free software",
        _ => return CL_INVALID_VALUE,
    };
    match unsafe { write_string(s, param_value_size, param_value, param_value_size_ret) } {
        CL_SUCCESS => CL_SUCCESS,
        _ => CL_INVALID_VALUE,
    }
}

#[no_mangle]
pub extern "C" fn clIcdGetPlatformIDsKHR(
    num_entries: cl_uint,
    platforms: *mut cl_platform_id,
    num_platforms: *mut cl_uint,
) -> cl_int {
    init();
    if DEINIT.load(Ordering::Acquire) {
        return CL_PLATFORM_NOT_FOUND_KHR;
    }
    unsafe { clGetPlatformIDs_body(num_entries, platforms, num_platforms) }
}

#[no_mangle]
pub extern "C" fn clGetExtensionFunctionAddress(func_name: *const core::ffi::c_char) -> *mut c_void {
    init();
    if DEINIT.load(Ordering::Acquire) {
        return core::ptr::null_mut();
    }
    unsafe { ext_addr_disp(func_name) }
}

pub unsafe extern "C" fn clGetExtensionFunctionAddress_disp(func_name: *const core::ffi::c_char) -> *mut c_void {
    init();
    ext_addr_disp(func_name)
}

unsafe fn ext_addr_disp(func_name: *const core::ffi::c_char) -> *mut c_void {
    if func_name.is_null() {
        return core::ptr::null_mut();
    }
    let name = match std::ffi::CStr::from_ptr(func_name).to_str() {
        Ok(s) => s,
        Err(_) => return core::ptr::null_mut(),
    };
    // C order: function_description table (KHR/EXT-suffixed names only),
    // then suffix-matched vendor lookup, then the OCLICD fallback last.
    // C order: the function_description table is consulted only for
    // KHR/EXT-suffixed names; the vendor suffix loop runs for EVERY name.
    if name.len() > 3 && (name.ends_with("KHR") || name.ends_with("EXT")) {
        if let Some(a) = crate::gen::func_desc_lookup(name) {
            return a;
        }
    }
    if name == "clDeinitCompound" {
        return clDeinitCompound as *mut c_void;
    }
    if let Some(reg) = registry() {
        // Suffix match against every platform's ICD, as in the C loader
        // (ungated: any name can end with a platform's ICD suffix).
        {
            // C: RETURN on the FIRST platform whose suffix matches (a bare
            // return inside the loop) -- never probes further vendors.
            for p in &reg.platforms {
                if !p.suffix.is_empty() && name.ends_with(p.suffix.as_str()) {
                    if let Some(v) = reg.vendors[p.vendor_idx].ext_fn_ptr {
                        let cname = match std::ffi::CString::new(name) {
                            Ok(c) => c,
                            Err(_) => return core::ptr::null_mut(),
                        };
                        return v(cname.as_ptr());
                    }
                    return core::ptr::null_mut();
                }
            }
        }
    }
    if name == "clGetICDLoaderInfoOCLICD" {
        // C fallback, kept last (and the fn itself hidden, like its static)
        return clGetICDLoaderInfoOCLICD as *mut c_void;
    }
    core::ptr::null_mut()
}

#[no_mangle]
pub extern "C" fn clUnloadCompiler() -> cl_int {
    if DEINIT.load(Ordering::Acquire) {
        return CL_INVALID_OPERATION;
    }
    CL_SUCCESS
}
pub unsafe extern "C" fn clUnloadCompiler_disp() -> cl_int {
    clUnloadCompiler()
}

#[no_mangle]
pub extern "C" fn clUnloadPlatformCompiler(platform: cl_platform_id) -> cl_int {
    if DEINIT.load(Ordering::Acquire) {
        return CL_INVALID_OPERATION;
    }
    unsafe { clUnloadPlatformCompiler_disp(platform) }
}
/// C: generated body — selectPlatformID, vendor dispatch slot 100, and the
/// loader's own _unsupp fallback when the platform's table has no entry.
pub unsafe extern "C" fn clUnloadPlatformCompiler_disp(platform: cl_platform_id) -> cl_int {
    let platform = if platform.is_null() {
        match default_platform_id() {
            Some(p) => p,
            None => return CL_INVALID_PLATFORM,
        }
    } else {
        platform
    };
    match platform_dispatch_table(platform) {
        Some(t) => {
            let f = slot_fn(t, slot_of("clUnloadPlatformCompiler"));
            if f.is_null() {
                return CL_INVALID_OPERATION;
            }
            let f: unsafe extern "C" fn(cl_platform_id) -> cl_int = std::mem::transmute(f);
            f(platform)
        }
        None => CL_INVALID_PLATFORM,
    }
}

// ─────────────────────── deinitialization ───────────────────────
// Port of _deinitClIcd_no_inline + ocl_icd_destructor.

#[no_mangle]
pub extern "C" fn clDeinitCompound() -> cl_int {
    unsafe { deinit_compound_body() }
}

pub unsafe fn deinit_compound_body() -> cl_int {
    if DEINITING.swap(true, Ordering::AcqRel) {
        return CL_SUCCESS; // already being torn down
    }
    if crate::registry::env_flag("OCL_ICD_FORCE_LEGACY_TERMINATION") {
        DEINITING.store(false, Ordering::Release);
        debug!(D_WARN, "Loader termination disabled (OCL_ICD_FORCE_LEGACY_TERMINATION)");
        return CL_SUCCESS;
    }
    debug!(D_LOG, "Terminating loader");
    DEINIT.store(true, Ordering::Release);

    if let Some(reg) = registry() {
        let disable_unload = crate::registry::env_flag("OCL_ICD_DISABLE_DYNAMIC_LIBRARY_UNLOADING");
        // Layers: clDeinitLayer, then dlclose (reverse order of loading).
        for layer in reg.layers.iter().rev() {
            if let Some(f) = layer.deinit_fn {
                let err = f();
                if err != CL_SUCCESS {
                    debug!(D_WARN, "Layer deinit returned error {}", err);
                }
            }
            if !disable_unload {
                crate::clib::dlclose(layer.dl_handle);
            }
        }
        // ICDs: C bookkeeping exactly (ocl_icd_loader.c:1524-1543).
        // Pass 1 (C loop over _picds): free per-platform state; for each
        // UNLOADABLE platform decrement its vendor's remaining-platform
        // count. The decrement runs whether or not unloading is disabled
        // (C: `_icds[...].num_platforms--` sits outside the flag) — only the
        // dlclose is conditional.
        for p in &reg.platforms {
            if p.unloadable != CL_FALSE {
                let v = &reg.vendors[p.vendor_idx];
                v.num_platforms.set(v.num_platforms.get().saturating_sub(1));
            }
        }
        // Pass 2 (C loop over _icds, i.e. LOAD/registration order, NOT the
        // sorted platform list): a vendor is closed exactly when its count
        // reaches 0, i.e. once all its unloadable platforms are gone, and the
        // close order therefore cannot be influenced by platform sorting.
        // dlclose symmetry: one close per unloaded platform -> the vendor
        // handle's refcount hits 0 only when its last user is gone.
        // Close order is the REVERSE of load order (stack-symmetric with the
        // dlopen sequence, mirroring the layers' .rev()). Iterating the
        // vendors vector — not the sorted platform list — keeps platform
        // sorting out of it. NB: deliberate divergence from C, whose second
        // loop walks _icds forward (same closes, opposite order).
        if !disable_unload {
            for v in reg.vendors.iter().rev() {
                if v.num_platforms.get() == 0 {
                    crate::clib::dlclose(v.dl_handle);
                }
            }
        }
        // C: free(_picds[i].extension_suffix/disp_data), free(_picds),
        // free(_icds) -- drop all registry-owned heap before returning.
        reg.release();
    }
    CL_SUCCESS
}

// The library's own destructor (C: ocl_icd_destructor). Runs when the loader
// is dlclosed; deliberately NOT registered as atexit, so a normal process
// exit skips unloading vendor code (prototype choice; avoids racing other
// libraries' destructors).
#[used]
#[cfg_attr(not(target_os = "macos"), link_section = ".fini_array")]
#[cfg_attr(target_os = "macos", link_section = "__DATA,__mod_term_func")]
static DESTRUCTOR: unsafe extern "C" fn() = destructor_fn;

unsafe extern "C" fn destructor_fn() {
    // Mirror C: ocl_icd_destructor skips teardown entirely when __initClIcd
    // never ran (no registry built). Printing/closing in an untouched
    // process is observable stderr noise vs the reference loader.
    if crate::registry::was_initialized() && !DEINIT.load(Ordering::Acquire) {
        clDeinitCompound();
    }
}


