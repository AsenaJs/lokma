//! What leads to the parts of the runtime that talk to others: `fetch`, S3, `Bun.serve`, processes, Workers, and what
//! runs beneath them. `sealed.rs` asks here for each thing that a program uses, beside its own tables. **In doubt, keep.**
//!
//! A name of run time or a text for `eval` may still meet a part that was cut. The guards of `fetch`, `Bun.serve`,
//! `Bun.spawn`, `Bun.S3Client`, `structuredClone`, `Worker` and `process.dlopen` throw an error that can be caught.

use bun_removable_features::Feature;

/// All features of the tables below. Each is in `CUTTABLE` as well.
pub(crate) const SERVICES: &[Feature] = &[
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
];

const NONE: &[Feature] = &[];
/// `fetch` reads compressed bodies and takes `s3:` URLs. It compresses what it sends only with the option `compress`.
const CLIENT: &[Feature] = &[
    Feature::Fetch,
    Feature::HttpClient,
    Feature::FetchHttp3,
    Feature::S3Client,
    Feature::S3Responses,
    Feature::Tls,
    Feature::TlsSockets,
    Feature::BrotliDecoder,
];
/// `tls.checkServerIdentity` makes ASCII of the name of a host.
const CLIENT_WITH_NAMES_OF_HOSTS: &[Feature] = &[
    Feature::Fetch,
    Feature::HttpClient,
    Feature::FetchHttp3,
    Feature::S3Client,
    Feature::S3Responses,
    Feature::Tls,
    Feature::TlsSockets,
    Feature::BrotliDecoder,
    Feature::NodeUrl,
];
/// Whoever has a `Request` can print it, and that reads its `headers`.
const SERVER: &[Feature] = &[
    Feature::Serve,
    Feature::Tls,
    Feature::TlsSockets,
    Feature::Headers,
];
const CLONE: &[Feature] = &[Feature::StructuredClone];
const TIMELINE: &[Feature] = &[Feature::PerformanceTimeline, Feature::StructuredClone];
const TRANSPILES: &[Feature] = &[
    Feature::RuntimeTranspiler,
    Feature::StructuredClone,
    Feature::Macros,
];
/// A message from another process may hold a file of S3 or a `Blob`, so it comes with what [`CLIENT`] has.
const PROCESSES: &[Feature] = &[
    Feature::Spawn,
    Feature::ChildProcess,
    Feature::Terminal,
    Feature::Ipc,
    Feature::NodeCluster,
    Feature::NodeHttp,
    Feature::StructuredClone,
    Feature::Fetch,
    Feature::HttpClient,
    Feature::FetchHttp3,
    Feature::S3Client,
    Feature::S3Responses,
    Feature::Tls,
    Feature::TlsSockets,
    Feature::BrotliDecoder,
];
const ADDONS: &[Feature] = &[Feature::NativeAddons];
const CHANNELS: &[Feature] = &[Feature::MessageChannel, Feature::StructuredClone];
const WORKERS: &[Feature] = &[
    Feature::Worker,
    Feature::WorkerConstructor,
    Feature::MessageChannel,
    Feature::PostMessage,
    Feature::StructuredClone,
    Feature::RuntimeTranspiler,
    Feature::Macros,
];
const COMPRESSION: &[Feature] = &[
    Feature::BrotliEncoder,
    Feature::BrotliDecoder,
    Feature::ZstdCompressor,
    Feature::LibdeflateCompressor,
];
/// `Bun.Archive` compresses, writes to S3 and reads names in old encodings.
const ARCHIVE: &[Feature] = &[
    Feature::LibdeflateCompressor,
    Feature::ZstdCompressor,
    Feature::BrotliEncoder,
    Feature::BrotliDecoder,
    Feature::LegacyEncodings,
];
/// `for await (const line of console)` finds lines and decodes them.
const CONSOLE: &[Feature] = &[
    Feature::ConsoleTable,
    Feature::BunUtilities,
    Feature::TextDecoder,
    Feature::TextEncoder,
];
const UTILITIES: &[Feature] = &[Feature::BunUtilities];
const DIALOGS: &[Feature] = &[Feature::Dialogs];
const ZIP: &[Feature] = &[Feature::NodeZlibZip];
const CODECS: &[Feature] = &[Feature::TextDecoder, Feature::TextEncoder];
const ENCODINGS: &[Feature] = &[
    Feature::LegacyEncodings,
    Feature::TextDecoder,
    Feature::TextEncoder,
];
/// What the runtime's own JavaScript uses everywhere: to check arguments, to print values, to name errors.
pub(crate) const OF_BUILTIN_CODE: &[Feature] = &[
    Feature::NodeValidators,
    Feature::NodeUtil,
    Feature::NodeSmallModules,
    Feature::StringWidth,
];
/// What the built-in modules use among themselves.
pub(crate) const OF_ANY_MODULE: &[Feature] = &[
    Feature::StringDecoder,
    Feature::TextDecoder,
    Feature::TextEncoder,
    Feature::Base64Globals,
    Feature::CryptoObject,
    Feature::Headers,
    Feature::FormData,
];
/// `node:v8` clones values, writes heap snapshots and takes the coverage.
const V8: &[Feature] = &[
    Feature::Spawn,
    Feature::ChildProcess,
    Feature::Ipc,
    Feature::StructuredClone,
    Feature::MessageChannel,
    Feature::Worker,
    Feature::WorkerConstructor,
    Feature::PostMessage,
    Feature::Fetch,
    Feature::HttpClient,
    Feature::FetchHttp3,
    Feature::S3Client,
    Feature::S3Responses,
    Feature::Tls,
    Feature::TlsSockets,
    Feature::BrotliDecoder,
    Feature::Inspector,
    Feature::CodeCoverage,
    Feature::BunUtilities,
    Feature::ProcessUsage,
];
/// The guards of these end the program, or the part is missed without a word, as the messages of another process are. So a
/// text for `eval` must not meet them.
const FOR_EVALUATED_TEXT: &[Feature] = &[
    Feature::Ipc,
    Feature::StructuredClone,
    Feature::MessageChannel,
    Feature::LegacyEncodings,
    Feature::Terminal,
    Feature::PerformanceTimeline,
    Feature::NodeValidators,
    Feature::NodeUtil,
    Feature::NodeSmallModules,
    Feature::StringWidth,
];

