//! What TypeScript takes for a built-in module of Node, and its version.

/// `core.Version`
pub const VERSION_C: &core::ffi::CStr = c"7.1.2";

bun_core::comptime_string_set! {
    /// `UnprefixedNodeCoreModules`: Node's built-in modules, with or without the `node:` prefix.
    static NODE_CORE_MODULES = {
        b"assert", b"assert/strict", b"async_hooks", b"buffer", b"child_process", b"cluster", b"console", b"constants",
        b"crypto", b"dgram", b"diagnostics_channel", b"dns", b"dns/promises", b"domain", b"events", b"fs", b"fs/promises",
        b"http", b"http2", b"https", b"inspector", b"inspector/promises", b"module", b"net", b"os", b"path", b"path/posix",
        b"path/win32", b"perf_hooks", b"process", b"punycode", b"querystring", b"readline", b"readline/promises", b"repl",
        b"stream", b"stream/consumers", b"stream/promises", b"stream/web", b"string_decoder", b"sys", b"timers",
        b"timers/promises", b"tls", b"trace_events", b"tty", b"url", b"util", b"util/types", b"v8", b"vm", b"wasi",
        b"worker_threads", b"zlib",
    };
}

bun_core::comptime_string_set! {
    /// `ExclusivelyPrefixedNodeCoreModules`
    static PREFIXED_NODE_CORE_MODULES = { b"node:quic", b"node:sea", b"node:sqlite", b"node:test", b"node:test/reporters" };
}

pub fn is_node_core_module(spec: &[u8]) -> bool {
    NODE_CORE_MODULES.contains(spec.strip_prefix(b"node:").unwrap_or(spec))
        || PREFIXED_NODE_CORE_MODULES.contains(spec)
}
