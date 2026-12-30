//! What a sealed program uses of the runtime: one that loads no code from disk and builds none from text. The uses come
//! from its bytecode (`src/quickjs/glue/uses.c`), the tables below say which of the guarded features each name leads to.
//! A feature that is not in [`CUTTABLE`] stays whatever the program does. **In doubt, keep.**

use bun_removable_features::{EnteredFrom, Feature, FeatureSet};

use crate::model::{UsedFeature, UsedFeatures, UsedLocales};
use crate::services;

/// The features that may leave a sealed program: their guards throw, and every name that leads to them is listed here.
pub const CUTTABLE: &[Feature] = &[
    Feature::Test,
    Feature::Bundler,
    Feature::CssParser,
    Feature::ReactCompiler,
    Feature::Sqlite,
    Feature::Sql,
    Feature::Valkey,
    Feature::Image,
    Feature::Ffi,
    Feature::Shell,
    Feature::HtmlRewriter,
    Feature::Glob,
    Feature::Archive,
    Feature::Cron,
    Feature::Color,
    Feature::Diff,
    Feature::Markdown,
    Feature::Xml,
    Feature::Yaml,
    Feature::Toml,
    Feature::Json5,
    Feature::Jsonc,
    Feature::Sockets,
    Feature::WebSocket,
    Feature::NodeHttp2,
    Feature::NodeQuic,
    Feature::Dns,
    Feature::BunDeflate,
    Feature::CompressionFunctions,
    Feature::BunZstdCompress,
    Feature::Ansi,
    Feature::EscapeHtml,
    Feature::Temporal,
    Feature::IntlLanguages,
    Feature::Fetch,
    Feature::HttpClient,
    Feature::FetchHttp3,
    Feature::S3Client,
    Feature::Tls,
    Feature::TlsSockets,
    Feature::Serve,
    Feature::ServeHttp2,
    Feature::Http3,
    Feature::Spawn,
    Feature::Worker,
    Feature::WorkerConstructor,
    Feature::StructuredClone,
    Feature::ConsoleTable,
    Feature::NativeAddons,
    Feature::ChildProcess,
    Feature::Terminal,
    Feature::WebView,
    Feature::MessageChannel,
    Feature::S3Responses,
    Feature::BrotliEncoder,
    Feature::BrotliDecoder,
    Feature::ZstdCompressor,
    Feature::LibdeflateCompressor,
    Feature::LegacyEncodings,
    Feature::Macros,
    Feature::RuntimeTranspiler,
    Feature::Ipc,
    Feature::NodeHttp,
    Feature::PerformanceTimeline,
    Feature::Inspector,
    Feature::CodeCoverage,
    Feature::Dialogs,
    Feature::Password,
    Feature::PostMessage,
    Feature::Mmap,
    Feature::AllocUnsafe,
    Feature::BunUtilities,
    Feature::NodeCluster,
    Feature::NodeUrl,
    Feature::NodeZlibZip,
    Feature::ProcessUsage,
    Feature::ProcessControl,
    Feature::ProcessInformation,
    Feature::StringDecoder,
    Feature::TextDecoder,
    Feature::TextEncoder,
    Feature::Base64Globals,
    Feature::Histogram,
    Feature::CryptoObject,
    Feature::FormData,
    Feature::Headers,
    Feature::NodeValidators,
    Feature::NodeUtil,
    Feature::NodeSmallModules,
    Feature::StringWidth,
    Feature::WebAssembly,
];

const BUNDLER: &[Feature] = &[
    Feature::Bundler,
    Feature::CssParser,
    Feature::ReactCompiler,
    Feature::Temporal,
];
const DEFLATE: &[Feature] = &[Feature::BunDeflate, Feature::CompressionFunctions];
const ZSTD: &[Feature] = &[Feature::BunZstdCompress, Feature::CompressionFunctions];
const SQL: &[Feature] = &[Feature::Sql, Feature::Sqlite];
const NET: &[Feature] = &[Feature::Sockets, Feature::Dns];
const HTTP: &[Feature] = &[Feature::Sockets, Feature::Dns, Feature::WebSocket];
const HTTP2: &[Feature] = &[Feature::Sockets, Feature::Dns, Feature::NodeHttp2];
const QUIC: &[Feature] = &[Feature::Sockets, Feature::Dns, Feature::NodeQuic];

const GLOBALS: &[(&str, &[Feature])] = &[
    ("WebSocket", &[Feature::WebSocket]),
    ("HTMLRewriter", &[Feature::HtmlRewriter]),
    ("Temporal", &[Feature::Temporal]),
    ("WebAssembly", &[Feature::WebAssembly]),
];

/// The methods of objects that lead to a feature of [`CUTTABLE`], as `Blob.prototype.image` does. The reader of the bytecode
/// follows names from globals only, so the word counts wherever a file of the program says it.
const METHOD_WORDS: &[(&str, &[Feature])] = &[
    ("image", &[Feature::Image]),
    ("toTemporalInstant", &[Feature::Temporal]),
];

