//! `lokma build --compile --sealed` with a runtime that was written anew for the program (`src/lokma/cut`).
//!
//! It happens only when `LOKMA_CUT` is set, which is for the people who work on it:
//!
//! | `LOKMA_CUT` | The runtime of the program |
//! |---|---|
//! | `linked` | every section in the order of the linker |
//! | a number | every section, mixed by the number |
//! | `mark` | what the program can reach |
//! | `words=` and a path | none: the build ends with the words that the program uses in that file, one in a line, or behind a `!` the reason why everything stays. For a shadow run (`src/lokma/cut/shadow.rs`) |

use bun_bundler::options::{OutputFile, OutputKind, Side};
use bun_core::{Global, Output, strings};
use bun_options_types::context::BundlerOptions;
use bun_options_types::trim::TrimRequest;
use bun_sort::SharedSort as _;
use lokma_cut::{
    Kept, Needs, Order, Rules, Tables, Words, bytes_of_languages, compact, cut, identifiers,
    mark_features, modules_in_doubt, words_to_keep,
};

/// Makes `options` name the runtime that the program is packed into, and takes back the request to trim it, whose table
/// has the old addresses. Ends the build when the runtime cannot be made.
pub(crate) fn replace_runtime(options: &mut BundlerOptions, output_files: &[OutputFile]) {
    let Some(setting) = bun_core::getenv_z(bun_core::zstr!("LOKMA_CUT")) else {
        return;
    };
    if !options.trim.sealed {
        return;
    }
    if let Some(path) = setting.strip_prefix(b"words=") {
        let written = bun_sys::File::create(bun_sys::Fd::cwd(), path, true)
            .and_then(|file| file.write_all(&describe(words_of(options, output_files))));
        if let Err(reason) = written {
            Output::err_generic("cannot write the words: {}", (reason.to_string().as_str(),));
            Global::exit(1);
        }
        Global::exit(0);
    }
    match make_runtime(setting, options, output_files) {
        Ok(path) => {
            options.compile_executable_path = Some(path);
            options.trim = TrimRequest::default();
        }
        Err(reason) => {
            Output::err_generic("cannot write the runtime anew: {}", (reason.as_str(),));
            Global::exit(1);
        }
    }
}

/// Gives the path of the new runtime. It lies in memory, and is gone when the build ends.
fn make_runtime(
    setting: &[u8],
    options: &BundlerOptions,
    output_files: &[OutputFile],
) -> Result<Box<[u8]>, String> {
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
    let (tables, rules) = Tables::read(&runtime).map_err(|error| error.to_string())?;
    let new = match setting {
        b"linked" => compact(&runtime, &tables, Order::AsLinked),
        b"mark" => {
            let mut words = words_of(options, output_files);
            for name in &options.trim.keep {
                words.keep(words_to_keep(&rules, name).ok_or_else(|| {
                    let name = bstr::BStr::new(name);
                    format!("--keep={name} names nothing that can be left out")
                })?);
            }
            if options.compile_exec_argv.is_some() {
                words.add_run_options(options.compile_exec_argv.as_deref().unwrap_or_default());
            }
            let needs = words
                .finish()
                .map_err(|reason| format!("the program can use everything: {reason}"))?;
            if let Some(name) = &needs.of_command_line {
                return Err(format!(
                    "the program uses {name}, which needs the command line of Bun"
                ));
            }
            tell_modules_in_doubt(&rules, &tables, &needs);
            tell_every_language(&rules, &tables, &needs);
            let kept = rules.keep(&tables, needs.words.iter().map(|word| &word[..]));
            tell_unread_options(&rules, &kept, &needs.unread_options);
            tell_tls_of_options(
                &needs.unread_options,
                needs.bytes_of_unread_tls(&rules, &tables),
            );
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
                    "LOKMA_CUT is neither `linked`, `mark`, `words=` with a path nor a number",
                )?;
            compact(&runtime, &tables, Order::Shuffled(number))
        }
    };
    let new = new.map_err(|error| error.to_string())?;
    keep_in_memory(&new).map_err(|error| error.to_string())
}

/// One line on stderr, if a function gets options that the program does not write out, and parts of the runtime are left out
/// that such options can ask for.
fn tell_unread_options(rules: &Rules, kept: &Kept, functions: &[Box<[u8]>]) {
    let is_server = functions.iter().any(|name| **name == *b"Bun.serve");
    let of_servers: &[&[u8]] = &[b"q:http3", b"q:perMessageDeflate"];
    let words: Vec<&[u8]> = [&b"q:tls"[..]]
        .into_iter()
        .chain(of_servers.iter().copied().filter(|_| is_server))
        .filter(|word| rules.leaves_out(kept, word))
        .collect();
    if functions.is_empty() || words.is_empty() {
        return;
    }
    let mut functions: Vec<&[u8]> = functions.iter().map(|name| &name[..]).collect();
    functions.shared_sort_unstable();
    functions.dedup();
    let names: Vec<&[u8]> = words.iter().map(|word| &word[2..]).collect();
    bun_core::note!(
        "the program does not write out the options of {} where it calls it. If they ask for one of these parts, it is missing: {}. To keep them, build with --keep={}",
        bstr::BStr::new(&bstr::join(" and ", functions)),
        bstr::BStr::new(&bstr::join(", ", names)),
        bstr::BStr::new(&bstr::join(",", words))
    );
    Output::flush();
}

