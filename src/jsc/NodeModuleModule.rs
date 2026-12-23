use crate::bindgen::{JsLocal, JsScope};
use crate::node_validators::{invalid_arg_value, is_array_through_proxies};
use crate::{
    ErrorCode, JSGlobalObject, JSObject, JSValue, JsResult, StringBuilder, StringJsc, Strong,
    VirtualMachineRef as VirtualMachine, bun_string_jsc, host_fn,
};
use bun_ast::Loader;
use bun_bundler::options::DEFAULT_LOADERS;
use bun_collections::MapEntry;
use bun_core::{String as BunString, StringView, strings};
use bun_options_types::LoaderExt as _;
use bun_options_types::schema::api;

use crate::node_compile_cache::{
    EnableResult, STATUS_ALREADY_ENABLED, STATUS_DISABLED, STATUS_ENABLED, STATUS_FAILED,
};

// `bun.schema.api.Loader` — bindgen-emitted schema enum.
// Mirrored as a transparent `u8` because the schema enum is *open*
// and the FFI caller may hand us discriminants outside
// the closed Rust `api::Loader` set; transmuting an unknown tag would be UB.
#[repr(transparent)]
#[derive(Copy, Clone, Eq, PartialEq, Debug)]
pub(crate) struct ApiLoader(pub u8);
impl ApiLoader {
    /// `_none = 254`.
    const NONE: Self = Self(api::Loader::_none as u8);

    /// Reconstruct the closed schema enum. Only valid when `self != NONE` is
    /// already established and the C++ caller honoured the `BunLoaderType`
    /// contract (headers-handwritten.h keeps the discriminants in sync).
    fn to_schema(self) -> api::Loader {
        debug_assert_ne!(self, Self::NONE);
        // C++ caller passes a valid `BunLoaderType` discriminant per
        // headers-handwritten.h; `from_raw` maps unknowns to `_none`.
        api::Loader::from_raw(self.0)
    }
}

unsafe extern "C" {
    safe fn Bun__NodeModule__createRequire(
        global: &JSGlobalObject,
        this_value: JSValue,
        filename: &BunString,
    ) -> JSValue;
    safe fn Bun__NodeModule__filenameOfModule(global: &JSGlobalObject, value: JSValue) -> JSValue;
    safe fn Bun__resolveSync(
        global: &JSGlobalObject,
        specifier: JSValue,
        source: JSValue,
        is_esm: bool,
        is_user_require_resolve: bool,
    ) -> JSValue;
    fn Bun__resolveSyncWithPaths(
        global: &JSGlobalObject,
        specifier: JSValue,
        source: JSValue,
        is_esm: bool,
        is_user_require_resolve: bool,
        paths: *const BunString,
        paths_len: usize,
    ) -> JSValue;
    safe fn Bun__Node__Path_joinWTF(lhs: &BunString, rhs: *const u8, len: usize) -> BunString;
}

crate::jsc_abi_extern! {
    safe fn Bun__Bindgen__NodePath__dirnamePosix(global: &JSGlobalObject, path: JSValue) -> JSValue;
    safe fn Bun__Bindgen__NodePath__dirnameWin32(global: &JSGlobalObject, path: JSValue) -> JSValue;
}

/// What `Module.builtinModules` lists, in its order: the names without the `node:` prefix, with
/// Bun's own modules and replacements, so that a bundler which takes the list as `external` leaves
/// them all out.
const BUILTIN_MODULES: &[&str] = &[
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
    "bun:ffi",
    "bun:jsc",
    "bun:sqlite",
    "bun:test",
    "bun",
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
    "node:sqlite",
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
    "timers",
    "timers/promises",
    "tls",
    "trace_events",
    "tty",
    "undici",
    "url",
    "util",
    "util/types",
    "v8",
    "vm",
    "wasi",
    "worker_threads",
    "ws",
    "zlib",
];

/// What `Module.isBuiltin` knows and `Module.builtinModules` does not list. `bun:test/vitest` is in
/// neither.
const UNLISTED_BUILTIN_MODULES: &[&str] = &["bun:wrap", "bun:main", "node:quic", "node:test"];

fn is_listed_builtin(name: &[u8]) -> bool {
    BUILTIN_MODULES
        .iter()
        .chain(UNLISTED_BUILTIN_MODULES)
        .any(|builtin| builtin.as_bytes() == name)
}

