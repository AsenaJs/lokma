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

/// The languages of `--trim-locales`. A template keeps them all, and an executable without the data of ICU has none to cut.
/// The tables are where this `bun` has them: a build from another one fails at the first table that is none.
#[cfg(bun_engine_quickjs)]
fn kept_languages(request: &TrimRequest, plan: &TrimPlan) -> Result<Option<bun_trim::KeptLanguages>, TrimError> {
    use bun_trim::{Feature, Removal, TrimRequestError};

    unsafe extern "C" {
        static Bun__removableFeatureState: u8;
    }
    let Some(tags) = &request.locales else {
        return Ok(None);
    };
    if request.is_template || plan.removal_of(Feature::IntlLanguages) != Removal::Present {
        return Ok(None);
    }
    let mut codes = Vec::new();
    for tag in tags {
        let of_tag = lokma_cut::codes_of_tag(tag);
        if !of_tag.iter().any(|code| bun_icu::has_language(*code)) {
            return Err(TrimRequestError::UnknownLocale(tag.clone()).into());
        }
        codes.extend(of_tag);
    }
    let state = (&raw const Bun__removableFeatureState).addr();
    let distance = |table: *const u8| table.addr().wrapping_sub(state) as i64;
    let (languages, shared) = bun_icu::tables();
    Ok(Some(bun_trim::KeptLanguages {
        codes,
        to_languages: distance(languages),
        to_shared: distance(shared),
    }))
}

#[cfg(not(bun_engine_quickjs))]
fn kept_languages(_: &TrimRequest, _: &TrimPlan) -> Result<Option<bun_trim::KeptLanguages>, TrimError> {
    Ok(None)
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
            if let Some(kept) = kept_languages(request, &plan).map_err(CompileFailure::Trim)? {
                plan.keep_languages_only(kept);
            }
            Ok(Some(plan))
        }
    }
}
