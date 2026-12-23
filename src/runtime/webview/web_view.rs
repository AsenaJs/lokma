//! `Bun.WebView`: `src/runtime/webview/JSWebView.cpp`, `src/runtime/webview/JSWebViewConstructor.cpp` and
//! `src/runtime/webview/JSWebViewPrototype.cpp`, with the operations of `src/runtime/webview/ChromeBackend.cpp`. The
//! backend of `WebKit` is for macOS only, so there is the one of Chrome.
//!
//! The object holds its pending promises and its callbacks. It is kept from being collected while a promise is pending,
//! as nothing else may hold it: a response finds the view through the transport.
#![forbid(unsafe_code)]

use std::cell::{Cell, RefCell};
use std::rc::Rc;
use std::sync::atomic::Ordering;

use bun_jsc::bindgen::{JsHeap, JsLocal, JsNewTarget, JsScope, JsWrapper};
use bun_jsc::virtual_machine::VirtualMachine;
use bun_jsc::webcore::event_target::{EventTarget, Overrides};
use bun_jsc::{
    ErrorCode, JSGlobalObject, JSPromise, JSValue, JsError, JsRef, JsResult, StringJsc as _,
    WeakDomContext,
};

use super::cdp_json::{self, Command};
use super::chrome_backend::{self, Method, Slot, Spawn, transport};
use super::chrome_process;
use crate::generated_bindgen::web_view::js_WebView as js;

type Object<'a> = JsWrapper<'a, WebViewRef>;

#[derive(Clone, Copy, Default, PartialEq, Eq)]
pub(crate) enum Format {
    #[default]
    Png,
    Jpeg,
    Webp,
}

impl Format {
    /// With the NUL at its end.
    pub(crate) fn mime_type(self) -> &'static [u8] {
        match self {
            Self::Png => b"image/png\0",
            Self::Jpeg => b"image/jpeg\0",
            Self::Webp => b"image/webp\0",
        }
    }

    fn name(self) -> &'static str {
        match self {
            Self::Png => "png",
            Self::Jpeg => "jpeg",
            Self::Webp => "webp",
        }
    }
}

/// How `screenshot()` hands the image over.
#[derive(Clone, Copy, Default, PartialEq, Eq)]
pub(crate) enum Encoding {
    #[default]
    Blob,
    Buffer,
    Base64,
    Shmem,
}

pub struct WebView {
    /// Strong while a promise is pending.
    pub(crate) this_value: JsRef,
    pub(crate) id: u32,
    width: Cell<u32>,
    height: Cell<u32>,
    pub(crate) closed: Cell<bool>,
    pub(crate) url: RefCell<Vec<u8>>,
    pub(crate) title: RefCell<Vec<u8>>,
    pub(crate) loading: Cell<bool>,
    /// Of the DevTools protocol. Both are empty until the first `navigate()` has attached.
    pub(crate) session: RefCell<Vec<u8>>,
    pub(crate) target: RefCell<Vec<u8>>,
    /// What the first `navigate()` goes to, once it has attached.
    pub(crate) pending_url: RefCell<Vec<u16>>,
    /// The button, the modifiers and the count of a `click(selector)`, for when the element is found.
    pub(crate) selector_click: Cell<(u8, u8, u8)>,
    pub(crate) history_delta: Cell<i8>,
    pub(crate) screenshot_format: Cell<Format>,
    pub(crate) screenshot_encoding: Cell<Encoding>,
    pub(crate) console_is_global: Cell<bool>,
    pending_count: Cell<u32>,
}

/// What the JavaScript object holds.
pub struct WebViewRef(Rc<WebView>);

impl core::ops::Deref for WebViewRef {
    type Target = WebView;
    #[inline]
    fn deref(&self) -> &WebView {
        &self.0
    }
}

/// The object is collected. The tab of the browser stays: nothing can be sent from here.
impl Drop for WebViewRef {
    fn drop(&mut self) {
        transport().forget(&self.0);
    }
}

/// What `new Bun.WebView(options)` reads, before anything is made.
struct Options {
    width: u32,
    height: u32,
    is_webkit: bool,
    spawn: Spawn,
    socket_url: Vec<u8>,
    skip_auto_detect: bool,
    url: Vec<u16>,
    console_is_global: bool,
    console: Option<JSValue>,
}

fn thrown(global: &JSGlobalObject, code: ErrorCode, message: &str) -> JsError {
    global.err(code, format_args!("{message}")).throw()
}

fn invalid_state(global: &JSGlobalObject, message: &str) -> JsError {
    global
        .err(ErrorCode::INVALID_STATE, format_args!("Invalid state: {message}"))
        .throw()
}

/// "The argument 'name' reason. Received value"
fn invalid_value(global: &JSGlobalObject, name: &str, value: JSValue, reason: &str) -> JsError {
    match JSGlobalObject::inspect_for_error_message(global, value) {
        Ok(received) => global
            .err(
                ErrorCode::INVALID_ARG_VALUE,
                format_args!("The argument '{name}' {reason}. Received {received}"),
            )
            .throw(),
        Err(error) => error,
    }
}

fn out_of_range(global: &JSGlobalObject, name: &str, min: i64, max: i64, value: f64) -> JsError {
    global.throw_range_error(
        value,
        bun_core::fmt::OutOfRangeOptions {
            field_name: name.as_bytes(),
            min,
            max,
            ..Default::default()
        },
    )
}

fn check_size(global: &JSGlobalObject, width: u32, height: u32) -> JsResult<()> {
    for (name, value) in [("width", width), ("height", height)] {
        if value == 0 || value > 16384 {
            return Err(out_of_range(global, name, 1, 16384, f64::from(value)));
        }
    }
    Ok(())
}

fn utf8(global: &JSGlobalObject, value: JSValue) -> JsResult<Vec<u8>> {
    let text = value.to_bun_string(global)?;
    Ok(text.to_utf8().slice().to_vec())
}

fn utf16(global: &JSGlobalObject, value: JSValue) -> JsResult<Vec<u16>> {
    let text = value.to_bun_string(global)?;
    Ok(if text.is_utf16() {
        text.utf16().to_vec()
    } else {
        text.latin1().iter().map(|&byte| u16::from(byte)).collect()
    })
}