const GLOBALS: &[(&str, &[Feature])] = &[
    ("fetch", CLIENT),
    ("WebSocket", CLIENT),
    ("EventSource", CLIENT),
    ("Worker", WORKERS),
    ("alert", DIALOGS),
    ("confirm", DIALOGS),
    ("prompt", DIALOGS),
];

const PROPERTIES_OF_BUN: &[(&str, &[Feature])] = &[
    ("FFI", ADDONS),
    ("$", PROCESSES),
    ("Image", CLIENT),
    ("RedisClient", CLIENT),
    ("S3Client", CLIENT),
    ("SQL", CLIENT),
    ("Shell", PROCESSES),
    ("Terminal", PROCESSES),
    ("Transpiler", TRANSPILES),
    ("Archive", ARCHIVE),
    ("FileSystemRouter", TRANSPILES),
    ("deflateSync", COMPRESSION),
    ("gzipSync", COMPRESSION),
    ("zstdCompress", COMPRESSION),
    ("zstdCompressSync", COMPRESSION),
    ("WebView", SERVICES),
    ("FetchSession", CLIENT),
    ("build", SERVICES),
    ("connect", CLIENT),
    ("cron", PROCESSES),
    ("fetch", CLIENT),
    ("file", CLIENT),
    ("jest", SERVICES),
    ("listen", CLIENT),
    ("openInEditor", PROCESSES),
    ("plugin", SERVICES),
    ("postgres", CLIENT),
    ("redis", CLIENT),
    ("registerMacro", SERVICES),
    ("s3", CLIENT),
    ("serve", SERVER),
    ("spawn", PROCESSES),
    ("spawnSync", PROCESSES),
    ("sql", CLIENT),
    ("write", CLIENT),
    ("allocUnsafe", &[Feature::AllocUnsafe]),
    ("mmap", &[Feature::Mmap]),
    ("password", &[Feature::Password]),
    ("concatArrayBuffers", UTILITIES),
    ("gc", UTILITIES),
    ("indexOfLine", UTILITIES),
    ("nanoseconds", UTILITIES),
    ("peek", UTILITIES),
    ("shrink", UTILITIES),
    ("sleep", UTILITIES),
    ("sleepSync", UTILITIES),
    ("stripANSI", UTILITIES),
    ("which", UTILITIES),
];