/// The properties of `Bun` that lead to a feature of [`CUTTABLE`].
const BUN_WITH_FEATURES: &[(&str, &[Feature])] = &[
    ("$", &[Feature::Shell]),
    ("Archive", &[Feature::Archive]),
    ("FFI", &[Feature::Ffi]),
    ("Glob", &[Feature::Glob]),
    ("Image", &[Feature::Image]),
    ("JSON5", &[Feature::Json5]),
    ("JSONC", &[Feature::Jsonc]),
    ("RedisClient", &[Feature::Valkey]),
    ("SQL", SQL),
    ("Shell", &[Feature::Shell]),
    ("TOML", &[Feature::Toml, Feature::Temporal]),
    ("WebView", &[Feature::WebSocket]),
    ("XML", &[Feature::Xml]),
    ("YAML", &[Feature::Yaml]),
    ("build", BUNDLER),
    ("color", &[Feature::Color]),
    ("connect", &[Feature::Sockets]),
    ("cron", &[Feature::Cron]),
    ("deflateSync", DEFLATE),
    ("diff", &[Feature::Diff]),
    ("dns", &[Feature::Dns]),
    ("escapeHTML", &[Feature::EscapeHtml]),
    ("gunzipSync", &[Feature::CompressionFunctions]),
    ("gzipSync", DEFLATE),
    ("inflateSync", &[Feature::CompressionFunctions]),
    ("jest", &[Feature::Test]),
    ("listen", &[Feature::Sockets]),
    ("markdown", &[Feature::Markdown]),
    ("plugin", BUNDLER),
    ("postgres", SQL),
    ("redis", &[Feature::Valkey]),
    ("sliceAnsi", &[Feature::Ansi]),
    ("sql", SQL),
    ("stripANSI", &[Feature::Ansi]),
    ("udpSocket", &[Feature::Sockets]),
    ("wrapAnsi", &[Feature::Ansi]),
    ("zstdCompress", ZSTD),
    ("zstdCompressSync", ZSTD),
    ("zstdDecompress", &[Feature::CompressionFunctions]),
    ("zstdDecompressSync", &[Feature::CompressionFunctions]),
];

/// The other properties of `Bun`. A name in neither list keeps what any property of `Bun` can lead to.
const BUN_WITHOUT_FEATURES: &str = "ArrayBufferSink CSRF Cookie CookieMap CryptoHasher FetchSession FileSystemRouter \
JSONL MD4 MD5 ModuleGraph S3Client SHA1 SHA224 SHA256 SHA384 SHA512 SHA512_256 Terminal Transpiler \
allocUnsafe argv concatArrayBuffers cwd deepEquals deepMatch embeddedFiles enableANSIColors env fetch file \
fileURLToPath gc generateHeapSnapshot hash indexOfLine inspect isMainThread isStandaloneExecutable main mmap \
nanoseconds openInEditor origin password pathToFileURL peek randomUUIDv5 randomUUIDv7 readableStreamToArray \
readableStreamToArrayBuffer readableStreamToBlob readableStreamToBytes readableStreamToFormData readableStreamToJSON \
readableStreamToText registerMacro resolve resolveSync revision s3 secrets semver serve sha shrink sleep sleepSync \
spawn spawnSync stderr stdin stdout stringWidth unsafe version version_with_sha which write";

/// What opens the channel to the parent. A message of the parent can carry a socket or a server, which the runtime makes
/// before it asks any listener, so [`Feature::Sockets`] stays. `process.anyEvent` is a listener for an event whose name the
/// reader does not know.
const OPENS_CHANNEL: &str = "process.anyEvent process.channel process.connected process.disconnect process.send";

/// What opens that channel if the event is one of [`CHANNEL_EVENTS`].
const LISTENS_ON_PROCESS: &str = "process.addListener process.on process.once process.prependListener process.prependOnceListener";

/// They count as a text of the program only: `error.message` names none.
const CHANNEL_EVENTS: &str = "disconnect internalMessage message";

/// Built-in modules by their name without `node:`.
const MODULES: &[(&str, &[Feature])] = &[
    ("_http_agent", NET),
    ("_http_client", NET),
    ("_http_server", NET),
    ("_tls_common", NET),
    ("_tls_wrap", NET),
    ("bun:ffi", &[Feature::Ffi]),
    ("bun:jsc", &[Feature::Sockets]),
    ("bun:sql", SQL),
    ("bun:sqlite", &[Feature::Sqlite]),
    ("bun:test", &[Feature::Test]),
    ("bun:test/vitest", &[Feature::Test]),
    ("child_process", NET),
    ("cluster", NET),
    ("dgram", NET),
    ("diagnostics_channel", &[Feature::WebSocket]),
    ("dns", NET),
    ("dns/promises", NET),
    ("fs", &[Feature::Glob]),
    ("fs/promises", &[Feature::Glob]),
    ("http", HTTP),
    ("http2", HTTP2),
    ("https", HTTP),
    ("inspector", &[Feature::Sockets]),
    ("inspector/promises", &[Feature::Sockets]),
    ("net", NET),
    ("path", &[Feature::Glob]),
    ("path/posix", &[Feature::Glob]),
    ("path/win32", &[Feature::Glob]),
    ("quic", QUIC),
    ("sqlite", &[Feature::Sqlite]),
    ("test", &[Feature::Test]),
    ("tls", NET),
    ("undici", &[Feature::WebSocket]),
    ("vitest", &[Feature::Test]),
    ("wasi", &[Feature::WebAssembly]),
    ("ws", HTTP),
];

