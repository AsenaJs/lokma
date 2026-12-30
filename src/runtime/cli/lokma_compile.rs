//! What `lokma build --compile` leaves out by itself, from the side of the build: the flags of the command line, and the
//! files that the bundler wrote. The decisions are those of `lokma_compile_defaults`.

use bun_sort::SharedSort as _;
use std::borrow::Cow;
use std::sync::OnceLock;

use bun_ast::Loader;
use bun_bundler::BundleV2;
use bun_bundler::options::{self, OutputFile, OutputKind};
use bun_core::{Fd, Global, Ordinal, Output, ZBox, strings};
use bun_jsc::{JSGlobalObject, JSValue, JsResult};
use bun_options_types::aot_options::{AotOptions, CompiledOutput};
use bun_options_types::compile_target::CompileTarget;
use bun_options_types::trim::{Feature, TrimFeature, TrimRequest};
use bun_resolve_builtins::Alias;
use bun_standalone_graph::StandaloneModuleGraph::{CompileResult, Flags as StandaloneFlags};
use bun_standalone_graph::with_executable_image;
use bun_trim::{
    KeptName, ProgramUse, RuntimeRequirement, SealedProgram, TrimPlan, UnseenCodeCause, UsedFeature, UsedFeatures,
    read_kept,
};
use lokma_compile_defaults::{
    BUN_BUILD, Choice, Flags, KeptFor, NO_FILE, Obstacle, Proof, Seen, Tools,
};

use core::sync::atomic::{AtomicBool, AtomicU32, Ordering};

use crate::api::js_bundler::js_bundler::{CompileOptions, Config};
use crate::cli::command::Context;
use crate::cli::compile_command::{CompileFailure, RequestOrigin, exit_with_failure};
use crate::cli::compile_options::{self, OptionError};

/// `--pack` of this process's build.
static PACKS: AtomicBool = AtomicBool::new(false);

/// The `flags_of_aot` of this process's build, and whether it trims without being told to.
static AOT_FLAGS: AtomicU32 = AtomicU32::new(0);

unsafe extern "C" {
    static lokma_pack_starter: [u8; 0];
    static lokma_pack_starter_end: [u8; 0];
}

/// The starter of packed programs, which `src/quickjs/pack_starter.c` holds. Empty where this `bun` cannot pack. Both
/// symbols bound one object in the read-only data, and the first is not behind the second, so the slice between them is
/// sound.
fn starter() -> &'static [u8] {
    let start = (&raw const lokma_pack_starter).cast::<u8>();
    let end = (&raw const lokma_pack_starter_end).cast::<u8>();
    unsafe { core::slice::from_raw_parts(start, end.addr() - start.addr()) }
}

fn note_packing(
    args: &bun_clap::Args<bun_clap::Help>,
    compiles: bool,
    compiles_ahead_of_time: bool,
    target: &CompileTarget,
) {
    if !args.flag(b"--pack") {
        return;
    }
    if !compiles {
        Output::err_generic("--pack requires --compile", ());
        Global::exit(1);
    }
    let is_browser = args.option(b"--target") == Some(b"browser");
    if let Some(why) = cannot_pack(compiles_ahead_of_time, target, is_browser) {
        Output::err_generic("--pack {}", format_args!("{why}"));
        Global::exit(1);
    }
    PACKS.store(true, Ordering::Relaxed);
}

/// The build decided by itself that the program does not read `bunfig.toml`, because of `--sealed`.
static LEAVES_BUNFIG_OUT: AtomicBool = AtomicBool::new(false);

/// Warns of a `bunfig.toml` that the program would follow, in the folder of the build and in those of the entry points.
/// `loads_code`: the program can load files that the build has not seen.
pub(crate) fn warn_of_unread_bunfig(output_files: &[OutputFile], loads_code: bool) {
    if !LEAVES_BUNFIG_OUT.load(Ordering::Relaxed) {
        return;
    }
    let Ok(cwd) = bun_sys::getcwd_alloc() else {
        return;
    };
    let entry_points = output_files
        .iter()
        .filter(|file| file.output_kind == OutputKind::EntryPoint)
        .map(|file| bun_paths::dirname(&file.src_path[..]).unwrap_or_default());
    let mut seen: Vec<Vec<u8>> = Vec::new();
    for folder in core::iter::once(&b""[..]).chain(entry_points) {
        let path = bun_paths::Path::resolve(&[cwd.as_bytes(), folder, b"bunfig.toml"]);
        if seen.iter().any(|it| it == path.as_bytes()) {
            continue;
        }
        seen.push(path.as_bytes().to_vec());
        let settings = bun_bunfig::settings_for_program(&path, loads_code);
        if settings.is_empty() {
            continue;
        }
        let shown = bun_paths::Path::relative(cwd.as_bytes(), path.as_bytes());
        bun_core::warn!(
            "{}",
            lokma_compile_defaults::unread_bunfig_warning(
                &String::from_utf8_lossy(shown.as_bytes()),
                &settings
            )
        );
    }
}

/// `--no-cut` of this process's build.
static KEEPS_RUNTIME_WHOLE: AtomicBool = AtomicBool::new(false);

fn note_whole_runtime(args: &bun_clap::Args<bun_clap::Help>) {
    if !args.flag(b"--no-cut") {
        return;
    }
    if !args.flag(b"--sealed") {
        Output::err_generic("--no-cut requires --sealed", ());
        Global::exit(1);
    }
    KEEPS_RUNTIME_WHOLE.store(true, Ordering::Relaxed);
}

/// Says at the build that `--inspect` in `--compile-exec-argv` gives the executable no debugger.
fn note_debugger(built_in: &[u8]) {
    if !super::lokma_start::asks_for_debugger(built_in) {
        return;
    }
    bun_core::warn!(
        "--inspect in --compile-exec-argv does nothing: Lokma has no debugger, quickjs-ng cannot step through code"
    );
    Output::flush();
}

/// Whether the build said that no runtime is to be written anew for the program (`lokma_cut.rs`).
pub(crate) fn keeps_runtime_whole() -> bool {
    KEEPS_RUNTIME_WHOLE.load(Ordering::Relaxed)
}

/// Why this build cannot pack, for the command line and for `Bun.build`.
fn cannot_pack(is_aot: bool, target: &CompileTarget, is_browser: bool) -> Option<&'static str> {
    if is_aot {
        return Some("cannot be used with aot");
    }
    (!target.is_default() || starter().is_empty() || is_browser)
        .then_some("is not there yet for this target, only for Linux x64")
}