/// The `name` argument of a method, which is a string.
fn string_argument(global: &JSGlobalObject, name: &str, value: JSValue) -> JsResult<Vec<u16>> {
    if !value.is_string_literal() {
        return Err(global.throw_invalid_argument_type_value(name, "string", value));
    }
    utf16(global, value)
}

/// A member of `options` which is one of `"inherit"` and `"ignore"`: whether it is the former.
fn read_stdio(global: &JSGlobalObject, backend: JSValue, key: &str) -> JsResult<bool> {
    let Some(value) = backend.get(global, key)? else {
        return Ok(false);
    };
    let message = format!("backend.{key} must be \"inherit\" or \"ignore\"");
    if !value.is_string_literal() {
        return Err(thrown(global, ErrorCode::INVALID_ARG_TYPE, &message));
    }
    match &utf8(global, value)?[..] {
        b"inherit" => Ok(true),
        b"ignore" => Ok(false),
        _ => Err(thrown(global, ErrorCode::INVALID_ARG_VALUE, &message)),
    }
}

fn read_backend_type(global: &JSGlobalObject, value: JSValue) -> JsResult<bool> {
    match &utf8(global, value)?[..] {
        b"chrome" => Ok(false),
        b"webkit" => Ok(true),
        _ => Err(thrown(
            global,
            ErrorCode::INVALID_ARG_VALUE,
            "backend.type must be \"webkit\" or \"chrome\"",
        )),
    }
}

impl Options {
    fn read_backend(&mut self, global: &JSGlobalObject, backend: JSValue) -> JsResult<()> {
        if backend.is_string_literal() {
            self.is_webkit = read_backend_type(global, backend)?;
            return Ok(());
        }
        if !backend.is_object() {
            return Ok(());
        }
        let Some(kind) = backend.get(global, "type")?.filter(|it| it.is_string_literal()) else {
            return Err(thrown(
                global,
                ErrorCode::INVALID_ARG_TYPE,
                "backend.type must be a string",
            ));
        };
        self.is_webkit = read_backend_type(global, kind)?;

        if let Some(path) = backend.get(global, "path")? {
            if !path.is_string_literal() {
                return Err(thrown(
                    global,
                    ErrorCode::INVALID_ARG_TYPE,
                    "backend.path must be a string",
                ));
            }
            self.spawn.path = utf8(global, path)?;
        }

        match backend.get(global, "url")? {
            Some(url) if url.is_string_literal() => {
                if self.is_webkit {
                    return Err(thrown(
                        global,
                        ErrorCode::INVALID_ARG_VALUE,
                        "backend.url requires type: \"chrome\"",
                    ));
                }
                self.socket_url = utf8(global, url)?;
                if !self.socket_url.starts_with(b"ws://") && !self.socket_url.starts_with(b"wss://")
                {
                    return Err(thrown(
                        global,
                        ErrorCode::INVALID_ARG_VALUE,
                        "backend.url must be a ws:// URL (read DevToolsActivePort from Chrome's profile dir, or omit url to auto-detect)",
                    ));
                }
            }
            Some(url) if url == JSValue::FALSE => self.skip_auto_detect = true,
            Some(_) => {
                return Err(thrown(
                    global,
                    ErrorCode::INVALID_ARG_TYPE,
                    "backend.url must be a ws:// string or false",
                ));
            }
            None => {}
        }

        if let Some(argv) = backend.get(global, "argv")? {
            if !argv.is_array() {
                return Err(thrown(
                    global,
                    ErrorCode::INVALID_ARG_TYPE,
                    "backend.argv must be an array of strings",
                ));
            }
            let length = u32::try_from(argv.get_length(global)?).unwrap_or(u32::MAX);
            for index in 0..length {
                let item = argv.get_index(global, index)?;
                if !item.is_string_literal() {
                    return Err(thrown(
                        global,
                        ErrorCode::INVALID_ARG_TYPE,
                        "backend.argv entries must be strings",
                    ));
                }
                self.spawn.argv.push(utf8(global, item)?);
            }
        }

        if !self.socket_url.is_empty() && (!self.spawn.path.is_empty() || !self.spawn.argv.is_empty())
        {
            return Err(thrown(
                global,
                ErrorCode::INVALID_ARG_VALUE,
                "backend.url (connect mode) cannot be combined with backend.path or backend.argv (spawn mode)",
            ));
        }

        self.spawn.stdout_inherit = read_stdio(global, backend, "stdout")?;
        self.spawn.stderr_inherit = read_stdio(global, backend, "stderr")?;
        Ok(())
    }

    fn read(global: &JSGlobalObject, options: JSValue) -> JsResult<Self> {
        let mut read = Self {
            width: 800,
            height: 600,
            is_webkit: false,
            spawn: Spawn::default(),
            socket_url: Vec::new(),
            skip_auto_detect: false,
            url: Vec::new(),
            console_is_global: false,
            console: None,
        };
        if !options.is_object() {
            return Ok(read);
        }
        if let Some(width) = options.get(global, "width")?.filter(|it| it.is_number()) {
            read.width = width.to_int32() as u32;
        }
        if let Some(height) = options.get(global, "height")?.filter(|it| it.is_number()) {
            read.height = height.to_int32() as u32;
        }
        if options.get(global, "headless")? == Some(JSValue::FALSE) {
            return Err(thrown(
                global,
                ErrorCode::METHOD_NOT_IMPLEMENTED,
                "headless: false is not yet implemented",
            ));
        }
        if let Some(backend) = options.get(global, "backend")? {
            read.read_backend(global, backend)?;
        }
        if let Some(url) = options.get(global, "url")? {
            if !url.is_string_literal() {
                return Err(thrown(global, ErrorCode::INVALID_ARG_TYPE, "url must be a string"));
            }
            read.url = utf16(global, url)?;
        }
        if let Some(console) = options.get(global, "console")? {
            let of_global = global.to_js_value().get(global, "console")?;
            if of_global == Some(console) {
                read.console_is_global = true;
            } else if console.is_callable() {
                read.console = Some(console);
            } else {
                return Err(thrown(
                    global,
                    ErrorCode::INVALID_ARG_TYPE,
                    "console must be globalThis.console or a function",
                ));
            }
        }
        if let Some(store) = options.get(global, "dataStore")? {
            if store.is_object() {
                let Some(directory) = store
                    .get(global, "directory")?
                    .filter(|it| it.is_string_literal())
                else {
                    return Err(thrown(
                        global,
                        ErrorCode::INVALID_ARG_TYPE,
                        "dataStore.directory must be a string",
                    ));
                };
                read.spawn.user_data_dir = utf8(global, directory)?;
            } else if store.is_string_literal() && utf8(global, store)? != b"ephemeral" {
                return Err(thrown(
                    global,
                    ErrorCode::INVALID_ARG_VALUE,
                    "dataStore must be \"ephemeral\" or { directory: string }",
                ));
            }
        }
        Ok(read)
    }

