//! `bun compile` and `--aot` in a build without the ahead-of-time compiler (`--code-tools=off`): they say so and fail.

use super::printing::exit_with_failure;
use super::{CompileCommand, CompileFailure, CompileOutcome, CompileProduct, RequestOrigin};
use crate::cli::command::{Context, ContextData};

pub(crate) const DEFAULT_LIBRARY_OUTDIR: &[u8] = b"dist";

fn exit_without_compiler(ctx: &ContextData, origin: RequestOrigin) -> ! {
    let target = &ctx.bundler_options.compile_target;
    exit_with_failure(ctx.log, origin, target, &CompileFailure::NoCompiler)
}

impl CompileCommand {
    pub(crate) fn exec(ctx: Context<'_>) -> Result<(), crate::Error> {
        exit_without_compiler(ctx, RequestOrigin::BuildFlag)
    }

    pub(crate) fn exec_command(ctx: Context<'_>) -> Result<(), crate::Error> {
        exit_without_compiler(ctx, RequestOrigin::CompileCommand)
    }
}

pub(crate) fn compile_from_context(
    _ctx: Context<'_>,
    _product: CompileProduct<'_>,
) -> Result<Result<CompileOutcome, CompileFailure>, crate::Error> {
    Ok(Err(CompileFailure::NoCompiler))
}
