//! `process.execve()`

use bun_jsc::ErrorCode;
use bun_jsc::bindgen::{self, JsLocal, JsScope};

#[cfg(windows)]
pub(crate) fn execve<'a>(
    cx: &mut JsScope<'a>,
    _path: JsLocal<'a>,
    _arguments: JsLocal<'a>,
    _environment: JsLocal<'a>,
) -> bindgen::Result<'a, ()> {
    begin(cx)?;
    let message = "The feature process.execve is unavailable on the current platform, which is being used to run Node.js";
    let code = ErrorCode::FEATURE_UNAVAILABLE_ON_PLATFORM;
    Err(cx.heap.error_with_code(code, format_args!("{message}")))
}

#[cfg(unix)]
pub(crate) use posix::execve;

/// Refuses a worker, and warns once in a process.
fn begin<'a>(cx: &mut JsScope<'a>) -> bindgen::Result<'a, ()> {
    use core::sync::atomic::{AtomicBool, Ordering};
    static HAS_WARNED: AtomicBool = AtomicBool::new(false);

    if !cx.global().bun_vm().is_main_thread.get() {
        let message = format_args!("Calling process.execve is not supported in workers");
        let code = ErrorCode::WORKER_UNSUPPORTED_OPERATION;
        return Err(cx.heap.error_with_code(code, message));
    }
    if !HAS_WARNED.swap(true, Ordering::Relaxed) {
        let message = b"process.execve is an experimental feature and might change at any time";
        let warning = cx.heap.create_latin1_string(message).as_value();
        let kind = cx.heap.create_latin1_string(b"ExperimentalWarning");
        let undefined = JsLocal::UNDEFINED;
        bun_jsc::process::emit_warning(cx, warning, kind.as_value(), undefined, undefined)?;
    }
    Ok(())
}

#[cfg(unix)]
mod posix {
    use core::ffi::{CStr, c_char, c_int};
    use std::ffi::CString;

    use bun_core::EncodedSlice;
    use bun_jsc::bindgen::{self, JsLocal, JsScope};
    use bun_jsc::{
        EncodedSliceJsc as _, ErrorCode, JSGlobalObject, JSPropertyIterator,
        JSPropertyIteratorOptions, JSValue, JsResult,
    };

    use crate::node::process_errors::{
        describe_errno, throw_invalid_arg_type, throw_invalid_arg_value,
    };

    const WITHOUT_NULL_BYTES: &str = "must be a string without null bytes";

    /// The text for the system. `None` if it has a null byte.
    fn text_of(string: &bun_core::String) -> Option<CString> {
        CString::new(&*string.to_utf8()).ok()
    }

    fn read_text(global: &JSGlobalObject, name: &str, value: JSValue) -> JsResult<CString> {
        let text = if value.is_string_literal() {
            text_of(&value.to_bun_string(global)?)
        } else {
            None
        };
        text.ok_or_else(|| {
            let code = ErrorCode::INVALID_ARG_VALUE;
            throw_invalid_arg_value(global, code, name, value, WITHOUT_NULL_BYTES)
        })
    }

    fn read_arguments(global: &JSGlobalObject, list: JSValue) -> JsResult<Vec<CString>> {
        let length = list.get_length(global)? as u32;
        let mut arguments = Vec::new();
        for index in 0..length {
            let item = list.get_index(global, index)?;
            arguments.push(read_text(global, &format!("args[{index}]"), item)?);
        }
        Ok(arguments)
    }

    /// `NAME=value` for each variable. `TZ` and the like are there and `undefined` while they are not set.
    fn read_environment(global: &JSGlobalObject, environment: JSValue) -> JsResult<Vec<CString>> {
        let options = JSPropertyIteratorOptions {
            skip_empty_name: false,
            include_value: true,
            ..Default::default()
        };
        let object = environment.to_object(global)?;
        let variables = JSPropertyIterator::init(global, object, options)?;
        let mut entries = Vec::with_capacity(variables.len);
        while let Some((name, value)) = variables.next()? {
            if value.is_undefined() {
                continue;
            }
            let entry = if value.is_string_literal() {
                let mut entry = name.to_utf8().into_owned().to_vec();
                entry.push(b'=');
                entry.extend_from_slice(&value.to_bun_string(global)?.to_utf8());
                CString::new(entry).ok()
            } else {
                None
            };
            entries.push(entry.ok_or_else(|| {
                let reason = "must be an object with string keys and values without null bytes";
                let code = ErrorCode::INVALID_ARG_VALUE;
                throw_invalid_arg_value(global, code, "env", environment, reason)
            })?);
        }
        Ok(entries)
    }

    fn create_array_of_texts(global: &JSGlobalObject, texts: &[CString]) -> JsResult<JSValue> {
        JSValue::create_array_from_iter(global, texts.iter(), |text| {
            bun_jsc::bun_string_jsc::create_utf8_for_js(global, text.as_bytes())
        })
    }

