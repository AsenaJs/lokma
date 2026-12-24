//! What `common` and `i18n` cannot do without `unsafe`: calls of the C library and Windows, and the linked data.

pub(crate) mod engine;
pub(crate) mod file;
pub(crate) mod host;
#[cfg(unix)]
mod host_unix;
#[cfg(windows)]
mod host_windows;
#[cfg(bun_engine_quickjs)]
pub(crate) mod lokma_package;
pub(crate) mod package;
pub(crate) mod ptr;
