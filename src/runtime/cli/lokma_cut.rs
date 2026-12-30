//! `lokma build --compile --sealed` with a runtime that was written anew for the program (`src/lokma/cut`).
//!
//! Every such build for the system that it runs on does it, if its runtime has the tables of a cut. `--no-cut` turns it off
//! for one build. Everywhere else `--sealed` only trims, and the build says so. The variable `LOKMA_CUT` is for the people who work on the cut:
//!
//! | `LOKMA_CUT` | The runtime of the program |
//! |---|---|
//! | `mark` | what the program can reach, as without the variable, but a build that cannot cut ends |
//! | `tell` | the same, and with `LOKMA_CUT_TOLD` it writes each error about a missing part to that file, also one that nobody shows. `bun:internal-for-testing` is a missing part there and does not end the build: the helpers of Node's tests name it |
//! | `linked` | every section in the order of the linker |
//! | a number | every section, mixed by the number |
//! | `words=` and a path | none: the build ends with the words that the program uses in that file, one in a line, or behind a `!` the reason why everything stays. For a shadow run (`src/lokma/cut/shadow.rs`) |

use super::lokma_compile::Maps;
use bun_bundler::options::{OutputFile, OutputKind, Side};
use bun_core::{Global, Output, strings};
use bun_exe_format::builtins::Image;
use bun_exe_format::identity::{find_file_identity, find_process_identity};
use bun_options_types::context::BundlerOptions;
use bun_options_types::trim::TrimRequest;
use bun_sort::SharedSort as _;
use lokma_cut::{
    DEFAULT_EXPORT, Needs, Order, Rules, Tables, Words, asks_for_bundler, asks_for_test_runner, bytes_of_languages, compact, cut, identifiers,
    mark_features, modules_in_doubt, words_to_keep,
};

/// Makes `options` name the runtime that the program is packed into, and takes back the request to trim it, whose table
/// has the old addresses. Ends the build when the runtime cannot be made.
///
/// To be called before the trimming is planned (`plan_bundle_trimming`). So no executable is cut and trimmed at once, and
/// `is_trimmed()` is false in every one that is cut: what stands behind it is a `never` part of `conditions.txt`.
/// `maps` are used to name a place, and are gone from `output_files` afterwards if the build did not ask for them.
pub(crate) fn replace_runtime(
    options: &mut BundlerOptions,
    output_files: &mut [OutputFile],
    maps: Maps,
) {
    if options.trim.sealed && !super::lokma_compile::keeps_runtime_whole() {
        make_and_take(options, output_files, maps);
        maps.forget(output_files);
    }
}

fn make_and_take(options: &mut BundlerOptions, output_files: &[OutputFile], maps: Maps) {
    let variable = bun_core::getenv_z(bun_core::zstr!("LOKMA_CUT"));
    if variable.is_none() && !is_cut_by_itself(options) {
        return;
    }
    if let Some(path) = variable.and_then(|setting| setting.strip_prefix(b"words=")) {
        let written = bun_sys::File::create(bun_sys::Fd::cwd(), path, true)
            .and_then(|file| file.write_all(&describe(words_of(options, output_files, maps).0)));
        if let Err(reason) = written {
            Output::err_generic("cannot write the words: {}", (reason.to_string().as_str(),));
            Global::exit(1);
        }
        Global::exit(0);
    }
    match make_runtime(variable, options, output_files, maps) {
        Ok(Some(path)) => {
            options.compile_executable_path = Some(path);
            options.trim = TrimRequest::default();
        }
        Ok(None) => {}
        Err(reason) => {
            Output::err_generic(
                "cannot cut the runtime for this program: {}. --no-cut builds it with the whole runtime",
                (reason.as_str(),),
            );
            Global::exit(1);
        }
    }
}

/// Whether a build that sets no variable gets a runtime of its own. The flags that work on the table of the whole runtime
/// go before it.
fn is_cut_by_itself(options: &BundlerOptions) -> bool {
    if options.compile_executable_path.is_none() && !options.compile_target.is_default() {
        note_whole_runtime(format_args!(
            "a runtime of its own is only made on the system that the program is for, which is {}. Build it there for a small one",
            options.compile_target
        ));
        return false;
    }
    let trim = &options.trim;
    let flags = [
        ("--trim-locales", trim.locales.is_some()),
        (
            "--trim-without",
            !trim.remove.is_empty() || !trim.remove_internal.is_empty(),
        ),
        ("--trim-template", trim.is_template),
    ];
    let Some((flag, _)) = flags.into_iter().find(|&(_, is_set)| is_set) else {
        return true;
    };
    bun_core::note!(
        "{} works on the whole runtime, so the executable is only trimmed and gets no runtime of its own",
        flag
    );
    Output::flush();
    false
}