    fn read_published(
        global: &JSGlobalObject,
        name: &str,
        list: JSValue,
    ) -> JsResult<Vec<CString>> {
        let mut texts = Vec::new();
        let mut index = 0;
        while u64::from(index) < list.get_length(global)? {
            let item = list.get_index(global, index)?;
            let text = text_of(&item.to_bun_string(global)?).ok_or_else(|| {
                let (name, code) = (format!("{name}[{index}]"), ErrorCode::INVALID_ARG_VALUE);
                throw_invalid_arg_value(global, code, &name, item, WITHOUT_NULL_BYTES)
            })?;
            texts.push(text);
            index += 1;
        }
        Ok(texts)
    }

    /// A subscriber can change both lists.
    fn publish(
        global: &JSGlobalObject,
        hook: JSValue,
        path: JSValue,
        arguments: &mut Vec<CString>,
        environment: &mut Vec<CString>,
    ) -> JsResult<()> {
        let argument_list = create_array_of_texts(global, arguments)?;
        let environment_list = create_array_of_texts(global, environment)?;
        let operands = [path, argument_list, environment_list];
        hook.call_for_running_script(global, JSValue::UNDEFINED, &operands)?;
        *arguments = read_published(global, "args", argument_list)?;
        *environment = read_published(global, "env", environment_list)?;
        Ok(())
    }

