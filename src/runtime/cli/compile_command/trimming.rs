use bun_core::ZStr;
use bun_options_types::trim::TrimRequest;
use bun_standalone_graph::StandaloneModuleGraph::Flags;
use bun_standalone_graph::with_executable_image;
use bun_trim::{OptionRequirement, TrimError, TrimInput, TrimPlan, UsedFeatures};

use super::CompileFailure;
use crate::cli::startup_options::read_exec_argv;

pub(crate) fn collect_exec_argv_requirements(exec_argv: &[u8]) -> Vec<OptionRequirement> {
    read_exec_argv(exec_argv).requirements
}

pub(crate) fn trim_settings_of(
    flags: Flags,
    exec_argv: &[u8],
    embeds_source_maps: bool,
) -> bun_trim::ExecutableSettings {
    bun_trim::ExecutableSettings {
        autoloads_bunfig: !flags.contains(Flags::DISABLE_AUTOLOAD_BUNFIG),
        autoloads_package_json: !flags.contains(Flags::DISABLE_AUTOLOAD_PACKAGE_JSON),
        autoloads_tsconfig: !flags.contains(Flags::DISABLE_AUTOLOAD_TSCONFIG),
        embeds_source_maps,
        exec_argv: collect_exec_argv_requirements(exec_argv),
    }
}

pub(crate) fn plan_trimming(
    used: &UsedFeatures,
    settings: &bun_trim::ExecutableSettings,
    request: &TrimRequest,
    template: &ZStr,
) -> Result<Option<TrimPlan>, CompileFailure> {
    let input = TrimInput {
        used,
        settings,
        request,
    };
    if !input.removes_anything() {
        return Ok(None);
    }
    match with_executable_image(template, |image| bun_trim::plan(&input, image)) {
        Err(error) => Err(CompileFailure::TemplateUnreadable { error }),
        // Nobody asked: a Bun that can't be cut is copied whole.
        Ok(Err(TrimError::Unsupported(_))) if !request.is_enabled() => Ok(None),
        Ok(Err(error)) => Err(CompileFailure::Trim(error)),
        Ok(Ok(mut plan)) => {
            crate::cli::lokma_compile::keep_languages_only(request, &mut plan).map_err(CompileFailure::Trim)?;
            Ok(Some(plan))
        }
    }
}