/// The built-in modules that lead to none of [`SERVICES`]. Any other keeps them all.
const MODULES_WITHOUT_SERVICES: &str = "_stream_duplex _stream_passthrough _stream_readable _stream_transform \
_stream_wrap _stream_writable assert assert/strict async_hooks constants crypto domain events fs fs/promises os \
path path/posix path/win32 punycode querystring readline readline/promises sqlite bun:sqlite stream stream/consumers \
stream/promises string_decoder timers timers/promises tty util/types dns dns/promises \
dgram";

const MODULES: &[(&str, &[Feature])] = &[
    ("bun:ffi", ADDONS),
    ("process", NONE),
    ("util", ENCODINGS),
    ("sys", ENCODINGS),
    ("buffer", ENCODINGS),
    ("child_process", PROCESSES),
    ("v8", V8),
    ("url", &[Feature::NodeUrl]),
    ("zlib", COMPRESSION),
    ("stream/web", COMPRESSION),
    ("net", CLIENT),
    ("tls", CLIENT_WITH_NAMES_OF_HOSTS),
    ("_tls_common", CLIENT_WITH_NAMES_OF_HOSTS),
    ("_tls_wrap", CLIENT_WITH_NAMES_OF_HOSTS),
    (
        "perf_hooks",
        &[
            Feature::PerformanceTimeline,
            Feature::StructuredClone,
            Feature::Histogram,
        ],
    ),
    ("console", CONSOLE),
    ("isomorphic-fetch", CLIENT),
    ("node-fetch", CLIENT),
];

/// Words of the text of a program, wherever they stand: names of methods and options, of the objects that a program can
/// get hold of without a global.
const WORDS: &[(&str, &[Feature])] = &[
    ("http2", &[Feature::ServeHttp2]),
    ("h2", &[Feature::ServeHttp2]),
    ("http3", &[Feature::Http3]),
    ("h3", &[Feature::Http3]),
    ("s3", CLIENT),
    ("image", CLIENT),
    ("table", &[Feature::ConsoleTable]),
    ("Worker", WORKERS),
    ("structuredClone", CLONE),
    (
        "postMessage",
        &[Feature::PostMessage, Feature::StructuredClone],
    ),
    ("Utf8Stream", UTILITIES),
    ("ZipEntry", ZIP),
    ("ZipFile", ZIP),
    ("ZipBuffer", ZIP),
    ("createZipArchive", ZIP),
    ("createZipArchiveSync", ZIP),
    ("zipFiles", ZIP),
    ("getMaxZipContentSize", ZIP),
    ("setMaxZipContentSize", ZIP),
    ("MessageChannel", CHANNELS),
    ("MessagePort", CHANNELS),
    ("BroadcastChannel", CHANNELS),
    ("CompressionStream", COMPRESSION),
    ("DecompressionStream", COMPRESSION),
    ("TextDecoder", ENCODINGS),
    ("TextEncoder", CODECS),
    ("atob", &[Feature::Base64Globals]),
    ("btoa", &[Feature::Base64Globals]),
    ("StringDecoder", &[Feature::StringDecoder]),
    ("crypto", &[Feature::CryptoObject]),
    ("Crypto", &[Feature::CryptoObject]),
    ("FormData", &[Feature::FormData]),
    ("formData", &[Feature::FormData]),
    ("readableStreamToFormData", &[Feature::FormData]),
    ("Headers", &[Feature::Headers]),
    ("headers", &[Feature::Headers]),
    ("Request", &[Feature::Headers]),
    ("Response", &[Feature::Headers]),
    ("nodejs", OF_BUILTIN_CODE),
    ("inspect", OF_BUILTIN_CODE),
    ("setEncoding", OF_ANY_MODULE),
    ("stdin", OF_ANY_MODULE),
    ("stdout", OF_ANY_MODULE),
    ("stderr", OF_ANY_MODULE),
    ("ReadableStream", CODECS),
    ("WritableStream", CODECS),
    ("TransformStream", CODECS),
    ("TextEncoderStream", CODECS),
    ("body", CODECS),
    ("stream", CODECS),
    ("getReader", CODECS),
    ("pipeThrough", CODECS),
    ("pipeTo", CODECS),
    ("TextDecoderStream", ENCODINGS),
    ("textStream", ENCODINGS),
    ("transcode", ENCODINGS),
    ("terminal", &[Feature::Terminal]),
    ("Performance", TIMELINE),
    ("PerformanceEntry", TIMELINE),
    ("PerformanceMark", TIMELINE),
    ("PerformanceMeasure", TIMELINE),
    ("PerformanceObserver", TIMELINE),
    ("PerformanceObserverEntryList", TIMELINE),
    ("PerformanceResourceTiming", TIMELINE),
    ("PerformanceServerTiming", TIMELINE),
    ("PerformanceTiming", TIMELINE),
    ("clearMarks", TIMELINE),
    ("clearMeasures", TIMELINE),
    ("clearResourceTimings", TIMELINE),
    ("getEntries", TIMELINE),
    ("getEntriesByName", TIMELINE),
    ("getEntriesByType", TIMELINE),
    ("mark", TIMELINE),
    ("markResourceTiming", TIMELINE),
    ("measure", TIMELINE),
    ("onresourcetimingbufferfull", TIMELINE),
    ("setResourceTimingBufferSize", TIMELINE),
    ("timing", TIMELINE),
    ("eval", FOR_EVALUATED_TEXT),
    ("Function", FOR_EVALUATED_TEXT),
];

