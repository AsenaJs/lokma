//! `process.binding("uv")`, `("natives")`, `("buffer")` and `("fs")`. Each realm makes each of them once. Only `uv`
//! does something: the functions of `buffer` and `fs` throw, and `natives` lists the names of modules.

use core::sync::atomic::Ordering;

use bun_core::EncodedSlice;
use bun_core::string::WTF_STRING_MAX_LENGTH;
use bun_errno::{uv, uv_e};
use bun_jsc::array_buffer::{ArrayBuffer, BinaryType};
use bun_jsc::bindgen::{JsHeap, JsLocal, JsScope};
use bun_jsc::webcore::{GlobalScope, NativeObject};
use bun_jsc::{
    JSFunction, JSGlobalObject, JSHostFn, JSMap, JSObject, JSValue, JsResult, StringJsc as _,
};

use crate::cli::arguments::Bun__Node__ProcessPendingDeprecation;
use crate::generated_bindgen::process_binding as generated;

#[repr(u8)]
#[derive(Clone, Copy)]
pub(crate) enum Binding {
    Uv,
    Natives,
    Buffer,
    Fs,
}

pub(crate) fn object<'a>(
    cx: &mut JsScope<'a>,
    binding: Binding,
) -> JsResult<JsLocal<'a, JSObject>> {
    let slot = match binding {
        Binding::Uv => NativeObject::ProcessBindingUv,
        Binding::Natives => NativeObject::ProcessBindingNatives,
        Binding::Buffer => NativeObject::ProcessBindingBuffer,
        Binding::Fs => NativeObject::ProcessBindingFs,
    };
    let realm = cx.default_realm();
    if let Some(object) = GlobalScope::native_object(&realm.heap, slot) {
        return Ok(object);
    }
    let object = match binding {
        Binding::Uv => create_uv(realm)?,
        Binding::Natives => create_natives(&realm.heap)?,
        Binding::Buffer => create_buffer(realm)?,
        Binding::Fs => create_fs(realm)?,
    };
    GlobalScope::set_native_object(&realm.heap, slot, object);
    Ok(object)
}

/// For `BunProcess.cpp` and `ZigGlobalObject.cpp`, which keep what it returns. `binding` is a [`Binding`].
#[unsafe(no_mangle)]
pub(crate) extern "C" fn Bun__ProcessBinding__create(
    global: &JSGlobalObject,
    binding: u8,
) -> JSValue {
    let binding = match binding {
        0 => Binding::Uv,
        1 => Binding::Natives,
        2 => Binding::Buffer,
        _ => Binding::Fs,
    };
    JsScope::of(global, |cx| match object(cx, binding) {
        Ok(object) => object.to_js(),
        Err(_) => JSValue::ZERO,
    })
}

fn function<'a>(
    cx: &mut JsScope<'a>,
    name: &'static str,
    host_function: JSHostFn,
    length: u32,
) -> JsLocal<'a> {
    let function = JSFunction::create(cx.global(), name, host_function, length, Default::default());
    JsLocal::new(&cx.heap, function)
}