    /// The transport is one per process, and the first view decides it: a `ws://` URL connects to it; a path, arguments
    /// or `url: false` spawn; else a running Chrome that `DevToolsActivePort` names is connected to, or one is spawned.
    fn open_transport(&self, cx: &mut JsScope<'_>) -> bool {
        let transport = transport();
        if !self.socket_url.is_empty() {
            let url = bun_core::String::clone_utf8(&self.socket_url);
            return transport.ensure_connected(cx, &url, None);
        }
        if self.skip_auto_detect || !self.spawn.path.is_empty() || !self.spawn.argv.is_empty() {
            return transport.ensure_spawned(cx, &self.spawn);
        }
        let mut found = Vec::new();
        if chrome_process::read_dev_tools_active_port(&mut found).is_none() {
            return transport.ensure_spawned(cx, &self.spawn);
        }
        let url = bun_core::String::clone_utf8(&found);
        transport.ensure_connected(cx, &url, Some(self.spawn.clone()))
    }
}

/// `this` of a method that works on an open view.
fn open_view<'a>(
    this: JsLocal<'a>,
    cx: &mut JsScope<'a>,
    method: &str,
) -> JsResult<Object<'a>> {
    let global = cx.global();
    let Some(object) = this.as_wrapper::<WebViewRef>() else {
        return Err(thrown(
            global,
            ErrorCode::INVALID_THIS,
            "Value of \"this\" must be of type WebView",
        ));
    };
    if object.payload_guard().closed.get() {
        return Err(invalid_state(global, &format!("WebView.{method}: view is closed")));
    }
    Ok(object)
}

fn pending(slot: Slot, object: JSValue) -> Option<JSValue> {
    match slot {
        Slot::Navigate => js::pending_navigate_get_cached(object),
        Slot::Evaluate => js::pending_eval_get_cached(object),
        Slot::Screenshot => js::pending_screenshot_get_cached(object),
        Slot::Misc => js::pending_misc_get_cached(object),
        Slot::Cdp => js::pending_cdp_get_cached(object),
    }
}

fn set_pending(slot: Slot, object: JSValue, global: &JSGlobalObject, promise: JSValue) {
    match slot {
        Slot::Navigate => js::pending_navigate_set_cached(object, global, promise),
        Slot::Evaluate => js::pending_eval_set_cached(object, global, promise),
        Slot::Screenshot => js::pending_screenshot_set_cached(object, global, promise),
        Slot::Misc => js::pending_misc_set_cached(object, global, promise),
        Slot::Cdp => js::pending_cdp_set_cached(object, global, promise),
    }
}

fn check_slot(object: Object<'_>, global: &JSGlobalObject, slot: Slot) -> JsResult<()> {
    if pending(slot, object.to_js()).is_none() {
        return Ok(());
    }
    let what = match slot {
        Slot::Navigate => "a navigation",
        Slot::Evaluate => "an evaluate()",
        Slot::Screenshot => "a screenshot()",
        Slot::Misc => "a simple operation",
        Slot::Cdp => "a cdp()",
    };
    Err(invalid_state(global, &format!("{what} is already pending")))
}

/// Stores a new promise in `slot` and sends `command`, whose response settles it.
fn operate<'a>(
    object: Object<'a>,
    cx: &mut JsScope<'a>,
    slot: Slot,
    method: Method,
    id: u32,
    command: Command,
) -> JsResult<JsLocal<'a>> {
    let transport = transport();
    let view = object.payload_guard();
    let global = cx.global();
    let promise = JSPromise::create(global).to_js();
    if transport.is_unavailable() {
        let error = chrome_backend::error(global, "Chrome connection is not available");
        if let Some(it) = promise.as_promise() {
            it.reject(global, Ok(error))?;
        }
        return Ok(JsLocal::new(&cx.heap, promise));
    }
    view.pending_count.set(view.pending_count.get() + 1);
    view.this_value.upgrade(global);
    set_pending(slot, object.to_js(), global, promise);
    transport.expect(id, method, slot, view.id);
    transport.send(cx, id, command);
    transport.update_keep_alive();
    Ok(JsLocal::new(&cx.heap, promise))
}

/// The command of the only, or the first, step of an operation of the page.
fn page_command(view: &WebView, id: u32, method: &str) -> Command {
    Command::new(id, method, &view.session.borrow())
}

fn navigate_to<'a>(
    object: Object<'a>,
    cx: &mut JsScope<'a>,
    url: Vec<u16>,
) -> JsResult<JsLocal<'a>> {
    let view = object.payload_guard();
    let id = transport().next_id();
    let (method, command) = if view.session.borrow().is_empty() {
        // `newWindow` is what makes Chrome take `width` and `height`.
        let command = Command::new(id, "Target.createTarget", b"")
            .str("url", "about:blank")
            .boolean("newWindow", true)
            .int("width", i64::from(view.width.get()))
            .int("height", i64::from(view.height.get()));
        *view.pending_url.borrow_mut() = url;
        (Method::TargetCreateTarget, command)
    } else {
        let command = page_command(&view, id, "Page.navigate").text("url", &url);
        (Method::PageNavigate, command)
    };
    let promise = operate(object, cx, Slot::Navigate, method, id, command)?;
    if pending(Slot::Navigate, object.to_js()).is_some() {
        view.loading.set(true);
    }
    Ok(promise)
}