const USAGE_OF_PROCESS: &str =
    "availableMemory constrainedMemory cpuUsage memoryUsage resourceUsage threadCpuUsage uptime";

const CONTROL_OF_PROCESS: &str = "chdir getegid geteuid getgid getgroups getuid initgroups setegid seteuid setgid \
setgroups setuid umask";

const INFORMATION_OF_PROCESS: &str = "_rawDebug allowedNodeEnvironmentFlags assert config features finalization \
hasUncaughtExceptionCaptureCallback loadEnvFile ref release revision setSourceMapsEnabled \
setUncaughtExceptionCaptureCallback unref versions";

/// The properties of `process` through which a message of another process comes or goes.
const PROPERTIES_OF_PROCESS: &str = "addListener channel connected disconnect emit eventNames listenerCount listeners \
on once prependListener prependOnceListener rawListeners send";

/// The globals of the language, which are native.
const LANGUAGE: &str = "AggregateError Array ArrayBuffer Atomics BigInt BigInt64Array BigUint64Array Boolean DataView Date \
Error EvalError FinalizationRegistry Float16Array Float32Array Float64Array Function Infinity Int16Array Int32Array \
Int8Array Iterator JSON Map Math NaN Number Object Promise Proxy RangeError ReferenceError Reflect RegExp Set \
SharedArrayBuffer String Symbol SyntaxError TypeError URIError Uint16Array Uint32Array Uint8Array Uint8ClampedArray \
WeakMap WeakRef WeakSet decodeURI decodeURIComponent encodeURI encodeURIComponent escape eval isFinite isNaN parseFloat \
parseInt undefined unescape";

const NATIVE_METHODS_OF_CONSOLE: &str = "assert count countReset debug error group groupCollapsed groupEnd info log time \
timeEnd timeLog trace warn";