    pub(crate) fn execve<'a>(
        cx: &mut JsScope<'a>,
        path: JsLocal<'a>,
        arguments: JsLocal<'a>,
        environment: JsLocal<'a>,
    ) -> bindgen::Result<'a, ()> {
        super::begin(cx)?;
        let path_value = path.to_js();
        if !path_value.is_string_literal() {
            let expected = "of type string";
            return Err(
                throw_invalid_arg_type(cx.global(), "execPath", expected, path_value).into(),
            );
        }
        if !arguments.is_undefined() && !arguments.to_js().is_array() {
            cx.validate_array(arguments, c"args")?;
        }
        let path_text = read_text(cx.global(), "execPath", path_value)?;
        let mut texts_of_arguments = if arguments.is_undefined() {
            Vec::new()
        } else {
            read_arguments(cx.global(), arguments.to_js())?
        };
        let environment = if environment.is_undefined() {
            bun_jsc::process::environment_object(cx)?.as_value()
        } else {
            environment
        };
        cx.default_realm().validate_object(environment, &"env")?;
        let mut variables = read_environment(cx.global(), environment.to_js())?;
        if let Some(hook) = bun_jsc::process::hook_of_execve(&cx.heap) {
            let global = cx.global();
            let hook = hook.to_js();
            publish(
                global,
                hook,
                path_value,
                &mut texts_of_arguments,
                &mut variables,
            )?;
        }
        let (syscall, errno) = replace_process(&path_text, &texts_of_arguments, &variables);
        let global = cx.global();
        if syscall == "fcntl" {
            return Err(
                crate::node::process_errors::throw_system_error(global, syscall, errno).into(),
            );
        }
        Err(create_error_of_execve(global, path_value, errno)?.into())
    }

    /// As Node.js's `ErrnoException`: `errno`, `code`, `syscall` and `path`
    fn create_error_of_execve(
        global: &JSGlobalObject,
        path: JSValue,
        errno: c_int,
    ) -> JsResult<bun_jsc::JsError> {
        let (name, description) = describe_errno(errno);
        let path_text = path.to_bun_string(global)?;
        let error =
            global.create_error_instance(format_args!("{name}, {description} '{path_text}'"));
        let text = |text: &'static str| EncodedSlice::latin1(text.as_bytes()).to_js(global);
        error.put(global, b"errno", JSValue::js_number_from_int32(errno));
        error.put(global, b"code", text(name));
        error.put(global, b"syscall", text("execve"));
        error.put(global, b"path", path);
        Ok(global.throw_value(error))
    }

    /// The flags of stdin, stdout and stderr as they were. The new program inherits the three.
    struct FlagsOfStandardStreams([c_int; 3]);

    impl FlagsOfStandardStreams {
        /// The number of the error if a flag cannot be changed, and then none is.
        ///
        /// `fcntl` with these commands takes and gives numbers.
        fn clear_close_on_exec() -> Result<Self, c_int> {
            let mut changed = Self([-1; 3]);
            for fd in 0..3 {
                let flags = unsafe { libc::fcntl(fd, libc::F_GETFD) };
                let cleared = flags & !libc::FD_CLOEXEC;
                if flags < 0
                    || (cleared != flags && unsafe { libc::fcntl(fd, libc::F_SETFD, cleared) } < 0)
                {
                    let errno = bun_sys::last_errno();
                    changed.restore();
                    return Err(errno);
                }
                if cleared != flags {
                    changed.0[fd as usize] = flags;
                }
            }
            Ok(changed)
        }

        /// As above.
        fn restore(&self) {
            for (fd, &flags) in (0..).zip(&self.0) {
                if flags >= 0 {
                    unsafe { libc::fcntl(fd, libc::F_SETFD, flags) };
                }
            }
        }
    }

    fn pointers_to(texts: &[CString]) -> Vec<*const c_char> {
        texts
            .iter()
            .map(|text| text.as_ptr())
            .chain([core::ptr::null()])
            .collect()
    }

    /// Returns only if it fails, with the call that did and the number of the error.
    fn replace_process(
        path: &CStr,
        arguments: &[CString],
        environment: &[CString],
    ) -> (&'static str, c_int) {
        let flags = match FlagsOfStandardStreams::clear_close_on_exec() {
            Ok(flags) => flags,
            Err(errno) => return ("fcntl", errno),
        };
        let errno = run_in_place(path, &pointers_to(arguments), &pointers_to(environment));
        flags.restore();
        ("execve", errno)
    }

    /// Every descriptor above the standard three is closed on the way. What is marked here stays marked if the call fails,
    /// which changes nothing for this program.
    ///
    /// `fcntl`, `sysconf` and `bun_close_range` take numbers. The two lists end with a null pointer, their texts and `path`
    /// end with NUL, and all outlive the call. The masks are on this frame.
    #[cfg(not(target_os = "macos"))]
    fn run_in_place(
        path: &CStr,
        arguments: &[*const c_char],
        environment: &[*const c_char],
    ) -> c_int {
        unsafe extern "C" {
            safe fn bun_close_range(start: u32, end: u32, flags: u32) -> isize;
        }
        const CLOSE_RANGE_CLOEXEC: u32 = 1 << 2;
        const MOST_DESCRIPTORS: c_int = 65536;
        unsafe {
            if bun_close_range(3, u32::MAX, CLOSE_RANGE_CLOEXEC) != 0 {
                let limit = libc::sysconf(libc::_SC_OPEN_MAX) as c_int;
                let limit = if (0..=MOST_DESCRIPTORS).contains(&limit) {
                    limit
                } else {
                    MOST_DESCRIPTORS
                };
                for fd in 3..limit {
                    let flags = libc::fcntl(fd, libc::F_GETFD);
                    if flags >= 0 {
                        libc::fcntl(fd, libc::F_SETFD, flags | libc::FD_CLOEXEC);
                    }
                }
            }
            let mut none: libc::sigset_t = bun_core::ffi::zeroed();
            let mut previous: libc::sigset_t = bun_core::ffi::zeroed();
            libc::sigemptyset(&raw mut none);
            libc::pthread_sigmask(libc::SIG_SETMASK, &raw const none, &raw mut previous);
            libc::execve(path.as_ptr(), arguments.as_ptr(), environment.as_ptr());
            let errno = bun_sys::last_errno();
            libc::pthread_sigmask(
                libc::SIG_SETMASK,
                &raw const previous,
                core::ptr::null_mut(),
            );
            errno
        }
    }

    /// macOS closes the descriptors itself, in the same step.
    ///
    /// The attributes and the actions are initialized before they are used and destroyed after. The lists are as above.
    #[cfg(target_os = "macos")]
    fn run_in_place(
        path: &CStr,
        arguments: &[*const c_char],
        environment: &[*const c_char],
    ) -> c_int {
        unsafe extern "C" {
            fn posix_spawn_file_actions_addinherit_np(
                actions: *mut libc::posix_spawn_file_actions_t,
                fd: c_int,
            ) -> c_int;
        }
        let flags = libc::POSIX_SPAWN_CLOEXEC_DEFAULT
            | libc::POSIX_SPAWN_SETEXEC
            | libc::POSIX_SPAWN_SETSIGMASK;
        let mut attributes = core::mem::MaybeUninit::uninit();
        let mut actions = core::mem::MaybeUninit::uninit();
        let mut none: libc::sigset_t = bun_core::ffi::zeroed();
        let mut pid: libc::pid_t = 0;
        unsafe {
            libc::posix_spawnattr_init(attributes.as_mut_ptr());
            libc::posix_spawn_file_actions_init(actions.as_mut_ptr());
            libc::sigemptyset(&raw mut none);
            libc::posix_spawnattr_setsigmask(attributes.as_mut_ptr(), &raw const none);
            libc::posix_spawnattr_setflags(attributes.as_mut_ptr(), flags as _);
            for fd in 0..3 {
                posix_spawn_file_actions_addinherit_np(actions.as_mut_ptr(), fd);
            }
            let errno = libc::posix_spawn(
                &raw mut pid,
                path.as_ptr(),
                actions.as_ptr(),
                attributes.as_ptr(),
                arguments.as_ptr().cast(),
                environment.as_ptr().cast(),
            );
            libc::posix_spawn_file_actions_destroy(actions.as_mut_ptr());
            libc::posix_spawnattr_destroy(attributes.as_mut_ptr());
            errno
        }
    }
}
