//! Makes a runtime for one program out of the finished one, without a linker.
//!
//! The build writes into the runtime what the linker knew ([`Tables`], `scripts/build/lokma/cut-tables.ts`): every
//! section it placed, and every reference from one to another. [`compact`] lays the sections of `.rodata` and `.text`
//! out anew and writes each reference to them again. Data that can be written keeps its address.
//!
//! [`Rules`] say what lets a part of the runtime stay (`scripts/build/lokma/cut-rules.ts`), and [`Rules::keep`] follows them
//! for the words that a program uses. [`cut`] is [`compact`] with only that.
//!
//! [`shadow`] writes down what a cut would leave out, for a run that shows whether anything needs it.
//!
//! ELF for x86-64 and arm64.

mod add_on;
mod arm64;
mod code_text;
mod compact;
mod dynamic;
mod elf;
mod error;
mod exports;
mod features;
mod keep;
mod languages;
mod macho;
mod placement;
mod rules;
mod shadow;
mod tables;
mod words;

pub use compact::{Order, compact, cut};
pub use error::Error;
pub use features::mark_features;
pub use keep::{asks_for_bundler, asks_for_test_runner, bytes_of_languages, loadable_modules, modules_in_doubt, served, words_to_keep};
pub use languages::codes_of_tag;
pub use macho::take_tables_out;
pub use rules::{Backwards, Kept, Missing, Rules};
pub use shadow::shadow;
pub use tables::{Reference, ReferenceKind, Section, Tables, length_of_tables};
pub use words::{DEFAULT_EXPORT, Needs, Words, identifiers};
