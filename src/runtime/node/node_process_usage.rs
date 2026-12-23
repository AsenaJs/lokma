//! `process.uptime()`, `process.hrtime()` and what a process reports of the time and the memory it has used.

use core::ffi::c_int;

use bun_jsc::bindgen::{self, JsLocal, JsScope};
use bun_jsc::process::member_if_present;
use bun_jsc::{ErrorCode, JSGlobalObject, JSValue, JsResult, MAX_SAFE_INTEGER, RangeErrorOptions};

use super::process_errors::{
    invalid_arg_value, throw_invalid_arg_type, throw_system_error, throw_system_error_with_message,
};

/// A failure of a call that measures: its name, and its error number.
type Failure = (&'static str, c_int);

pub(crate) fn uptime(cx: &mut JsScope<'_>) -> f64 {
    let nanoseconds = bun_jsc::virtual_machine_exports::read_origin_timer(cx.global().bun_vm());
    nanoseconds as f64 / 1_000_000.0 / 1000.0
}

const NANOSECONDS_PER_SECOND: u64 = 1_000_000_000;

fn high_resolution_time(global: &JSGlobalObject) -> u64 {
    crate::timer::timer::read_hrtime_export(global.bun_vm())
}

/// The seconds and the nanoseconds from `earlier` to `now`. As in Node.js, what is not a number makes both `NaN`.
fn elapsed([seconds, nanoseconds]: [f64; 2], earlier: [f64; 2]) -> [f64; 2] {
    let per_second = NANOSECONDS_PER_SECOND as f64;
    if nanoseconds < earlier[1] {
        [
            seconds - earlier[0] - 1.0,
            nanoseconds + per_second - earlier[1],
        ]
    } else {
        [seconds - earlier[0], nanoseconds - earlier[1]]
    }
}

pub(crate) fn hrtime<'a>(
    cx: &mut JsScope<'a>,
    earlier: JsLocal<'a>,
) -> bindgen::Result<'a, JsLocal<'a>> {
    let global = cx.global();
    let time = high_resolution_time(global);
    let mut result = [
        (time / NANOSECONDS_PER_SECOND) as f64,
        (time % NANOSECONDS_PER_SECOND) as f64,
    ];
    if !earlier.is_undefined() {
        let earlier = earlier.to_js();
        if !earlier.is_array() {
            let expected = "an instance of Array";
            return Err(throw_invalid_arg_type(global, "time", expected, earlier).into());
        }
        let length = earlier.get_length(global)?;
        if length != 2 {
            let options = RangeErrorOptions {
                field_name: b"time",
                msg: b"2",
                ..Default::default()
            };
            let length = bun_core::fmt::NodeNumber(length as f64);
            return Err(global.throw_range_error(length, options).into());
        }
        let seconds = earlier.get_index(global, 0)?;
        let nanoseconds = earlier.get_index(global, 1)?;
        let earlier = [seconds.to_number(global)?, nanoseconds.to_number(global)?];
        result = elapsed(result, earlier);
    }
    let array = JSValue::create_array_from_slice(global, &result.map(JSValue::js_number))?;
    Ok(JsLocal::new(&cx.heap, array))
}

pub(crate) fn hrtime_bigint(cx: &mut JsScope<'_>) -> u64 {
    high_resolution_time(cx.global())
}

pub(crate) fn available_memory() -> f64 {
    super::os::freemem() as f64
}

pub(crate) fn constrained_memory() -> f64 {
    bun_core::get_total_memory_size() as f64
}

fn object_of_numbers<'a, const N: usize>(
    cx: &mut JsScope<'a>,
    numbers: [(&'static [u8], f64); N],
) -> JsLocal<'a> {
    let global = cx.global();
    let object = JSValue::create_empty_object(global, N);
    for (name, number) in numbers {
        object.put(global, name, JSValue::js_number(number));
    }
    JsLocal::new(&cx.heap, object)
}

#[cfg(not(windows))]
fn resource_usage_of_process() -> Result<libc::rusage, Failure> {
    let mut usage: libc::rusage = bun_core::ffi::zeroed();
    if bun_sys::c::getrusage(libc::RUSAGE_SELF, &mut usage) != 0 {
        return Err(("getrusage", bun_sys::last_errno()));
    }
    Ok(usage)
}

#[cfg(not(windows))]
fn microseconds(time: libc::timeval) -> f64 {
    1e6 * time.tv_sec as f64 + time.tv_usec as f64
}

/// The microseconds in user mode and in the kernel.
fn cpu_usage_of_process() -> Result<[f64; 2], Failure> {
    #[cfg(not(windows))]
    {
        let usage = resource_usage_of_process()?;
        Ok([microseconds(usage.ru_utime), microseconds(usage.ru_stime)])
    }
    #[cfg(windows)]
    {
        let usage = bun_sys::windows::process_info::cpu_usage()
            .map_err(|error| ("uv_getrusage", uv_error_of(error)))?;
        Ok([usage.user as f64, usage.system as f64])
    }
}