/// `compile.pack` of `Bun.build`.
pub(crate) fn read_pack(
    global: &JSGlobalObject,
    compile: JSValue,
    target: &CompileTarget,
    is_aot: bool,
) -> JsResult<bool> {
    if !compile.get_boolean_loose(global, "pack")?.unwrap_or(false) {
        return Ok(false);
    }
    if let Some(why) = cannot_pack(is_aot, target, false) {
        return Err(global.throw_invalid_arguments(format_args!("compile.pack {why}")));
    }
    Ok(true)
}

/// What the program has to know about how this process's command line built it.
pub(crate) fn flags_of_this_build() -> StandaloneFlags {
    let of_aot = StandaloneFlags::from_bits_truncate(AOT_FLAGS.load(Ordering::Relaxed));
    packed_flags(PACKS.load(Ordering::Relaxed)) | of_aot
}

/// What an executable that was asked for with `--aot` has to know about that request. As one that Bun compiles ahead of
/// time, it loads no code from outside, unless the build said `--aot-allow-code-from-disk` or `--compile-inspector`, and
/// the second says nothing in an executable without the source text of its functions.
fn flags_of_aot(aot: &AotOptions) -> StandaloneFlags {
    let omits_text = !aot.embeds_function_source;
    let mut flags = StandaloneFlags::default();
    if omits_text {
        flags |= StandaloneFlags::OMITS_SOURCE_TEXT;
    }
    if !aot.loads_code_from_disk && (omits_text || !aot.admits_inspector) {
        flags |= StandaloneFlags::RUNS_ONLY_COMPILED_CODE;
    }
    flags
}

/// For a `Bun.build` with `compile`, what the thread of the bundler notes for the thread that writes the executable. `None`
/// for every other build.
pub(crate) type OwnFiles = Option<FilesOfBuild>;

/// What the files of one build are.
pub(crate) struct FilesOfBuild {
    is_aot: bool,
    /// For `aot`, the files that the build was read from: its executable must not replace one of them.
    read: OnceLock<Vec<Box<[u8]>>>,
    /// The files that use their own `__filename`.
    own_sources: OnceLock<Vec<Box<[u8]>>>,
}

/// Notes the files of the build of `bundle`, if it keeps them.
pub(crate) fn note_own_files(config: &Config, bundle: &BundleV2<'_>) {
    let compile = config.compile.as_ref();
    if let Some(files) = compile.and_then(|compile| compile.own_files.as_ref()) {
        let _ = files.own_sources.set(bun_bundler::lokma_own_sources::take());
        if files.is_aot {
            let _ = files.read.set(bun_bundler::lokma_keeps::files_of(bundle));
        }
    }
}

/// The failure of a `Bun.build` whose executable at `outfile` would replace a file of its program: one that the build
/// read, or one of a folder of `compile.assets`.
pub(crate) fn refusal_to_replace(
    config: &Config,
    outfile: &[u8],
    output_files: &[OutputFile],
) -> Option<CompileResult> {
    let compile = config.compile.as_ref()?;
    let files = compile.own_files.as_ref()?;
    let own_sources = files.own_sources.get().cloned().unwrap_or_default();
    bun_bundler::lokma_own_sources::hand_on(own_sources);
    let read = files.read.get()?;
    let entry_points = output_files
        .iter()
        .filter(|file| file.output_kind == options::OutputKind::EntryPoint);
    let written = config.entry_points.keys().iter().map(|path| &path[..]);
    let checked = crate::cli::compile_command::check_entry_points_are_kept(
        outfile,
        written,
        entry_points.map(|file| &*file.src_path),
    );
    let sources = read.iter().map(|path| &**path);
    let assets = compile.assets.iter().map(|path| &**path);
    let failure = match checked {
        Err(failure) => failure,
        Ok(())
            if bun_bundler::lokma_keeps::is_one_of(outfile, sources)
                || bun_bundler::lokma_keeps::is_at_or_below_one_of(outfile, assets) =>
        {
            let outfile = outfile.to_vec();
            CompileFailure::OverwritesSource { outfile }
        }
        Ok(()) => return None,
    };
    let mut message = Vec::new();
    failure.write_message(RequestOrigin::BuildApi, &compile.compile_target, &mut message);
    let message = bstr::BStr::new(&message);
    Some(CompileResult::fail_fmt(format_args!("{message}")))
}

/// What the program has to know about how `Bun.build` built it.
pub(crate) fn flags_of_options(compile: &CompileOptions) -> StandaloneFlags {
    packed_flags(compile.pack) | compile.aot_flags
}

/// The flags of a program that is packed, or none.
fn packed_flags(is_packed: bool) -> StandaloneFlags {
    match is_packed {
        true => StandaloneFlags::PACKED,
        false => StandaloneFlags::default(),
    }
}

/// Puts the packed form of the executable in its place, if the build asked for `--pack`.
pub(crate) fn pack_if_asked(folder: Fd, outfile: &[u8]) {
    if !PACKS.load(Ordering::Relaxed) {
        return;
    }
    match pack_file(folder, outfile) {
        Ok((plain, packed)) => bun_core::pretty!(
            "    <green>pack<r>  <b><blue>{}<r>  {} to {}. It needs /proc and memory that may be made executable, and perf and gdb cannot read it\n",
            bstr::BStr::new(outfile),
            bun_core::fmt::size(plain, Default::default()),
            bun_core::fmt::size(packed, Default::default()),
        ),
        Err(why) => {
            Output::err_generic(
                "--pack failed for {}: {}",
                (bstr::BStr::new(outfile), bstr::BStr::new(&why)),
            );
            Global::exit(1);
        }
    }
}

/// Puts the packed form in the place of the executable, and gives the sizes of the file before and after. `folder` is
/// the one that `outfile` names, as for the writer of the executable.
pub(crate) fn pack_file(folder: Fd, outfile: &[u8]) -> Result<(usize, usize), Vec<u8>> {
    let failed = |error: bun_sys::Error| error.name().to_vec();
    let name = ZBox::from_bytes(bun_paths::basename(outfile));
    let program = bun_sys::File::read_from(folder, name.as_bytes()).map_err(failed)?;
    let packed = lokma_pack::pack(&program, starter())
        .map_err(|error| error.message().as_bytes().to_vec())?;
    let mut buffer = [0u8; 64];
    let written =
        bun_paths::fs::FileSystem::tmpname(b"packed", &mut buffer, bun_core::fast_random())
            .map_err(|error| bun_core::output::ErrName::name(&error).to_vec())?;
    let temporary = bun_sys::Tmpfile::create_with_mode(folder, written, 0o755).map_err(failed)?;
    bun_sys::File::borrow(&temporary.file.fd()).write_all(&packed).map_err(failed)?;
    bun_sys::fchmod(temporary.file.fd(), 0o755).map_err(failed)?;
    temporary.close().rename_to(folder, &name).map_err(failed)?;
    Ok((program.len(), packed.len()))
}

