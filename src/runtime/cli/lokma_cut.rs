//! `lokma build --compile --sealed` with a runtime that was written anew for the program (`src/lokma/cut`).
//!
//! It happens only when `LOKMA_CUT` is set, which is for the people who work on it:
//!
//! | `LOKMA_CUT` | The runtime of the program |
//! |---|---|
//! | `linked` | every section in the order of the linker |
//! | a number | every section, mixed by the number |
//! | `mark` | what the program can reach |

use bun_bundler::options::{OutputFile, OutputKind, Side};
use bun_core::{Global, Output, strings};
use bun_options_types::context::BundlerOptions;
use bun_options_types::trim::TrimRequest;
use lokma_cut::{Order, Tables, compact, cut};

/// Makes `options` name the runtime that the program is packed into, and takes back the request to trim it, whose table
/// has the old addresses. Ends the build when the runtime cannot be made.
pub(crate) fn replace_runtime(options: &mut BundlerOptions, output_files: &[OutputFile]) {
    let Some(setting) = bun_core::getenv_z(bun_core::zstr!("LOKMA_CUT")) else {
        return;
    };
    if !options.trim.sealed {
        return;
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
            let program = Program::read(output_files);
            if let Some(reason) = program.reason_to_keep_all {
                return Err(format!("the program can use everything: {reason}"));
            }
            let kept = rules.keep(&tables, program.words.iter().map(|word| &word[..]));
            let texts = rules
                .texts(&kept)
                .map(|(name, text)| match rules.has_bytecode() {
                    true => compile(name, text),
                    false => Ok(text.to_vec()),
                })
                .collect::<Result<Vec<_>, _>>()?;
            cut(&runtime, &tables, &rules, &kept, &texts, Order::AsLinked)
        }
        number => {
            let number = core::str::from_utf8(number)
                .ok()
                .and_then(|text| text.parse().ok())
                .ok_or("LOKMA_CUT is neither `linked`, `mark` nor a number")?;
            compact(&runtime, &tables, Order::Shuffled(number))
        }
    };
    let new = new.map_err(|error| error.to_string())?;
    keep_in_memory(&new).map_err(|error| error.to_string())
}

/// What a program uses of the runtime, in the words that `scripts/build/lokma/cut-rules.ts` describes.
#[derive(Default)]
struct Program {
    words: Vec<Vec<u8>>,
    texts: Vec<Box<[u8]>>,
    makes_code_from_text: bool,
    reason_to_keep_all: Option<String>,
}

impl Program {
    fn read(output_files: &[OutputFile]) -> Self {
        let mut program = Self::default();
        for file in output_files {
            program.add_file(file, output_files);
        }
        if program.makes_code_from_text {
            for text in core::mem::take(&mut program.texts) {
                program.add(b"i:", text.strip_prefix(b"node:").unwrap_or(&text));
                for name in identifiers(&text) {
                    for prefix in [
                        &b"g:"[..],
                        b"n:",
                        b"p:Bun.",
                        b"p:process.",
                        b"p:console.",
                        b"i:",
                    ] {
                        program.add(prefix, name);
                    }
                }
            }
        }
        program
    }

    fn add(&mut self, prefix: &[u8], name: &[u8]) {
        self.words.push([prefix, name].concat());
    }

    fn add_file(&mut self, file: &OutputFile, output_files: &[OutputFile]) {
        for loader in [file.input_loader, file.loader] {
            match loader {
                bun_ast::Loader::Sqlite | bun_ast::Loader::SqliteEmbedded => {
                    self.add(b"i:", b"bun:sqlite");
                }
                bun_ast::Loader::Napi => self.add(b"p:", b"process.dlopen"),
                _ => {}
            }
        }
        if file.source_map_index != u32::MAX {
            self.add(b"build:", b"sourcemap");
        }
        if file.loader == bun_ast::Loader::Html {
            self.keep_all("it bundles an HTML page".into());
        }
        let is_run = matches!(file.output_kind, OutputKind::EntryPoint | OutputKind::Chunk)
            && file.loader.is_javascript_like()
            && file.side != Some(Side::Client);
        if !is_run {
            return;
        }
        if file.output_kind == OutputKind::EntryPoint && may_serve(file.value.as_slice()) {
            self.add(b"build:", b"serves");
        }
        for word in identifiers(file.value.as_slice()) {
            self.add(b"w:", word);
            self.add(b"q:", word);
        }
        let is_read = output_files
            .get(file.bytecode_index as usize)
            .is_some_and(|bytecode| self.add_uses(bytecode.value.as_slice()));
        if !is_read {
            self.keep_all(format!(
                "{} has no bytecode to read",
                bstr::BStr::new(&file.dest_path)
            ));
        }
    }