/// The built-in modules that lead to nothing of [`CUTTABLE`]. A module in neither list, such as `node:vm`,
/// `node:module` or `node:repl`, which load by name or run text, keeps what any module and any property of `Bun` can
/// lead to.
const MODULES_WITHOUT_FEATURES: &str = "_http_common _http_incoming _http_outgoing _stream_duplex _stream_passthrough \
_stream_readable _stream_transform _stream_wrap _stream_writable assert assert/strict async_hooks buffer \
console constants crypto domain events isomorphic-fetch node-fetch os perf_hooks process punycode \
querystring readline readline/promises stream stream/consumers stream/promises stream/web string_decoder sys timers \
timers/promises trace_events tty url util util/types v8 worker_threads zlib";

/// The files that the runtime reads and does not run, by their extension, and what reading one leads to.
const DATA_FILES: &[(&str, &[Feature])] = &[
    (".json", &[]),
    (".txt", &[]),
    (".jsonc", &[Feature::Jsonc]),
    (".json5", &[Feature::Json5]),
    (".toml", &[Feature::Toml, Feature::Temporal]),
    (".yaml", &[Feature::Yaml]),
    (".yml", &[Feature::Yaml]),
    (".sqlite", &[Feature::Sqlite]),
    (".db", &[Feature::Sqlite]),
    (".wasm", &[Feature::WebAssembly]),
];

/// What keeps the loader of modules on the disk. A database that is imported is made by code that it writes.
const LOADS_FROM_DISK: &[u8] = b"Bun.Transpiler";

/// Where the files of a program find each other. Another path or the name of a package is read from the disk.
const FOLDERS_OF_THE_PROGRAM: [&[u8]; 3] = [b".", b"/$bunfs/root/", b"B:/~BUN/root/"];

fn features_of_data_file(name: &[u8]) -> Option<&'static [Feature]> {
    DATA_FILES
        .iter()
        .find(|(extension, _)| name.ends_with(extension.as_bytes()))
        .map(|&(_, features)| features)
}

/// Whether the module `name` is a file of data.
pub fn is_data_file(name: &[u8]) -> bool {
    features_of_data_file(name).is_some()
}

/// Whether `name`, without `node:`, is a built-in module of which the tables above say what it leads to.
pub fn is_known_module(name: &[u8]) -> bool {
    features_of(MODULES, name).is_some() || lists(MODULES_WITHOUT_FEATURES, name)
}

