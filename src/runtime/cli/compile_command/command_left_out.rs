//! What needs the ahead-of-time compiler, in a build without it (`--code-tools=off`): it says so and fails.

use super::named_entry_points::NamedBy;
use super::printing::exit_with_failure;
use super::{CompileCommand, CompileFailure, CompileOutcome, CompileProduct, RequestOrigin};
use crate::cli::command::{Context, ContextData};

fn exit_without_compiler(ctx: &ContextData, origin: RequestOrigin) -> ! {
    let target = &ctx.bundler_options.compile_target;
    exit_with_failure(ctx.log, origin, target, &CompileFailure::NoCompiler)
}

impl CompileCommand {
    pub(crate) fn exec(ctx: Context<'_>) -> Result<(), crate::Error> {
        exit_without_compiler(ctx, RequestOrigin::BuildFlag)
    }
}

pub(super) fn run(
    ctx: Context<'_>,
    origin: RequestOrigin,
    _named_by: NamedBy,
) -> Result<(), crate::Error> {
    exit_without_compiler(ctx, origin)
}

pub(crate) fn compile_from_context(
    _ctx: Context<'_>,
    _product: CompileProduct<'_>,
) -> Result<Result<CompileOutcome, CompileFailure>, crate::Error> {
    Ok(Err(CompileFailure::NoCompiler))
}
