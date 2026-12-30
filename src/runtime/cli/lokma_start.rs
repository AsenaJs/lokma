//! The start of an executable whose runtime was cut for its program (`src/lokma/cut`).

use core::cell::Cell;
use core::sync::atomic::{AtomicBool, Ordering};

use bun_core::{Global, Output, WTFStringImplExt as _};
use bun_jsc::{ErrorableResolvedSource, JSGlobalObject, JSValue};
use bun_standalone_graph::StandaloneModuleGraph::Flags as StandaloneFlags;
use bun_standalone_graph::lokma_own_sources::{self, Fork};

use crate::bake::is_allowed_host_header;
use crate::generated_bindgen::node_util_binding::ForkInExecutable;
use crate::server::server_config::AllowedHosts;

static READS_OPTIONS: AtomicBool = AtomicBool::new(false);

/// Says that the parser of options is there. A cut leaves this function out together with the parser, and what stands in
/// its place does nothing (`scripts/build/lokma/cut-rules.ts`).
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_options_use() {
    READS_OPTIONS.store(true, Ordering::Relaxed);
}

static HAS_TRANSPILER: AtomicBool = AtomicBool::new(false);

/// Says that the transpiler is there, as `lokma_options_use` does for the parser of options.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_transpiler_use() {
    HAS_TRANSPILER.store(true, Ordering::Relaxed);
}

/// Whether this executable can transpile. `--define` and `--drop` change nothing in one that cannot, and only the
/// transpiler could read their values.
pub(crate) fn has_transpiler() -> bool {
    lokma_transpiler_use();
    HAS_TRANSPILER.load(Ordering::Relaxed)
}

static HAS_FETCH: AtomicBool = AtomicBool::new(false);

/// Says that the client of `fetch` is there, as `lokma_transpiler_use` does for the transpiler.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_fetch_use() {
    HAS_FETCH.store(true, Ordering::Relaxed);
}

/// Ends a program that gets `--fetch-preconnect` from outside and has no client for it. The build keeps the client if the
/// option is in the executable.
pub(crate) fn refuse_preconnect_without_fetch() {
    lokma_fetch_use();
    if !HAS_FETCH.load(Ordering::Relaxed) {
        Output::err_generic(
            "--fetch-preconnect is set, and fetch was left out of this executable. Unset it, or build with --keep=g:fetch",
            (),
        );
        Global::exit(1);
    }
}

/// Ends a program that gets `--install` from outside: no cut runtime has the package manager, and the cut does not mark
/// that. `startup_options::reject_unusable_bunfig_settings` does it for `install.auto`, and for a runtime that was trimmed.
pub(crate) fn refuse_installer(asked: bun_options_types::global_cache::GlobalCache) {
    if is_cut() && super::startup_options::uses_package_manager(asked) {
        Output::err_generic(
            "--install can't be used with this executable because it doesn't include the Bun command line. Run bun instead",
            (),
        );
        Global::exit(1);
    }
}

/// Whether an option of `words` is `--inspect` or one of its kin.
pub(crate) fn asks_for_debugger(words: &[u8]) -> bool {
    bun_core::strings::tokenize_any(words, b" \t\n\r").any(|word| word.starts_with(b"--inspect"))
}

/// Says for `--inspect` and its kin what `lokma run` says. The start of a compiled program hands these options to nobody.
/// Of one that `built_in`, the options in the executable, asks for, the build has said it (`lokma_compile::note_debugger`), and the
/// program prints what it prints on the stock Bun, unless it ends for it.
pub(crate) fn refuse_debugger(asked: &bun_options_types::context::Debugger, built_in: &[u8]) {
    use bun_jsc::debugger::{Debugger, Wait};
    let bun_options_types::context::Debugger::Enable(enable) = asked else {
        return;
    };
    let waits = enable.wait_for_connection;
    let is_asked_from_outside =
        || bun_core::getenv_z(bun_core::zstr!("BUN_OPTIONS")).is_some_and(asks_for_debugger);
    if !waits && asks_for_debugger(built_in) && !is_asked_from_outside() {
        return;
    }
    let flag = match enable.set_breakpoint_on_first_line {
        true => "--inspect-brk",
        false if waits => "--inspect-wait",
        false => "--inspect",
    };
    let debugger = Debugger {
        wait_for_connection: Cell::new(if waits { Wait::Forever } else { Wait::Off }),
        ..Default::default()
    };
    crate::lokma_absent::refuse_debugger(&debugger, flag);
}

unsafe extern "C" {
    safe fn lk_error_say_missing_parts();
}

/// To be called before the first realm of the program is made. No switch turns it off: a program that catches such an error goes
/// another way than with the whole runtime, and nobody else would say so.
pub(crate) fn say_missing_parts() {
    if is_cut() {
        lk_error_say_missing_parts();
    }
}

/// To be called before the transpiler of the program is configured, which the resolver needs too.
pub(crate) fn tell_whether_defines_are_read() {
    if !has_transpiler() {
        bun_bundler::lokma_defines::say_that_nobody_reads_them();
    }
}

