//! A part of ICU's C API (README.md). Derived from ICU4C 79.1 (LICENSE.md). macOS uses the system's, except with quickjs-ng.
#![cfg(not(any(all(target_os = "macos", not(bun_engine_quickjs)), bun_system_icu)))]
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
pub use sys::engine::{has_icu, language_of_process, say_once_which_files_are_ignored};
#[cfg(bun_engine_quickjs)]
pub use sys::lokma_package::{has_language, is_language_removed, language_of_item, tables, take_removed};