/// `Module.builtinModules`, a new array each time.
#[unsafe(no_mangle)]
extern "C" fn Bun__NodeModule__builtinModules(global: &JSGlobalObject) -> JSValue {
    let names: Vec<StringView> = BUILTIN_MODULES
        .iter()
        .map(|name| StringView::ascii(name.as_bytes()))
        .collect();
    host_fn::to_js_host_call(global, || {
        bun_string_jsc::to_js_array(global, StringView::as_strings(&names))
    })
}

/// `Module.isBuiltin`: false for what is not a string.
pub fn is_builtin(name: Option<BunString>) -> bool {
    name.is_some_and(|name| {
        let name = name.to_utf8();
        let name = name.slice();
        is_listed_builtin(name) || name.strip_prefix(b"node:").is_some_and(is_listed_builtin)
    })
}

pub fn wrap<'a>(cx: &mut JsScope<'a>, script: JsLocal<'a>) -> JsResult<JSValue> {
    let global = cx.global();
    let script = script.to_js().to_bun_string(global)?;
    let mut wrapped = StringBuilder::init();
    wrapped.append_latin1(b"(function (exports, require, module, __filename, __dirname) { ");
    wrapped.append_string(&script);
    wrapped.append_latin1(b"\n});");
    wrapped.to_string(global)
}

pub fn create_require<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    filename: Option<JsLocal<'a>>,
) -> JsResult<JSValue> {
    let global = cx.global();
    let Some(argument) = filename else {
        return Err(global
            .err(
                ErrorCode::MISSING_ARGS,
                format_args!("createRequire() requires at least one argument"),
            )
            .throw());
    };
    let argument = argument.to_js();
    let mut path = argument.to_bun_string(global)?;
    if !bun_paths::is_absolute(path.to_utf8().slice()) {
        let file_path = bun_url::whatwg::Parsed::from_string(&path)
            .filter(|url| url.protocol().slice() == b"file")
            .map(|url| url.file_system_path());
        let Some(file_path) = file_path else {
            return Err(invalid_arg_value(
                global,
                b"filename",
                argument,
                b"must be a file URL object, file URL string, or absolute path string",
            ));
        };
        path = file_path;
    }
    let has_trailing_separator = {
        let text = path.to_utf8();
        let last = text.slice().last();
        last == Some(&b'/') || cfg!(windows) && last == Some(&b'\\')
    };
    if has_trailing_separator {
        path = Bun__Node__Path_joinWTF(&path, b"noop.js".as_ptr(), b"noop.js".len());
    }
    host_fn::from_js_host_call(global, || {
        Bun__NodeModule__createRequire(global, this_value.to_js(), &path)
    })
}

/// `object[key]` as an ordinary read, which also finds what is inherited from `Object.prototype`, as
/// [`JSValue::get`] does not. `None` for a property that is missing or `undefined`.
fn property<'a>(
    cx: &mut JsScope<'a>,
    object: JsLocal<'a, JSObject>,
    key: &'static str,
) -> JsResult<Option<JSValue>> {
    let value = object.get_named(cx, key)?.to_js();
    Ok((!value.is_undefined()).then_some(value))
}

/// The name of the file that `parent` stands for: itself if it is a string, else its `filename`, else
/// its `id`, else the empty string.
fn requirer_name<'a>(cx: &mut JsScope<'a>, parent: JsLocal<'a>) -> JsResult<JSValue> {
    let value = parent.to_js();
    if value.is_string_literal() {
        return Ok(value);
    }
    let global = cx.global();
    let filename = host_fn::from_js_host_call_generic(global, || {
        Bun__NodeModule__filenameOfModule(global, value)
    })?;
    if !filename.is_empty() {
        return Ok(filename);
    }
    if let Some(parent) = parent.as_object() {
        for key in ["filename", "id"] {
            if let Some(name) = parent.get_named_if_exists(cx, key)?.map(JsLocal::to_js)
                && name.is_string_literal()
            {
                return Ok(name);
            }
        }
    }
    Ok(JSValue::js_empty_string(cx.global()))
}