/// Ends a program that finds options in `BUN_OPTIONS`, `count` words of them, and has no parser for them. The build keeps
/// the parser for `--compile-exec-argv`, whose options are in the executable.
///
/// `--no-install` alone is no reason to end: a program that is compiled installs nothing. Gives how many words are left
/// without a reader for that reason. They stand in front of the arguments of the program.
pub(crate) fn refuse_options_that_nobody_reads(count: usize) -> usize {
    if count == 0 {
        return 0;
    }
    lokma_options_use();
    if READS_OPTIONS.load(Ordering::Relaxed) {
        return 0;
    }
    let mut options = bun_core::argv().iter().skip(1).take(count);
    if !options.all(|option| option == &b"--no-install"[..]) {
        Output::err_generic(
            "BUN_OPTIONS is set, and the part that reads it was left out of this executable. Unset it, or build with --keep=build:options",
            (),
        );
        Global::exit(1);
    }
    count
}

static HAS_COMMAND_LINE: AtomicBool = AtomicBool::new(false);

/// Says that the command line is there. Every cut leaves this function out, as `lokma_options_use` without the parser.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_command_line_use() {
    HAS_COMMAND_LINE.store(true, Ordering::Relaxed);
}

/// Ends an executable that is started with `BUN_BE_BUN=1` and whose runtime was cut, so that it cannot be `bun`, and one
/// that runs only what was compiled into it, with the words of an executable that Bun compiled ahead of time: that one
/// still prints its version. Where a build has removed the command line, the guards of it say the same, and wait for no
/// reader of the error.
pub(crate) fn refuse_to_be_bun_without_command_line() {
    let flags = bun_standalone_graph::Graph::flags_of_executable().unwrap_or_default();
    let asks_for_version = bun_core::argv()
        .iter()
        .nth(1)
        .is_some_and(|word| matches!(word, b"--version" | b"-v" | b"--revision"));
    let has_tools = !bun_removable_features::is_removed(bun_removable_features::Feature::Tools);
    if has_tools && flags.contains(StandaloneFlags::RUNS_ONLY_COMPILED_CODE) && !asks_for_version {
        Output::err_generic(
            "BUN_BE_BUN is set, but this executable doesn't include the Bun command line. Run bun instead.",
            (),
        );
        Global::exit(70);
    }
    lokma_command_line_use();
    if !HAS_COMMAND_LINE.load(Ordering::Relaxed) {
        Output::err_generic(
            "BUN_BE_BUN is set, and the command line was left out of this executable. Unset it, or build with --no-trim and without --sealed",
            (),
        );
        Global::exit(1);
    }
}

/// Whether a part of the runtime is gone, which options may need: a cut runtime does not count as trimmed.
pub(crate) fn is_cut() -> bool {
    !bun_removable_features::is_trimmed()
        && bun_removable_features::is_removed(bun_removable_features::Feature::BunInfo)
}

/// Says which of the `execArgv` of a Worker do nothing after a cut, which always leaves out `Bun__preExecutionBootstrap`.
/// `startup_options::warn_of_ignored_options` does it for a runtime that was trimmed, with the parser of options.
pub(crate) fn warn_of_options_of_worker(options: &[bun_core::SharedString]) {
    if !is_cut() {
        return;
    }
    for option in options {
        let option = option.to_owned_slice_z();
        let option = option.as_bytes();
        if bun_core::is_bootstrap_flag(option)
            && !bun_core::is_stack_trace_limit_flag(option)
            && !option.starts_with(b"--trace-env-native-stack")
        {
            bun_core::warn!(
                "{} is ignored by this executable, because the part that reads it was left out. To keep it, build with --no-trim and without --sealed",
                bstr::BStr::new(option)
            );
        }
    }
}

/// Answers `GET /bun:info` of a server in development, whose part every cut leaves out: it needs the transpiler. It says so
/// to whom Bun answers, and hands on the request of anybody else, as Bun does.
pub(crate) fn answer_without_bun_info<const SSL: bool>(
    config: &crate::server::server_config::ServerConfig,
    request: &bun_uws::Request,
    response: &bun_uws_sys::NewAppResponse<SSL>,
) {
    let is_for_us = config.address.is_unix()
        || (is_allowed_host_header(request, Some(config), &AllowedHosts::BuiltIn)
            && (response.get_remote_socket_info()).is_some_and(|address| address.is_loopback()));
    request.set_yield(!is_for_us);
    if is_for_us {
        response.write_status(b"501 Not Implemented");
        response.end(
            b"/bun:info was left out of this executable. To keep it, build with --no-cut\n",
            false,
        );
    }
}

fn has_flag(flag: StandaloneFlags) -> bool {
    bun_standalone_graph::Graph::get_ref().is_some_and(|graph| graph.flags.contains(flag))
}

/// Whether this executable was built with `--aot` and loads no code that the build has not put into it.
pub(crate) fn runs_only_compiled_code() -> bool {
    has_flag(StandaloneFlags::RUNS_ONLY_COMPILED_CODE)
}

