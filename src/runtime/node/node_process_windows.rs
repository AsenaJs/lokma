//! Windows implementations of what `BunProcess.cpp` gets from libc on POSIX.

use core::ffi::c_int;

use bun_sys::windows;

fn store_size(size: Option<usize>, out: &mut usize) -> c_int {
    let Some(size) = size else { return -1 };
    *out = size;
    0
}

#[unsafe(no_mangle)]
extern "C" fn getRSS(rss: &mut usize) -> c_int {
    store_size(bun_sys::self_process_memory_usage(), rss)
}

#[unsafe(no_mangle)]
extern "C" fn getPeakRSS(peak: &mut usize) -> c_int {
    store_size(bun_sys::self_process_peak_memory_usage(), peak)
}

#[unsafe(no_mangle)]
extern "C" fn Bun__Process__getParentId() -> i32 {
    windows::parent_process_id().map_or(-1, |id| id as i32)
}

#[unsafe(no_mangle)]
extern "C" fn Bun__Process__writeAllToStdio(fd: i32, bytes: bun_core::ffi::FfiSlice<'_>) -> bool {
    bun_sys::write_all_to_stdio(bun_sys::Fd::from_crt(fd), bytes.as_slice()).is_ok()
}