/// Says why a sealed program is as large as one that is only trimmed.
fn note_whole_runtime(why: core::fmt::Arguments<'_>) {
    bun_core::note!("the executable is only trimmed and gets no runtime of its own: {}", why);
    Output::flush();
}

/// Whether `runtime` is the executable that runs this build, or a copy of it. The program is compiled for the engine of this
/// one, and the built-in modules that are left are compiled anew.
fn is_of_this_build(runtime: &[u8]) -> bool {
    let mut read = |offset: usize, out: &mut [u8]| {
        let bytes = runtime.get(offset..).and_then(|rest| rest.get(..out.len()));
        bytes.map(|bytes| out.copy_from_slice(bytes)).is_some()
    };
    let mut image = Image {
        len: runtime.len(),
        read: &mut read,
    };
    matches!(
        (find_file_identity(&mut image), find_process_identity()),
        (Ok(its), Ok(ours)) if its == ours
    )
}

/// Gives the path of the new runtime. It lies in memory, and is gone when the build ends. None: the build goes on with the
/// whole one, which only a build without the variable does.
fn make_runtime(
    variable: Option<&[u8]>,
    options: &BundlerOptions,
    output_files: &[OutputFile],
    maps: Maps,
) -> Result<Option<Box<[u8]>>, String> {
    let setting = variable.unwrap_or(b"mark");
    let template = match &options.compile_executable_path {
        Some(path) => &path[..],
        None if options.compile_target.is_default() => bun_core::self_exe_path()
            .map_err(|error| error.name().to_owned())?
            .as_bytes(),
        None => {
            return Err("the runtime of another platform needs --compile-executable-path".into());
        }
    };
    let runtime = bun_sys::File::read_from(bun_sys::Fd::cwd(), template)
        .map_err(|error| error.to_string())?;
    let length_of_tables = lokma_cut::length_of_tables(&runtime);
    if length_of_tables == 0 && variable.is_none() {
        note_whole_runtime(format_args!("this build of lokma has no tables to make one"));
        return Ok(None);
    }
    if options.compile_executable_path.is_some() && !is_of_this_build(&runtime) {
        return Err(format!(
            "{} is the runtime of another build of lokma than the one that builds. Both have to be of one build",
            bstr::BStr::new(template)
        ));
    }
    let (tables, rules) = Tables::read(&runtime).map_err(|error| error.to_string())?;
    let new = match setting {
        b"linked" => compact(&runtime, &tables, Order::AsLinked),
        b"mark" | b"tell" => {
            let (mut words, loads) = words_of(options, output_files, maps);
            if setting == b"tell" {
                words.add(b"build:", b"tell");
            }
            for file in output_files {
                if [file.input_loader, file.loader].contains(&bun_ast::Loader::Napi) {
                    words.add_add_on(&rules, file.value.as_slice());
                }
            }
            for name in &options.trim.keep {
                if asks_for_test_runner(name) {
                    let name = bstr::BStr::new(name);
                    return Err(format!("--keep={name} asks for the test runner, which needs the command line of Bun"));
                }
                if asks_for_bundler(name) {
                    let name = bstr::BStr::new(name);
                    if variable.is_some() {
                        return Err(format!("--keep={name} asks for the bundler, which needs the command line of Bun"));
                    }
                    bun_core::note!("--keep={} needs the whole runtime, so the executable is only trimmed", name);
                    Output::flush();
                    return Ok(None);
                }
                let kept = words_to_keep(&rules, name).or_else(|| words_of_unknown_language(&rules, name));
                words.keep(kept.ok_or_else(|| {
                    let name = bstr::BStr::new(name);
                    format!("--keep={name} names nothing that can be left out")
                })?);
            }
            if let Some(argv) = &options.compile_exec_argv {
                let argv = super::startup_options::split_option_words(argv);
                if let Some(option) = super::startup_options::for_a_cut::option_that_no_cut_takes(&argv) {
                    let option = bstr::BStr::new(&option);
                    if variable.is_some() {
                        return Err(format!("{option} in --compile-exec-argv needs the whole runtime"));
                    }
                    bun_core::note!(
                        "{} in --compile-exec-argv needs the whole runtime, so the executable is only trimmed",
                        option
                    );
                    Output::flush();
                    return Ok(None);
                }
                words.add_run_options(&argv);
            }
            let only_named = words.clone();
            if !options.trim.only_named_modules {
                words.can_load(lokma_cut::loadable_modules(&rules));
            }
            let needs = match words.finish() {
                Ok(needs) => needs,
                Err(reason) if variable.is_none() => {
                    bun_core::note!(
                        "the program can use every part of the runtime, so the executable is only trimmed: {}",
                        reason
                    );
                    Output::flush();
                    return Ok(None);
                }
                Err(reason) => return Err(format!("the program can use everything: {reason}")),
            };
            let is_missing_on_purpose = |name: &&String| setting == b"tell" && **name == "bun:internal-for-testing";
            if let Some(name) = needs.of_command_line.as_ref().filter(|name| !is_missing_on_purpose(name)) {
                if variable.is_none() {
                    bun_core::note!(
                        "the program uses {}, which needs the command line of Bun, so the executable is only trimmed",
                        name
                    );
                    Output::flush();
                    return Ok(None);
                }
                return Err(format!(
                    "the program uses {name}, which needs the command line of Bun"
                ));
            }
            tell_every_language(&rules, &tables, &needs);
            tell_every_global(output_files, loads.globals, needs.bytes_of_all_globals(&rules, &tables));
            let kept = rules.keep(&tables, needs.words.iter().map(|word| &word[..]));
            if needs.loads_any_module && !options.trim.only_named_modules {
                let bytes = only_named.finish().map_or(0, |less| needs.bytes_beside(&less, &rules, &tables));
                tell_any_module(output_files, loads.any, bytes, rules.reads_no_code(&kept));
            } else if let Some(place) = loads.any.or(loads.file) {
                let modules = modules_in_doubt(&rules, &tables, &needs);
                tell_computed_load(output_files, place, rules.reads_no_code(&kept), modules);
            }
            tell_parts_of_options(&needs, &rules, &tables);
            tell_handles_of_children(needs.bytes_of_handles_of_children(&rules, &tables));
            super::lokma_compile::warn_of_unread_bunfig(output_files, !rules.reads_no_code(&kept));
            let texts = rules
                .texts(&kept)
                .map(|(name, text)| match rules.has_bytecode() {
                    true => compile(name, text),
                    false => Ok(text.to_vec()),
                })
                .collect::<Result<Vec<_>, _>>()?;
            let mut new = cut(&runtime, &tables, &rules, &kept, &texts, Order::AsLinked);
            if let Ok(new) = &mut new {
                let knows = |wanted: &[u8]| {
                    let brought = |(number, word): (usize, &[u8])| {
                        *word == *wanted && kept.source_of(number).is_some()
                    };
                    needs.words.iter().any(|word| word[..] == *wanted)
                        || rules.words().enumerate().any(brought)
                };
                mark_features(new, &rules, &kept, knows).map_err(|error| error.to_string())?;
            }
            new
        }
        number => {
            let number = core::str::from_utf8(number)
                .ok()
                .and_then(|text| text.parse().ok())
                .ok_or(
                    "LOKMA_CUT is neither `linked`, `mark`, `tell`, `words=` with a path nor a number",
                )?;
            compact(&runtime, &tables, Order::Shuffled(number))
        }
    };
    let new = new.map_err(|error| error.to_string())?;
    let size = |bytes| bun_core::fmt::size(bytes, Default::default());
    Output::println(format_args!(
        "sealed: the runtime of this program has {} of {}. What the program does not name is left out, and an error says so if it is needed after all; --keep=<name> keeps a part, --no-cut keeps all; {}",
        size(new.len()),
        size(runtime.len() - length_of_tables),
        match options.compile_autoload_bunfig {
            true => lokma_compile_defaults::CUT_WITH_BUNFIG,
            false => lokma_compile_defaults::NO_BUNFIG,
        },
    ));
    keep_in_memory(&new)
        .map(Some)
        .map_err(|error| error.to_string())
}