/// Whether the build of this executable cut it without being told to.
#[unsafe(no_mangle)]
extern "C" fn Lokma__wasTrimmedByItself() -> bool {
    has_flag(StandaloneFlags::TRIMMED_BY_ITSELF)
}

/// How `fork()` goes on with `path` as seen from this process, which names no module of the executable and no file that
/// it starts from disk. `None`: the executable is started again, as Node.js does it. A path that nothing can run starts
/// the executable all the same, and `end_refused_fork` ends that child. `is_bun`: the child needs `BUN_BE_BUN=1` for a
/// module of the program.
pub(crate) fn fork_of_unfound_path(
    graph: &bun_standalone_graph::Graph,
    path: &[u8],
    given_path: &[u8],
    is_absolute: bool,
    runs_from_disk: bool,
    is_bun: bool,
) -> Option<ForkInExecutable> {
    let as_bun = || {
        Some(ForkInExecutable {
            own_module: None,
            script_on_disk: None,
            needs_be_bun: true,
        })
    };
    if graph.compiled_program.is_some() {
        return as_bun();
    }
    let recorded = match bun_sys::getcwd_alloc() {
        Ok(directory) => {
            let absolute = bun_paths::Path::resolve(&[directory.as_bytes(), path]);
            lokma_own_sources::recorded(&absolute)
        }
        Err(_) => lokma_own_sources::recorded(path),
    };
    let runs_only_compiled_code = runs_only_compiled_code();
    let word = match lokma_own_sources::choose(
        recorded,
        is_absolute,
        runs_from_disk,
        runs_only_compiled_code,
    ) {
        Fork::ProgramAgain => return None,
        Fork::AsBun => return as_bun(),
        Fork::Module(module) => [b"--bun-fork=", module].concat(),
        Fork::Refused => [lokma_own_sources::REFUSED_FORK, given_path].concat(),
    };
    Some(ForkInExecutable {
        own_module: Some(vec![bun_core::String::clone_utf8(&word)]),
        script_on_disk: None,
        needs_be_bun: is_bun,
    })
}

/// Ends a child that `fork()` started for a path that nothing can run, and says why. Nothing of the program has run, and
/// none of the options that are in the executable or in `BUN_OPTIONS` has been read. The parent sees the exit code 1, as
/// Node.js gives it for a file that does not exist.
pub(crate) fn end_refused_fork(graph: &bun_standalone_graph::Graph) {
    let words = bun_core::argv();
    let Some(path) = lokma_own_sources::refused_fork(
        words.iter(),
        bun_core::bun_options_argc(),
        bun_core::env_var::NODE_CHANNEL_FD.get().is_some(),
    ) else {
        return;
    };
    let how_to_run_it = match graph
        .flags
        .contains(StandaloneFlags::RUNS_ONLY_COMPILED_CODE)
    {
        true => "",
        false => ", or build with --no-trim and without --sealed to run it from disk",
    };
    Output::err_generic(
        "Cannot fork '{}': it isn't in this executable, which can't run a file from disk. Pass the file to the build as another entry point{}",
        (bstr::BStr::new(path), how_to_run_it),
    );
    Global::exit(1);
}

/// Whether this executable was built with `--no-compile-function-source`.
pub(crate) fn omits_source_text() -> bool {
    has_flag(StandaloneFlags::OMITS_SOURCE_TEXT)
}

/// The error for code from outside in an executable that `runs_only_compiled_code`: a file of code on the disk, or the
/// code in a `data:` or `blob:` URL other than the main module of a Worker, which `is_main` says. `None` for everything
/// else.
pub(crate) fn refusal_of_code_from_outside(
    global: &JSGlobalObject,
    code: bun_jsc::ErrCode,
    specifier: &bun_core::String,
    is_main: bool,
) -> Option<JSValue> {
    if !runs_only_compiled_code() {
        return None;
    }
    let path = specifier.to_utf8();
    let path = path.slice();
    let is_on_disk = path.starts_with(b"/")
        && !bun_options_types::standalone_path::is_bun_standalone_file_path(path);
    let is_url_of_code = !is_main && (path.starts_with(b"blob:") || path.starts_with(b"data:"));
    (is_on_disk || is_url_of_code)
        .then(|| bun_jsc::module_loader::module_not_compiled_in_error(global, code, specifier))
}

/// Refuses into `ret`, as `refusal_of_code_from_outside` does, a `data:` or `blob:` URL that says no kind, which is run
/// as code. `false` for everything else.
pub(crate) fn refuses_url(
    global: &JSGlobalObject,
    specifier: &bun_core::String,
    is_main: bool,
    ret: &mut ErrorableResolvedSource,
) -> bool {
    let name = specifier.to_utf8();
    if !name.slice().starts_with(b"data:") && !name.slice().starts_with(b"blob:") {
        return false;
    }
    let code = bun_jsc::ErrCode::ERR_MODULE_NOT_FOUND;
    let refusal = refusal_of_code_from_outside(global, code, specifier, is_main);
    if let Some(error) = refusal {
        *ret = ErrorableResolvedSource::err(error);
    }
    refusal.is_some()
}
