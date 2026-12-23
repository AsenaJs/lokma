//! The texts that `toLocale…String` and `Intl` make, for English and Turkish. No engine and no I/O: `src/jsc/intl_format.rs` reads
//! the zone files and exports these functions to `src/quickjs/glue/intl_format.c`, which reads the options.
//!
//! `README.md` says where the tables come from and what is not built.

#![forbid(unsafe_code)]

pub mod collation;
pub mod date;
pub mod names;
pub mod number;
pub mod parts;
mod tables;
pub mod zone;

#[cfg(test)]
mod tests;