/// Where a file of the program loads a module whose name the build cannot read.
#[derive(Clone, Copy)]
struct Place {
    file: usize,
    line: u32,
    column: u32,
}

const NO_CODE_FROM_DISK: &str = ". From disk it loads files of data there, such as JSON, TOML, YAML and text, but no code: for that, build with --keep=build:transpiler";

/// The first places where the program loads a module by a computed name.
#[derive(Clone, Copy, Default)]
struct Loads {
    /// It can be any module.
    any: Option<Place>,
    /// It is a file: a piece of the name that the program writes out says so.
    file: Option<Place>,
    /// Not a load: the program hands the global object on, lists it or reads a computed name from it.
    globals: Option<Place>,
}

/// The words for `--keep=locale:xx`, which an error of the program can name: that nobody has data of the language `xx` is only
/// known beside the data of the others. The program falls back to English then, as on the stock Bun.
fn words_of_unknown_language(rules: &Rules, name: &[u8]) -> Option<Vec<Vec<u8>>> {
    let tag = name.strip_prefix(b"locale:")?;
    let language = strings::split_once_char(tag, b'-').map_or(tag, |(language, _)| language);
    if !matches!(language.len(), 2 | 3) || !language.iter().all(u8::is_ascii_alphabetic) {
        return None;
    }
    let mut words = words_to_keep(rules, b"locale:en")?;
    words.push(b"locale:any".to_vec());
    bun_core::note!(
        "there are no data of the language {}, so the program falls back to English for it, as in Bun",
        bstr::BStr::new(language)
    );
    Output::flush();
    Some(words)
}

