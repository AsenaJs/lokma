#[cfg(not(bun_no_code_tools))]
mod build;
#[cfg_attr(bun_no_code_tools, path = "compile_command/command_left_out.rs")]
mod command;
#[cfg(not(bun_no_code_tools))]
mod configuration;
mod entry_points;
mod failure;
mod kept_entry_points;
#[cfg(not(bun_no_code_tools))]
mod library;
mod named_entry_points;
#[cfg_attr(bun_no_code_tools, expect(dead_code))]
mod printing;
#[cfg(not(bun_no_code_tools))]
mod reports;
mod stored_strings;
mod trimming;
#[cfg(not(bun_no_code_tools))]
mod trimming_of_compiled;

use core::time::Duration;

use bun_aot::report::ReportMessage;
#[cfg(not(bun_no_code_tools))]
use bun_bundler::aot::PluginSetup;
#[cfg(not(bun_no_code_tools))]
use bun_bundler::bundle_v2::FileMap;
use bun_bundler::options::OutputFile;
#[cfg(not(bun_no_code_tools))]
use bun_bundler::transpiler::Transpiler;
use bun_exe_format::identity::IdentityError;
#[cfg(not(bun_no_code_tools))]
use bun_options_types::WindowsOptions;
#[cfg(not(bun_no_code_tools))]
use bun_options_types::aot_options::AotOptions;
#[cfg(not(bun_no_code_tools))]
use bun_options_types::compile_target::CompileTarget;
use bun_options_types::schema::api;
use bun_standalone_graph::StandaloneModuleGraph::{CompileError, ExecutableDetails};
#[cfg(not(bun_no_code_tools))]
use bun_standalone_graph::StandaloneModuleGraph::{Flags, RuntimeOptions};
#[cfg(not(bun_no_code_tools))]
use bun_sys::Fd;
use bun_trim::TrimError;

use self::named_entry_points::NamedBy;
use crate::cli::build_command::{BuildCommand, has_only_html_entry_points};
use crate::cli::command::Context;

#[cfg(not(bun_no_code_tools))]
pub(crate) use self::build::compile_to_executable;
pub(crate) use self::command::compile_from_context;
pub(crate) use self::kept_entry_points::check_entry_points_are_kept;
#[cfg(not(bun_no_code_tools))]
pub(crate) use self::library::{
    TypedOutputs, add_declaration_files, add_package_files, add_typed_files,
    check_names_of_entry_points, configure_library,
};
pub(crate) use self::named_entry_points::DEFAULT_LIBRARY_OUTDIR;
pub(crate) use self::printing::{
    exit_with_failure, print_error_and_notes, print_failure, print_log, write_trimmed_size,
};
#[cfg(not(bun_no_code_tools))]
pub(crate) use self::printing::{print_report_messages, time_since_start};
pub(crate) use self::stored_strings::print_stored_strings_and_exit;
pub(crate) use self::trimming::{plan_trimming, trim_settings_of};

pub(crate) struct CompileCommand;

impl CompileCommand {
    #[cold]
    #[inline(never)]
    pub(crate) fn exec_command(ctx: Context<'_>) -> Result<(), crate::Error> {
        let named_by = NamedBy::of(&ctx.bundler_options.outfile);
        named_entry_points::use_installed_executable(ctx);
        if ctx.bundler_options.aot.is_none() || ctx.args.target == Some(api::Target::Browser) {
            named_entry_points::use_default_entry_point(ctx);
            if ctx.bundler_options.aot.is_none()
                || has_only_html_entry_points(&ctx.args.entry_points)
            {
                ctx.bundler_options.aot = None;
                ctx.bundler_options.keeps_entry_points = true;
                bun_bundler::lokma_keeps::keep_sources();
                named_entry_points::load_script_as_code(ctx);
                return BuildCommand::exec(ctx, None);
            }
        }
        command::run(ctx, RequestOrigin::CompileCommand, named_by)
    }
}

#[derive(Copy, Clone, PartialEq, Eq, Debug)]
pub(crate) enum RequestOrigin {
    CompileCommand,
    BuildFlag,
    BuildApi,
}

impl RequestOrigin {
    pub(crate) fn subject(self) -> &'static str {
        match self {
            RequestOrigin::CompileCommand => "bun compile",
            RequestOrigin::BuildFlag => "--aot",
            RequestOrigin::BuildApi => "compile.aot",
        }
    }
}

#[derive(Copy, Clone)]
#[cfg_attr(bun_no_code_tools, expect(dead_code))]
pub(crate) enum CompileProduct<'r> {
    Executable {
        outfile: &'r [u8],
    },
    #[cfg_attr(all(unix, not(bun_fuzzilli), not(test)), expect(dead_code))]
    GraphBytes,
    /// The same bytes in a file without a name, written while the image lies where the engine left it.
    #[cfg(unix)]
    UnnamedFile,
    ReportsOnly,
}