    fn keep_all(&mut self, reason: String) {
        self.reason_to_keep_all.get_or_insert(reason);
    }

    /// The reader only borrows the bytes, and calls [`note_use`] before it returns.
    fn add_uses(&mut self, bytecode: &[u8]) -> bool {
        let program = core::ptr::from_mut(self).cast();
        unsafe { lk_uses_of_compiled(bytecode.as_ptr(), bytecode.len(), note_use, program) }
    }

    fn add_path(&mut self, path: &[u8]) {
        let (first, rest) = strings::split_once_char(path, b'.').unwrap_or((path, b""));
        self.add(b"g:", first);
        self.add(b"n:", first);
        self.makes_code_from_text |= matches!(first, b"eval" | b"Function");
        if !rest.is_empty() && matches!(first, b"Bun" | b"process" | b"console") {
            let member = strings::split_once_char(rest, b'.').map_or(rest, |(member, _)| member);
            self.add(b"p:", &[first, b".", member].concat());
        }
    }

    fn add_all_of(&mut self, path: &[u8]) {
        match path {
            b"" => {
                self.add(b"g:", b"*");
                self.add(b"n:", b"*");
                for holder in [&b"Bun"[..], b"process", b"console"] {
                    self.add_all_of(holder);
                }
            }
            b"Bun" | b"process" | b"console" => {
                self.add(b"g:", path);
                self.add(b"p:", &[path, b".*"].concat());
            }
            _ => self.add_path(path),
        }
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

/// The names in a text of a program. A name with a letter outside of ASCII is none of the runtime.
fn identifiers(text: &[u8]) -> impl Iterator<Item = &[u8]> {
    text.split(|byte| !byte.is_ascii_alphanumeric() && !matches!(byte, b'_' | b'$'))
        .filter(|word| word.first().is_some_and(|first| !first.is_ascii_digit()))
}

unsafe extern "C" {
    fn lk_uses_of_compiled(
        bytes: *const u8,
        length: usize,
        report: unsafe extern "C" fn(*mut core::ffi::c_void, u32, *const u8, usize),
        program: *mut core::ffi::c_void,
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

/// The `LkUseFunction` of `src/quickjs/uses.h`, with its kinds in their order there.
///
/// # Safety
///
/// `program` is the [`Program`] given to `lk_uses_of_compiled`, and `name` has `length` bytes. Both hold for the length of
/// the call, as the reader promises.
unsafe extern "C" fn note_use(
    program: *mut core::ffi::c_void,
    kind: u32,
    name: *const u8,
    length: usize,
) {
    let (program, name) = unsafe {
        (
            &mut *program.cast::<Program>(),
            core::slice::from_raw_parts(name, length),
        )
    };
    match kind {
        0 => program.add_path(name),
        1 => program.add_all_of(name),
        2 => {
            if name.ends_with(b".node") {
                program.add(b"p:", b"process.dlopen");
            }
            program.add(b"i:", name.strip_prefix(b"node:").unwrap_or(name));
        }
        3 => program.add(b"i:", b"*"),
        4 => {}
        5 => program.texts.push(name.into()),
        _ => program.keep_all(String::from_utf8_lossy(name).into_owned()),
    }
}

/// The bytecode of what is left of a built-in module.
///
/// `lokma_cut_compile` borrows the text and the name, writes `size` when it gives bytes, and ends `error` with a zero when it
/// gives none. The bytes come from `malloc`.
fn compile(name: &[u8], text: &[u8]) -> Result<Vec<u8>, String> {
    let file = std::ffi::CString::new(name).map_err(|error| error.to_string())?;
    let mut size = 0;
    let mut error = [0_u8; 256];
    let bytes = unsafe {
        lokma_cut_compile(
            text.as_ptr(),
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