/// One line on stderr, if every global stays because the program uses the global object as a whole: where, and what that costs.
fn tell_every_global(output_files: &[OutputFile], place: Option<Place>, bytes: Option<u64>) {
    let Some(bytes) = bytes else {
        return;
    };
    let uses = "the program uses the global object as a whole";
    let uses = match place {
        Some(place) => super::lokma_compile::with_place(uses, output_files, place.file, place.line, place.column),
        None => uses.to_owned(),
    };
    bun_core::note!(
        "{}, so everything that it leads to stays: {} more. Where the program only reads or sets names that it writes out, as in globalThis.name = value, only those count",
        uses,
        bun_core::fmt::size(bytes as usize, Default::default())
    );
    Output::flush();
}

/// One line on stderr, if every built-in module stays because the program computes the name of one: where, what that costs, and
/// the option that takes it back.
fn tell_any_module(output_files: &[OutputFile], place: Option<Place>, bytes: u64, reads_no_code: bool) {
    if bytes == 0 {
        return;
    }
    let loads = "the program loads a module by a computed name";
    let loads = match place {
        Some(place) => super::lokma_compile::with_place(loads, output_files, place.file, place.line, place.column),
        None => "the program imports node:module, which loads a module by any name".to_owned(),
    };
    bun_core::note!(
        "{}, which can be any built-in one, so all of them stay: {} more. If it never is one, --only-named-modules leaves out those that the program does not name{}",
        loads,
        bun_core::fmt::size(bytes as usize, Default::default()),
        if reads_no_code { NO_CODE_FROM_DISK } else { "" }
    );
    Output::flush();
}

/// One line on stderr, if the program computes the name of a module, with the first place: what cannot be loaded there, and
/// which modules of the runtime the texts of the program could mean.
fn tell_computed_load(
    output_files: &[OutputFile],
    place: Place,
    reads_no_code: bool,
    (modules, others): (Vec<Vec<u8>>, usize),
) {
    if !reads_no_code && modules.is_empty() {
        return;
    }
    let mut line = super::lokma_compile::with_place(
        "the program loads a module by a computed name",
        output_files,
        place.file,
        place.line,
        place.column,
    );
    if reads_no_code {
        line.push_str(NO_CODE_FROM_DISK);
    }
    if !modules.is_empty() {
        let others = match others {
            0 => String::new(),
            count => format!(" (and {count} more)"),
        };
        line.push_str(&format!(
            ". Some of its texts could be the names of modules that are left out: loading one throws an error. To keep them, build with --keep={}{others}",
            bstr::BStr::new(&bstr::join(",", modules)),
        ));
    }
    bun_core::note!("{}", line);
    Output::flush();
}

/// One line on stderr, if the program brings every language with it.
fn tell_every_language(rules: &Rules, tables: &Tables, needs: &Needs) {
    let Some(place) = &needs.language_from_program else {
        return;
    };
    let bytes = bytes_of_languages(rules, tables, needs);
    let place = match place.is_empty() {
        true => String::new(),
        false => format!(" ({place})"),
    };
    bun_core::note!(
        "the program takes a language from a value that is only known when it runs{}, so all languages are in it: {} bytes",
        place,
        bytes
    );
    Output::flush();
}