/// The rows of libuv's `UV_ERRNO_MAP`, in its order: name, description and code.
const ERRORS: &[(&str, &str, i32)] = &[
    ("E2BIG", "argument list too long", -uv_e::_2BIG),
    ("EACCES", "permission denied", -uv_e::ACCES),
    ("EADDRINUSE", "address already in use", -uv_e::ADDRINUSE),
    (
        "EADDRNOTAVAIL",
        "address not available",
        -uv_e::ADDRNOTAVAIL,
    ),
    (
        "EAFNOSUPPORT",
        "address family not supported",
        -uv_e::AFNOSUPPORT,
    ),
    ("EAGAIN", "resource temporarily unavailable", -uv_e::AGAIN),
    (
        "EAI_ADDRFAMILY",
        "address family not supported",
        uv::UV_EAI_ADDRFAMILY,
    ),
    ("EAI_AGAIN", "temporary failure", uv::UV_EAI_AGAIN),
    ("EAI_BADFLAGS", "bad ai_flags value", uv::UV_EAI_BADFLAGS),
    (
        "EAI_BADHINTS",
        "invalid value for hints",
        uv::UV_EAI_BADHINTS,
    ),
    ("EAI_CANCELED", "request canceled", uv::UV_EAI_CANCELED),
    ("EAI_FAIL", "permanent failure", uv::UV_EAI_FAIL),
    ("EAI_FAMILY", "ai_family not supported", uv::UV_EAI_FAMILY),
    ("EAI_MEMORY", "out of memory", uv::UV_EAI_MEMORY),
    ("EAI_NODATA", "no address", uv::UV_EAI_NODATA),
    ("EAI_NONAME", "unknown node or service", uv::UV_EAI_NONAME),
    (
        "EAI_OVERFLOW",
        "argument buffer overflow",
        uv::UV_EAI_OVERFLOW,
    ),
    (
        "EAI_PROTOCOL",
        "resolved protocol is unknown",
        uv::UV_EAI_PROTOCOL,
    ),
    (
        "EAI_SERVICE",
        "service not available for socket type",
        uv::UV_EAI_SERVICE,
    ),
    (
        "EAI_SOCKTYPE",
        "socket type not supported",
        uv::UV_EAI_SOCKTYPE,
    ),
    ("EALREADY", "connection already in progress", -uv_e::ALREADY),
    ("EBADF", "bad file descriptor", -uv_e::BADF),
    ("EBUSY", "resource busy or locked", -uv_e::BUSY),
    ("ECANCELED", "operation canceled", -uv_e::CANCELED),
    ("ECHARSET", "invalid Unicode character", -uv_e::CHARSET),
    (
        "ECONNABORTED",
        "software caused connection abort",
        -uv_e::CONNABORTED,
    ),
    ("ECONNREFUSED", "connection refused", -uv_e::CONNREFUSED),
    ("ECONNRESET", "connection reset by peer", -uv_e::CONNRESET),
    (
        "EDESTADDRREQ",
        "destination address required",
        -uv_e::DESTADDRREQ,
    ),
    ("EEXIST", "file already exists", -uv_e::EXIST),
    (
        "EFAULT",
        "bad address in system call argument",
        -uv_e::FAULT,
    ),
    ("EFBIG", "file too large", -uv_e::FBIG),
    ("EHOSTUNREACH", "host is unreachable", -uv_e::HOSTUNREACH),
    ("EINTR", "interrupted system call", -uv_e::INTR),
    ("EINVAL", "invalid argument", -uv_e::INVAL),
    ("EIO", "i/o error", -uv_e::IO),
    ("EISCONN", "socket is already connected", -uv_e::ISCONN),
    ("EISDIR", "illegal operation on a directory", -uv_e::ISDIR),
    ("ELOOP", "too many symbolic links encountered", -uv_e::LOOP),
    ("EMFILE", "too many open files", -uv_e::MFILE),
    ("EMSGSIZE", "message too long", -uv_e::MSGSIZE),
    ("ENAMETOOLONG", "name too long", -uv_e::NAMETOOLONG),
    ("ENETDOWN", "network is down", -uv_e::NETDOWN),
    ("ENETUNREACH", "network is unreachable", -uv_e::NETUNREACH),
    ("ENFILE", "file table overflow", -uv_e::NFILE),
    ("ENOBUFS", "no buffer space available", -uv_e::NOBUFS),
    ("ENODEV", "no such device", -uv_e::NODEV),
    ("ENOENT", "no such file or directory", -uv_e::NOENT),
    ("ENOMEM", "not enough memory", -uv_e::NOMEM),
    ("ENONET", "machine is not on the network", -uv_e::NONET),
    ("ENOPROTOOPT", "protocol not available", -uv_e::NOPROTOOPT),
    ("ENOSPC", "no space left on device", -uv_e::NOSPC),
    ("ENOSYS", "function not implemented", -uv_e::NOSYS),
    ("ENOTCONN", "socket is not connected", -uv_e::NOTCONN),
    ("ENOTDIR", "not a directory", -uv_e::NOTDIR),
    ("ENOTEMPTY", "directory not empty", -uv_e::NOTEMPTY),
    ("ENOTSOCK", "socket operation on non-socket", -uv_e::NOTSOCK),
    (
        "ENOTSUP",
        "operation not supported on socket",
        -uv_e::NOTSUP,
    ),
    (
        "EOVERFLOW",
        "value too large for defined data type",
        -uv_e::OVERFLOW,
    ),
    ("EPERM", "operation not permitted", -uv_e::PERM),
    ("EPIPE", "broken pipe", -uv_e::PIPE),
    ("EPROTO", "protocol error", -uv_e::PROTO),
    (
        "EPROTONOSUPPORT",
        "protocol not supported",
        -uv_e::PROTONOSUPPORT,
    ),
    (
        "EPROTOTYPE",
        "protocol wrong type for socket",
        -uv_e::PROTOTYPE,
    ),
    ("ERANGE", "result too large", -uv_e::RANGE),
    ("EROFS", "read-only file system", -uv_e::ROFS),
    (
        "ESHUTDOWN",
        "cannot send after transport endpoint shutdown",
        -uv_e::SHUTDOWN,
    ),
    ("ESPIPE", "invalid seek", -uv_e::SPIPE),
    ("ESRCH", "no such process", -uv_e::SRCH),
    ("ETIMEDOUT", "connection timed out", -uv_e::TIMEDOUT),
    ("ETXTBSY", "text file is busy", -uv_e::TXTBSY),
    ("EXDEV", "cross-device link not permitted", -uv_e::XDEV),
    ("UNKNOWN", "unknown error", uv::UV_UNKNOWN),
    ("EOF", "end of file", uv::UV_EOF),
    ("ENXIO", "no such device or address", -uv_e::NXIO),
    ("EMLINK", "too many links", -uv_e::MLINK),
    ("EHOSTDOWN", "host is down", -uv_e::HOSTDOWN),
    ("EREMOTEIO", "remote I/O error", -uv_e::REMOTEIO),
    ("ENOTTY", "inappropriate ioctl for device", -uv_e::NOTTY),
    ("EFTYPE", "inappropriate file type or format", -uv_e::FTYPE),
    ("EILSEQ", "illegal byte sequence", -uv_e::ILSEQ),
    (
        "ESOCKTNOSUPPORT",
        "socket type not supported",
        -uv_e::SOCKTNOSUPPORT,
    ),
    ("ENODATA", "no data available", -uv_e::NODATA),
    ("EUNATCH", "protocol driver not attached", -uv_e::UNATCH),
    ("ENOEXEC", "exec format error", -uv_e::NOEXEC),
];