/// One line on stderr, if the program computes the name of a module and has texts that could be one.
fn tell_modules_in_doubt(rules: &Rules, tables: &Tables, needs: &Needs) {
    let (modules, others) = modules_in_doubt(rules, tables, needs);
    if modules.is_empty() {
        return;
    }
    let modules = bstr::join(",", modules);
    let others = match others {
        0 => String::new(),
        count => format!(" (and {count} more)"),
    };
    bun_core::note!(
        "the program loads a module by a computed name, and some of its texts could be the names of modules that are left out: loading one throws an error. To keep them, build with --keep={}{}",
        bstr::BStr::new(&modules),
        others
    );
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

fn words_of(options: &BundlerOptions, output_files: &[OutputFile]) -> Words {
    let mut words = Words::default();
    if options.compile_autoload_bunfig {
        words.add(b"build:", b"bunfig");
    }
    for file in output_files {
        add_file(&mut words, file, output_files);
    }
    words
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

/// One line on stderr, if TLS stays only because options that the program does not write out can ask for it.
fn tell_tls_of_options(functions: &[Box<[u8]>], bytes: Option<u64>) {
    let (Some(function), Some(bytes)) = (functions.first(), bytes) else {
        return;
    };
    bun_core::note!(
        "TLS stays in the program ({}), because {} gets options that are not written out where it is called, and they can ask for it. Write them out there, as in {}, to leave it out",
        bun_core::fmt::size(bytes as usize, Default::default()),
        bstr::BStr::new(function),
        format_args!("{}({{ port, … }})", bstr::BStr::new(function))
    );
    Output::flush();
}

/// An entry point that `bun:main` may serve brings what the text of `bun:main` says for it
/// (`ServerEntryPoint::generate` in `src/bundler/entry_points.rs`), because that text is no file of the program.
fn add_file(words: &mut Words, file: &OutputFile, output_files: &[OutputFile]) {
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
    if file.source_map_index != u32::MAX {
        words.add(b"build:", b"sourcemap");
    }
    if file.loader == bun_ast::Loader::Html {
        words.keep_all("it bundles an HTML page".into());
    }
    let is_run = matches!(file.output_kind, OutputKind::EntryPoint | OutputKind::Chunk)
        && file.loader.is_javascript_like()
        && file.side != Some(Side::Client);
    if !is_run {
        return;
    }
    if file.output_kind == OutputKind::EntryPoint && may_serve(file.value.as_slice()) {
        let served = [
            &b"build:serves"[..],
            b"g:Bun",
            b"p:Bun.serve",
            b"g:console",
            b"p:console.debug",
            b"g:reportError",
            b"w:development",
            b"w:hostname",
            b"w:port",
            b"w:protocol",
        ];
        words.keep(served.map(<[u8]>::to_vec).into());
    }
    for word in identifiers(file.value.as_slice()) {
        words.add(b"w:", word);
        words.add(b"q:", word);
    }
    let is_read = output_files
        .get(file.bytecode_index as usize)
        .is_some_and(|bytecode| add_uses(words, &file.dest_path, bytecode.value.as_slice()));
    if !is_read {
        words.keep_all(format!(
            "{} has no bytecode to read",
            bstr::BStr::new(&file.dest_path)
        ));
    }
}

/// Whether `bun:main` may find something to serve in an entry point: it reads the default export and `then`. The wrapper of a
/// CommonJS bundle names `exports` once, so a second time means that something is exported.
fn may_serve(text: &[u8]) -> bool {
    let is_commonjs = strings::contains(&text[..text.len().min(64)], b"@bun-cjs");
    let (mut exports, mut export, mut named) = (0_usize, false, false);
    for word in identifiers(text) {
        match word {
            b"exports" => exports += 1,
            b"export" => export = true,
            b"default" | b"then" => named = true,
            _ => {}
        }
    }
    if is_commonjs {
        exports > 1
    } else {
        export && named
    }
}

/// What [`note_use`] writes to: the words, and the file whose uses are read.
struct Uses<'a> {
    words: &'a mut Words,
    file: &'a [u8],
}

/// The reader only borrows the bytes, and calls [`note_use`] before it returns.
fn add_uses(words: &mut Words, file: &[u8], bytecode: &[u8]) -> bool {
    let mut uses = Uses { words, file };
    let uses = core::ptr::from_mut(&mut uses).cast();
    unsafe { lk_uses_of_compiled(bytecode.as_ptr(), bytecode.len(), note_use, uses) }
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
    _column: u32,
) {
    let (uses, name) = unsafe {
        (
            &mut *uses.cast::<Uses<'_>>(),
            core::slice::from_raw_parts(name, length),
        )
    };
    uses.words.note(kind, name);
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

#[cfg(not(target_os = "linux"))]
fn keep_in_memory(_: &[u8]) -> bun_sys::Result<Box<[u8]>> {
    Err(bun_sys::Error::from_code(
        bun_sys::E::EOPNOTSUPP,
        bun_sys::Tag::open,
    ))
}