/// Called when every flag of `bun build` is read. Without a flag that says what to cut, a build that compiles trims, and
/// cuts what the program does not reach if it can prove that no code arrives. `--aot` is refused with a written
/// `--bytecode`, but not with the one that `--sealed` implies.
pub(crate) fn apply_defaults(args: &bun_clap::Args<bun_clap::Help>, ctx: Context<'_>) {
    let aot = &mut ctx.bundler_options.aot;
    if let Some(aot) = aot.take_if(|aot| does_without_machine_code(aot)) {
        let writes_bytecode = args.flag(b"--bytecode");
        let bytecode = core::mem::replace(&mut ctx.bundler_options.bytecode, writes_bytecode);
        compile_options::check_build_conflicts(&ctx, RequestOrigin::BuildFlag);
        ctx.bundler_options.bytecode = bytecode;
        AOT_FLAGS.store(flags_of_aot(&aot).bits(), Ordering::Relaxed);
        ctx.bundler_options.trim = aot.trim;
        ctx.bundler_options.keeps_entry_points = true;
        bun_bundler::lokma_keeps::keep_sources();
        bun_bundler::lokma_keeps::tell_forks();
    }
    let asks_for_a_cut = [
        ("--trim", args.flag(b"--trim")),
        ("--sealed", args.flag(b"--sealed")),
        ("--trim-template", args.flag(b"--trim-template")),
        (
            "--trim-locales",
            !args.options(b"--trim-locales").is_empty(),
        ),
        (
            "--trim-without",
            !args.options(b"--trim-without").is_empty(),
        ),
    ];
    let options = &mut ctx.bundler_options;
    options.trim.keep = names_to_keep(args, options.compile);
    options.trim.only_named_modules = args.flag(b"--only-named-modules");
    if options.trim.only_named_modules && !options.trim.sealed {
        Output::err_generic("--only-named-modules requires --sealed", ());
        Global::exit(1);
    }
    let flags = Flags {
        compiles: options.compile,
        keeps_all: args.flag(b"--no-trim"),
        asks_for_a_cut: asks_for_a_cut
            .into_iter()
            .find(|&(_, is_written)| is_written)
            .map(|(flag, _)| flag),
        compiles_ahead_of_time: options.aot.is_some(),
        targets_browser: args.option(b"--target") == Some(b"browser"),
    };
    let executable_path = options.compile_executable_path.as_deref();
    let target = &options.compile_target;
    note_packing(args, options.compile, options.aot.is_some(), target);
    note_whole_runtime(args);
    note_debugger(options.compile_exec_argv.as_deref().unwrap_or_default());
    if let Some(flag) = flags.asks_for_a_cut
        && flags.compiles
        && !flags.compiles_ahead_of_time
        && target.is_this_bun()
        && executable_path.is_none()
        && !can_be_cut(target, None)
    {
        refuse_cut_without_tables(flag);
    }
    match lokma_compile_defaults::choose(flags, || can_be_cut(target, executable_path)) {
        Err(refusal) => {
            Output::err_generic("{}", format_args!("{}", refusal.message()));
            Global::exit(1);
        }
        Ok(Choice::AsWritten) => {
            if options.trim.sealed && !args.flag(b"--compile-autoload-bunfig") {
                options.compile_autoload_bunfig = false;
                let is_left_to_us = options.compile && !args.flag(b"--no-compile-autoload-bunfig");
                LEAVES_BUNFIG_OUT.store(is_left_to_us, Ordering::Relaxed);
            }
        }
        Ok(Choice::Trims) => {
            trim_by_default(&mut options.trim);
            AOT_FLAGS.fetch_or(StandaloneFlags::TRIMMED_BY_ITSELF.bits(), Ordering::Relaxed);
            if !args.flag(b"--compile-autoload-bunfig") {
                options.compile_autoload_bunfig = false;
            }
        }
    }
}

/// `--aot` asks for an executable that holds machine code, and nothing makes it here: the executable is built as one
/// without the flag, and the JIT translates the program while it runs. Without the source text of its functions
/// (`--no-compile-function-source`) the executable holds the bytecode alone, and a source map that the build was asked to
/// put into it, as in Bun. Two requests stay refused: a program file without a runtime, which is machine code and nothing
/// else, and `--obfuscate` and `--sourcemap=external`, which with `--aot` leave out the names too.
fn does_without_machine_code(aot: &AotOptions) -> bool {
    aot.output == CompiledOutput::WithRuntime && !aot.obfuscates && !bun_aot::engine::has_compiler()
}

/// Ends the build if the executable would replace a file of its program that is not an entry point.
pub(crate) fn exit_if_source_is_replaced(
    outfile: &[u8],
    log: &bun_ast::Log,
    target: &CompileTarget,
) {
    if bun_bundler::lokma_keeps::is_source_replaced(outfile) {
        let outfile = outfile.to_vec();
        let failure = CompileFailure::OverwritesSource { outfile };
        exit_with_failure(log, RequestOrigin::BuildFlag, target, &failure);
    }
}

/// The values of `--keep`, each one name.
fn names_to_keep(args: &bun_clap::Args<bun_clap::Help>, compiles: bool) -> Vec<Box<[u8]>> {
    let lists = args.options(b"--keep");
    if !lists.is_empty() && !compiles {
        Output::err_generic("--keep requires --compile", ());
        Global::exit(1);
    }
    lists
        .iter()
        .flat_map(|list| strings::split(list, b","))
        .map(|name| Box::from(name.trim_ascii()))
        .filter(|name: &Box<[u8]>| !name.is_empty())
        .collect()
}

