//! A part of ICU's C API (README.md). Derived from ICU4C 79.1 (LICENSE.md). macOS uses the system's.
#![cfg(not(any(target_os = "macos", bun_system_icu)))]
// The arguments come from JavaScript and a panic aborts the process.
#![deny(
    clippy::indexing_slicing,
    clippy::unwrap_used,
    clippy::expect_used,
    clippy::panic,
    clippy::unreachable
)]
#![warn(unused_must_use)]
#![feature(allocator_ext, fn_align)]

mod bun_collation;
mod bun_exports;
mod capi;
mod common;
mod i18n;
#[cfg(bun_engine_quickjs)]
pub mod lokma;
mod sys;

#[cfg(bun_engine_quickjs)]
pub use sys::engine::language_of_process;
#[cfg(bun_engine_quickjs)]
pub use sys::lokma_package::{has_language, is_language_removed, language_of_item, tables, take_removed};