/// The words of the program, and the first places where it computes the name of a module.
fn words_of(
    options: &BundlerOptions,
    output_files: &[OutputFile],
    maps: Maps,
) -> (Words, Loads) {
    let mut words = Words::default();
    let mut loads = Loads::default();
    if options.compile_autoload_bunfig {
        words.add(b"build:", b"bunfig");
        words.add(b"build:", b"transpiler");
    }
    if options.compile_autoload_tsconfig || options.compile_autoload_package_json {
        words.add(b"build:", b"resolver");
    }
    for (index, file) in output_files.iter().enumerate() {
        let found = add_file(&mut words, file, output_files, maps, options.compile_autoload_bunfig);
        let place = |found: Option<(u32, u32)>| found.map(|(line, column)| Place { file: index, line, column });
        loads.any = loads.any.or(place(found.any));
        loads.file = loads.file.or(place(found.file));
        loads.globals = loads.globals.or(place(found.globals));
    }
    (words, loads)
}

/// The words in lines, or behind a `!` the reason why they say nothing. A word with a line break would be read as several
/// words, and matches no rule, so it is left out.
fn describe(words: Words) -> Vec<u8> {
    match words.finish() {
        Ok(Needs { mut words, .. }) => {
            words.retain(|word| bun_core::strings::index_of_any(word, b"\r\n").is_none());
            words.shared_sort_unstable();
            words.dedup();
            words.push(Vec::new());
            words.join(&b'\n')
        }
        Err(reason) => format!("!{reason}\n").into_bytes(),
    }
}

/// One line on stderr, if parts stay only because options that the program does not write out can ask for them.
fn tell_parts_of_options(needs: &Needs, rules: &Rules, tables: &Tables) {
    let functions = &needs.unread_options;
    let is_server = |name: &&Box<[u8]>| ***name == *b"Bun.serve";
    let (Some(function), Some((parts, bytes))) = (
        functions.iter().find(is_server).or(functions.first()),
        needs.parts_of_unread_options(rules, tables),
    ) else {
        return;
    };
    bun_core::note!(
        "{} stay in the program ({}), because {} gets options that are not written out where it is called, and they can ask for them. Write them out there, as in {}, to leave them out",
        bstr::BStr::new(&bstr::join(", ", parts)),
        bun_core::fmt::size(bytes as usize, Default::default()),
        bstr::BStr::new(function),
        format_args!("{}({{ port, … }})", bstr::BStr::new(function))
    );
    Output::flush();
}

/// One line on stderr, if sockets stay only because the program gives `Bun.spawn` an `ipc`.
fn tell_handles_of_children(bytes: Option<u64>) {
    let Some(bytes) = bytes else {
        return;
    };
    bun_core::note!(
        "sockets and servers stay in the program ({}), because it gives Bun.spawn an `ipc`: a child can send one with its message",
        bun_core::fmt::size(bytes as usize, Default::default())
    );
    Output::flush();
}

/// An entry point that `bun:main` may serve brings what the text of `bun:main` says for it
/// (`ServerEntryPoint::generate` in `src/bundler/entry_points.rs`), because that text is no file of the program.
///
/// Gives the first loads of a module by a computed name.
fn add_file(
    words: &mut Words,
    file: &OutputFile,
    output_files: &[OutputFile],
    maps: Maps,
    reads_bunfig: bool,
) -> LoadsOfFile {
    for loader in [file.input_loader, file.loader] {
        match loader {
            bun_ast::Loader::Sqlite | bun_ast::Loader::SqliteEmbedded => {
                words.add(b"i:", b"bun:sqlite");
                if loader == bun_ast::Loader::SqliteEmbedded {
                    words.add(b"i:", b"fs");
                    words.add(b"build:", b"texts");
                }
            }
            bun_ast::Loader::Napi => words.add(b"p:", b"process.dlopen"),
            _ => {}
        }
    }
    if file.source_map_index != u32::MAX && !maps.are_ours() {
        words.add(b"build:", b"sourcemap");
    }
    if file.loader == bun_ast::Loader::Html {
        words.keep_all("it bundles an HTML page".into());
    }
    let is_run = matches!(file.output_kind, OutputKind::EntryPoint | OutputKind::Chunk)
        && file.loader.is_javascript_like()
        && file.side != Some(Side::Client);
    if !is_run {
        return LoadsOfFile::default();
    }
    let serves = file.output_kind == OutputKind::EntryPoint && may_serve(file, reads_bunfig);
    if serves {
        words.keep(lokma_cut::served());
        if is_commonjs(file.value.as_slice()) {
            words.note(UNREAD_OPTIONS, b"Bun.serve");
        }
    }
    words.add_names(file.value.as_slice());
    let mut uses = Uses {
        words,
        file: &file.dest_path,
        loads: LoadsOfFile::default(),
        serves,
    };
    let is_read = output_files
        .get(file.bytecode_index as usize)
        .is_some_and(|bytecode| uses.read(bytecode.value.as_slice()));
    let loads = uses.loads;
    if !is_read {
        words.keep_all(format!(
            "{} has no bytecode to read",
            bstr::BStr::new(&file.dest_path)
        ));
    }
    loads
}