/// The values of `--keep` for a build that trims. Ends the build at one that names nothing.
fn read_names_to_keep(trim: &TrimRequest) -> Vec<KeptName<'_>> {
    let is_builtin = |name: &[u8]| Alias::has(name, bun_ast::Target::Bun, Default::default());
    let read = |value| {
        let kept = read_kept(value, is_builtin);
        let value = bstr::BStr::new(value);
        match kept {
            KeptName::NamesNothing => {
                Output::err_generic("--keep={} names nothing that can be left out", (value,));
                Global::exit(1);
            }
            KeptName::WordOfACut => {
                Output::err_generic(
                    "--keep={} names nothing that can be left out by --trim, which keeps modules and names and no word that starts with w:, q:, x:, b:, task: or timer:",
                    (value,),
                );
                Global::exit(1);
            }
            KeptName::Unheard => {
                bun_core::note!(
                    "--keep={} changes nothing: --trim leaves out nothing of that name",
                    value
                );
                Output::flush();
            }
            KeptName::Module(_) | KeptName::Path(_) | KeptName::AllOfBun | KeptName::Languages => {}
        }
        kept
    };
    trim.keep.iter().map(|value| read(value)).collect()
}

/// The same for `compile` of `Bun.build`, where `trim: false` is what `--no-trim` is on the command line. `keeps_all` and
/// `says_bunfig` are what the one reading of the object saw, so that a getter runs once.
pub(crate) fn apply_api_defaults(
    compile: Option<&mut CompileOptions>,
    keeps_all: bool,
    says_bunfig: bool,
    bytecode: bool,
) -> Result<(), OptionError<'static>> {
    let Some(compile) = compile else {
        return Ok(());
    };
    compile.own_files = Some(FilesOfBuild {
        is_aot: compile.aot.is_some(),
        read: OnceLock::new(),
        own_sources: OnceLock::new(),
    });
    if let Some(aot) = compile.aot.take_if(|aot| does_without_machine_code(aot)) {
        if bytecode {
            return Err(OptionError::Bytecode);
        }
        compile.aot_flags = flags_of_aot(&aot);
        compile.trim = aot.trim;
        compile.bytecode_order.clear();
    }
    let flags = Flags {
        compiles: true,
        keeps_all,
        asks_for_a_cut: compile.trim.is_enabled().then_some("compile.trim"),
        compiles_ahead_of_time: compile.aot.is_some(),
        targets_browser: false,
    };
    let path = compile.executable_path.list.as_slice();
    let path = (!path.is_empty()).then_some(path);
    let target = &compile.compile_target;
    let trims =
        lokma_compile_defaults::choose(flags, || can_be_cut(target, path)) == Ok(Choice::Trims);
    if trims {
        trim_by_default(&mut compile.trim);
        compile.aot_flags |= StandaloneFlags::TRIMMED_BY_ITSELF;
    }
    if !says_bunfig && (trims || compile.trim.sealed) {
        compile.autoload_bunfig = false;
    }
    Ok(())
}

/// The languages of `--trim-locales`. A template keeps them all, and an executable without the data of ICU has none to cut.
/// A `bun` that was trimmed itself and has no languages cannot say where they are.
pub(crate) fn keep_languages_only(request: &TrimRequest, plan: &mut TrimPlan) -> Result<(), bun_trim::TrimError> {
    use bun_trim::{Removal, UnsupportedReason};

    let Some(tags) = &request.locales else {
        return Ok(());
    };
    if request.is_template || plan.removal_of(Feature::IntlLanguages) != Removal::Present {
        return Ok(());
    }
    let kept = bun_removable_features::call_removable_or!(
        IntlLanguages,
        Abort,
        { Err(UnsupportedReason::AlreadyTrimmed.into()) },
        find_kept_languages,
        tags
    )?;
    plan.keep_languages_only(kept);
    Ok(())
}

/// The tables are where this `bun` has them: a build from another one fails at the first table that is none. Every program
/// with `Bun.build` has this function, and without the guard at its call it would hold the data of all languages.
#[inline(never)]
fn find_kept_languages(tags: &[Box<[u8]>]) -> Result<bun_trim::KeptLanguages, bun_trim::TrimError> {
    unsafe extern "C" {
        static Bun__removableFeatureState: u8;
    }
    let mut codes = Vec::new();
    for tag in tags {
        let of_tag = lokma_cut::codes_of_tag(tag);
        if !of_tag.iter().any(|code| bun_icu::has_language(*code)) {
            return Err(bun_trim::TrimRequestError::UnknownLocale(tag.clone()).into());
        }
        codes.extend(of_tag);
    }
    let state = (&raw const Bun__removableFeatureState).addr();
    let distance = |table: *const u8| table.addr().wrapping_sub(state) as i64;
    let (languages, shared) = bun_icu::tables();
    Ok(bun_trim::KeptLanguages {
        codes,
        to_languages: distance(languages),
        to_shared: distance(shared),
    })
}

/// Ends a build that asks for a cut where Lokma was built without the tables for it, which are there on Linux alone.
/// A build that does not ask gets the whole runtime.
fn refuse_cut_without_tables(flag: &str) -> ! {
    Output::err_generic(
        "{} is not there yet for this system: Lokma {} leaves out unused parts only on Linux. Without the flag the executable holds the whole runtime",
        (flag, bun_core::lokma_name::VERSION),
    );
    Global::exit(1);
}

/// The request of a build that compiles and says nothing about what to cut.
fn trim_by_default(trim: &mut TrimRequest) {
    trim.removes_unused = true;
    trim.seals_if_proven = true;
}

/// Whether the runtime that the executable is built from has a table of its parts. The one of another platform, which the
/// build would have to fetch first, counts as having none.
fn can_be_cut(target: &CompileTarget, executable_path: Option<&[u8]>) -> bool {
    let path = match executable_path {
        Some(path) => ZBox::from_bytes(path),
        None if target.is_default() => match bun_core::self_exe_path() {
            Ok(path) => ZBox::from_bytes(path.as_bytes()),
            Err(_) => return false,
        },
        None => return false,
    };
    with_executable_image(&path, |image| {
        bun_trim::table::read_trim_table(image).is_ok()
    })
    .unwrap_or(false)
}

/// The source maps that the proof and the cut (`lokma_cut.rs`) need to name a place, when the build asked for none.
#[derive(Clone, Copy)]
pub(crate) struct Maps {
    are_ours: bool,
}

impl Maps {
    /// `asked_for`: what the build asked for.
    pub(crate) fn of(trim: &TrimRequest, asked_for: options::SourceMapOption) -> Maps {
        let names_places = trim.seals_if_proven || trim.sealed && !keeps_runtime_whole();
        Maps {
            are_ours: names_places && asked_for == options::SourceMapOption::None,
        }
    }

    /// Whether the build asked for none, so that nothing of them may go into the program.
    pub(crate) fn are_ours(self) -> bool {
        self.are_ours
    }

    /// Makes the bundler write them, if they are ours.
    pub(crate) fn request(trim: &TrimRequest, source_map: &mut options::SourceMapOption) -> Maps {
        let maps = Maps::of(trim, *source_map);
        if maps.are_ours {
            *source_map = options::SourceMapOption::External;
        }
        maps
    }