/// `Module._resolveFilename(request, parent, isMain, options)`, the one `require` uses.
///
/// Its `unsafe` call hands `folders` to the resolver: it holds `folders.len()` strings and outlives
/// the call.
pub fn resolve_filename<'a>(
    cx: &mut JsScope<'a>,
    request: Option<JsLocal<'a>>,
    parent: Option<JsLocal<'a>>,
    _is_main: Option<JsLocal<'a>>,
    options: Option<JsLocal<'a>>,
) -> JsResult<JSValue> {
    let Some(request) = request else {
        return Err(cx.global().throw_type_error(format_args!(
            "Module._resolveFilename needs 2+ arguments (a string)"
        )));
    };
    let request = request.to_js();
    if request.is_undefined_or_null() {
        return Err(cx
            .global()
            .throw_type_error(format_args!("Module._resolveFilename expects a string")));
    }
    let from = requirer_name(cx, parent.unwrap_or(JsLocal::UNDEFINED))?;
    let paths = match options.and_then(JsLocal::as_object) {
        Some(options) => property(cx, options, "paths")?,
        None => None,
    };
    let global = cx.global();
    let resolved = match paths.filter(|paths| !paths.is_undefined_or_null()) {
        Some(paths) => {
            if !is_array_through_proxies(global, paths)? {
                return Err(global
                    .err(
                        ErrorCode::INVALID_ARG_TYPE,
                        format_args!("options.paths must be an array"),
                    )
                    .throw());
            }
            let mut folders: Vec<BunString> = Vec::new();
            let most_folders = crate::virtual_machine::synthetic_allocation_limit()
                .min((u32::MAX >> 1) as usize)
                / core::mem::size_of::<BunString>();
            paths.try_for_each(global, |folder| {
                let folder = folder.to_bun_string(global)?;
                if folders.len() >= most_folders || folders.try_reserve(1).is_err() {
                    return Err(global.throw_out_of_memory());
                }
                folders.push(folder);
                Ok(())
            })?;
            host_fn::from_js_host_call(global, || unsafe {
                Bun__resolveSyncWithPaths(
                    global,
                    request,
                    from,
                    false,
                    true,
                    folders.as_ptr(),
                    folders.len(),
                )
            })?
        }
        None => host_fn::from_js_host_call(global, || {
            Bun__resolveSync(global, request, from, false, true)
        })?,
    };
    if !resolved.is_string() {
        return Err(global.throw_value(resolved));
    }
    Ok(resolved)
}

fn dirname(global: &JSGlobalObject, path: JSValue) -> JsResult<JSValue> {
    host_fn::from_js_host_call(global, || {
        if cfg!(windows) {
            Bun__Bindgen__NodePath__dirnameWin32(global, path)
        } else {
            Bun__Bindgen__NodePath__dirnamePosix(global, path)
        }
    })
}

/// The folders where `require(request)` looks, from the `paths` and `filename` of the module that
/// asks. With `derives_paths`, a module that has no `paths` gets those of its `filename`.
/// <https://github.com/nodejs/node/blob/40ef9d541ed79470977f90eb445c291b95ab75a0/lib/internal/modules/cjs/loader.js#L895>
fn lookup_paths(
    global: &JSGlobalObject,
    request: &BunString,
    paths: Option<JSValue>,
    filename: Option<JSValue>,
    derives_paths: bool,
) -> JsResult<JSValue> {
    let unit = |index: usize| (index < request.length()).then(|| request.char_at(index));
    let second = unit(1);
    let is_relative = unit(0) == Some(u16::from(b'.'))
        && (second.is_none()
            || second == Some(u16::from(b'.'))
            || second == Some(u16::from(b'/'))
            || cfg!(windows) && second == Some(u16::from(b'\\')));
    if !is_relative {
        return match (paths, filename) {
            (Some(paths), _) => {
                let copy = JSValue::create_empty_array(global, 0)?;
                for index in 0..paths.get_length(global)? as u32 {
                    copy.push(global, paths.get_index(global, index)?)?;
                }
                Ok(copy)
            }
            (None, Some(filename)) if derives_paths => {
                let filename = filename.to_bun_string(global)?;
                bun_string_jsc::to_js_array(
                    global,
                    &crate::resolver_jsc::node_module_paths_list(&filename, true),
                )
            }
            _ => JSValue::create_empty_array(global, 0),
        };
    }
    let folder = match filename {
        Some(filename) => dirname(global, filename)?,
        None => BunString::static_(b".").to_js(global)?,
    };
    JSValue::create_array_from_slice(global, &[folder])
}

pub fn resolve_lookup_paths<'a>(
    cx: &mut JsScope<'a>,
    request: JsLocal<'a>,
    parent: JsLocal<'a>,
) -> JsResult<JSValue> {
    let request = request.to_js().to_bun_string(cx.global())?;
    if crate::module_loader::is_builtin(request.to_utf8().slice()) {
        return Ok(JSValue::NULL);
    }
    let (mut paths, mut filename) = (None, None);
    if let Some(parent) = parent.as_object() {
        paths = property(cx, parent, "paths")?.filter(|value| value.is_array());
        filename = property(cx, parent, "filename")?.filter(|value| value.is_string_literal());
    }
    lookup_paths(cx.global(), &request, paths, filename, false)
}