/// The number of `LK_USE_UNREAD_OPTIONS` in `src/quickjs/uses.h`.
const UNREAD_OPTIONS: u32 = 9;

/// The reader does not say what a CommonJS file exports, so nobody knows whether it writes that out.
fn is_commonjs(text: &[u8]) -> bool {
    strings::contains(&text[..text.len().min(64)], b"@bun-cjs")
}

/// Whether `bun:main` may find something to serve in an entry point: it reads the default export and `then`.
///
/// A file in the format of CommonJS may always: its object is in `require.cache`, in `require.main` and in `module`, and any code
/// can write to it there under a name that no text has. In any format it is there for a `preload` out of a `bunfig.toml`, which
/// can load the entry point before `bun:main` does.
fn may_serve(file: &OutputFile, reads_bunfig: bool) -> bool {
    let text = file.value.as_slice();
    if is_commonjs(text) {
        return true;
    }
    if !reads_bunfig && bun_bundler::lokma_entries::exports_nothing(&file.src_path) {
        return false;
    }
    let (mut export, mut named) = (false, false);
    for word in identifiers(text) {
        match word {
            b"export" => export = true,
            b"default" | b"then" => named = true,
            _ => {}
        }
    }
    export && named
}

/// As [`Loads`], by line and column. The first in the text of the file, for the reader does not report in that order.
#[derive(Clone, Copy, Default)]
struct LoadsOfFile {
    any: Option<(u32, u32)>,
    file: Option<(u32, u32)>,
    globals: Option<(u32, u32)>,
}

/// What [`note_use`] writes to: the words, and the file whose uses are read.
struct Uses<'a> {
    words: &'a mut Words,
    file: &'a [u8],
    loads: LoadsOfFile,
    /// Its default export is what `bun:main` hands to `Bun.serve`.
    serves: bool,
}

impl Uses<'_> {
    /// The reader only borrows the bytes, and calls [`note_use`] before it returns.
    fn read(&mut self, bytecode: &[u8]) -> bool {
        let uses = core::ptr::from_mut(self).cast();
        unsafe { lk_uses_of_compiled(bytecode.as_ptr(), bytecode.len(), note_use, uses) }
    }
}

unsafe extern "C" {
    fn lk_uses_of_compiled(
        bytes: *const u8,
        length: usize,
        report: unsafe extern "C" fn(*mut core::ffi::c_void, u32, *const u8, usize, u32, u32),
        words: *mut core::ffi::c_void,
    ) -> bool;

    fn lokma_cut_compile(
        text: *const u8,
        length: usize,
        file: *const core::ffi::c_char,
        size: *mut usize,
        error: *mut u8,
        error_size: usize,
    ) -> *mut u8;
}

