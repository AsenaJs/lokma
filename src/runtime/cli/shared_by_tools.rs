//! What `bun check`, `bun lint` and `bun fmt` share, and other commands with them.

use bstr::BStr;
use bun_core::{Global, Output};

/// `process.versions.typescript`
#[unsafe(no_mangle)]
pub(crate) extern "C" fn Bun__typescript_version() -> *const core::ffi::c_char {
    bun_resolve_builtins::node_core_modules::VERSION_C.as_ptr()
}

pub(crate) fn working_directory() -> Vec<u8> {
    let mut buf = bun_paths::path_buffer_pool::get();
    match bun_core::getcwd(&mut buf) {
        Ok(cwd) => cwd.as_bytes().to_vec(),
        Err(err) => {
            Output::err(err, "Could not read the working directory", ());
            Global::exit(1);
        }
    }
}

/// Prints the output of `bun lint`, `bun fmt` or `bun check` and returns the exit code. `stdout` is the requested
/// output: the formatted text, the report, a list. `Output` drops write errors, and with exit code 0 a script like
/// `bun fmt --stdin-filepath f < f > f.tmp && mv f.tmp f` would then lose `f` on a full disk. So that's an error here.
/// A reader that has gone away (`| head`) isn't.
#[cfg_attr(bun_no_code_tools, expect(dead_code))]
pub(crate) fn print(stdout: &[u8], stderr: &[u8], exit_code: u8) -> u8 {
    finish(write_to_stdout(stdout), stderr, exit_code)
}

#[cfg_attr(bun_no_code_tools, expect(dead_code))]
pub(crate) fn write_to_stdout(text: &[u8]) -> bun_sys::Result<()> {
    bun_sys::write_all_to_stdio(bun_core::Fd::stdout(), text)
}

/// [`print`], after the write to standard output.
#[cfg_attr(bun_no_code_tools, expect(dead_code))]
pub(crate) fn finish(write_result: bun_sys::Result<()>, stderr: &[u8], exit_code: u8) -> u8 {
    Output::error_writer().write_all(stderr);
    let reader_is_gone = |error: &bun_sys::Error| {
        use bun_sys::E;
        matches!(error.get_errno(), E::EPIPE | E::ENOTCONN | E::ECONNRESET)
    };
    let exit_code = match write_result {
        Err(error) if !reader_is_gone(&error) => {
            let why = error.msg().unwrap_or(b"unknown error");
            Output::err_generic(
                "Cannot write standard output: {}: {}",
                (BStr::new(error.name()), BStr::new(why)),
            );
            2
        }
        _ => exit_code,
    };
    Output::flush();
    exit_code
}