    /// Leaves the build without them: nothing of them goes into the executable or beside it.
    pub(crate) fn forget(self, output_files: &mut [OutputFile]) {
        if !self.are_ours {
            return;
        }
        for file in output_files {
            file.source_map_index = u32::MAX;
            if file.output_kind == OutputKind::Sourcemap {
                file.value = options::OutputFileValue::Buffer {
                    bytes: Box::default(),
                };
            }
        }
    }
}

/// What the build knows about the parts that the program reaches.
pub(crate) enum Sealed {
    /// The build asked for neither `--sealed` nor the proof, or for `--sealed` and a program that reads `bunfig.toml`, which
    /// can load any file: `breaks_promise`.
    No {
        leaves_languages: bool,
        breaks_promise: bool,
    },
    /// The build trims by itself, and the program keeps the command line, for `why`. `tools` leave all the same.
    /// `reads_bunfig`: the executable reads `bunfig.toml`.
    KeepsCommandLine {
        why: KeptFor,
        tools: Tools,
        reads_bunfig: bool,
    },
    /// `--sealed`.
    Promised(SealedProgram),
    /// No code arrives that the build has not seen.
    Proven(SealedProgram),
    /// The same, in a build that was told to trim.
    AskedAndProven(SealedProgram),
    /// Code may arrive, for these reasons, and for `others` more. `reads_bunfig`: the executable reads `bunfig.toml`.
    InTheWay {
        shown: Vec<String>,
        others: usize,
        reads_bunfig: bool,
        leaves_languages: bool,
    },
}

impl Sealed {
    pub(crate) fn of(
        output_files: &mut [OutputFile],
        maps: Maps,
        format: options::Format,
        trim: &TrimRequest,
        flags: StandaloneFlags,
        exec_argv: &[u8],
    ) -> Sealed {
        let kept = read_names_to_keep(trim);
        let reads_bunfig = !flags.contains(StandaloneFlags::DISABLE_AUTOLOAD_BUNFIG);
        let sealed = if trim.sealed && !reads_bunfig {
            let reader = Reader::Sealed {
                goes_by_name: trim.only_named_modules,
            };
            Sealed::Promised(read_program(output_files, format, &kept, reader))
        } else if trim.seals_if_proven {
            prove(output_files, format, &kept, flags, exec_argv)
        } else if trim.sealed {
            let may_leave = !trim.is_template && trim.locales.is_none();
            Sealed::No {
                leaves_languages: may_leave
                    && leaves_languages(&read_program(
                        output_files,
                        format,
                        &kept,
                        Reader::Sealed { goes_by_name: false },
                    )),
                breaks_promise: true,
            }
        } else {
            Sealed::as_asked(output_files, format, trim, kept, flags, exec_argv)
        };
        warn_of_unread_bunfig(output_files, sealed.loads_code());
        maps.forget(output_files);
        sealed
    }

    /// Whether the program can load a file that the build has not seen.
    fn loads_code(&self) -> bool {
        !matches!(self, Sealed::Promised(_) | Sealed::Proven(_) | Sealed::AskedAndProven(_))
    }

    /// A build that was told to trim leaves out at least what one without a flag does. It keeps no command line, prints no line
    /// of its own, and `--trim-locales` says which languages stay.
    ///
    /// With `--aot` no file arrives that the build has not seen. Text that the program evaluates and names that it computes
    /// find the parts that its code names, as in Bun: a call of another one throws an error that says how to keep it.
    fn as_asked(
        output_files: &[OutputFile],
        format: options::Format,
        trim: &TrimRequest,
        mut kept: Vec<KeptName<'_>>,
        flags: StandaloneFlags,
        exec_argv: &[u8],
    ) -> Sealed {
        if !trim.removes_unused || trim.is_template {
            return Sealed::No { leaves_languages: false, breaks_promise: false };
        }
        if trim.locales.is_some() {
            kept.push(KeptName::Languages);
        }
        let settings = crate::cli::compile_command::trim_settings_of(flags, exec_argv, false);
        let goes_by_name = flags.contains(StandaloneFlags::RUNS_ONLY_COMPILED_CODE)
            && !settings.exec_argv.iter().any(|option| loads_code(&option.requirement));
        if goes_by_name {
            return Sealed::AskedAndProven(read_program(output_files, format, &kept, Reader::ByName));
        }
        let (obstacles, program) = read_proof(output_files, format, &kept, flags, exec_argv);
        match obstacles.is_empty() {
            true => Sealed::AskedAndProven(program),
            false => Sealed::No { leaves_languages: leaves_languages(&program), breaks_promise: false },
        }
    }

    /// What stays because the program can use it. Code that the build has not seen can use everything but the languages: they
    /// leave with an error that names them, unless the program asks for one or runs scripts on disk.
    pub(crate) fn used_features(&self) -> UsedFeatures {
        let leaves_languages = match self {
            Sealed::Promised(program) | Sealed::Proven(program) | Sealed::AskedAndProven(program) => {
                return program.used_features();
            }
            Sealed::No {
                leaves_languages, ..
            }
            | Sealed::InTheWay { leaves_languages, .. } => *leaves_languages,
            Sealed::KeepsCommandLine { .. } => false,
        };
        let mut used = UsedFeatures::with_cause(UnseenCodeCause::ProgramNotCompiled);
        let languages = (!leaves_languages).then_some(Feature::IntlLanguages);
        for feature in languages.into_iter().chain([Feature::PackageFiles]) {
            used.features.push(UsedFeature {
                feature,
                witness: None,
                is_named: true,
            });
        }
        used
    }