/// The `LkUseFunction` of `src/quickjs/uses.h`.
///
/// # Safety
///
/// `uses` is the [`Uses`] given to `lk_uses_of_compiled`, and `name` has `length` bytes. Both hold for the length of the
/// call, as the reader promises.
unsafe extern "C" fn note_use(
    uses: *mut core::ffi::c_void,
    kind: u32,
    name: *const u8,
    length: usize,
    line: u32,
    column: u32,
) {
    const ALL_OF: u32 = 1;
    const ANY_MODULE: u32 = 3;
    const ANY_IMPORT: u32 = 4;
    const COMPUTED_FILE: u32 = 13;
    let (uses, name) = unsafe {
        (
            &mut *uses.cast::<Uses<'_>>(),
            core::slice::from_raw_parts(name, length),
        )
    };
    let first = match kind {
        ANY_MODULE | ANY_IMPORT => Some(&mut uses.loads.any),
        COMPUTED_FILE => Some(&mut uses.loads.file),
        ALL_OF if name.is_empty() => Some(&mut uses.loads.globals),
        _ => None,
    };
    if let Some(first) = first {
        *first = [*first, Some((line, column))]
            .into_iter()
            .flatten()
            .min_by_key(|&(line, column)| (line == 0, line, column));
    }
    let name = match name {
        DEFAULT_EXPORT if kind == UNREAD_OPTIONS && uses.serves => b"Bun.serve",
        name => name,
    };
    uses.words.note(kind, name);
    uses.words.add_short_names(kind, name);
    if line > 0 {
        uses.words.note_place(kind, name, uses.file, line);
    }
}

/// The bytecode of what is left of a built-in module.
///
/// `lokma_cut_compile` borrows the text and the name, writes `size` when it gives bytes, and ends `error` with a zero when it
/// gives none. The bytes come from `malloc`. The text that it is given has a zero behind its `length` bytes, as `JS_Eval`
/// requires.
fn compile(name: &[u8], text: &[u8]) -> Result<Vec<u8>, String> {
    let file = std::ffi::CString::new(name).map_err(|error| error.to_string())?;
    let terminated = [text, &[0]].concat();
    let mut size = 0;
    let mut error = [0_u8; 256];
    let bytes = unsafe {
        lokma_cut_compile(
            terminated.as_ptr(),
            text.len(),
            file.as_ptr(),
            &raw mut size,
            error.as_mut_ptr(),
            error.len(),
        )
    };
    if bytes.is_null() {
        return Err(format!(
            "what is left of {} does not compile: {}",
            bstr::BStr::new(name),
            bstr::BStr::new(bun_core::slice_to_nul(&error))
        ));
    }
    let copy = unsafe { core::slice::from_raw_parts(bytes, size) }.to_vec();
    unsafe { libc::free(bytes.cast()) };
    Ok(copy)
}

#[cfg(target_os = "linux")]
fn keep_in_memory(runtime: &[u8]) -> bun_sys::Result<Box<[u8]>> {
    let fd = bun_sys::memfd_create(c"lokma-runtime".into(), bun_sys::MemfdFlags::NonExecutable)?;
    let file = core::mem::ManuallyDrop::new(bun_sys::File::from_fd(fd));
    file.write_all(runtime)?;
    Ok(format!("/proc/self/fd/{}", fd.native()).into_bytes().into())
}

/// macOS has no such files. This one lies in the folder for temporary files until the build ends, on the same disk as most
/// programs, so that the program begins as a clone of it.
#[cfg(target_os = "macos")]
fn keep_in_memory(runtime: &[u8]) -> bun_sys::Result<Box<[u8]>> {
    let folder = bun_resolver::fs::RealFS::platform_temp_dir();
    let name = format!("/lokma-runtime-{}\0", std::process::id());
    let path = [folder, name.as_bytes()].concat();
    let path = RUNTIME_ON_DISK.get_or_init(|| path.into());
    let path = bun_core::ZStr::from_slice_with_nul(path);
    let _ = bun_sys::unlink(path);
    let flags = bun_sys::O::CREAT | bun_sys::O::EXCL | bun_sys::O::WRONLY | bun_sys::O::CLOEXEC;
    let file = bun_sys::File::open(path, flags, 0o600)?;
    Global::add_exit_callback(forget_runtime);
    file.write_all(runtime)?;
    Ok(path.as_bytes().into())
}

#[cfg(target_os = "macos")]
static RUNTIME_ON_DISK: std::sync::OnceLock<Box<[u8]>> = std::sync::OnceLock::new();

#[cfg(target_os = "macos")]
extern "C" fn forget_runtime() {
    if let Some(path) = RUNTIME_ON_DISK.get() {
        let _ = bun_sys::unlink(bun_core::ZStr::from_slice_with_nul(path));
    }
}

#[cfg(not(any(target_os = "linux", target_os = "macos")))]
fn keep_in_memory(_: &[u8]) -> bun_sys::Result<Box<[u8]>> {
    Err(bun_sys::Error::from_code(
        bun_sys::E::EOPNOTSUPP,
        bun_sys::Tag::open,
    ))
}
