//! `lokma build --compile --sealed` with a runtime that was laid out anew for the program (`src/lokma/cut`).
//!
//! It happens only when `LOKMA_CUT` is set, which is for the people who work on it: `linked` keeps the order of the
//! linker, a number mixes the sections by it. Every section stays, so the program has to run as before.

use bun_core::{Global, Output};
use bun_options_types::context::BundlerOptions;
use bun_options_types::trim::TrimRequest;
use lokma_cut::{Order, Tables, compact};

/// Makes `options` name the runtime that the program is packed into, and takes back the request to trim it, whose table
/// has the old addresses. Ends the build when the runtime cannot be made.
pub(crate) fn replace_runtime(options: &mut BundlerOptions) {
    let Some(setting) = bun_core::getenv_z(bun_core::zstr!("LOKMA_CUT")) else {
        return;
    };
    if !options.trim.sealed {
        return;
    }
    match make_runtime(setting, options) {
        Ok(path) => {
            options.compile_executable_path = Some(path);
            options.trim = TrimRequest::default();
        }
        Err(reason) => {
            Output::err_generic("cannot lay the runtime out anew: {}", (reason.as_str(),));
            Global::exit(1);
        }
    }
}

fn order_of(setting: &[u8]) -> Option<Order> {
    if setting == b"linked" {
        return Some(Order::AsLinked);
    }
    let number = core::str::from_utf8(setting).ok()?.parse().ok()?;
    Some(Order::Shuffled(number))
}

/// Gives the path of the new runtime. It lies in memory, and is gone when the build ends.
fn make_runtime(setting: &[u8], options: &BundlerOptions) -> Result<Box<[u8]>, String> {
    let order = order_of(setting).ok_or("LOKMA_CUT is neither `linked` nor a number")?;
    let template = match &options.compile_executable_path {
        Some(path) => &path[..],
        None if options.compile_target.is_default() => bun_core::self_exe_path()
            .map_err(|error| error.name().to_owned())?
            .as_bytes(),
        None => {
            return Err("the runtime of another platform needs --compile-executable-path".into());
        }
    };
    let runtime = bun_sys::File::read_from(bun_sys::Fd::cwd(), template)
        .map_err(|error| error.to_string())?;
    let new = Tables::read(&runtime)
        .and_then(|tables| compact(&runtime, &tables, order))
        .map_err(|error| error.to_string())?;
    keep_in_memory(&new).map_err(|error| error.to_string())
}

#[cfg(target_os = "linux")]
fn keep_in_memory(runtime: &[u8]) -> bun_sys::Result<Box<[u8]>> {
    let fd = bun_sys::memfd_create(c"lokma-runtime".into(), bun_sys::MemfdFlags::NonExecutable)?;
    let file = core::mem::ManuallyDrop::new(bun_sys::File::from_fd(fd));
    file.write_all(runtime)?;
    Ok(format!("/proc/self/fd/{}", fd.native()).into_bytes().into())
}

#[cfg(not(target_os = "linux"))]
fn keep_in_memory(_: &[u8]) -> bun_sys::Result<Box<[u8]>> {
    Err(bun_sys::Error::from_code(
        bun_sys::E::EOPNOTSUPP,
        bun_sys::Tag::open,
    ))
}