#[cfg(windows)]
fn uv_error_of(error: bun_sys::windows::Win32Error) -> c_int {
    use bun_sys::windows::Win32ErrorExt as _;
    bun_errno::errno_to_uv(error.to_node_errno())
}

/// The same of the thread that calls it.
fn cpu_usage_of_thread() -> Result<[f64; 2], Failure> {
    #[cfg(windows)]
    {
        let usage = bun_sys::windows::process_info::thread_cpu_usage()
            .map_err(|error| ("uv_getrusage_thread", uv_error_of(error)))?;
        Ok([usage.user as f64, usage.system as f64])
    }
    #[cfg(not(windows))]
    {
        let syscall = if cfg!(target_os = "macos") {
            "thread_info"
        } else {
            "getrusage"
        };
        bun_sys::thread_cpu_usage()
            .map(|usage| usage.map(|it| it as f64))
            .ok_or_else(|| (syscall, bun_sys::last_errno()))
    }
}

/// The own or inherited `user` and `system` of a former result.
fn read_previous_usage(global: &JSGlobalObject, previous: JSValue) -> JsResult<[JSValue; 2]> {
    let user = member_if_present(global, previous, b"user")?;
    let system = member_if_present(global, previous, b"system")?;
    Ok([user, system].map(|it| it.unwrap_or(JSValue::UNDEFINED)))
}

const NAMES_OF_PREVIOUS_USAGE: [&str; 2] = ["prevValue.user", "prevValue.system"];

fn number_of_usage(global: &JSGlobalObject, name: &str, value: JSValue) -> JsResult<f64> {
    value
        .get_number()
        .ok_or_else(|| throw_invalid_arg_type(global, name, "of type number", value))
}

fn check_range_of_usage(
    global: &JSGlobalObject,
    name: &str,
    number: f64,
    value: JSValue,
) -> JsResult<()> {
    if (0.0..=MAX_SAFE_INTEGER as f64).contains(&number) {
        return Ok(());
    }
    let code = ErrorCode::INVALID_ARG_VALUE_RangeError;
    let error = invalid_arg_value(global, code, name, value, "is invalid")?;
    error.put_non_enumerable(global, "cause", JSValue::UNDEFINED);
    Err(global.throw_value(error))
}

fn usage_since<'a>(cx: &mut JsScope<'a>, usage: [f64; 2], previous: [f64; 2]) -> JsLocal<'a> {
    let since = [
        (&b"user"[..], usage[0] - previous[0]),
        (&b"system"[..], usage[1] - previous[1]),
    ];
    object_of_numbers(cx, since)
}

pub(crate) fn cpu_usage<'a>(
    cx: &mut JsScope<'a>,
    previous: JsLocal<'a>,
) -> bindgen::Result<'a, JsLocal<'a>> {
    let global = cx.global();
    let usage = cpu_usage_of_process().map_err(|(syscall, errno)| {
        throw_system_error_with_message(global, "Failed to get CPU usage", syscall, errno)
    })?;
    let mut numbers = [0.0; 2];
    if !previous.is_undefined() {
        let previous = previous.to_js();
        if !previous.is_object() {
            let expected = "of type object";
            return Err(throw_invalid_arg_type(global, "prevValue", expected, previous).into());
        }
        let values = read_previous_usage(global, previous)?;
        let [user, system] = NAMES_OF_PREVIOUS_USAGE;
        numbers = [
            number_of_usage(global, user, values[0])?,
            number_of_usage(global, system, values[1])?,
        ];
        check_range_of_usage(global, user, numbers[0], values[0])?;
        check_range_of_usage(global, system, numbers[1], values[1])?;
    }
    Ok(usage_since(cx, usage, numbers))
}

pub(crate) fn thread_cpu_usage<'a>(
    cx: &mut JsScope<'a>,
    previous: JsLocal<'a>,
) -> bindgen::Result<'a, JsLocal<'a>> {
    let mut numbers = [0.0; 2];
    if !previous.is_undefined() {
        cx.default_realm().validate_object(previous, &"prevValue")?;
        let global = cx.global();
        let values = read_previous_usage(global, previous.to_js())?;
        for ((name, value), number) in
            (NAMES_OF_PREVIOUS_USAGE.into_iter().zip(values)).zip(&mut numbers)
        {
            *number = number_of_usage(global, name, value)?;
            check_range_of_usage(global, name, *number, value)?;
        }
    }
    let usage = cpu_usage_of_thread().map_err(|(syscall, errno)| {
        let message = "Failed to get thread CPU usage";
        throw_system_error_with_message(cx.global(), message, syscall, errno)
    })?;
    Ok(usage_since(cx, usage, numbers))
}

