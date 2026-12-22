//! `check_command` in a build without the type checker (`--code-tools=off`). Whatever would check types says that this
//! build cannot, and fails.

pub(crate) use super::shared_by_tools::working_directory;
use bun_bundler::options::TypeChecked;
use bun_core::{Global, Output, ZStr};
use bun_options_types::context::ContextData;
use bun_options_types::schema::api::TransformOptions;

const MISSING: &str = "the type checker is not in this build: it was built with --code-tools=off";

pub(crate) struct CheckCommand;

impl CheckCommand {
    pub(crate) fn exec(_ctx: &mut ContextData, _args: &[&ZStr]) -> ! {
        exit_without_checker()
    }

    pub(crate) fn exec_without_arguments(_ctx: &mut ContextData) -> ! {
        exit_without_checker()
    }
}

pub(crate) fn exit_without_checker() -> ! {
    Output::err_generic("{}", (MISSING,));
    Global::exit(1);
}

fn report_missing_checker(log: &bun_ast::Log) -> bool {
    log.add_error(None, bun_ast::Loc::EMPTY, MISSING.as_bytes());
    false
}

/// `--runExternalCode` allows a type check to start programs. Without a type check nothing asks.
pub(crate) fn is_allowed_to_run_code(_args: &[&ZStr], _passed_on: usize) -> bool {
    false
}

pub(crate) fn set_command_runs_external_code(_runs_external_code: bool) {}

pub(crate) fn command_runs_external_code() -> bool {
    false
}

/// What a check would call before it reads a file. No check runs, so there is no such function.
pub(crate) enum BeforeRead {}

#[allow(dead_code)]
pub(crate) struct EntryPoint<'a> {
    pub(crate) path: &'a [u8],
    pub(crate) loader: Option<bun_ast::Loader>,
    pub(crate) text: Option<&'a [u8]>,
}

impl<'a> EntryPoint<'a> {
    pub(crate) fn file(path: &'a [u8]) -> EntryPoint<'a> {
        EntryPoint {
            path,
            loader: None,
            text: None,
        }
    }
}

pub(crate) fn watching(_vm: &bun_jsc::virtual_machine::VirtualMachine) -> Option<BeforeRead> {
    None
}

pub(crate) fn check_before(
    _args: &TransformOptions,
    _entry_points: &[EntryPoint<'_>],
    _before_read: Option<BeforeRead>,
) -> bool {
    exit_without_checker()
}

pub(crate) fn check_project_before(
    _args: &TransformOptions,
    _before_read: Option<BeforeRead>,
) -> bool {
    exit_without_checker()
}

pub(crate) fn check_for_build_command(_checked: TypeChecked, log: &bun_ast::Log) -> bool {
    report_missing_checker(log)
}

pub(crate) fn check_for_bun_build(_checked: TypeChecked, log: &bun_ast::Log) -> bool {
    report_missing_checker(log)
}

pub(crate) fn check_for_bun_build_with_external_code(
    _checked: TypeChecked,
    log: &bun_ast::Log,
) -> bool {
    report_missing_checker(log)
}

pub(crate) fn check_and_emit_declarations_for_build_command(
    _checked: TypeChecked,
    log: &bun_ast::Log,
    _writes_package_json: bool,
) -> bool {
    report_missing_checker(log)
}

pub(crate) fn check_and_emit_declarations(
    _checked: TypeChecked,
    log: &bun_ast::Log,
    _writes_package_json: bool,
) -> bool {
    report_missing_checker(log)
}

pub(crate) fn check_and_emit_declarations_with_external_code(
    _checked: TypeChecked,
    log: &bun_ast::Log,
    _writes_package_json: bool,
) -> bool {
    report_missing_checker(log)
}