fn features_of(table: &[(&str, &'static [Feature])], name: &[u8]) -> Option<&'static [Feature]> {
    table
        .iter()
        .find(|(known, _)| known.as_bytes() == name)
        .map(|&(_, features)| features)
}

fn lists(names: &str, name: &[u8]) -> bool {
    names.split(' ').any(|known| known.as_bytes() == name)
}

pub(crate) fn has_global(name: &[u8]) -> bool {
    features_of(GLOBALS, name).is_some()
}

/// Whether `path` may run JavaScript of the runtime. **In doubt, yes.**
pub(crate) fn may_run_builtin_code(path: &[u8]) -> bool {
    let mut names = bun_core::strings::split(path, b".");
    let first = names.next().unwrap_or_default();
    match (first, names.next()) {
        (b"console", Some(method)) => !lists(NATIVE_METHODS_OF_CONSOLE, method),
        (b"Bun", Some(member)) => features_of(PROPERTIES_OF_BUN, member) != Some(UTILITIES),
        (b"console" | b"Bun", None) => false,
        _ => !lists(LANGUAGE, first),
    }
}

/// `path` is what the reader of the bytecode reports: a global, or one with the name of a member behind it.
pub(crate) fn of_path(path: &[u8]) -> &'static [Feature] {
    let mut names = bun_core::strings::split(path, b".");
    let first = names.next().unwrap_or_default();
    let member = names.next();
    match (first, member) {
        (b"Bun", Some(member)) => features_of(PROPERTIES_OF_BUN, member).unwrap_or(NONE),
        (b"process", Some(b"dlopen" | b"binding" | b"getBuiltinModule" | b"mainModule")) => {
            SERVICES
        }
        (b"process", Some(b"report")) => &[Feature::ProcessUsage, Feature::ProcessInformation],
        (b"process", Some(member)) if lists(PROPERTIES_OF_PROCESS, member) => PROCESSES,
        (b"process", Some(member)) if lists(USAGE_OF_PROCESS, member) => &[Feature::ProcessUsage],
        (b"process", Some(member)) if lists(CONTROL_OF_PROCESS, member) => {
            &[Feature::ProcessControl]
        }
        (b"process", Some(member)) if lists(INFORMATION_OF_PROCESS, member) => {
            &[Feature::ProcessInformation]
        }
        _ => features_of(GLOBALS, first).unwrap_or(NONE),
    }
}

/// `path` is called, or handed to where nobody follows it. Whoever calls `fetch` can print the `Response`, and that reads its
/// `headers`. A program that only asks whether there is a `fetch` has none.
pub(crate) fn of_call(path: &[u8]) -> &'static [Feature] {
    match path.strip_prefix(b"Bun.").unwrap_or(path) {
        b"fetch" | b"fetch.call" | b"fetch.apply" | b"fetch.bind" | b"FetchSession" => {
            &[Feature::Headers]
        }
        _ => NONE,
    }
}

/// What a function can ask for by options that the build does not see. `Bun.listen` and `Bun.connect` have all of it already.
pub(crate) fn of_unread_options(path: &[u8]) -> &'static [Feature] {
    match path {
        b"Bun.serve" => &[Feature::ServeHttp2, Feature::Http3],
        b"fetch" | b"Bun.fetch" => COMPRESSION,
        _ => NONE,
    }
}

/// The words of the option of `fetch` that compresses what it sends. They are everyday names of parameters, so they count
/// only in a program that calls `fetch`: [`of_compression`].
pub(crate) fn names_compression(word: &[u8]) -> bool {
    matches!(word, b"compress" | b"compression")
}

pub(crate) fn of_compression() -> &'static [Feature] {
    COMPRESSION
}

/// Whether the module hands the options of a program to `fetch`.
pub(crate) fn is_client_module(name: &[u8]) -> bool {
    matches!(name, b"isomorphic-fetch" | b"node-fetch")
}

/// An object that is used as a whole, or with a computed name.
pub(crate) fn of_whole(path: &[u8]) -> &'static [Feature] {
    match path {
        b"" | b"Bun" | b"process" => SERVICES,
        b"console" => CONSOLE,
        b"performance" => TIMELINE,
        _ => of_path(path),
    }
}

/// `name` is without `node:`, and no file of the program.
pub(crate) fn of_module(name: &[u8]) -> &'static [Feature] {
    match features_of(MODULES, name) {
        Some(features) => features,
        None if lists(MODULES_WITHOUT_SERVICES, name) => NONE,
        None => SERVICES,
    }
}

