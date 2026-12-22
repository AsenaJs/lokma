//! The functions of the compiler that speak of the program as the type checker sees it.

use bun_ast::Log;
use bun_sema::atom::Interner;
use bun_sema::check::aot::NamedValues;
use bun_sema::hir_from_data::DataValue;
use bun_sema::program::Files;
use bun_sema::session::Arena;

use crate::compile::{BuildFailed, Compilation};
use crate::diagnostic_codes::Code;
use crate::load::source_provider::SourceProvider;
use crate::options::Options;

bun_core::declare_linked! {
    pub fn bun_aot_compile(options: &Options<'_>, provider: &dyn SourceProvider, log: &mut Log) -> Result<Compilation, BuildFailed>;
    pub fn bun_aot_log_diagnostic(log: &Log, code: Code, arguments: &[&[u8]]);
    pub(crate) fn bun_aot_parse_json<'s>(text: &[u8], arena: &'s Arena, atoms: &Interner<'s>) -> Option<&'s DataValue<'s>>;
    pub fn bun_aot_name_values_of_unlinked_files<'a>(files: &'a Files<'_>) -> Box<dyn NamedValues + 'a>;
}