fn create_uv<'a>(cx: &mut JsScope<'a>) -> JsResult<JsLocal<'a, JSObject>> {
    let object = cx.heap.create_empty_object();
    let errname = function(cx, "errname", generated::Bun__ProcessBindingUv__errname, 1);
    object.to_js().put(cx.global(), "errname", errname.to_js());
    for &(name, _, code) in ERRORS {
        let name = format!("UV_{name}");
        object.to_js().put(
            cx.global(),
            EncodedSlice::latin1(name.as_bytes()),
            JSValue::js_number_from_int32(code),
        );
    }
    let get_error_map = function(
        cx,
        "getErrorMap",
        generated::Bun__ProcessBindingUv__getErrorMap,
        0,
    );
    object
        .to_js()
        .put(cx.global(), "getErrorMap", get_error_map.to_js());
    Ok(object)
}

/// `errname(code)`. It throws only if the warning of `--pending-deprecation` does.
pub(crate) fn uv_errname<'a>(cx: &mut JsScope<'a>, code: JsLocal<'a>) -> JsResult<JSValue> {
    if Bun__Node__ProcessPendingDeprecation.load(Ordering::Relaxed)
        && GlobalScope::warns_of_uv_errname_once(&cx.default_realm().heap)
    {
        let global = cx.global();
        let warning = bun_core::String::static_(
            "Directly calling process.binding('uv').errname(<val>) is being deprecated. Please make sure to use util.getSystemErrorName() instead.",
        )
        .to_js(global)?;
        let kind = bun_core::String::static_("DeprecationWarning").to_js(global)?;
        let deprecation = bun_core::String::static_("DEP0119").to_js(global)?;
        global.emit_warning(warning, kind, deprecation, JSValue::UNDEFINED)?;
    }

    let code = code.to_js().get_number().filter(|number| {
        number.fract() == 0.0
            && (f64::from(i32::MIN)..=f64::from(i32::MAX)).contains(number)
            && !(*number == 0.0 && number.is_sign_negative())
    });
    let Some(code) = code.map(|number| number as i32) else {
        return Ok(cx
            .heap
            .create_latin1_string(b"Unknown system error")
            .to_js());
    };
    let name = match ERRORS.iter().find(|error| error.2 == code) {
        Some(&(name, ..)) => cx.heap.create_latin1_string(name.as_bytes()),
        None => {
            let text = format!("Unknown system error {code}");
            cx.heap.create_latin1_string(text.as_bytes())
        }
    };
    Ok(name.to_js())
}

