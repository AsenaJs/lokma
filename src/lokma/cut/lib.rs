//! Makes a runtime for one program out of the finished one, without a linker.
//!
//! The build writes into the runtime what the linker knew ([`Tables`], `scripts/build/lokma/cut-tables.ts`): every
//! section it placed, and every reference from one to another. [`compact`] lays the sections of `.rodata` and `.text`
//! out anew and writes each reference to them again. Data that can be written keeps its address.
//!
//! x86-64 ELF only. Nothing here decides yet what may be left out: every section stays.

mod compact;
mod elf;
mod error;
mod tables;

pub use compact::{Order, compact};
pub use error::Error;
pub use tables::{Reference, ReferenceKind, Section, Tables, length_of_tables};