/// One thing that a file of the program uses, as the reader of its bytecode reports it.
#[derive(Clone, Copy, Debug)]
pub enum ProgramUse<'a> {
    Path(&'a [u8]),
    /// The path is called or constructed. It is reported as a [`ProgramUse::Path`] too.
    Call(&'a [u8]),
    AllOf(&'a [u8]),
    /// The options of `Bun.serve`, `Bun.listen`, `Bun.connect` or `fetch` are not written out where it is called.
    UnreadOptions(&'a [u8]),
    /// A method is called by a name that is only known at run time: `response[type]()`.
    ComputedCall,
    Module(&'a [u8]),
    /// `require` or `process.getBuiltinModule` of a computed name.
    AnyModule,
    /// `import()` of a computed name. It can be `node:zlib` as well as a file of the program.
    AnyImport,
    Everything(&'a [u8]),
    /// A constant text of the program.
    Text(&'a [u8]),
    /// A word of the text of a file.
    Word(&'a [u8]),
    /// A language other than English, or something of English that needs the data of ICU.
    Languages,
}

/// What a value of `--keep` is to a build that trims.
#[derive(Debug, PartialEq, Eq)]
pub enum KeptName<'a> {
    Module(&'a [u8]),
    /// A global, or a property of `Bun`.
    Path(&'a [u8]),
    AllOfBun,
    /// `locale:de`. A build that trims keeps all languages or none.
    Languages,
    /// No list above has the name, so keeping it changes nothing.
    Unheard,
    /// A module that there is not, or a property that `Bun` does not have.
    NamesNothing,
    /// A word of `src/lokma/cut` that is neither a module nor a name.
    WordOfACut,
}

const WORDS_OF_A_CUT: [&[u8]; 6] = [b"w:", b"q:", b"x:", b"b:", b"task:", b"timer:"];

/// Reads a value of `--keep`: a name as a program writes it, or `i:`, `m:`, `g:`, `n:` or `p:` in front of one.
/// `is_builtin` says whether a name is that of a built-in module which the tables above do not list, such as `node:vm`.
pub fn read_kept(value: &[u8], is_builtin: impl Fn(&[u8]) -> bool) -> KeptName<'_> {
    if value.starts_with(b"locale:") {
        return KeptName::Languages;
    }
    if WORDS_OF_A_CUT.iter().any(|word| value.starts_with(word)) {
        return KeptName::WordOfACut;
    }
    if value == b"build:transpiler" {
        return KeptName::Path(LOADS_FROM_DISK);
    }
    let after = |prefixes: &[&[u8]]| {
        prefixes
            .iter()
            .find_map(|&prefix| value.strip_prefix(prefix))
    };
    let as_module = after(&[b"i:", b"m:"]);
    let as_name = after(&[b"g:", b"n:", b"p:"]);
    let name = as_module.or(as_name).unwrap_or(value);
    let is_module = is_builtin(name) || !name.starts_with(b"node:") && is_known_module(name);
    if as_module.is_some() || name.starts_with(b"node:") || name.starts_with(b"bun:") {
        return match is_module {
            true => KeptName::Module(name),
            false => KeptName::NamesNothing,
        };
    }
    if name == b"Bun" || name == b"Bun.*" {
        return KeptName::AllOfBun;
    }
    if let Some(member) = name.strip_prefix(b"Bun.") {
        let is_listed =
            features_of(BUN_WITH_FEATURES, member).is_some() || lists(BUN_WITHOUT_FEATURES, member);
        return match is_listed {
            true => KeptName::Path(name),
            false => KeptName::NamesNothing,
        };
    }
    if as_name.is_none() && is_module {
        return KeptName::Module(name);
    }
    match features_of(GLOBALS, name).is_some()
        || services::has_global(name)
        || services::has_word(name)
        || lists(BUN_WITHOUT_FEATURES, name)
    {
        true => KeptName::Path(name),
        false => KeptName::Unheard,
    }
}

/// The uses of all files of a sealed program.
#[derive(Default)]
pub struct SealedProgram {
    needed: FeatureSet,
    unread: Vec<String>,
    reads_package_files: bool,
    served_export: services::ServedExport,
    names_compression: bool,
    calls_fetch: bool,
    calls_by_computed_name: bool,
    loads_by_computed_name: bool,
    spawns: bool,
    says_ipc: bool,
    opens_channel: bool,
    listens_on_process: bool,
    names_channel_event: bool,
}

fn union_of(table: &[(&str, &[Feature])]) -> FeatureSet {
    table
        .iter()
        .flat_map(|(_, features)| features.iter().copied())
        .collect()
}

/// What a module that is only known at run time can lead to. It may be `bun`, and `node:vm` runs text that names `Bun`.
fn any_module() -> FeatureSet {
    let mut features = union_of(MODULES);
    features.union_with(&all_of_bun());
    features
}

fn all_of_bun() -> FeatureSet {
    let mut features = union_of(BUN_WITH_FEATURES);
    features.union_with(&FeatureSet::from_features(services::SERVICES));
    features
}

fn features_of(table: &[(&str, &'static [Feature])], name: &[u8]) -> Option<&'static [Feature]> {
    table
        .iter()
        .find(|(known, _)| known.as_bytes() == name)
        .map(|&(_, features)| features)
}

fn lists(names: &str, name: &[u8]) -> bool {
    names.split(' ').any(|known| known.as_bytes() == name)
}

impl SealedProgram {
    fn need(&mut self, features: &[Feature]) {
        for &feature in features {
            self.needed.insert(feature);
        }
    }

    fn keep(&mut self, features: &FeatureSet, reason: String) {
        self.needed.union_with(features);
        self.reads_package_files = true;
        if !self.unread.contains(&reason) {
            self.unread.push(reason);
        }
    }

    /// Nothing can be left out, for `reason`.
    pub fn keep_all(&mut self, reason: String) {
        self.keep(&FeatureSet::from_features(CUTTABLE), reason);
    }

    pub fn add(&mut self, used: ProgramUse<'_>) {
        match used {
            ProgramUse::Path(path) => self.add_path(path),
            ProgramUse::Call(path) => self.add_call(path),
            ProgramUse::UnreadOptions(path) => self.need(services::of_unread_options(path)),
            ProgramUse::ComputedCall => self.calls_by_computed_name = true,
            ProgramUse::AllOf(path) => self.add_all_of(path),
            ProgramUse::Module(name) => self.add_module(name),
            ProgramUse::AnyModule => {
                self.loads_by_computed_name = true;
                self.keep(
                    &any_module(),
                    "every built-in module (require of a computed name)".into(),
                );
            }
            ProgramUse::AnyImport => {
                self.loads_by_computed_name = true;
                self.keep(
                    &any_module(),
                    "every built-in module (import() of a computed name)".into(),
                );
            }
            ProgramUse::Everything(why) => {
                self.keep_all(format!("everything ({})", String::from_utf8_lossy(why)))
            }
            ProgramUse::Text(text) => self.names_channel_event |= lists(CHANNEL_EVENTS, text),
            ProgramUse::Word(word) => {
                self.says_ipc |= word == b"ipc";
                if let Some(features) = features_of(METHOD_WORDS, word) {
                    self.need(features);
                }
                self.need(services::of_word(word));
                self.names_compression |= services::names_compression(word);
                let served = self.served_export.add_word(word);
                self.need(served);
            }
            ProgramUse::Languages => self.need(&[Feature::IntlLanguages]),
        }
    }

    /// Keeps what a value of `--keep` stands for, as if the program used it.
    pub fn keep_name(&mut self, kept: &KeptName<'_>) {
        match *kept {
            KeptName::Module(name) => {
                self.add_module(name);
                self.need(services::of_kept_module(name));
            }
            KeptName::Path(path) => {
                self.add_path(path);
                self.add_call(path);
                self.need(services::of_word(path));
            }
            KeptName::AllOfBun => {
                self.needed.union_with(&all_of_bun());
                self.reads_package_files = true;
            }
            KeptName::Languages => self.need(&[Feature::IntlLanguages]),
            KeptName::Unheard | KeptName::NamesNothing | KeptName::WordOfACut => {}
        }
    }

    fn add_path(&mut self, path: &[u8]) {
        self.need(services::of_path(path));
        if services::may_run_builtin_code(path) {
            self.need(services::OF_BUILTIN_CODE);
        }
        self.spawns |= path == b"Bun.spawn";
        self.opens_channel |= lists(OPENS_CHANNEL, path);
        self.listens_on_process |= lists(LISTENS_ON_PROCESS, path);
        let mut names = bun_core::strings::split(path, b".");
        let first = names.next().unwrap_or_default();
        if first != b"Bun" {
            if let Some(features) = features_of(GLOBALS, first) {
                self.need(features);
            }
            return;
        }
        let Some(name) = names.next() else {
            return;
        };
        self.reads_package_files |= services::reads_package_files(name);
        if let Some(features) = features_of(BUN_WITH_FEATURES, name) {
            self.need(features);
        } else if !lists(BUN_WITHOUT_FEATURES, name) {
            let reason = format!(
                "all of Bun (Bun.{} is not known)",
                String::from_utf8_lossy(name)
            );
            self.keep(&all_of_bun(), reason);
        }
    }

    fn add_call(&mut self, path: &[u8]) {
        let features = services::of_call(path);
        self.calls_fetch |= !features.is_empty();
        self.need(features);
    }

    fn add_all_of(&mut self, path: &[u8]) {
        self.need(services::of_whole(path));
        self.add_call(path);
        self.need(services::OF_BUILTIN_CODE);
        match path {
            b"" => self.keep_all("everything (globalThis is used as a whole)".into()),
            b"Bun" => self.keep(
                &all_of_bun(),
                "all of Bun (used as a whole or with a computed name)".into(),
            ),
            b"process" => self.keep(
                &any_module(),
                "every built-in module (process is used as a whole or with a computed name)".into(),
            ),
            _ => self.add_path(path),
        }
    }

    fn add_module(&mut self, name: &[u8]) {
        let name = name.strip_prefix(b"node:").unwrap_or(name);
        if let Some(features) = features_of_data_file(name) {
            self.need(features);
            if features.contains(&Feature::Sqlite) {
                self.add_path(LOADS_FROM_DISK);
            }
            return;
        }
        let is_file_of_the_program = FOLDERS_OF_THE_PROGRAM
            .iter()
            .any(|&folder| name.starts_with(folder))
            && [&b".js"[..], b".mjs", b".cjs"]
                .iter()
                .any(|&suffix| name.ends_with(suffix));
        if is_file_of_the_program {
            return;
        }
        self.need(services::of_module(name));
        self.calls_fetch |= services::is_client_module(name);
        self.need(services::OF_ANY_MODULE);
        self.need(services::OF_BUILTIN_CODE);
        if let Some(features) = features_of(MODULES, name) {
            self.need(features);
            return;
        }
        if lists(MODULES_WITHOUT_FEATURES, name) {
            return;
        }
        if name == b"bun" {
            let reason = "all of Bun (the module \"bun\" is imported)".into();
            self.keep(&all_of_bun(), reason);
            return;
        }
        let reason = format!(
            "every built-in module (the module \"{}\" is not known)",
            String::from_utf8_lossy(name)
        );
        self.keep(&any_module(), reason);
    }

    /// What kept features in because the reader could not tell what is used.
    pub fn unread(&self) -> &[String] {
        &self.unread
    }

    /// Whether a module that is loaded by a computed name kept the runtime's own in.
    pub fn loads_by_computed_name(&self) -> bool {
        self.loads_by_computed_name
    }

    /// Whether another process can send the program a socket or a server: the program has a child with a channel, or
    /// opens the one to its parent.
    fn can_be_sent_a_handle(&self) -> bool {
        self.spawns && self.says_ipc
            || self.opens_channel
            || self.listens_on_process && self.names_channel_event
    }

    /// The features of [`CUTTABLE`] that nothing reaches.
    pub fn unreached(&self) -> FeatureSet {
        let mut features = FeatureSet::from_features(CUTTABLE);
        features.subtract(&self.needed);
        if self.can_be_sent_a_handle() {
            features.subtract(&FeatureSet::from_features(&[Feature::Sockets]));
        }
        if self.calls_fetch && self.names_compression {
            features.subtract(&FeatureSet::from_features(services::of_compression()));
        }
        if self.calls_by_computed_name && self.needed.contains(Feature::Headers) {
            features.subtract(&FeatureSet::from_features(&[Feature::FormData]));
        }
        features
    }

    /// All that a program can use, without what nothing reaches. The runtime's own edges between features still apply.
    /// No realm runs a built-in module from its text here, so `ShadowRealm` does not count as named, which would keep the transpiler.
    pub fn used_features(&self) -> UsedFeatures {
        let unreached = self.unreached();
        let mut features = Feature::all_entered_from(EnteredFrom::Program);
        features.insert(Feature::Jit);
        features.insert(Feature::IntlLanguages);
        features.subtract(&unreached);
        if self.reads_package_files {
            features.insert(Feature::PackageFiles);
        }
        UsedFeatures {
            features: features
                .iter()
                .map(|feature| UsedFeature {
                    feature,
                    witness: None,
                    is_named: feature != Feature::ShadowRealm,
                })
                .collect(),
            causes: Vec::new(),
            locales: UsedLocales::Unknown(None),
            starts_workers_from_unseen_code: false,
            names_bun_build: self.needed.contains(Feature::Bundler),
            can_reach_test_runner: self.needed.contains(Feature::Test),
            builtin_functions: Vec::new(),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use bun_removable_features::RuntimeRequirement;

    fn program(uses: &[ProgramUse<'_>]) -> SealedProgram {
        let mut program = SealedProgram::default();
        for &used in uses {
            program.add(used);
        }
        program
    }

    fn read(value: &str) -> KeptName<'_> {
        read_kept(value.as_bytes(), |name| {
            matches!(
                name,
                b"vm" | b"node:vm" | b"node:sea" | b"node:http" | b"node:http2"
            )
        })
    }

    #[test]
    fn a_value_of_keep_names_a_module_a_name_or_nothing() {
        for value in [
            "node:http",
            "http",
            "i:http",
            "m:node:http",
            "node:vm",
            "vm",
            "m:node:sea",
            "bun:sqlite",
        ] {
            assert!(matches!(read(value), KeptName::Module(_)), "{value}");
        }
        for value in [
            "WebSocket",
            "g:WebSocket",
            "n:WebSocket",
            "fetch",
            "Bun.file",
            "p:Bun.SQL",
        ] {
            assert!(matches!(read(value), KeptName::Path(_)), "{value}");
        }
        for value in ["Bun", "Bun.*", "p:Bun.*"] {
            assert_eq!(read(value), KeptName::AllOfBun, "{value}");
        }
        for value in [
            "node:htp",
            "node:ws",
            "node:bun:sqlite",
            "node:*",
            "bun:sqlit",
            "node:Bun.serve",
            "node:fetch",
            "i:htp",
            "m:node:htp",
            "Bun.srve",
            "p:Bun.srve",
        ] {
            assert_eq!(read(value), KeptName::NamesNothing, "{value}");
        }
        for value in [
            "w:emit",
            "q:http2",
            "x:node:fs:readFile",
            "b:toClass",
            "task:12",
            "timer:3",
        ] {
            assert_eq!(read(value), KeptName::WordOfACut, "{value}");
        }
        for value in ["htp", "g:htp", "SQL", "fetch-typo", "*", "process.channel"] {
            assert_eq!(read(value), KeptName::Unheard, "{value}");
        }
    }

    #[test]
    fn a_kept_name_is_reached() {
        for (value, feature) in [
            ("n:WebSocket", Feature::WebSocket),
            ("m:node:http2", Feature::NodeHttp2),
            ("p:Bun.SQL", Feature::Sql),
            ("bun:sqlite", Feature::Sqlite),
            ("Bun", Feature::Glob),
        ] {
            let mut program = SealedProgram::default();
            program.keep_name(&read(value));
            assert!(!program.unreached().contains(feature), "{value}");
            assert!(program.unread().is_empty(), "{value}");
        }
    }

    #[test]
    fn a_program_that_uses_nothing_reaches_nothing() {
        let program = program(&[
            ProgramUse::Path(b"console.log"),
            ProgramUse::Path(b"JSON.stringify"),
        ]);
        assert_eq!(program.unreached(), FeatureSet::from_features(CUTTABLE));
        assert!(program.unread().is_empty());
    }

    #[test]
    fn a_name_reaches_its_features_only() {
        let program = program(&[
            ProgramUse::Path(b"Bun.SQL"),
            ProgramUse::Path(b"WebSocket"),
            ProgramUse::Module(b"node:http2"),
        ]);
        let unreached = program.unreached();
        for feature in [
            Feature::Sql,
            Feature::Sqlite,
            Feature::WebSocket,
            Feature::NodeHttp2,
            Feature::Sockets,
        ] {
            assert!(!unreached.contains(feature), "{}", feature.name());
        }
        assert!(unreached.contains(Feature::Valkey));
        assert!(program.unread().is_empty());
    }

    #[test]
    fn a_name_that_is_built_on_other_parts_reaches_them() {
        for (used, reached) in [
            (
                ProgramUse::Path(b"Bun.TOML"),
                &[Feature::Toml, Feature::Temporal][..],
            ),
            (ProgramUse::Path(b"Bun.WebView"), &[Feature::WebSocket]),
            (ProgramUse::Path(b"Bun.build"), BUNDLER),
            (ProgramUse::Path(b"Bun.gzipSync"), DEFLATE),
            (ProgramUse::Path(b"Bun.zstdCompress"), ZSTD),
            (ProgramUse::Module(b"bun:jsc"), &[Feature::Sockets]),
            (ProgramUse::Module(b"node:inspector"), &[Feature::Sockets]),
            (
                ProgramUse::Module(b"inspector/promises"),
                &[Feature::Sockets],
            ),
        ] {
            let program = program(&[used]);
            let mut expected = FeatureSet::from_features(CUTTABLE);
            expected.subtract(&reached.iter().copied().collect());
            let services = FeatureSet::from_features(services::SERVICES);
            expected.subtract(&services);
            let mut unreached = program.unreached();
            unreached.subtract(&services);
            assert_eq!(unreached, expected, "{used:?}");
            assert!(program.unread().is_empty(), "{used:?}");
        }
    }

    #[test]
    fn a_program_without_a_client_has_none() {
        let server = program(&[
            ProgramUse::Path(b"Bun.serve"),
            ProgramUse::Word(b"fetch"),
            ProgramUse::Word(b"default"),
            ProgramUse::Module(b"node:fs"),
        ]);
        let unreached = server.unreached();
        assert!(!unreached.contains(Feature::Serve));
        for feature in [
            Feature::HttpClient,
            Feature::S3Client,
            Feature::Http3,
            Feature::Spawn,
        ] {
            assert!(unreached.contains(feature), "{}", feature.name());
        }
        for used in [
            ProgramUse::Path(b"Bun"),
            ProgramUse::AllOf(b"Bun"),
            ProgramUse::Module(b"node:vm"),
        ] {
            let is_whole = !matches!(used, ProgramUse::Path(_));
            let unreached = program(&[used]).unreached();
            assert_eq!(
                !unreached.contains(Feature::HttpClient),
                is_whole,
                "{used:?}"
            );
        }
    }

    #[test]
    fn what_is_read_from_the_disk_keeps_its_loader() {
        let has_loader =
            |program: &SealedProgram| !program.unreached().contains(Feature::RuntimeTranspiler);
        for name in [
            &b"./t.db"[..],
            b"/data/t.sqlite",
            b"/plugins/a.js",
            b"package/a.js",
        ] {
            assert!(has_loader(&program(&[ProgramUse::Module(name)])));
        }
        for name in [
            &b"./chunk-1.js"[..],
            b"/$bunfs/root/chunk-1.js",
            b"./settings.json",
            b"node:fs",
        ] {
            assert!(!has_loader(&program(&[ProgramUse::Module(name)])));
        }
        let mut kept = SealedProgram::default();
        kept.keep_name(&read("build:transpiler"));
        assert!(has_loader(&kept));
    }

    #[test]
    fn a_call_of_fetch_gives_a_response_that_can_be_printed() {
        let has_headers =
            |uses: &[ProgramUse<'_>]| !program(uses).unreached().contains(Feature::Headers);
        assert!(!has_headers(&[ProgramUse::Path(b"fetch")]));
        assert!(has_headers(&[
            ProgramUse::Path(b"fetch"),
            ProgramUse::Call(b"fetch")
        ]));
        assert!(has_headers(&[ProgramUse::AllOf(b"fetch")]));
    }

    #[test]
    fn what_only_data_asks_for_stays() {
        let has = |uses: &[ProgramUse<'_>], feature| !program(uses).unreached().contains(feature);
        let server = ProgramUse::Path(b"Bun.serve");
        let options = ProgramUse::UnreadOptions(b"Bun.serve");
        for feature in [Feature::ServeHttp2, Feature::Http3] {
            assert!(!has(&[server], feature) && has(&[server, options], feature));
        }
        let client = [ProgramUse::Path(b"fetch"), ProgramUse::Call(b"fetch")];
        let compress = ProgramUse::Word(b"compress");
        let brotli = Feature::BrotliEncoder;
        assert!(!has(&client, brotli) && !has(&[server, compress], brotli));
        assert!(has(&[client[0], client[1], compress], brotli));
        assert!(has(
            &[client[0], ProgramUse::UnreadOptions(b"fetch")],
            brotli
        ));
        let form = Feature::FormData;
        assert!(!has(&client, form) && !has(&[ProgramUse::ComputedCall], form));
        assert!(has(&[client[1], ProgramUse::ComputedCall], form));
        assert!(has(
            &[ProgramUse::Module(b"node:util")],
            Feature::LegacyEncodings
        ));
    }

    fn keeps_sockets(uses: &[ProgramUse<'_>]) -> bool {
        !program(uses).unreached().contains(Feature::Sockets)
    }

    #[test]
    fn a_child_with_a_channel_can_send_a_handle() {
        let spawn = ProgramUse::Path(b"Bun.spawn");
        let ipc = ProgramUse::Word(b"ipc");
        assert!(keeps_sockets(&[spawn, ipc]));
        assert!(keeps_sockets(&[ipc, spawn]));
        assert!(keeps_sockets(&[ProgramUse::AllOf(b"Bun"), ipc]));
        assert!(keeps_sockets(&[ProgramUse::Module(b"bun"), ipc]));
        assert!(!keeps_sockets(&[spawn]));
        assert!(!keeps_sockets(&[ipc]));
        assert!(!keeps_sockets(&[ProgramUse::Path(b"Bun.spawnSync"), ipc]));
    }

    #[test]
    fn a_program_that_opens_the_channel_to_its_parent_can_be_sent_a_handle() {
        for path in [
            "process.send",
            "process.channel",
            "process.connected",
            "process.disconnect",
            "process.anyEvent",
        ] {
            assert!(
                keeps_sockets(&[ProgramUse::Path(path.as_bytes())]),
                "{path}"
            );
        }
        for listen in [
            "process.on",
            "process.once",
            "process.addListener",
            "process.prependListener",
            "process.prependOnceListener",
        ] {
            let listen = ProgramUse::Path(listen.as_bytes());
            assert!(!keeps_sockets(&[listen]));
            for event in ["message", "disconnect", "internalMessage"] {
                let text = ProgramUse::Text(event.as_bytes());
                assert!(keeps_sockets(&[listen, text]), "{event}");
                assert!(keeps_sockets(&[text, listen]), "{event}");
            }
        }
        assert!(keeps_sockets(&[ProgramUse::AllOf(b"process")]));
    }

    #[test]
    fn a_program_without_a_channel_is_sent_no_handle() {
        assert!(!keeps_sockets(&[
            ProgramUse::Path(b"console.log"),
            ProgramUse::Text(b"hello"),
        ]));
        assert!(!keeps_sockets(&[
            ProgramUse::Path(b"process.on"),
            ProgramUse::Text(b"SIGTERM"),
            ProgramUse::Word(b"message"),
        ]));
        assert!(!keeps_sockets(&[ProgramUse::Text(b"message")]));
    }

    #[test]
    fn the_module_process_is_the_global() {
        let imported = program(&[
            ProgramUse::Module(b"node:process"),
            ProgramUse::Path(b"process.cwd"),
        ]);
        assert!(imported.unreached().contains(Feature::Worker));
        let whole = program(&[ProgramUse::AllOf(b"process")]);
        assert!(!whole.unreached().contains(Feature::Worker));
    }

    #[test]
    fn a_kept_name_brings_what_its_word_does() {
        for (value, feature) in [
            ("TextDecoder", Feature::TextDecoder),
            ("g:Headers", Feature::Headers),
            ("structuredClone", Feature::StructuredClone),
            ("zlib", Feature::NodeZlibZip),
            ("process", Feature::ProcessUsage),
        ] {
            let mut program = SealedProgram::default();
            program.keep_name(&read(value));
            assert!(!program.unreached().contains(feature), "{value}");
        }
    }

    #[test]
    fn what_reads_a_tsconfig_keeps_it() {
        let has_package_files = |used: ProgramUse<'_>| {
            let used = program(&[used]).used_features().features;
            used.iter()
                .any(|used| used.feature == Feature::PackageFiles)
        };
        assert!(has_package_files(ProgramUse::Path(b"Bun.build")));
        assert!(has_package_files(ProgramUse::Path(b"Bun.Transpiler")));
        assert!(has_package_files(ProgramUse::AllOf(b"Bun")));
        assert!(!has_package_files(ProgramUse::Path(b"Bun.file")));
    }

    #[test]
    fn the_word_of_a_method_reaches_its_feature() {
        let named = program(&[ProgramUse::Word(b"image")]);
        assert!(!named.unreached().contains(Feature::Image));
        assert!(named.unreached().contains(Feature::Sqlite));
        assert!(named.unread().is_empty());
        let other = program(&[ProgramUse::Word(b"images"), ProgramUse::Word(b"Sqlite")]);
        assert_eq!(other.unreached(), FeatureSet::from_features(CUTTABLE));
    }

    #[test]
    fn languages_stay_when_one_is_asked_for_or_kept() {
        let has_languages = |program: &SealedProgram| {
            let used = program.used_features().features;
            used.iter()
                .any(|used| used.feature == Feature::IntlLanguages)
        };
        assert!(!has_languages(&program(&[ProgramUse::Path(
            b"Intl.NumberFormat"
        )])));
        assert!(has_languages(&program(&[ProgramUse::Languages])));
        assert!(has_languages(&program(&[ProgramUse::Everything(b"why")])));
        for value in ["locale:de", "locale:*"] {
            let mut kept = SealedProgram::default();
            kept.keep_name(&read(value));
            assert!(has_languages(&kept), "{value}");
        }
    }

    #[test]
    fn languages_do_not_belong_to_the_whole_runtime() {
        let whole = RuntimeRequirement::WholeRuntime;
        assert!(whole.is_available_with(|feature| feature == Feature::IntlLanguages));
        assert!(!whole.is_available_with(|feature| feature == Feature::Sql));
    }

    #[test]
    fn a_data_file_reaches_what_reads_it() {
        let program = program(&[
            ProgramUse::Module(b"/$bunfs/root/notes.txt"),
            ProgramUse::Module(b"./base.sqlite"),
            ProgramUse::Module(b"./settings.yaml"),
        ]);
        let unreached = program.unreached();
        assert!(!unreached.contains(Feature::Sqlite));
        assert!(!unreached.contains(Feature::Yaml));
        assert!(unreached.contains(Feature::Toml));
        assert!(program.unread().is_empty());
    }

    #[test]
    fn a_name_is_in_one_list_only() {
        for (table, without) in [
            (BUN_WITH_FEATURES, BUN_WITHOUT_FEATURES),
            (MODULES, MODULES_WITHOUT_FEATURES),
        ] {
            for (name, _) in table {
                assert!(!lists(without, name.as_bytes()), "{name}");
            }
        }
    }

    #[test]
    fn what_cannot_be_read_keeps_the_group_and_says_why() {
        for used in [
            ProgramUse::AllOf(b"Bun"),
            ProgramUse::Path(b"Bun.somethingNew"),
            ProgramUse::Module(b"bun"),
        ] {
            let program = program(&[used]);
            assert!(!program.unreached().contains(Feature::Glob), "{used:?}");
            assert!(program.unreached().contains(Feature::NodeQuic), "{used:?}");
            assert_eq!(program.unread().len(), 1, "{used:?}");
        }
        for used in [
            ProgramUse::AnyModule,
            ProgramUse::AnyImport,
            ProgramUse::AllOf(b"process"),
            ProgramUse::Module(b"node:vm"),
        ] {
            let program = program(&[used]);
            assert!(!program.unreached().contains(Feature::NodeQuic), "{used:?}");
            assert!(!program.unreached().contains(Feature::Valkey), "{used:?}");
            assert!(
                program.unreached().contains(Feature::HtmlRewriter),
                "{used:?}"
            );
            assert_eq!(program.unread().len(), 1, "{used:?}");
        }
        for used in [ProgramUse::AllOf(b""), ProgramUse::Everything(b"an opcode")] {
            assert!(program(&[used]).unreached().is_empty(), "{used:?}");
        }
    }
}