/// The bits of the DevTools protocol: Alt 1, Control 2, Meta 4, Shift 8.
fn read_modifiers(global: &JSGlobalObject, value: Option<JSValue>) -> JsResult<u8> {
    let Some(array) = value.filter(|it| it.is_array()) else {
        return Ok(0);
    };
    let mut modifiers = 0;
    let length = u32::try_from(array.get_length(global)?).unwrap_or(u32::MAX);
    for index in 0..length {
        let item = array.get_index(global, index)?;
        modifiers |= match &utf8(global, item)?[..] {
            b"Alt" | b"alt" | b"Option" | b"option" => 1,
            b"Control" | b"Ctrl" | b"ctrl" | b"control" => 2,
            b"Meta" | b"meta" | b"Cmd" | b"cmd" | b"Command" | b"command" => 4,
            b"Shift" | b"shift" => 8,
            _ => 0,
        };
    }
    Ok(modifiers)
}

/// `timeout`, in milliseconds. 30 seconds if `options` names no number.
fn read_timeout(global: &JSGlobalObject, options: JSValue) -> JsResult<u32> {
    Ok(match options.get(global, "timeout")?.filter(|it| it.is_number()) {
        Some(timeout) => timeout.as_number().max(0.0) as u32,
        None => 30_000,
    })
}

#[derive(Clone, Copy)]
struct Click {
    button: u8,
    modifiers: u8,
    count: u8,
    timeout: u32,
}

impl Click {
    fn read(global: &JSGlobalObject, options: JSValue) -> JsResult<Self> {
        let mut click = Self {
            button: 0,
            modifiers: 0,
            count: 1,
            timeout: 30_000,
        };
        if !options.is_object() {
            return Ok(click);
        }
        if let Some(button) = options
            .get(global, "button")?
            .filter(|it| it.is_string_literal())
        {
            click.button = match &utf8(global, button)?[..] {
                b"right" => 1,
                b"middle" => 2,
                _ => 0,
            };
        }
        click.modifiers = read_modifiers(global, options.get(global, "modifiers")?)?;
        if let Some(count) = options
            .get(global, "clickCount")?
            .filter(|it| it.is_number())
        {
            click.count = count.to_int32().clamp(1, 3) as u8;
        }
        click.timeout = read_timeout(global, options)?;
        Ok(click)
    }
}

/// Resolves with the center of the element once it can be clicked: it is attached, has a size, is in the viewport, has
/// not moved for two frames and nothing is over it. The same test as that of `WebKit` in Bun.
const ACTIONABLE: &str = r#"(async (sel, timeout) => {
const deadline = performance.now() + timeout;
let last;
document.querySelector(sel);
for (;;) {
  await new Promise(f => requestAnimationFrame(f));
  const el = document.querySelector(sel);
  if (el) {
    const r = el.getBoundingClientRect();
    const cx = r.left + r.width / 2, cy = r.top + r.height / 2;
    if (r.width > 0 && r.height > 0 && cx >= 0 && cy >= 0 && cx < innerWidth && cy < innerHeight) {
      const held = [];
      for (let e = el; e; e = e.parentElement)
        for (const a of e.getAnimations()) if (a.pending && a.timeline?.currentTime != null) held.push([a, a.currentTime]);
      if (last && last.l === r.left && last.t === r.top && last.w === r.width && last.h === r.height && !last.held.some(([a, t]) => a.playState === "running" && a.currentTime === t)) {
        const hit = document.elementFromPoint(cx, cy);
        if (hit === el || el.contains(hit)) return [cx, cy];
      }
      last = { l: r.left, t: r.top, w: r.width, h: r.height, held };
    } else last = undefined;
  } else last = undefined;
  if (performance.now() > deadline) throw "timeout waiting for '" + sel + "' to be actionable";
}
})"#;

const SCROLL_TO: &str = r#"(async (sel, timeout, block) => {
const deadline = performance.now() + timeout;
for (;;) {
  const el = document.querySelector(sel);
  if (el) { el.scrollIntoView({ block, behavior: 'instant' }); return; }
  if (performance.now() > deadline) throw "timeout waiting for '" + sel + "'";
  await new Promise(f => requestAnimationFrame(f));
}
})"#;

fn evaluation(view: &WebView, id: u32, expression: &[u16]) -> Command {
    page_command(view, id, "Runtime.evaluate")
        .text("expression", expression)
        .boolean("returnByValue", true)
        .boolean("awaitPromise", true)
}

/// `function(selector, rest)`
fn call_on_selector(function: &str, selector: &[u16], rest: &str) -> Vec<u16> {
    let mut expression: Vec<u16> = function.encode_utf16().collect();
    expression.push(u16::from(b'('));
    let mut quoted = Vec::new();
    cdp_json::quote(&mut quoted, selector.iter().copied());
    expression.extend(String::from_utf8_lossy(&quoted).encode_utf16());
    expression.push(u16::from(b','));
    expression.extend(rest.encode_utf16());
    expression.push(u16::from(b')'));
    expression
}

/// The key, the key code of Windows and the text that it types, of a key that has a name.
fn named_key(name: &[u8]) -> Option<(&'static str, i64, &'static str)> {
    Some(match name {
        b"Enter" => ("Enter", 13, "\r"),
        b"Tab" => ("Tab", 9, "\t"),
        b"Space" => (" ", 32, " "),
        b"Backspace" => ("Backspace", 8, ""),
        b"Delete" => ("Delete", 46, ""),
        b"Escape" => ("Escape", 27, ""),
        b"ArrowLeft" => ("ArrowLeft", 37, ""),
        b"ArrowRight" => ("ArrowRight", 39, ""),
        b"ArrowUp" => ("ArrowUp", 38, ""),
        b"ArrowDown" => ("ArrowDown", 40, ""),
        b"Home" => ("Home", 36, ""),
        b"End" => ("End", 35, ""),
        b"PageUp" => ("PageUp", 33, ""),
        b"PageDown" => ("PageDown", 34, ""),
        _ => return None,
    })
}