pub(crate) fn uv_get_error_map<'a>(cx: &mut JsScope<'a>) -> JsResult<JSValue> {
    let map = JSMap::create(cx.global());
    let entries = JsLocal::new(&cx.heap, map)
        .downcast::<JSMap>()
        .expect("a Map");
    for &(name, description, code) in ERRORS {
        let name = cx.heap.create_latin1_string(name.as_bytes());
        let description = cx.heap.create_latin1_string(description.as_bytes());
        let pair = cx
            .heap
            .create_pair([name.as_value(), description.as_value()])?;
        entries.set(&cx.heap, JsLocal::int32(code), pair)?;
    }
    Ok(map)
}

const NATIVES: &[&str] = &[
    "_http_agent",
    "_http_client",
    "_http_common",
    "_http_incoming",
    "_http_outgoing",
    "_http_server",
    "_stream_duplex",
    "_stream_passthrough",
    "_stream_readable",
    "_stream_transform",
    "_stream_wrap",
    "_stream_writable",
    "_tls_common",
    "_tls_wrap",
    "assert",
    "assert/strict",
    "async_hooks",
    "buffer",
    "child_process",
    "cluster",
    "console",
    "constants",
    "crypto",
    "dgram",
    "diagnostics_channel",
    "dns",
    "dns/promises",
    "domain",
    "events",
    "fs",
    "fs/promises",
    "http",
    "http2",
    "https",
    "inspector",
    "inspector/promises",
    "module",
    "net",
    "os",
    "path",
    "path/posix",
    "path/win32",
    "perf_hooks",
    "process",
    "punycode",
    "querystring",
    "readline",
    "readline/promises",
    "repl",
    "stream",
    "stream/consumers",
    "stream/promises",
    "stream/web",
    "string_decoder",
    "sys",
    "test",
    "test/reporters",
    "timers",
    "timers/promises",
    "tls",
    "trace_events",
    "tty",
    "url",
    "util",
    "util/types",
    "v8",
    "vm",
    "wasi",
    "worker_threads",
    "zlib",
    "configs",
    "internal/abort_listener",
    "internal/assert/assertion_error",
    "internal/assert/calltracker",
    "internal/assert/myers_diff",
    "internal/assert/utils",
    "internal/buffer",
    "internal/cluster/child",
    "internal/cluster/isPrimary",
    "internal/cluster/primary",
    "internal/cluster/RoundRobinHandle",
    "internal/cluster/Worker",
    "internal/debugger",
    "internal/errors",
    "internal/fifo",
    "internal/fixed_queue",
    "internal/freelist",
    "internal/fs/binding",
    "internal/fs/cp-sync",
    "internal/fs/cp",
    "internal/fs/glob",
    "internal/fs/streams",
    "internal/fs/watch",
    "internal/fs/watchfile",
    "internal/html",
    "internal/http",
    "internal/http/FakeSocket",
    "internal/linkedlist",
    "internal/primordials.js",
    "internal/promisify",
    "internal/shared",
    "internal/sql/errors",
    "internal/sql/mysql",
    "internal/sql/options",
    "internal/sql/pool",
    "internal/sql/postgres",
    "internal/sql/query",
    "internal/sql/shared",
    "internal/sql/sqlite",
    "internal/stream.promises",
    "internal/stream",
    "internal/streams/add-abort-signal",
    "internal/streams/compose",
    "internal/streams/destroy",
    "internal/streams/duplex",
    "internal/streams/duplexify",
    "internal/streams/duplexpair",
    "internal/streams/end-of-stream",
    "internal/streams/from",
    "internal/streams/lazy_transform",
    "internal/streams/legacy",
    "internal/streams/native-readable",
    "internal/streams/operators",
    "internal/streams/passthrough",
    "internal/streams/pipeline",
    "internal/streams/readable",
    "internal/streams/state",
    "internal/streams/transform",
    "internal/streams/utils",
    "internal/streams/writable",
    "internal/timers",
    "internal/tls",
    "internal/tty",
    "internal/url",
    "internal/util/colors",
    "internal/util/deprecate",
    "internal/util/inspect",
    "internal/util/mime",
    "internal/validators",
    "internal/webstreams_adapters",
];

