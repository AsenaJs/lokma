//! `process.kill()`, `process._kill()` and `process.abort()`

use core::ffi::c_int;

use bun_jsc::bindgen::{self, JsLocal, JsScope};
use bun_jsc::{ErrorCode, JSGlobalObject, JSValue, JsResult, process_signals};

use super::process_errors::{throw_invalid_arg_type, throw_system_error};

pub(crate) fn abort() {
    #[cfg(unix)]
    {
        process_signals::give_default_action(libc::SIGABRT);
        end_with_abort();
    }
    #[cfg(windows)]
    {
        unsafe extern "C" {
            safe fn _exit(code: c_int) -> !;
        }
        /// What a shell shows for a process that has aborted. The C runtime of Windows would exit with 3.
        const ABORTED: c_int = 134;
        bun_core::output::source::stdio::restore();
        _exit(ABORTED);
    }
}

/// `abort` takes nothing and does not return.
#[cfg(unix)]
fn end_with_abort() -> ! {
    unsafe { libc::abort() }
}

fn own_pid() -> c_int {
    #[cfg(unix)]
    return bun_core::ffi::getpid();
    #[cfg(windows)]
    return std::process::id() as c_int;
}

/// A signal to -1 never comes back to its sender, not even to one in the process group 1.
#[cfg(unix)]
fn reaches_this_process(pid: c_int, own_pid: c_int) -> bool {
    pid == own_pid || pid == 0 || (pid < -1 && pid == -own_process_group())
}

/// `getpgrp` takes nothing and cannot fail.
#[cfg(unix)]
fn own_process_group() -> c_int {
    unsafe { libc::getpgrp() }
}

/// Whether the signal is sure to end this process: it reaches the process, it is one that programs end themselves with,
/// and its default action is what it meets. Any other may leave the process running.
///
/// `sigaction` and `pthread_sigmask` only read, into values of this frame, which a call that succeeds has filled.
#[cfg(unix)]
fn ends_this_process(pid: c_int, own_pid: c_int, signal: c_int) -> bool {
    unsafe extern "C" {
        fn onExitSignal(number: c_int);
        fn Bun__raiseDefaultAction(number: c_int);
    }
    if !reaches_this_process(pid, own_pid) {
        return false;
    }
    if signal == libc::SIGKILL {
        return true;
    }
    if ![libc::SIGHUP, libc::SIGINT, libc::SIGQUIT, libc::SIGTERM].contains(&signal) {
        return false;
    }
    let mut blocked: libc::sigset_t = bun_core::ffi::zeroed();
    let mut current: libc::sigaction = bun_core::ffi::zeroed();
    unsafe {
        if libc::pthread_sigmask(libc::SIG_SETMASK, core::ptr::null(), &raw mut blocked) != 0
            || libc::sigismember(&raw const blocked, signal) != 0
            || libc::sigaction(signal, core::ptr::null(), &raw mut current) != 0
        {
            return false;
        }
    }
    let handlers_that_raise_it_again: [unsafe extern "C" fn(c_int); 2] =
        [onExitSignal, Bun__raiseDefaultAction];
    current.sa_flags & libc::SA_SIGINFO == 0
        && (current.sa_sigaction == libc::SIG_DFL
            || handlers_that_raise_it_again
                .iter()
                .any(|&handler| current.sa_sigaction == handler as usize as libc::sighandler_t))
}

/// The same. These are the signals for which `Bun__killProcess` ends a process.
#[cfg(windows)]
fn ends_this_process(pid: c_int, own_pid: c_int, signal: c_int) -> bool {
    let ending = [&b"SIGINT"[..], b"SIGTERM", b"SIGKILL", b"SIGQUIT"];
    (pid == own_pid || pid == 0)
        && ending
            .iter()
            .any(|name| process_signals::number_of(name) == Some(signal))
}

/// Returns 0 or the number of the error.
///
/// `kill` takes two numbers.
#[cfg(unix)]
fn send_signal(pid: c_int, own_pid: c_int, signal: c_int) -> c_int {
    unsafe extern "C" {
        safe fn CrashHandler__isCrashSignal(signal: c_int) -> bool;
        safe fn Bun__willSendSignalToSelf(signal: c_int);
    }
    if reaches_this_process(pid, own_pid) {
        if CrashHandler__isCrashSignal(signal)
            && process_signals::is_forwarded(signal) == Some(false)
        {
            process_signals::give_default_action(signal);
        }
        Bun__willSendSignalToSelf(signal);
    }
    match unsafe { libc::kill(pid, signal) } {
        0 => 0,
        _ => bun_sys::last_errno(),
    }
}