/// What `--keep` of a module brings beside [`of_module`]: what a program that uses the module by its words or paths has from
/// them.
pub(crate) fn of_kept_module(name: &[u8]) -> &'static [Feature] {
    match name.strip_prefix(b"node:").unwrap_or(name) {
        b"zlib" => ZIP,
        b"process" => of_whole(b"process"),
        _ => NONE,
    }
}

pub(crate) fn has_word(word: &[u8]) -> bool {
    features_of(WORDS, word).is_some()
}

pub(crate) fn of_word(word: &[u8]) -> &'static [Feature] {
    features_of(WORDS, word).unwrap_or(NONE)
}

/// The runtime serves the default export of an entry point that looks like the options of `Bun.serve`. Such a program has
/// a word of the first kind and one of the second, and leads to `Bun.serve`.
#[derive(Default)]
pub(crate) struct ServedExport {
    exports: bool,
    has_options: bool,
}

impl ServedExport {
    pub(crate) fn add_word(&mut self, word: &[u8]) -> &'static [Feature] {
        self.exports |= matches!(word, b"default" | b"exports");
        self.has_options |= matches!(word, b"fetch" | b"routes" | b"app" | b"websocket" | b"dir");
        if self.exports && self.has_options {
            SERVER
        } else {
            NONE
        }
    }
}

/// Whether a program with this property of `Bun` can make the runtime read a `tsconfig.json` or a `package.json`, which it
/// otherwise does only where the build asked for it.
pub(crate) fn reads_package_files(property_of_bun: &[u8]) -> bool {
    matches!(
        property_of_bun,
        b"Transpiler" | b"build" | b"plugin" | b"registerMacro"
    )
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_tables_name_services_only() {
        for table in [GLOBALS, PROPERTIES_OF_BUN, MODULES, WORDS] {
            for (name, features) in table {
                assert!(
                    features.iter().all(|feature| SERVICES.contains(feature)),
                    "{name}"
                );
            }
        }
    }

    #[test]
    fn a_name_leads_to_what_it_needs() {
        assert!(of_path(b"fetch").contains(&Feature::HttpClient));
        assert!(of_path(b"Bun.serve").contains(&Feature::Serve));
        assert!(!of_path(b"Bun.serve").contains(&Feature::HttpClient));
        assert!(of_path(b"process.on").contains(&Feature::StructuredClone));
        assert!(of_path(b"process.exit").is_empty());
        assert!(of_path(b"console.log").is_empty());
        assert!(of_path(b"Response").is_empty());
        assert!(of_word(b"table").contains(&Feature::ConsoleTable));
        assert!(of_module(b"tls").contains(&Feature::NodeUrl));
    }

    #[test]
    fn who_has_a_request_or_a_response_can_print_it() {
        assert!(!of_path(b"fetch").contains(&Feature::Headers));
        for features in [
            of_call(b"fetch"),
            of_call(b"Bun.fetch"),
            of_path(b"Bun.serve"),
            of_word(b"Request"),
            of_word(b"Response"),
        ] {
            assert!(features.contains(&Feature::Headers));
        }
    }

    #[test]
    fn the_language_runs_no_code_of_the_runtime() {
        for path in [&b"console.log"[..], b"Array.isArray", b"Bun.sleep", b"Math"] {
            assert!(!may_run_builtin_code(path));
        }
        for path in [
            &b"console.table"[..],
            b"process.on",
            b"Bun.inspect",
            b"setTimeout",
        ] {
            assert!(may_run_builtin_code(path));
        }
    }

    #[test]
    fn an_export_that_is_served_needs_both_words() {
        let mut export = ServedExport::default();
        assert!(export.add_word(b"fetch").is_empty());
        assert!(export.add_word(b"other").is_empty());
        assert_eq!(export.add_word(b"default"), SERVER);
    }

    #[test]
    fn a_module_that_is_not_known_keeps_all() {
        assert!(of_module(b"path").is_empty());
        for name in [&b"http"[..], b"vm", b"bun:jsc", b"worker_threads"] {
            assert_eq!(of_module(name), SERVICES);
        }
        assert_eq!(of_whole(b"Bun"), SERVICES);
    }
}