/// `require.resolve.paths(request)` of the module in `filename`.
#[unsafe(no_mangle)]
extern "C" fn Bun__NodeModule__requireResolvePaths(
    global: &JSGlobalObject,
    request: JSValue,
    filename: JSValue,
) -> JSValue {
    host_fn::to_js_host_call(global, || {
        let request = request.to_bun_string(global)?;
        lookup_paths(global, &request, None, Some(filename), true)
    })
}

/// <https://github.com/nodejs/node/blob/40ef9d541ed79470977f90eb445c291b95ab75a0/lib/internal/modules/cjs/loader.js#L666>
pub fn find_path<'a>(
    cx: &mut JsScope<'a>,
    request: JsLocal<'a>,
    paths: JsLocal<'a>,
) -> JsResult<JSValue> {
    let global = cx.global();
    let request = request.to_js().to_bun_string(global)?;
    let paths = Some(paths.to_js()).filter(|paths| paths.is_array());

    let absolute_request = bun_paths::is_absolute(request.to_utf8().slice());
    if !absolute_request && paths.is_none() {
        return Ok(JSValue::FALSE);
    }

    // for each path
    let found = if let Some(paths) = paths {
        'found: {
            let mut iter = paths.array_iterator(global)?;
            while let Some(path) = iter.next()? {
                let cur_path = BunString::from_js(path, global)?;

                if let Some(found) = find_path_inner(&request, &cur_path, global)? {
                    break 'found Some(found);
                }
            }

            break 'found None;
        }
    } else {
        find_path_inner(&request, &BunString::EMPTY, global)?
    };

    if let Some(str) = found {
        return str.into_js(global);
    }

    Ok(JSValue::FALSE)
}

fn find_path_inner(
    request: &BunString,
    cur_path: &BunString,
    global: &JSGlobalObject,
) -> JsResult<Option<BunString>> {
    Ok(VirtualMachine::resolve_maybe_needs_trailing_slash::<true>(
        global,
        request,
        cur_path,
        None,
        crate::virtual_machine::ResolveMode::RequireResolve,
    )?
    .ok())
}

/// `Module.enableCompileCache`: a folder, or `{ directory, portable }`.
pub fn enable_compile_cache<'a>(
    cx: &mut JsScope<'a>,
    options: Option<JsLocal<'a>>,
) -> JsResult<JSValue> {
    let options = options.unwrap_or(JsLocal::UNDEFINED);
    let mut directory = options.to_js();
    let mut portable = None;
    if let Some(object) = options.as_object()
        && !directory.is_callable()
    {
        directory = property(cx, object, "directory")?.unwrap_or(JSValue::UNDEFINED);
        portable = property(cx, object, "portable")?.map(|value| value.to_boolean());
    }
    let global = cx.global();

    let directory = if directory.is_undefined() {
        None
    } else if directory.is_string_literal() {
        Some(directory.to_bun_string(global)?)
    } else {
        return Err(global
            .err(
                ErrorCode::INVALID_ARG_TYPE,
                format_args!("cacheDir should be a string"),
            )
            .throw());
    };
    let directory = directory.as_ref().map(|directory| directory.to_utf8());

    let (status, message, directory) = match crate::node_compile_cache::enable(
        directory.as_ref().map(|directory| directory.slice()),
        portable,
    ) {
        EnableResult::Failed { message } => (STATUS_FAILED, Some(message), None),
        EnableResult::Enabled { directory } => (STATUS_ENABLED, None, Some(directory)),
        EnableResult::AlreadyEnabled { directory } => (STATUS_ALREADY_ENABLED, None, directory),
        EnableResult::Disabled => (
            STATUS_DISABLED,
            Some(String::from("Disabled by NODE_DISABLE_COMPILE_CACHE")),
            None,
        ),
    };

    let result = JSValue::create_empty_object(global, 3);
    result.put(global, b"status", JSValue::js_number(f64::from(status)));
    if let Some(message) = message.filter(|message| !message.is_empty()) {
        let message = bun_string_jsc::create_utf8_for_js(global, message.as_bytes())?;
        result.put(global, b"message", message);
    }
    if let Some(directory) = directory.filter(|directory| !directory.is_empty()) {
        let directory = bun_string_jsc::create_utf8_for_js(global, &directory)?;
        result.put(global, b"directory", directory);
    }
    Ok(result)
}

pub fn get_compile_cache_dir() -> Option<Vec<u8>> {
    crate::node_compile_cache::get_dir().filter(|directory| !directory.is_empty())
}