fn create_natives<'a>(heap: &JsHeap<'a>) -> JsResult<JsLocal<'a, JSObject>> {
    let object = heap.create_object_without_prototype();
    let source = heap.create_latin1_string(b"/* [native code] */");
    for &name in NATIVES {
        let value = if name == "configs" {
            JsLocal::UNDEFINED
        } else {
            source.as_value()
        };
        object
            .upcast()
            .put(heap, EncodedSlice::latin1(name.as_bytes()), value)?;
    }
    Ok(object.as_seen().upcast())
}

const BUFFER_FUNCTIONS: &[&str] = &[
    "asciiSlice",
    "asciiWriteStatic",
    "atob",
    "base64Slice",
    "base64Write",
    "base64urlSlice",
    "base64urlWrite",
    "btoa",
    "byteLengthUtf8",
    "compare",
    "compareOffset",
    "copy",
    "copyArrayBuffer",
    "detachArrayBuffer",
    "fill",
    "getZeroFillToggle",
    "hexSlice",
    "hexWrite",
    "indexOfBuffer",
    "indexOfNumber",
    "indexOfString",
    "isAscii",
    "isUtf8",
    "latin1Slice",
    "latin1WriteStatic",
    "swap16",
    "swap32",
    "swap64",
    "ucs2Slice",
    "ucs2Write",
    "utf8Slice",
    "utf8WriteStatic",
];

fn create_buffer<'a>(cx: &mut JsScope<'a>) -> JsResult<JsLocal<'a, JSObject>> {
    let object = cx.heap.create_object_without_prototype().as_seen();
    let object = object.upcast::<JSObject>();
    for &name in BUFFER_FUNCTIONS {
        let stub = function(cx, name, generated::Bun__ProcessBindingBuffer__stub, 1);
        object.to_js().put(cx.global(), name, stub.to_js());
    }
    let global = cx.global();
    object.to_js().put(
        global,
        "kMaxLength",
        JSValue::js_number(ArrayBuffer::MAX_SIZE as f64),
    );
    object.to_js().put(
        global,
        "kStringMaxLength",
        JSValue::js_number(WTF_STRING_MAX_LENGTH as f64),
    );
    Ok(object)
}

#[derive(Clone, Copy)]
enum FsProperty {
    Stub,
    Number(i32),
    /// A typed array of this many zeros.
    Zeros(BinaryType, usize),
}