#[cfg(not(bun_no_code_tools))]
pub(crate) struct BundlerInputs<'a> {
    pub(crate) transpiler: &'a mut Transpiler<'a>,
    pub(crate) arena: &'a bun_alloc::Arena,
    pub(crate) event_loop: &'a bun_event_loop::AnyEventLoop,
    pub(crate) worker_pool: Option<&'a bun_threading::ThreadPool>,
    pub(crate) plugins: Option<PluginSetup<'a>>,
    pub(crate) file_map: Option<&'a FileMap>,
}

#[cfg(not(bun_no_code_tools))]
pub(crate) struct ExecutableSettings<'r> {
    pub(crate) target: &'r CompileTarget,
    pub(crate) executable_path: Option<&'r [u8]>,
    pub(crate) root_dir: Fd,
    /// Aliases `Transpiler::env`, which is read while the build runs. Dereference it for each use.
    pub(crate) env: *mut bun_dotenv::Loader,
    pub(crate) windows: &'r WindowsOptions,
    pub(crate) exec_argv: &'r [u8],
    pub(crate) flags: Flags,
    pub(crate) runtime_options: RuntimeOptions,
    pub(crate) assets: &'r [Box<[u8]>],
    /// Where the caller writes the metafiles behind the build, seen from the working directory. An empty path: no such file.
    pub(crate) metafiles: [&'r [u8]; 2],
    pub(crate) embeds_source_maps: bool,
}

#[cfg(not(bun_no_code_tools))]
pub(crate) struct CompileRequest<'r, 'a> {
    pub(crate) origin: RequestOrigin,
    pub(crate) product: CompileProduct<'r>,
    pub(crate) options: &'r AotOptions,
    pub(crate) entry_points: &'r [&'r [u8]],
    pub(crate) bundler: Option<BundlerInputs<'a>>,
    pub(crate) executable: ExecutableSettings<'r>,
    pub(crate) log: &'a bun_ast::Log,
}

#[cfg_attr(bun_no_code_tools, expect(dead_code))]
pub(crate) struct CompileOutcome {
    pub(crate) output_files: Vec<OutputFile>,
    pub(crate) graph_bytes: Option<Vec<u8>>,
    #[cfg(unix)]
    pub(crate) unnamed_file: Option<super::run_compiled::WrittenProgram>,
    pub(crate) metafile: Option<Vec<u8>>,
    pub(crate) summary: Vec<u8>,
    /// The line of `summary` that names them, or nothing.
    pub(crate) developer_options: Vec<u8>,
    pub(crate) report_messages: Vec<ReportMessage>,
    pub(crate) trim_log_lines: Vec<Vec<u8>>,
    pub(crate) executable: Option<ExecutableDetails>,
    pub(crate) module_count: u32,
    pub(crate) line_count: u64,
    pub(crate) untyped_file_count: u64,
    /// `bun check --aot`: dependency files with unlisted type errors, or that it can't check.
    pub(crate) unverified_dependency_file_count: u64,
    /// `Compilation::names_added_to_builtins`
    pub(crate) names_added_to_builtins: Vec<(u32, Vec<u8>)>,
    /// `Compilation::importers`
    pub(crate) importers: Vec<(Vec<u8>, Vec<u8>)>,
    /// `nano_timestamp()` at the call of the compiler.
    pub(crate) compiler_called_at: i128,
    pub(crate) load_time: Duration,
    pub(crate) check_time: Duration,
}

#[cfg_attr(bun_no_code_tools, expect(dead_code))]
pub(crate) enum AssetError {
    WorkingDirectoryUnreadable(bun_sys::Error),
    Unreadable {
        asset: Box<[u8]>,
        error: bun_sys::Error,
    },
    EmbedsAtEntryPoint {
        asset: Box<[u8]>,
    },
    Collides {
        asset: Box<[u8]>,
        path: Box<[u8]>,
    },
    NotCollected(String),
}

#[cfg_attr(bun_no_code_tools, expect(dead_code))]
pub(crate) enum CompileFailure {
    NoCompiler,
    CrossCompilation,
    NoIdentity(IdentityError),
    TemplateUnreadable {
        error: bun_sys::Error,
    },
    TemplateIsNotBun {
        path: Vec<u8>,
    },
    TemplateDiffers {
        path: Vec<u8>,
        difference: Vec<u8>,
    },
    /// `files_checked`: 0 where the build ended before it had counted them.
    Build {
        files_checked: u32,
    },
    Assets(AssetError),
    Trim(TrimError),
    Executable(CompileError),
    Graph(bun_standalone_graph::Error),
    OverwritesEntryPoint {
        outfile: Vec<u8>,
    },
    OverwritesSource {
        outfile: Vec<u8>,
    },
    FileNotWritten {
        path: Vec<u8>,
        error: bun_sys::Error,
    },
    SourceChanged {
        path: Vec<u8>,
    },
}