/// The numbers of [`resource_usage`], under Node.js's names and in its order.
#[cfg(not(windows))]
fn read_resource_usage() -> Result<[(&'static [u8], f64); 16], Failure> {
    let usage = resource_usage_of_process()?;
    let peak_kilobytes = if cfg!(target_os = "macos") {
        let peak = bun_sys::self_process_peak_memory_usage();
        (peak.unwrap_or(usage.ru_maxrss as usize) / 1024) as f64
    } else {
        usage.ru_maxrss as f64
    };
    Ok([
        (b"userCPUTime", microseconds(usage.ru_utime)),
        (b"systemCPUTime", microseconds(usage.ru_stime)),
        (b"maxRSS", peak_kilobytes),
        (b"sharedMemorySize", usage.ru_ixrss as f64),
        (b"unsharedDataSize", usage.ru_idrss as f64),
        (b"unsharedStackSize", usage.ru_isrss as f64),
        (b"minorPageFault", usage.ru_minflt as f64),
        (b"majorPageFault", usage.ru_majflt as f64),
        (b"swappedOut", usage.ru_nswap as f64),
        (b"fsRead", usage.ru_inblock as f64),
        (b"fsWrite", usage.ru_oublock as f64),
        (b"ipcSent", usage.ru_msgsnd as f64),
        (b"ipcReceived", usage.ru_msgrcv as f64),
        (b"signalsCount", usage.ru_nsignals as f64),
        (b"voluntaryContextSwitches", usage.ru_nvcsw as f64),
        (b"involuntaryContextSwitches", usage.ru_nivcsw as f64),
    ])
}

/// The same. Windows counts seven of them, and the others are 0.
#[cfg(windows)]
fn read_resource_usage() -> Result<[(&'static [u8], f64); 16], Failure> {
    let usage = bun_sys::windows::process_info::resource_usage()
        .map_err(|error| ("uv_getrusage", uv_error_of(error)))?;
    Ok([
        (b"userCPUTime", usage.cpu.user as f64),
        (b"systemCPUTime", usage.cpu.system as f64),
        (b"maxRSS", (usage.peak_working_set_bytes / 1024) as f64),
        (b"sharedMemorySize", 0.0),
        (b"unsharedDataSize", 0.0),
        (b"unsharedStackSize", 0.0),
        (b"minorPageFault", 0.0),
        (b"majorPageFault", usage.page_fault_count as f64),
        (b"swappedOut", 0.0),
        (b"fsRead", usage.read_operation_count as f64),
        (b"fsWrite", usage.write_operation_count as f64),
        (b"ipcSent", 0.0),
        (b"ipcReceived", 0.0),
        (b"signalsCount", 0.0),
        (b"voluntaryContextSwitches", 0.0),
        (b"involuntaryContextSwitches", 0.0),
    ])
}

pub(crate) fn resource_usage<'a>(cx: &mut JsScope<'a>) -> bindgen::Result<'a, JsLocal<'a>> {
    match read_resource_usage() {
        Ok(numbers) => Ok(object_of_numbers(cx, numbers)),
        Err((syscall, errno)) if cfg!(windows) => {
            Err(throw_system_error(cx.global(), syscall, errno).into())
        }
        Err((syscall, errno)) => {
            let message = "Failed to get resource usage";
            Err(throw_system_error_with_message(cx.global(), message, syscall, errno).into())
        }
    }
}

fn resident_set_size(global: &JSGlobalObject) -> JsResult<f64> {
    bun_sys::self_process_memory_usage()
        .map(|bytes| bytes as f64)
        .ok_or_else(|| {
            let message = "Failed to get memory usage";
            throw_system_error_with_message(global, message, "memoryUsage", bun_sys::last_errno())
        })
}

pub(crate) fn memory_usage_rss(cx: &mut JsScope<'_>) -> JsResult<f64> {
    resident_set_size(cx.global())
}

/// What the engine says of its memory, in bytes.
#[repr(C)]
#[derive(Default)]
struct HeapUsage {
    total: usize,
    /// As of the end of the last collection, because counting it now would walk the whole heap. All of it before the first.
    used: usize,
    external: usize,
    /// Only of those that JavaScript has seen: the engine makes the `ArrayBuffer` of a typed array when it is asked for.
    array_buffers: usize,
}

unsafe extern "C" {
    safe fn Bun__Process__heapUsage(global: &JSGlobalObject, usage: &mut HeapUsage);
}

pub(crate) fn memory_usage<'a>(cx: &mut JsScope<'a>) -> bindgen::Result<'a, JsLocal<'a>> {
    let global = cx.global();
    let resident = resident_set_size(global)?;
    let mut heap = HeapUsage::default();
    Bun__Process__heapUsage(global, &mut heap);
    let numbers = [
        (&b"rss"[..], resident),
        (&b"heapTotal"[..], heap.total as f64),
        (&b"heapUsed"[..], heap.used as f64),
        (&b"external"[..], heap.external as f64),
        (&b"arrayBuffers"[..], heap.array_buffers as f64),
    ];
    Ok(object_of_numbers(cx, numbers))
}