    /// What is planned with in place of `asked`. A program that keeps the command line loses only its tools, as with
    /// `trim: { allow: ["cli"], remove: ["test", "lint", "fmt", "check"] }` without those that it reaches. In a build
    /// that trims by itself or has `--aot`, a program that names `bun:internal-for-testing` keeps it, as with
    /// `trim: { allow: ["test"] }`.
    pub(crate) fn request<'a>(
        &self,
        asked: &'a TrimRequest,
        output_files: &[OutputFile],
        flags: StandaloneFlags,
    ) -> Cow<'a, TrimRequest> {
        let is_asked_by_name = asked.removes_unused && flags.contains(StandaloneFlags::RUNS_ONLY_COMPILED_CODE);
        let keeps_testing = (asked.seals_if_proven || is_asked_by_name) && names_testing_module(output_files);
        let (mut allow, mut remove) = (Vec::new(), Vec::new());
        if let Sealed::KeepsCommandLine { tools, .. } = self {
            allow.push(TrimFeature::Cli);
            if tools.test_runner && !keeps_testing {
                remove.push(TrimFeature::Test);
            }
            if tools.code_tools {
                remove.extend([TrimFeature::Lint, TrimFeature::Fmt, TrimFeature::Check]);
            }
        }
        if keeps_testing {
            allow.push(TrimFeature::Test);
        }
        if allow.is_empty() {
            return Cow::Borrowed(asked);
        }
        Cow::Owned(TrimRequest {
            allow,
            remove,
            ..asked.clone()
        })
    }

    /// The lines that the build prints about `plan`.
    pub(crate) fn lines(&self, plan: &TrimPlan) -> Vec<String> {
        match self {
            Sealed::AskedAndProven(_)
            | Sealed::No {
                breaks_promise: false,
                ..
            } => Vec::new(),
            Sealed::No {
                leaves_languages, ..
            } => {
                let languages = leaves_languages.then_some(lokma_compile_defaults::NO_LANGUAGES_LINE);
                let line = lokma_compile_defaults::SEALED_WITH_BUNFIG_LINE;
                core::iter::once(line).chain(languages).map(str::to_string).collect()
            }
            Sealed::KeepsCommandLine {
                why,
                tools,
                reads_bunfig,
            } => vec![lokma_compile_defaults::kept_command_line_line(
                why,
                *tools,
                *reads_bunfig,
            )],
            Sealed::Promised(program) => vec![
                promised_line(program, plan),
                format!("sealed: {}", lokma_compile_defaults::NO_BUNFIG),
            ],
            Sealed::Proven(program) => {
                let parts = left_out(program, plan);
                let mut line = lokma_compile_defaults::left_out_line(Some(&parts), false);
                push_unread(&mut line, program);
                vec![line]
            }
            Sealed::InTheWay {
                shown,
                others,
                reads_bunfig,
                leaves_languages,
            } => {
                let mut lines = vec![
                    lokma_compile_defaults::left_out_line(None, *reads_bunfig),
                    lokma_compile_defaults::in_the_way_line(shown, *others),
                ];
                if *leaves_languages {
                    lines.push(lokma_compile_defaults::NO_LANGUAGES_LINE.to_string());
                }
                lines
            }
        }
    }
}

fn left_out(program: &SealedProgram, plan: &TrimPlan) -> Vec<&'static str> {
    program
        .unreached()
        .iter()
        .filter(|&feature| plan.decision().unused.contains(feature))
        .map(|feature| feature.name())
        .collect()
}

fn push_unread(line: &mut String, program: &SealedProgram) {
    if !program.unread().is_empty() {
        line.push_str("; kept because of an access that could not be read: ");
        line.push_str(&program.unread().join(", "));
        if program.loads_by_computed_name() {
            line.push_str(". If that name is never one of the runtime's own modules, --only-named-modules leaves out those that the program does not name");
        }
    }
}

/// One line: what `--sealed` left out, and what it kept because of an access that it could not read.
fn promised_line(program: &SealedProgram, plan: &TrimPlan) -> String {
    let left_out = left_out(program, plan);
    let mut line = match left_out.is_empty() {
        true => "sealed: left out nothing".to_string(),
        false => format!("sealed: left out {}", left_out.join(", ")),
    };
    push_unread(&mut line, program);
    line
}

/// A program that can run a script on disk keeps the command line, and so does one that names `Bun.build`, which the
/// proof has among its `obstacles`.
fn kept_for(
    output_files: &[OutputFile],
    obstacles: &[Obstacle],
    map: &mut Option<(usize, Option<ChunkMap>)>,
) -> Option<KeptFor> {
    let run: Vec<usize> = (0..output_files.len())
        .filter(|&index| is_run(&output_files[index]))
        .collect();
    let script = lokma_compile_defaults::runs_scripts_on_disk(
        run.iter()
            .map(|&index| output_files[index].value.as_slice()),
    );
    if let Some(found) = script {
        let place = Obstacle {
            what: found.word.to_string(),
            file: run[found.text],
            line: found.line,
            column: found.column,
            module: None,
        };
        return Some(KeptFor::RunsScripts(describe(&place, output_files, map)));
    }
    let build = obstacles
        .iter()
        .find(|obstacle| obstacle.what == BUN_BUILD)?;
    Some(KeptFor::BuildsAtRunTime(describe(build, output_files, map)))
}

fn loads_code(requirement: &RuntimeRequirement) -> bool {
    matches!(
        requirement,
        RuntimeRequirement::WholeRuntime | RuntimeRequirement::RuntimeCode
    )
}