const FS_PROPERTIES: &[(&str, FsProperty)] = &[
    ("access", FsProperty::Stub),
    (
        "bigintStatFsValues",
        FsProperty::Zeros(BinaryType::BigInt64Array, 7),
    ),
    (
        "bigintStatValues",
        FsProperty::Zeros(BinaryType::BigInt64Array, 36),
    ),
    ("chmod", FsProperty::Stub),
    ("chown", FsProperty::Stub),
    ("close", FsProperty::Stub),
    ("copyFile", FsProperty::Stub),
    ("cpSyncCheckPaths", FsProperty::Stub),
    ("existsSync", FsProperty::Stub),
    ("fchmod", FsProperty::Stub),
    ("fchown", FsProperty::Stub),
    ("fdatasync", FsProperty::Stub),
    ("fstat", FsProperty::Stub),
    ("fsync", FsProperty::Stub),
    ("ftruncate", FsProperty::Stub),
    ("futimes", FsProperty::Stub),
    ("getFormatOfExtensionlessFile", FsProperty::Stub),
    ("internalModuleStat", FsProperty::Stub),
    ("kFsStatsFieldsNumber", FsProperty::Number(18)),
    ("lchown", FsProperty::Stub),
    ("legacyMainResolve", FsProperty::Stub),
    ("link", FsProperty::Stub),
    ("lstat", FsProperty::Stub),
    ("lutimes", FsProperty::Stub),
    ("mkdir", FsProperty::Stub),
    ("mkdtemp", FsProperty::Stub),
    ("open", FsProperty::Stub),
    ("openFileHandle", FsProperty::Stub),
    ("read", FsProperty::Stub),
    ("readBuffers", FsProperty::Stub),
    ("readdir", FsProperty::Stub),
    ("readFileUtf8", FsProperty::Stub),
    ("readlink", FsProperty::Stub),
    ("realpath", FsProperty::Stub),
    ("rename", FsProperty::Stub),
    ("rmdir", FsProperty::Stub),
    ("rmSync", FsProperty::Stub),
    ("stat", FsProperty::Stub),
    ("statfs", FsProperty::Stub),
    (
        "statFsValues",
        FsProperty::Zeros(BinaryType::Float64Array, 7),
    ),
    (
        "statValues",
        FsProperty::Zeros(BinaryType::Float64Array, 36),
    ),
    ("StatWatcher", FsProperty::Stub),
    ("symlink", FsProperty::Stub),
    ("unlink", FsProperty::Stub),
    ("utimes", FsProperty::Stub),
    ("writeBuffer", FsProperty::Stub),
    ("writeBuffers", FsProperty::Stub),
    ("writeFileUtf8", FsProperty::Stub),
    ("writeString", FsProperty::Stub),
];

fn create_fs<'a>(cx: &mut JsScope<'a>) -> JsResult<JsLocal<'a, JSObject>> {
    let object = cx.heap.create_object_without_prototype().as_seen();
    let object = object.upcast::<JSObject>();
    for &(name, property) in FS_PROPERTIES {
        let value = match property {
            FsProperty::Stub => {
                function(cx, name, generated::Bun__ProcessBindingFs__stub, 1).to_js()
            }
            FsProperty::Number(number) => JSValue::js_number_from_int32(number),
            FsProperty::Zeros(kind, length) => {
                kind.to_js(&[0; 36 * 8][..length * 8], cx.global())?
            }
        };
        object.to_js().put(cx.global(), name, value);
    }
    Ok(object)
}

/// The message names the function by its `name`.
fn not_implemented<'a>(
    cx: &mut JsScope<'a>,
    callee: JsLocal<'a>,
    binding: &str,
) -> JsResult<JSValue> {
    let name = callee.to_js().get(cx.global(), "name")?;
    let name = name
        .unwrap_or(JSValue::UNDEFINED)
        .to_bun_string(cx.global())?;
    Err(cx.global().throw(format_args!(
        "process.binding('{binding}').{name} is not implemented in Bun. If that breaks something, please file an issue and include a reproducible code sample."
    )))
}

pub(crate) fn buffer_stub<'a>(cx: &mut JsScope<'a>, callee: JsLocal<'a>) -> JsResult<JSValue> {
    not_implemented(cx, callee, "buffer")
}

pub(crate) fn fs_stub<'a>(cx: &mut JsScope<'a>, callee: JsLocal<'a>) -> JsResult<JSValue> {
    not_implemented(cx, callee, "fs")
}