fn js_text<'a>(cx: &mut JsScope<'a>, text: &[u8]) -> JsResult<JsLocal<'a>> {
    let value = bun_core::String::clone_utf8(text).to_js(cx.global())?;
    Ok(JsLocal::new(&cx.heap, value))
}

impl WebView {
    pub(crate) fn constructor<'a>(
        cx: &mut JsScope<'a>,
        new_target: JsNewTarget<'a, WebViewRef>,
        options: JsLocal<'a>,
    ) -> JsResult<Object<'a>> {
        let options = Options::read(cx.global(), options.to_js())?;
        check_size(cx.global(), options.width, options.height)?;
        let structure = new_target.structure(cx)?;
        if options.is_webkit {
            return Err(thrown(
                cx.global(),
                ErrorCode::METHOD_NOT_IMPLEMENTED,
                "Bun.WebView with backend \"webkit\" is only available on macOS; use backend: \"chrome\"",
            ));
        }
        if !VirtualMachine::get().is_main_thread.get() {
            return Err(thrown(
                cx.global(),
                ErrorCode::INVALID_STATE,
                "Bun.WebView with backend \"chrome\" is only available on the main thread",
            ));
        }
        bun_analytics::features::webview_chrome.fetch_add(1, Ordering::Relaxed);
        if !options.open_transport(cx) {
            let message = if options.socket_url.is_empty() {
                "Failed to spawn Chrome (set BUN_CHROME_PATH, backend.path, or install Chrome/Chromium)"
            } else {
                "Failed to connect to Chrome (check backend.url is a valid ws:// debugger endpoint)"
            };
            return Err(thrown(cx.global(), ErrorCode::DLOPEN_FAILED, message));
        }

        let transport = transport();
        let view = Rc::new(WebView {
            this_value: JsRef::empty(),
            id: transport.next_view_id(),
            width: Cell::new(options.width),
            height: Cell::new(options.height),
            closed: Cell::new(false),
            url: RefCell::default(),
            title: RefCell::default(),
            loading: Cell::new(false),
            session: RefCell::default(),
            target: RefCell::default(),
            pending_url: RefCell::default(),
            selector_click: Cell::new((0, 0, 1)),
            history_delta: Cell::new(0),
            screenshot_format: Cell::default(),
            screenshot_encoding: Cell::default(),
            console_is_global: Cell::new(options.console_is_global),
            pending_count: Cell::new(0),
        });
        let target = EventTarget::new(WeakDomContext::current(&cx.heap), &Overrides::NONE);
        let object = structure.create(&cx.heap, (target, WebViewRef(Rc::clone(&view))));
        object.set_js_ref_weak();
        transport.register(view);
        if let Some(console) = options.console {
            js::on_console_set_cached(object.to_js(), cx.global(), console);
        }
        // No code of the user holds this promise, so a rejection of it is handled.
        if !options.url.is_empty() {
            let promise = navigate_to(object, cx, options.url)?;
            if let Some(promise) = promise.to_js().as_promise() {
                promise.set_handled();
            }
        }
        Ok(object)
    }

    /// Kills the browsers. What waits for them hears of it in a later turn of the event loop.
    pub(crate) fn close_all() {
        super::host_process::Bun__WebView__closeAllForTermination();
    }

    fn object<'a>(&self, heap: &JsHeap<'a>) -> Option<Object<'a>> {
        JsLocal::new(heap, self.this_value.try_get()?).as_wrapper()
    }

    /// Settles the promise of `slot`, if there is one. `handled`: a caller that awaits it gets the error all the same,
    /// and one that nobody holds is no unhandled rejection.
    fn finish(
        &self,
        cx: &mut JsScope<'_>,
        slot: Slot,
        outcome: Result<JSValue, JSValue>,
        handled: bool,
    ) -> JsResult<()> {
        let Some(object) = self.object(&cx.heap) else {
            return Ok(());
        };
        let object = object.to_js();
        let Some(promise) = pending(slot, object) else {
            return Ok(());
        };
        let global = cx.global();
        set_pending(slot, object, global, JSValue::ZERO);
        self.pending_count.set(self.pending_count.get() - 1);
        if self.pending_count.get() == 0 {
            self.this_value.downgrade();
        }
        let Some(promise) = promise.as_promise() else {
            return Ok(());
        };
        match outcome {
            Ok(value) => promise.resolve(global, value),
            Err(error) => {
                if handled {
                    promise.set_handled();
                }
                promise.reject(global, Ok(error))
            }
        }
    }

    pub(crate) fn settle(
        &self,
        cx: &mut JsScope<'_>,
        slot: Slot,
        outcome: Result<JSValue, JSValue>,
    ) -> JsResult<()> {
        self.finish(cx, slot, outcome, false)
    }

    /// Rejects what is pending. From the slots and not from the table of the responses: a navigation that Chrome has
    /// answered waits for `Page.loadEventFired` and is only in its slot.
    pub(crate) fn reject_all(&self, cx: &mut JsScope<'_>, error: JSValue, handled: bool) {
        self.loading.set(false);
        for slot in Slot::ALL {
            // Only a termination of the script fails here.
            let _ = self.finish(cx, slot, Err(error), handled);
        }
    }

    pub(crate) fn call_on_navigated(&self, cx: &mut JsScope<'_>) -> JsResult<()> {
        let Some(object) = self.object(&cx.heap) else {
            return Ok(());
        };
        if let Some(callback) = js::on_navigated_get_cached(object.to_js()) {
            let global = cx.global();
            let url = bun_core::String::clone_utf8(&self.url.borrow()).to_js(global)?;
            let arguments = [url, JSValue::UNDEFINED];
            global.bun_vm().event_loop().run_callback(
                bun_jsc::ContextId::NONE,
                callback,
                global,
                JSValue::UNDEFINED,
                &arguments,
            );
        }
        Ok(())
    }

    pub(crate) fn call_on_navigation_failed(&self, cx: &mut JsScope<'_>, error: JSValue) {
        let Some(object) = self.object(&cx.heap) else {
            return;
        };
        if let Some(callback) = js::on_navigation_failed_get_cached(object.to_js()) {
            let global = cx.global();
            let arguments = [error, JSValue::UNDEFINED];
            global.bun_vm().event_loop().run_callback(
                bun_jsc::ContextId::NONE,
                callback,
                global,
                JSValue::UNDEFINED,
                &arguments,
            );
        }
    }

    /// The function that was given as `console`.
    pub(crate) fn on_console(&self, cx: &mut JsScope<'_>) -> Option<JSValue> {
        js::on_console_get_cached(self.object(&cx.heap)?.to_js())
    }

    pub(crate) fn has_listeners(&self, cx: &mut JsScope<'_>, name: &str) -> JsResult<bool> {
        let Some(object) = self.object(&cx.heap) else {
            return Ok(false);
        };
        let name = js_text(cx, name.as_bytes())?;
        let answer = object.base().payload_guard().has_listeners_for(cx, name)?;
        Ok(answer.to_js() == JSValue::TRUE)
    }

    /// An event of the page, for what `addEventListener` was given.
    pub(crate) fn fire(&self, cx: &mut JsScope<'_>, name: &str, data: JSValue) -> JsResult<()> {
        let Some(object) = self.object(&cx.heap) else {
            return Ok(());
        };
        let name = js_text(cx, name.as_bytes())?;
        let data = JsLocal::new(&cx.heap, data);
        let base = object.base();
        base.payload_guard()
            .fire_message_event(base, cx, name, data)
            .map_err(|error| bun_jsc::bindgen::IntoError::into_thrown(error, &cx.heap))
    }

    pub(crate) fn navigate<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        url: JsLocal<'a>,
    ) -> JsResult<JsLocal<'a>> {
        let object = open_view(this, cx, "navigate")?;
        let url = string_argument(cx.global(), "url", url.to_js())?;
        check_slot(object, cx.global(), Slot::Navigate)?;
        navigate_to(object, cx, url)
    }

    pub(crate) fn evaluate<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        script: JsLocal<'a>,
    ) -> JsResult<JsLocal<'a>> {
        let object = open_view(this, cx, "evaluate")?;
        let script = string_argument(cx.global(), "script", script.to_js())?;
        check_slot(object, cx.global(), Slot::Evaluate)?;
        let mut expression: Vec<u16> = "(async()=>{return await (".encode_utf16().collect();
        expression.extend(script);
        expression.extend(")})()".encode_utf16());
        let id = transport().next_id();
        let command = evaluation(&object.payload_guard(), id, &expression);
        operate(object, cx, Slot::Evaluate, Method::RuntimeEvaluate, id, command)
    }

    pub(crate) fn screenshot<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JsLocal<'a>> {
        let object = open_view(this, cx, "screenshot")?;
        let global = cx.global();
        let options = options.to_js();
        let mut format = Format::Png;
        let mut encoding = Encoding::Blob;
        let mut quality = 80.0;
        if options.is_object() {
            if let Some(value) = options.get(global, "format")? {
                if !value.is_string_literal() {
                    return Err(thrown(global, ErrorCode::INVALID_ARG_TYPE, "format must be a string"));
                }
                format = match &utf8(global, value)?[..] {
                    b"png" => Format::Png,
                    b"jpeg" => Format::Jpeg,
                    b"webp" => Format::Webp,
                    _ => {
                        return Err(thrown(
                            global,
                            ErrorCode::INVALID_ARG_VALUE,
                            "format must be \"png\", \"jpeg\", or \"webp\"",
                        ));
                    }
                };
            }
            if let Some(value) = options.get(global, "quality")? {
                if !value.is_number() {
                    return Err(thrown(global, ErrorCode::INVALID_ARG_TYPE, "quality must be a number"));
                }
                quality = value.as_number();
                if !quality.is_finite() || !(0.0..=100.0).contains(&quality) {
                    return Err(out_of_range(global, "quality", 0, 100, quality));
                }
            }
            if let Some(value) = options.get(global, "encoding")? {
                if !value.is_string_literal() {
                    return Err(thrown(global, ErrorCode::INVALID_ARG_TYPE, "encoding must be a string"));
                }
                encoding = match &utf8(global, value)?[..] {
                    b"blob" => Encoding::Blob,
                    b"buffer" => Encoding::Buffer,
                    b"base64" => Encoding::Base64,
                    b"shmem" => Encoding::Shmem,
                    _ => {
                        return Err(thrown(
                            global,
                            ErrorCode::INVALID_ARG_VALUE,
                            "encoding must be \"blob\", \"buffer\", \"base64\", or \"shmem\"",
                        ));
                    }
                };
            }
        }
        // A getter of `options` can have closed the view.
        check_slot(object, global, Slot::Screenshot)?;
        let view = object.payload_guard();
        if view.closed.get() {
            return Err(thrown(global, ErrorCode::INVALID_STATE, "WebView is closed"));
        }
        view.screenshot_format.set(format);
        view.screenshot_encoding.set(encoding);
        let id = transport().next_id();
        let command = page_command(&view, id, "Page.captureScreenshot")
            .str("format", format.name())
            .int("quality", quality as i64);
        operate(object, cx, Slot::Screenshot, Method::PageCaptureScreenshot, id, command)
    }

    pub(crate) fn cdp<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        method: JsLocal<'a>,
        params: JsLocal<'a>,
    ) -> JsResult<JsLocal<'a>> {
        let object = open_view(this, cx, "cdp")?;
        let global = cx.global();
        let view = object.payload_guard();
        if view.session.borrow().is_empty() {
            return Err(invalid_state(global, "WebView.cdp(): no session - await navigate() first"));
        }
        let method = string_argument(global, "method", method.to_js())?;
        let params = params.to_js();
        let params = if params.is_undefined_or_null() {
            b"{}".to_vec()
        } else {
            let json = params.json_stringify(global, 0)?;
            let json = json.to_utf8().slice().to_vec();
            if json.first() != Some(&b'{') {
                return Err(thrown(
                    global,
                    ErrorCode::INVALID_ARG_TYPE,
                    "params must be a JSON-serializable object",
                ));
            }
            json
        };
        // A `toJSON` of `params` can have closed the view.
        if view.closed.get() {
            return Err(thrown(global, ErrorCode::INVALID_STATE, "WebView is closed"));
        }
        check_slot(object, global, Slot::Cdp)?;
        let id = transport().next_id();
        let command = Command::raw(id, &method, &view.session.borrow(), &params);
        operate(object, cx, Slot::Cdp, Method::UserRaw, id, command)
    }

    /// `click(selector, options)` and `click(x, y, options)`
    pub(crate) fn click<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        first: JsLocal<'a>,
        second: JsLocal<'a>,
        third: JsLocal<'a>,
    ) -> JsResult<JsLocal<'a>> {
        let object = open_view(this, cx, "click")?;
        let global = cx.global();
        let first = first.to_js();
        if first.is_string_literal() {
            let selector = utf16(global, first)?;
            if selector.is_empty() {
                return Err(invalid_value(global, "selector", first, "must not be empty"));
            }
            let click = Click::read(global, second.to_js())?;
            check_slot(object, global, Slot::Misc)?;
            let view = object.payload_guard();
            view.selector_click
                .set((click.button, click.modifiers, click.count));
            let expression = call_on_selector(ACTIONABLE, &selector, &click.timeout.to_string());
            let id = transport().next_id();
            let command = evaluation(&view, id, &expression);
            return operate(object, cx, Slot::Misc, Method::ClickSelectorEval, id, command);
        }
        let x = first.to_number(global)?;
        let y = second.to_js().to_number(global)?;
        let click = Click::read(global, third.to_js())?;
        check_slot(object, global, Slot::Misc)?;
        // The position of an event of the page has the precision of a float.
        let point = (f64::from(x as f32), f64::from(y as f32));
        let session = object.payload_guard().session.borrow().clone();
        let transport = transport();
        let id = transport.next_id();
        let pressed = chrome_backend::mouse_event(
            id,
            &session,
            "mousePressed",
            point,
            click.button,
            click.count,
            click.modifiers,
        );
        transport.send(cx, 0, pressed);
        let id = transport.next_id();
        let released = chrome_backend::mouse_event(
            id,
            &session,
            "mouseReleased",
            point,
            click.button,
            click.count,
            click.modifiers,
        );
        operate(object, cx, Slot::Misc, Method::InputDispatchMouseEvent, id, released)
    }

    pub(crate) fn r#type<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        text: JsLocal<'a>,
    ) -> JsResult<JsLocal<'a>> {
        let object = open_view(this, cx, "type")?;
        let text = string_argument(cx.global(), "text", text.to_js())?;
        check_slot(object, cx.global(), Slot::Misc)?;
        let id = transport().next_id();
        let command = page_command(&object.payload_guard(), id, "Input.insertText").text("text", &text);
        operate(object, cx, Slot::Misc, Method::InputInsertText, id, command)
    }

    pub(crate) fn press<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        key: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JsLocal<'a>> {
        let object = open_view(this, cx, "press")?;
        let global = cx.global();
        let key = key.to_js();
        let characters = string_argument(global, "key", key)?;
        let options = options.to_js();
        let modifiers = if options.is_object() {
            read_modifiers(global, options.get(global, "modifiers")?)?
        } else {
            0
        };
        let named = named_key(&utf8(global, key)?);
        if named.is_none() && characters.len() != 1 {
            return Err(invalid_value(
                global,
                "key",
                key,
                "must be a virtual key name (Enter, Tab, Escape, Arrow*, etc.) or a single character",
            ));
        }
        check_slot(object, global, Slot::Misc)?;
        let (name, code, text): (Vec<u16>, i64, Vec<u16>) = match named {
            Some((name, code, text)) => (
                name.encode_utf16().collect(),
                code,
                text.encode_utf16().collect(),
            ),
            None => (characters.clone(), 0, characters),
        };
        let view = object.payload_guard();
        let transport = transport();
        let id = transport.next_id();
        let kind = if text.is_empty() { "rawKeyDown" } else { "keyDown" };
        let down = page_command(&view, id, "Input.dispatchKeyEvent")
            .str("type", kind)
            .text("key", &name)
            .text("text", &text)
            .int("windowsVirtualKeyCode", code)
            .int("modifiers", i64::from(modifiers));
        transport.send(cx, 0, down);
        let id = transport.next_id();
        let up = page_command(&view, id, "Input.dispatchKeyEvent")
            .str("type", "keyUp")
            .text("key", &name)
            .int("windowsVirtualKeyCode", code)
            .int("modifiers", i64::from(modifiers));
        operate(object, cx, Slot::Misc, Method::InputDispatchKeyEvent, id, up)
    }

    pub(crate) fn scroll<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        dx: JsLocal<'a>,
        dy: JsLocal<'a>,
    ) -> JsResult<JsLocal<'a>> {
        let object = open_view(this, cx, "scroll")?;
        let global = cx.global();
        let dx = dx.to_js().to_number(global)?;
        let dy = dy.to_js().to_number(global)?;
        if !dx.is_finite() || !dy.is_finite() {
            let wrong = JSValue::js_number(if dx.is_finite() { dy } else { dx });
            return Err(invalid_value(global, "dx/dy", wrong, "must be finite"));
        }
        check_slot(object, global, Slot::Misc)?;
        let view = object.payload_guard();
        let id = transport().next_id();
        let command = page_command(&view, id, "Input.dispatchMouseEvent")
            .str("type", "mouseWheel")
            .number("x", f64::from(view.width.get()) / 2.0)
            .number("y", f64::from(view.height.get()) / 2.0)
            .number("deltaX", dx)
            .number("deltaY", dy);
        operate(object, cx, Slot::Misc, Method::InputDispatchMouseEvent, id, command)
    }

    pub(crate) fn scroll_to<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        selector: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JsLocal<'a>> {
        let object = open_view(this, cx, "scrollTo")?;
        let global = cx.global();
        let value = selector.to_js();
        let selector = string_argument(global, "selector", value)?;
        if selector.is_empty() {
            return Err(invalid_value(global, "selector", value, "must not be empty"));
        }
        let mut timeout = 30_000;
        let mut block = "center";
        let options = options.to_js();
        if options.is_object() {
            timeout = read_timeout(global, options)?;
            if let Some(value) = options
                .get(global, "block")?
                .filter(|it| it.is_string_literal())
            {
                block = match &utf8(global, value)?[..] {
                    b"start" => "start",
                    b"center" => "center",
                    b"end" => "end",
                    b"nearest" => "nearest",
                    _ => {
                        return Err(invalid_value(
                            global,
                            "block",
                            value,
                            "must be \"start\", \"center\", \"end\", or \"nearest\"",
                        ));
                    }
                };
            }
        }
        check_slot(object, global, Slot::Misc)?;
        let expression = call_on_selector(SCROLL_TO, &selector, &format!("{timeout},\"{block}\""));
        let id = transport().next_id();
        let command = evaluation(&object.payload_guard(), id, &expression);
        operate(object, cx, Slot::Misc, Method::ScrollToSelectorEval, id, command)
    }

    pub(crate) fn resize<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        width: JsLocal<'a>,
        height: JsLocal<'a>,
    ) -> JsResult<JsLocal<'a>> {
        let object = open_view(this, cx, "resize")?;
        let global = cx.global();
        let width = width.to_js().coerce_to_i32(global)? as u32;
        let height = height.to_js().coerce_to_i32(global)? as u32;
        check_size(global, width, height)?;
        check_slot(object, global, Slot::Misc)?;
        let view = object.payload_guard();
        view.width.set(width);
        view.height.set(height);
        let id = transport().next_id();
        let command = page_command(&view, id, "Emulation.setDeviceMetricsOverride")
            .int("width", i64::from(width))
            .int("height", i64::from(height))
            .int("deviceScaleFactor", 1)
            .boolean("mobile", false);
        operate(object, cx, Slot::Misc, Method::EmulationSetDeviceMetricsOverride, id, command)
    }

    /// `Page.getNavigationHistory`, then `Page.navigateToHistoryEntry`.
    fn go<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        name: &str,
        delta: i8,
    ) -> JsResult<JsLocal<'a>> {
        let object = open_view(this, cx, name)?;
        check_slot(object, cx.global(), Slot::Navigate)?;
        let view = object.payload_guard();
        view.history_delta.set(delta);
        let id = transport().next_id();
        let command = page_command(&view, id, "Page.getNavigationHistory");
        operate(object, cx, Slot::Navigate, Method::PageGetNavigationHistory, id, command)
    }

    pub(crate) fn go_back<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JsLocal<'a>> {
        Self::go(this, cx, "goBack", -1)
    }

    pub(crate) fn go_forward<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JsLocal<'a>> {
        Self::go(this, cx, "goForward", 1)
    }

    pub(crate) fn reload<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JsLocal<'a>> {
        let object = open_view(this, cx, "reload")?;
        check_slot(object, cx.global(), Slot::Navigate)?;
        let id = transport().next_id();
        let command = page_command(&object.payload_guard(), id, "Page.reload");
        operate(object, cx, Slot::Navigate, Method::PageReload, id, command)
    }

    /// Also `Symbol.dispose` and `Symbol.asyncDispose`. It asks nothing of `this`.
    pub(crate) fn close<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JsLocal<'a>> {
        if let Some(object) = this.as_wrapper::<WebViewRef>() {
            let view = object.payload_guard();
            if !view.closed.replace(true) {
                transport().close(cx, &view);
            }
        }
        Ok(JsLocal::new(&cx.heap, JSValue::UNDEFINED))
    }

    pub(crate) fn get_url<'a>(&self, heap: &JsHeap<'a>) -> JsResult<JsLocal<'a>> {
        let value = bun_core::String::clone_utf8(&self.url.borrow()).to_js(heap.global_object())?;
        Ok(JsLocal::new(heap, value))
    }

    pub(crate) fn get_title<'a>(&self, heap: &JsHeap<'a>) -> JsResult<JsLocal<'a>> {
        let value = bun_core::String::clone_utf8(&self.title.borrow()).to_js(heap.global_object())?;
        Ok(JsLocal::new(heap, value))
    }

    pub(crate) fn get_loading<'a>(&self, heap: &JsHeap<'a>) -> JsResult<JsLocal<'a>> {
        Ok(JsLocal::new(heap, JSValue::js_boolean(self.loading.get())))
    }

    pub(crate) fn get_on_navigated<'a>(
        &self,
        this_value: Object<'a>,
        heap: &JsHeap<'a>,
    ) -> JsResult<JsLocal<'a>> {
        let callback = js::on_navigated_get_cached(this_value.to_js()).unwrap_or(JSValue::NULL);
        Ok(JsLocal::new(heap, callback))
    }

    pub(crate) fn set_on_navigated<'a>(
        &self,
        this_value: Object<'a>,
        heap: &JsHeap<'a>,
        value: JsLocal<'a>,
    ) -> JsResult<()> {
        let global = heap.global_object();
        js::on_navigated_set_cached(this_value.to_js(), global, callback(global, value.to_js())?);
        Ok(())
    }

    pub(crate) fn get_on_navigation_failed<'a>(
        &self,
        this_value: Object<'a>,
        heap: &JsHeap<'a>,
    ) -> JsResult<JsLocal<'a>> {
        let callback =
            js::on_navigation_failed_get_cached(this_value.to_js()).unwrap_or(JSValue::NULL);
        Ok(JsLocal::new(heap, callback))
    }

    pub(crate) fn set_on_navigation_failed<'a>(
        &self,
        this_value: Object<'a>,
        heap: &JsHeap<'a>,
        value: JsLocal<'a>,
    ) -> JsResult<()> {
        let global = heap.global_object();
        let value = callback(global, value.to_js())?;
        js::on_navigation_failed_set_cached(this_value.to_js(), global, value);
        Ok(())
    }
}

/// What an `on..` accessor stores: empty for `undefined` and `null`.
fn callback(global: &JSGlobalObject, value: JSValue) -> JsResult<JSValue> {
    if value.is_undefined_or_null() {
        Ok(JSValue::ZERO)
    } else if value.is_callable() {
        Ok(value)
    } else {
        Err(global.throw_invalid_argument_type_value("callback", "function", value))
    }
}
