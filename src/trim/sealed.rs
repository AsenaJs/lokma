//! What a sealed program uses of the runtime: one that loads no code from disk and builds none from text. The uses come
//! from its bytecode (`src/quickjs/glue/uses.c`), the tables below say which of the guarded features each name leads to.
//! A feature that is not in [`CUTTABLE`] stays whatever the program does. **In doubt, keep.**

use bun_removable_features::{EnteredFrom, Feature, FeatureSet};

use crate::model::{UsedFeature, UsedFeatures, UsedLocales};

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
];

/// The methods of objects that lead to a feature of [`CUTTABLE`], as `Blob.prototype.image` does. The reader of the bytecode
/// follows names from globals only, so the word counts wherever a file of the program says it.
const METHOD_WORDS: &[(&str, &[Feature])] = &[("image", &[Feature::Image])];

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
    ("ws", HTTP),
];

/// The built-in modules that lead to nothing of [`CUTTABLE`]. A module in neither list, such as `node:vm`,
/// `node:module` or `node:repl`, which load by name or run text, keeps what any module and any property of `Bun` can
/// lead to.
const MODULES_WITHOUT_FEATURES: &str = "_http_common _http_incoming _http_outgoing _stream_duplex _stream_passthrough \
_stream_readable _stream_transform _stream_wrap _stream_writable assert assert/strict async_hooks buffer \
console constants crypto domain events isomorphic-fetch node-fetch os perf_hooks process punycode \
querystring readline readline/promises stream stream/consumers stream/promises stream/web string_decoder sys timers \
timers/promises trace_events tty url util util/types v8 wasi worker_threads zlib";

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
];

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
    AllOf(&'a [u8]),
    Module(&'a [u8]),
    AnyModule,
    Everything(&'a [u8]),
    /// A word of the text of a file.
    Word(&'a [u8]),
}

/// The uses of all files of a sealed program.
#[derive(Default)]
pub struct SealedProgram {
    needed: FeatureSet,
    unread: Vec<String>,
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
    features.union_with(&union_of(BUN_WITH_FEATURES));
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
            ProgramUse::AllOf(path) => self.add_all_of(path),
            ProgramUse::Module(name) => self.add_module(name),
            ProgramUse::AnyModule => self.keep(
                &any_module(),
                "every built-in module (require of a computed name)".into(),
            ),
            ProgramUse::Everything(why) => {
                self.keep_all(format!("everything ({})", String::from_utf8_lossy(why)))
            }
            ProgramUse::Word(word) => {
                if let Some(features) = features_of(METHOD_WORDS, word) {
                    self.need(features);
                }
            }
        }
    }

    fn add_path(&mut self, path: &[u8]) {
        let mut names = path.split(|&byte| byte == b'.');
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
        if let Some(features) = features_of(BUN_WITH_FEATURES, name) {
            self.need(features);
        } else if !lists(BUN_WITHOUT_FEATURES, name) {
            let reason = format!(
                "all of Bun (Bun.{} is not known)",
                String::from_utf8_lossy(name)
            );
            self.keep(&union_of(BUN_WITH_FEATURES), reason);
        }
    }

    fn add_all_of(&mut self, path: &[u8]) {
        match path {
            b"" => self.keep_all("everything (globalThis is used as a whole)".into()),
            b"Bun" => self.keep(
                &union_of(BUN_WITH_FEATURES),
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
        if let Some(features) = features_of(MODULES, name).or_else(|| features_of_data_file(name)) {
            self.need(features);
            return;
        }
        let is_file_of_the_program = [&b".js"[..], b".mjs", b".cjs"]
            .iter()
            .any(|&suffix| name.ends_with(suffix));
        if is_file_of_the_program || lists(MODULES_WITHOUT_FEATURES, name) {
            return;
        }
        if name == b"bun" {
            let reason = "all of Bun (the module \"bun\" is imported)".into();
            self.keep(&union_of(BUN_WITH_FEATURES), reason);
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

    /// The features of [`CUTTABLE`] that nothing reaches.
    pub fn unreached(&self) -> FeatureSet {
        let mut features = FeatureSet::from_features(CUTTABLE);
        features.subtract(&self.needed);
        features
    }

    /// All that a program can use, without what nothing reaches. The runtime's own edges between features still apply.
    pub fn used_features(&self) -> UsedFeatures {
        let unreached = self.unreached();
        let mut features = Feature::all_entered_from(EnteredFrom::Program);
        features.insert(Feature::Jit);
        features.subtract(&unreached);
        UsedFeatures {
            features: features
                .iter()
                .map(|feature| UsedFeature {
                    feature,
                    witness: None,
                    is_named: true,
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

    fn program(uses: &[ProgramUse<'_>]) -> SealedProgram {
        let mut program = SealedProgram::default();
        for &used in uses {
            program.add(used);
        }
        program
    }

    #[test]
    fn a_program_that_uses_nothing_reaches_nothing() {
        let program = program(&[
            ProgramUse::Path(b"console.log"),
            ProgramUse::Path(b"Bun.serve"),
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
            assert_eq!(program.unreached(), expected, "{used:?}");
            assert!(program.unread().is_empty(), "{used:?}");
        }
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