/// The program, and what stands in the way of the proof that no code arrives which the build has not seen.
fn read_proof(
    output_files: &[OutputFile],
    format: options::Format,
    kept: &[KeptName<'_>],
    flags: StandaloneFlags,
    exec_argv: &[u8],
) -> (Vec<Obstacle>, SealedProgram) {
    let paths: Vec<Option<&[u8]>> = output_files
        .iter()
        .map(|file| is_run(file).then(|| bun_paths::without_leading_dot_slash(&file.dest_path)))
        .collect();
    let mut proof = Proof::new(&paths);
    let settings = crate::cli::compile_command::trim_settings_of(flags, exec_argv, false);
    if settings.autoloads_bunfig {
        proof.obstruct("bunfig.toml at the start, which may load files".to_string());
    }
    if settings.exec_argv.iter().any(|option| loads_code(&option.requirement)) {
        proof.obstruct("an option of --compile-exec-argv that loads code".to_string());
    }
    let program = read_program(output_files, format, kept, Reader::Proves(&mut proof));
    (proof.into_obstacles(), program)
}

fn prove(
    output_files: &[OutputFile],
    format: options::Format,
    kept: &[KeptName<'_>],
    flags: StandaloneFlags,
    exec_argv: &[u8],
) -> Sealed {
    let reads_bunfig = crate::cli::compile_command::trim_settings_of(flags, exec_argv, false).autoloads_bunfig;
    let (mut obstacles, program) = read_proof(output_files, format, kept, flags, exec_argv);
    obstacles.shared_sort_by_key(|obstacle| (obstacle.file != NO_FILE, obstacle.file, obstacle.line));
    let mut map = None;
    if let Some(why) = kept_for(output_files, &obstacles, &mut map) {
        let unreached = program.unreached();
        return Sealed::KeepsCommandLine {
            why,
            tools: lokma_compile_defaults::tools_that_leave(
                !unreached.contains(Feature::Test),
                !unreached.contains(Feature::Bundler),
            ),
            reads_bunfig,
        };
    }
    if obstacles.is_empty() {
        return Sealed::Proven(program);
    }
    let shown: Vec<String> = obstacles
        .iter()
        .take(lokma_compile_defaults::SHOWN_OBSTACLES)
        .map(|obstacle| describe(obstacle, output_files, &mut map))
        .collect();
    let others = obstacles.len() - shown.len();
    Sealed::InTheWay {
        shown,
        others,
        reads_bunfig,
        leaves_languages: leaves_languages(&program),
    }
}

/// Whether nothing in the program asks for a language other than English.
fn leaves_languages(program: &SealedProgram) -> bool {
    program.unreached().contains(Feature::IntlLanguages)
}

fn is_run(file: &OutputFile) -> bool {
    matches!(file.output_kind, OutputKind::EntryPoint | OutputKind::Chunk)
        && file.loader.is_javascript_like()
        && file.side != Some(options::Side::Client)
}

/// Whether a file that the executable runs has the name of `bun:internal-for-testing` or `internal/test/binding` in it.
fn names_testing_module(output_files: &[OutputFile]) -> bool {
    output_files.iter().filter(|file| is_run(file)).any(|file| {
        let text = file.value.as_slice();
        strings::contains(text, b"bun:internal-for-testing")
            || strings::contains(text, b"internal/test/binding")
    })
}

/// What the uses of a program are read for.
enum Reader<'r, 'p> {
    /// For `--sealed`, with the reader of the bytecode that the cut has (`src/quickjs/glue/uses.c`). The others have the one
    /// that a build without `--sealed` has always had (`uses_plain.c`).
    Sealed { goes_by_name: bool },
    /// A module whose name is computed counts as none.
    ByName,
    Proves(&'r mut Proof<'p>),
}

/// Reads from the bytecode of every file that the executable runs what the program uses. A file that the build wrote
/// without bytecode is compiled for this alone.
fn read_program(
    output_files: &[OutputFile],
    format: options::Format,
    kept: &[KeptName<'_>],
    reader: Reader<'_, '_>,
) -> SealedProgram {
    let goes_by_name = matches!(reader, Reader::ByName | Reader::Sealed { goes_by_name: true });
    let is_sealed = matches!(reader, Reader::Sealed { .. });
    let mut proof = match reader {
        Reader::Proves(proof) => Some(proof),
        Reader::Sealed { .. } | Reader::ByName => None,
    };
    let mut program = SealedProgram::default();
    let mut words = lokma_cut::Words::default();
    kept.iter().for_each(|name| program.keep_name(name));
    for (index, file) in output_files.iter().enumerate() {
        if file.loader == Loader::Html {
            program.keep_all("everything (the program bundles an HTML page)".into());
            if let Some(proof) = proof.as_deref_mut() {
                proof.obstruct("an HTML page in the program".to_string());
            }
        }
        if file.loader == Loader::Napi
            && let Some(proof) = proof.as_deref_mut()
        {
            proof.obstruct(format!(
                "the native addon {}",
                bstr::BStr::new(&file.dest_path)
            ));
        }
        if matches!(file.input_loader, Loader::Sqlite | Loader::SqliteEmbedded) {
            program.add(ProgramUse::Module(b"bun:sqlite"));
        }
        if !is_run(file) {
            continue;
        }
        for word in lokma_cut::identifiers(file.value.as_slice()) {
            program.add(ProgramUse::Word(word));
            words.add(b"q:", word);
        }
        let written = output_files
            .get(file.bytecode_index as usize)
            .filter(|bytecode| bytecode.output_kind == OutputKind::Bytecode);
        let compiled;
        let bytecode = match written {
            Some(bytecode) => Some(bytecode.value.as_slice()),
            None => {
                compiled = bun_jsc::cached_bytecode::generate(
                    format,
                    file.value.as_slice(),
                    &bun_core::String::clone_utf8(&file.dest_path),
                    u32::MAX,
                );
                compiled.as_deref()
            }
        };
        let mut reading = Reading {
            program: &mut program,
            words: &mut words,
            proof: proof.as_deref_mut(),
            goes_by_name,
            is_sealed,
            file: index,
        };
        if !bytecode.is_some_and(|bytecode| read_uses(bytecode, &mut reading)) {
            let why = format!(
                "everything ({} has no bytecode to read)",
                bstr::BStr::new(&file.dest_path)
            );
            program.keep_all(why.clone());
            if let Some(proof) = proof.as_deref_mut() {
                proof.obstruct(why);
            }
        }
    }
    if words.finish().map_or(true, |needs| needs.asks_for_languages()) {
        program.add(ProgramUse::Languages);
    }
    program
}

struct Reading<'a, 'p> {
    program: &'a mut SealedProgram,
    /// Only what they say about languages counts.
    words: &'a mut lokma_cut::Words,
    proof: Option<&'a mut Proof<'p>>,
    goes_by_name: bool,
    is_sealed: bool,
    file: usize,
}

unsafe extern "C" {
    fn lk_uses_of_compiled_plain(
        bytes: *const u8,
        length: usize,
        report: unsafe extern "C" fn(*mut core::ffi::c_void, u32, *const u8, usize, u32, u32),
        reading: *mut core::ffi::c_void,
    ) -> bool;
    fn lk_uses_of_compiled(
        bytes: *const u8,
        length: usize,
        report: unsafe extern "C" fn(*mut core::ffi::c_void, u32, *const u8, usize, u32, u32),
        reading: *mut core::ffi::c_void,
    ) -> bool;
}

/// Code that a program makes from text can listen to the parent process, and would hear nothing without a word if the channel
/// was left out.
const LISTENS_TO_PARENT: &[u8] = b"process.channel";

/// The `LkUseFunction` of `src/quickjs/uses.h`, with its kinds in their order there.
///
/// # Safety
///
/// `reading` is the `Reading` given to `lk_uses_of_compiled`, and `name` has `length` bytes. Both hold for the length of
/// the call, as the reader promises.
unsafe extern "C" fn note_use(
    reading: *mut core::ffi::c_void,
    kind: u32,
    name: *const u8,
    length: usize,
    line: u32,
    column: u32,
) {
    let (reading, name) = unsafe {
        (
            &mut *reading.cast::<Reading<'_, '_>>(),
            core::slice::from_raw_parts(name, length),
        )
    };
    let (used, seen) = match kind {
        0 => (Some(ProgramUse::Path(name)), Some(Seen::Path(name))),
        1 => (Some(ProgramUse::AllOf(name)), Some(Seen::AllOf(name))),
        2 => (Some(ProgramUse::Module(name)), Some(Seen::Module(name))),
        3 => (
            (!reading.goes_by_name).then_some(ProgramUse::AnyModule),
            Some(Seen::AnyModule),
        ),
        4 => (
            (reading.is_sealed && !reading.goes_by_name).then_some(ProgramUse::AnyImport),
            Some(Seen::AnyImport),
        ),
        5 => (Some(ProgramUse::Text(name)), None),
        10 | 12 => (None, None),
        7 => (Some(ProgramUse::Call(name)), Some(Seen::Call(name))),
        8 => (None, Some(Seen::RunsText(name))),
        9 if name == lokma_cut::DEFAULT_EXPORT => (None, None),
        9 => (Some(ProgramUse::UnreadOptions(name)), None),
        11 => (Some(ProgramUse::ComputedCall), None),
        13 if name == b"import" => (None, Some(Seen::AnyImport)),
        13 => (Some(ProgramUse::Path(b"Bun.resolveSync")), Some(Seen::AnyModule)),
        _ => (Some(ProgramUse::Everything(name)), Some(Seen::Lost(name))),
    };
    reading.words.note(kind, name);
    if let Some(used) = used {
        reading.program.add(used);
    }
    if reading.is_sealed && kind == 0 && matches!(name, b"eval" | b"Function") {
        reading.program.add(ProgramUse::Path(LISTENS_TO_PARENT));
    }
    if let (Some(proof), Some(seen)) = (reading.proof.as_deref_mut(), seen) {
        proof.see(reading.file, seen, line, column);
    }
}

/// The reader only borrows the bytes, and calls `note_use` before it returns.
fn read_uses(bytecode: &[u8], reading: &mut Reading<'_, '_>) -> bool {
    let read = match reading.is_sealed {
        true => lk_uses_of_compiled,
        false => lk_uses_of_compiled_plain,
    };
    let reading = core::ptr::from_mut(reading).cast();
    unsafe { read(bytecode.as_ptr(), bytecode.len(), note_use, reading) }
}

/// `what` with the place in the source where it stands, or with the file of the program if no map leads there. `line` and
/// `column` are those of the text of `output_files[file]`, counted from 1.
pub(crate) fn with_place(
    what: &str,
    output_files: &[OutputFile],
    file: usize,
    line: u32,
    column: u32,
) -> String {
    let obstacle = Obstacle {
        what: what.to_owned(),
        file,
        line,
        column,
        module: None,
    };
    describe(&obstacle, output_files, &mut None)
}

/// The obstacle with its place in the file that it was written in. `map` keeps the source map of the last file that was
/// asked about.
fn describe(
    obstacle: &Obstacle,
    output_files: &[OutputFile],
    map: &mut Option<(usize, Option<ChunkMap>)>,
) -> String {
    let what = &obstacle.what;
    if obstacle.file == NO_FILE {
        return what.clone();
    }
    let file = &output_files[obstacle.file];
    let place = match (obstacle.line, &obstacle.module) {
        (0, Some(module)) => place_of_text(file.value.as_slice(), module),
        (0, None) => None,
        (line, _) => Some((line, obstacle.column)),
    };
    if map
        .as_ref()
        .is_none_or(|(index, _)| *index != obstacle.file)
    {
        let read = output_files
            .get(file.source_map_index as usize)
            .and_then(|map| ChunkMap::read(map.value.as_slice()));
        *map = Some((obstacle.file, read));
    }
    let original =
        place.and_then(|(line, column)| map.as_ref()?.1.as_ref()?.original(line, column));
    match original {
        Some((path, line)) => format!("{what} at {}:{line}", bstr::BStr::new(path)),
        None => format!("{what} in {}", bstr::BStr::new(&file.dest_path)),
    }
}

/// The line and column of the first `"name"` in `text`, which is where a static `import` of it stands.
fn place_of_text(text: &[u8], name: &[u8]) -> Option<(u32, u32)> {
    let quoted = [&b"\""[..], name, b"\""].concat();
    let start = bun_core::strings::index_of(text, &quoted)?;
    let before = &text[..start];
    let line = bun_core::strings::count_char(before, b'\n') + 1;
    let column =
        start - bun_core::strings::last_index_of_char(before, b'\n').map_or(0, |end| end + 1) + 1;
    Some((u32::try_from(line).ok()?, u32::try_from(column).ok()?))
}

/// The source map of one file of the program.
struct ChunkMap {
    mappings: bun_sourcemap::ParsedSourceMap,
    sources: Vec<Vec<u8>>,
}

impl ChunkMap {
    fn read(json: &[u8]) -> Option<ChunkMap> {
        let source = bun_ast::Source::init_path_string("sourcemap.json", json);
        let log = bun_ast::Log::init();
        bun_ast::initialize_store();
        let _store = bun_ast::StoreResetGuard::new();
        let json = bun_parsers::json::ParsedJson::parse_json(&source, &log).ok()?;
        let bun_ast::ExprData::EArrayJSON(sources) = json.root.get(b"sources")?.data else {
            return None;
        };
        let sources = sources
            .get()
            .items()
            .iter()
            .map(|source| source.as_str().map(<[u8]>::to_vec))
            .collect::<Option<Vec<_>>>()?;
        let mappings = bun_sourcemap::mapping::parse(
            json.root.get(b"mappings")?.as_utf8_string_literal()?,
            None,
            i32::try_from(sources.len()).ok()?,
            bun_sourcemap::mapping::ParseOptions {
                allow_names: false,
                sort: false,
            },
        )
        .ok()?;
        Some(ChunkMap { mappings, sources })
    }

    /// The source file and line of the place, both counted from 1.
    fn original(&self, line: u32, column: u32) -> Option<(&[u8], u32)> {
        let generated = Ordinal::from_zero_based(i32::try_from(line.checked_sub(1)?).ok()?);
        let column = Ordinal::from_zero_based(i32::try_from(column.saturating_sub(1)).ok()?);
        let found = [column, Ordinal::from_zero_based(i32::MAX)]
            .into_iter()
            .filter_map(|column| self.mappings.mappings.find(generated, column))
            .find(|mapping| mapping.generated.lines == generated)?;
        let path = self
            .sources
            .get(usize::try_from(found.source_index).ok()?)?;
        let line = u32::try_from(found.original.lines.zero_based()).ok()? + 1;
        Some((path, line))
    }
}