/// Returns 0 or the number of the error.
#[cfg(windows)]
fn send_signal(pid: c_int, own_pid: c_int, signal: c_int) -> c_int {
    unsafe extern "C" {
        safe fn Bun__killProcess(pid: c_int, signal: c_int) -> c_int;
    }
    if ends_this_process(pid, own_pid, signal) {
        bun_core::output::source::stdio::restore();
    }
    Bun__killProcess(pid, signal)
}

pub(crate) fn really_kill<'a>(cx: &mut JsScope<'a>, arguments: &'a [JsLocal<'a>]) -> JsResult<i32> {
    unsafe extern "C" {
        safe fn Bun__writeProfilesBeforeSelfKill(signal_ends_process: bool);
    }
    let global = cx.global();
    let &[pid, signal, ..] = arguments else {
        return Err(global.throw(format_args!("Not enough arguments")));
    };
    let pid = pid.to_js().coerce_to_i32(global)?;
    let signal = signal.to_js().coerce_to_i32(global)?;
    let own_pid = own_pid();
    let may_reach_itself = [0, -1, own_pid, -own_pid].contains(&pid);
    let is_heard = global.bun_vm().is_main_thread.get() && process_signals::has_listener(signal);
    if signal > 0 && may_reach_itself && !is_heard {
        Bun__writeProfilesBeforeSelfKill(ends_this_process(pid, own_pid, signal));
    }
    Ok(send_signal(pid, own_pid, signal))
}

fn read_signal(global: &JSGlobalObject, signal: JSValue) -> JsResult<c_int> {
    if signal.is_undefined_or_null() {
        return Ok(bun_core::SignalCode::SIGTERM as c_int);
    }
    if signal.is_number() {
        return signal.coerce_to_i32(global);
    }
    if !signal.is_string_literal() {
        let expected = "of type string or number";
        return Err(throw_invalid_arg_type(global, "signal", expected, signal));
    }
    let name = signal.to_bun_string(global)?;
    process_signals::number_of(&name.to_utf8()).ok_or_else(|| {
        global
            .err(
                ErrorCode::UNKNOWN_SIGNAL,
                format_args!("Unknown signal: {name}"),
            )
            .throw()
    })
}

pub(crate) fn kill<'a>(
    cx: &mut JsScope<'a>,
    pid: JsLocal<'a>,
    signal: JsLocal<'a>,
) -> bindgen::Result<'a, bool> {
    let global = cx.global();
    let number = pid.to_js().coerce_to_i32(global)?;
    if !is_loosely_equal(global, pid.to_js(), number)? {
        return Err(throw_invalid_arg_type(global, "pid", "of type number", pid.to_js()).into());
    }
    let signal = read_signal(global, signal.to_js())?;
    let process = bun_jsc::process::process_object(&cx.heap);
    let global = cx.global();
    let really_kill = (process.to_js().get(global, b"_kill")?)
        .filter(|function| function.is_callable())
        .ok_or_else(|| global.throw_type_error(format_args!("process._kill is not a function")))?;
    let arguments = [number, signal].map(JSValue::js_number_from_int32);
    let global_this = JSValue::ZERO;
    let errno = really_kill
        .call_for_running_script(global, global_this, &arguments)?
        .coerce_to_i32(global)?;
    if errno != 0 {
        return Err(throw_system_error(global, "kill", errno).into());
    }
    Ok(true)
}

/// `value == number`, where `number` is what `value | 0` gave
fn is_loosely_equal(global: &JSGlobalObject, value: JSValue, number: i32) -> JsResult<bool> {
    unsafe extern "C" {
        safe fn Bun__Process__isLooselyEqual(
            global: &JSGlobalObject,
            left: JSValue,
            right: JSValue,
        ) -> bool;
    }
    let number = JSValue::js_number_from_int32(number);
    bun_jsc::call_check_slow(global, || {
        Bun__Process__isLooselyEqual(global, value, number)
    })
}