pub fn flush_compile_cache() {
    crate::node_compile_cache::flush();
}

pub(crate) fn stat(path: &[u8]) -> i32 {
    // Node passes the path to `uv_fs_stat` as a C string, which ends at the first NUL.
    let path = bun_core::slice_to_nul(path);
    // PERF: `exists_at_type`
    // takes a `&ZStr`, so we copy into a NUL-terminated heap buffer here.
    let zpath = bun_core::ZBox::from_bytes(path);
    match bun_sys::exists_at_type(bun_sys::Fd::cwd(), &zpath) {
        Ok(bun_sys::ExistsAtType::File) => 0, // Returns 0 for files.
        Ok(bun_sys::ExistsAtType::Directory) => 1, // Returns 1 for directories.
        Err(_) => -1, // Returns a negative integer for any other kind of strings.
    }
}

pub enum CustomLoader {
    Loader(Loader),
    Custom(Strong),
}

fn on_require_extension_modify(
    global: &JSGlobalObject,
    str: &[u8],
    loader: ApiLoader,
    value: JSValue,
) {
    let vm = global.bun_vm();
    let is_built_in = DEFAULT_LOADERS.get(str).is_some();

    vm.commonjs_custom_extensions
        .with_mut(|extensions| match extensions.entry_ref(str) {
            MapEntry::Vacant(entry) => {
                if is_built_in {
                    vm.has_mutated_built_in_extensions.update(|n| n + 1);
                }

                entry.insert(if loader != ApiLoader::NONE {
                    CustomLoader::Loader(Loader::from_api(loader.to_schema()))
                } else {
                    CustomLoader::Custom(Strong::create(value, global))
                });
            }
            MapEntry::Occupied(mut entry) if loader != ApiLoader::NONE => {
                // Replacing with a built-in loader: drop any held Strong via assignment.
                *entry.get_mut() = CustomLoader::Loader(Loader::from_api(loader.to_schema()));
            }
            MapEntry::Occupied(mut entry) => match entry.get_mut() {
                CustomLoader::Loader(_) => {
                    *entry.get_mut() = CustomLoader::Custom(Strong::create(value, global));
                }
                CustomLoader::Custom(strong) => strong.set(global, value),
            },
        });

    tell_resolver_the_extensions(vm);
}

fn on_require_extension_modify_non_function(global: &JSGlobalObject, str: &[u8]) {
    let vm = global.bun_vm();
    let is_built_in = DEFAULT_LOADERS.get(str).is_some();

    if let Some(prev) = (vm.commonjs_custom_extensions).with_mut(|it| it.fetch_swap_remove(str)) {
        // `prev.key: Box<[u8]>` — freed on drop.
        if is_built_in {
            vm.has_mutated_built_in_extensions.update(|n| n - 1);
        }
        // `prev.value` drops here, releasing any held `Strong`.
        drop(prev);
    }

    tell_resolver_the_extensions(vm);
}

pub(crate) fn forget_require_extensions(vm: &VirtualMachine) {
    drop(vm.commonjs_custom_extensions.take());
    vm.has_mutated_built_in_extensions.set(0);
    tell_resolver_the_extensions(vm);
}

fn tell_resolver_the_extensions(vm: &VirtualMachine) {
    let extensions = vm.commonjs_custom_extensions.get().keys().into();
    (vm.transpiler).configure(move |t| t.resolver.opts.extra_cjs_extensions = extensions);
}

pub fn find_longest_registered_extension<'a>(
    vm: &'a VirtualMachine,
    filename: &[u8],
) -> Option<&'a CustomLoader> {
    let basename = bun_paths::basename(filename);
    let mut next: usize = 0;
    while let Some(i) = strings::index_of_char_pos(basename, b'.', next) {
        next = i + 1;
        if i == 0 {
            continue;
        }
        let ext = &basename[i..];
        if let Some(value) = vm.commonjs_custom_extensions.get().get(ext) {
            return Some(value);
        }
    }
    None
}

#[unsafe(no_mangle)]
extern "C" fn NodeModuleModule__onRequireExtensionModify(
    global: &JSGlobalObject,
    str: &BunString,
    loader: ApiLoader,
    value: JSValue,
) {
    let str_slice = str.to_utf8();
    on_require_extension_modify(global, str_slice.slice(), loader, value);
}

#[unsafe(no_mangle)]
extern "C" fn NodeModuleModule__onRequireExtensionModifyNonFunction(
    global: &JSGlobalObject,
    str: &BunString,
) {
    let str_slice = str.to_utf8();
    on_require_extension_modify_non_function(global, str_slice.slice());
}
