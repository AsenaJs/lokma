//! `src/runtime/webview/ChromeBackend.cpp` and `src/runtime/webview/ChromeBackend.h`: the DevTools protocol with a
//! Chrome that `ChromeProcess.rs` spawned, over one socketpair with a NUL after each message, or with one that runs
//! already, over a WebSocket with one message in each frame.
//!
//! One transport per thread, and only the main thread has views. A command has an id, `pending` says which slot of
//! which view its response settles, and `sessions` which view an event is for.

use std::cell::{Cell, RefCell};
use std::ffi::CString;
use std::rc::Rc;

use bun_collections::HashMap;
use bun_core::{CStrRef, ffi::FfiSlice, strings};
use bun_jsc::console_object::{MessageLevel, MessageType, message_with_type_and_level};
use bun_jsc::event_loop::EventLoopKeepAlive;
use bun_jsc::virtual_machine::VirtualMachine;
use bun_jsc::{JSGlobalObject, JSValue, JsResult, StringJsc as _, WeakDomContext};
use bun_jsc::bindgen::JsScope;
use bun_uws as uws;
use bun_uws::vtable::SocketWithExt;

use super::cdp_json::{self as json, Command};
use super::chrome_process;
use super::chrome_socket::ChromeSocket;
use super::web_view::{Encoding, WebView};

/// What a response is for, and so what is read out of it.
#[derive(Clone, Copy, PartialEq, Eq)]
pub(crate) enum Method {
    TargetCreateTarget,
    TargetAttachToTarget,
    PageEnable,
    PageNavigate,
    PageReload,
    /// `document.title`, after `Page.loadEventFired`.
    PageTitle,
    PageGetNavigationHistory,
    PageNavigateToHistoryEntry,
    PageCaptureScreenshot,
    RuntimeEvaluate,
    InputDispatchMouseEvent,
    InputDispatchKeyEvent,
    InputInsertText,
    EmulationSetDeviceMetricsOverride,
    ClickSelectorEval,
    ScrollToSelectorEval,
    /// `view.cdp()`.
    UserRaw,
}

/// Which promise of the view an operation settles. A view has one operation of each pending at a time.
#[derive(Clone, Copy, PartialEq, Eq)]
pub(crate) enum Slot {
    Navigate,
    Evaluate,
    Screenshot,
    Misc,
    Cdp,
}

impl Slot {
    pub(crate) const ALL: [Self; 5] = [
        Self::Navigate,
        Self::Evaluate,
        Self::Screenshot,
        Self::Misc,
        Self::Cdp,
    ];
}

#[derive(Clone, Copy)]
struct Pending {
    method: Method,
    slot: Slot,
    view: u32,
}

#[derive(Clone, Copy, PartialEq, Eq, Default)]
enum Mode {
    #[default]
    None,
    Pipe,
    WebSocket,
}

/// What a spawn needs, kept while an auto-detected Chrome is tried.
#[derive(Default, Clone)]
pub(crate) struct Spawn {
    pub user_data_dir: Vec<u8>,
    pub path: Vec<u8>,
    pub argv: Vec<Vec<u8>>,
    pub stdout_inherit: bool,
    pub stderr_inherit: bool,
}

#[derive(Default)]
pub(crate) struct Transport {
    /// Of the global object that spawned or connected. Null once it is retired.
    global: Cell<*const JSGlobalObject>,
    context: RefCell<Option<WeakDomContext>>,
    mode: Cell<Mode>,
    socket: uws::SocketCell<false>,
    ws: RefCell<Option<Rc<ChromeSocket>>>,
    /// Commands from before the handshake ended, with their ids.
    ws_pending: RefCell<Vec<(u32, Vec<u8>)>>,
    ws_open: Cell<bool>,
    /// The URL came from `DevToolsActivePort`, so a connection that fails means a stale file.
    was_auto_detected: Cell<bool>,
    fallback: RefCell<Spawn>,
    dead: Cell<bool>,
    last_id: Cell<u32>,
    last_view_id: Cell<u32>,
    pending: RefCell<HashMap<u32, Pending>>,
    views: RefCell<HashMap<u32, Rc<WebView>>>,
    sessions: RefCell<HashMap<Vec<u8>, u32>>,
    received: RefCell<Vec<u8>>,
    unsent: RefCell<Vec<u8>>,
    keep_alive: EventLoopKeepAlive,
}

thread_local! {
    static TRANSPORT: &'static Transport = Box::leak(Box::default());
    static GROUP: &'static uws::SocketGroup = Box::leak(Box::default());
}

pub(crate) fn transport() -> &'static Transport {
    TRANSPORT.with(|it| *it)
}

/// The events of the pipe socket.
struct PipeSocket;

impl uws::vtable::Handler for PipeSocket {
    type Ext = usize;

    const HAS_ON_DATA: bool = true;
    const HAS_ON_WRITABLE: bool = true;
    const HAS_ON_CLOSE: bool = true;
    const HAS_ON_END: bool = true;

    fn on_data(_: &SocketWithExt<usize>, data: &[u8]) {
        transport().on_data(data);
    }

    fn on_writable(_: &SocketWithExt<usize>) {
        transport().on_writable();
    }

    fn on_close(_: &SocketWithExt<usize>, _: i32) {
        transport().on_pipe_closed();
    }

    /// `fail` closes the socket before a callback of the user can spawn the next browser: `on_close` of this socket
    /// must not come to the transport when it holds another one.
    fn on_end(_: &SocketWithExt<usize>) {
        if !transport().dead.get() {
            transport().fail("Chrome process closed the pipe");
        }
    }
}

fn c_bytes(bytes: &[u8]) -> CString {
    let end = strings::index_of_char_usize(bytes, 0).unwrap_or(bytes.len());
    CString::new(&bytes[..end]).unwrap_or_default()
}

/// `None` for an empty string, which is an argument that was not given.
fn given(string: &CString) -> Option<CStrRef<'_>> {
    (!string.as_bytes().is_empty())
        .then(|| CStrRef::from_slice_with_nul(string.as_bytes_with_nul()))
}

pub(crate) fn error(global: &JSGlobalObject, message: &str) -> JSValue {
    global.create_error_instance(format_args!("{message}"))
}

/// `None` if `bytes` is no JSON.
fn parse(global: &JSGlobalObject, bytes: &[u8]) -> Option<JSValue> {
    match bun_core::String::clone_utf8(bytes).to_js_by_parse_json(global) {
        Ok(value) if !value.is_empty() => Some(value),
        _ => {
            global.clear_exception_except_termination();
            None
        }
    }
}

/// A property of what [`parse`] made.
fn member(global: &JSGlobalObject, object: JSValue, name: &str) -> JsResult<Option<JSValue>> {
    if !object.is_object() {
        return Ok(None);
    }
    object.get(global, name)
}

fn member_text(global: &JSGlobalObject, object: JSValue, name: &str) -> JsResult<Option<String>> {
    Ok(match member(global, object, name)? {
        Some(value) if value.is_string_literal() => {
            let text = value.to_bun_string(global)?;
            Some(String::from_utf8_lossy(text.to_utf8().slice()).into_owned())
        }
        _ => None,
    })
}

fn member_number(global: &JSGlobalObject, object: JSValue, name: &str) -> JsResult<Option<f64>> {
    Ok(member(global, object, name)?
        .filter(|value| value.is_number())
        .map(JSValue::as_number))
}

/// The error of `exceptionDetails`. Its `description` is the stack as V8 prints it, `Name: message` and the frames.
fn error_of_exception(global: &JSGlobalObject, details: &[u8]) -> JsResult<JSValue> {
    let Some(details) = parse(global, details).filter(|it| it.is_object()) else {
        return Ok(error(global, "JavaScript exception"));
    };
    let mut stack = String::new();
    if let Some(exception) = member(global, details, "exception")? {
        stack = member_text(global, exception, "description")?.unwrap_or_default();
        if stack.is_empty() {
            stack = member_text(global, exception, "value")?.unwrap_or_default();
        }
    }
    if stack.is_empty() {
        stack = member_text(global, details, "text")?.unwrap_or_default();
    }
    if stack.is_empty() {
        stack = "JavaScript exception".to_owned();
    }
    let first_line = match strings::index_of_char_usize(stack.as_bytes(), b'\n') {
        Some(end) => &stack[..end],
        None => &stack[..],
    };
    let message = match strings::index_of(first_line.as_bytes(), b": ") {
        Some(colon) if colon < 32 => &first_line[colon + 2..],
        _ => first_line,
    };
    let result = error(global, message);
    let line = member_number(global, details, "lineNumber")?.unwrap_or(0.0);
    let column = member_number(global, details, "columnNumber")?.unwrap_or(0.0);
    let url = member_text(global, details, "url")?.unwrap_or_default();
    result.put_non_enumerable(global, "line", JSValue::js_number(line + 1.0));
    result.put_non_enumerable(global, "column", JSValue::js_number(column + 1.0));
    let url = bun_core::String::clone_utf8(url.as_bytes()).to_js(global)?;
    result.put_non_enumerable(global, "sourceURL", url);
    let stack = bun_core::String::clone_utf8(stack.as_bytes()).to_js(global)?;
    result.put_non_enumerable(global, "stack", stack);
    Ok(result)
}

impl Transport {
    pub(crate) fn next_id(&self) -> u32 {
        let id = self.last_id.get().wrapping_add(1);
        self.last_id.set(id);
        id
    }

    pub(crate) fn next_view_id(&self) -> u32 {
        let id = self.last_view_id.get().wrapping_add(1);
        self.last_view_id.set(id);
        id
    }

    pub(crate) fn register(&self, view: Rc<WebView>) {
        self.views.borrow_mut().insert(view.id, view);
    }

    fn view(&self, id: u32) -> Option<Rc<WebView>> {
        self.views.borrow().get(&id).cloned()
    }

    /// No command can reach the browser.
    pub(crate) fn is_unavailable(&self) -> bool {
        self.dead.get() || self.mode.get() == Mode::None
    }

    fn belongs_to(&self, cx: &mut JsScope<'_>) {
        self.global.set(core::ptr::from_ref(cx.global()));
        *self.context.borrow_mut() = Some(WeakDomContext::of_realm(&cx.heap));
    }

    /// Nothing, once the global object is gone or runs no more script.
    fn with_scope(&self, f: impl for<'a> FnOnce(&mut JsScope<'a>)) {
        let vm = VirtualMachine::get();
        if vm.is_shutting_down() {
            return;
        }
        let context = self.context.borrow().clone();
        if let Some(context) = context {
            context.with_scope(f);
        }
    }

    pub(crate) fn ensure_spawned(&self, cx: &mut JsScope<'_>, spawn: &Spawn) -> bool {
        if self.mode.get() != Mode::None && !self.dead.get() {
            return true;
        }
        if self.dead.get() {
            self.dead.set(false);
            self.socket.detach();
            self.received.borrow_mut().clear();
            self.unsent.borrow_mut().clear();
        }
        self.mode.set(Mode::Pipe);

        let user_data_dir = c_bytes(&spawn.user_data_dir);
        let path = c_bytes(&spawn.path);
        let argv: Vec<CString> = spawn.argv.iter().map(|it| c_bytes(it)).collect();
        let argv: Vec<CStrRef<'_>> = argv
            .iter()
            .map(|it| CStrRef::from_slice_with_nul(it.as_bytes_with_nul()))
            .collect();
        let fd = chrome_process::Bun__Chrome__ensure(
            cx.global(),
            given(&user_data_dir),
            given(&path),
            FfiSlice::new(&argv),
            spawn.stdout_inherit,
            spawn.stderr_inherit,
        );
        if fd < 0 {
            self.dead.set(true);
            return false;
        }
        self.belongs_to(cx);
        if !self.adopt(fd) {
            self.dead.set(true);
            return false;
        }
        true
    }

    /// Takes over `fd`.
    ///
    /// SAFETY: the group is leaked, so it is never freed and outlives its socket. `PipeSocket` is its only handler and
    /// reads no ext. `on_pipe_closed` detaches the cell before uSockets frees the socket.
    fn adopt(&self, fd: i32) -> bool {
        let fd = bun_sys::Fd::from_native(fd);
        let group = GROUP.with(|it| *it);
        let group = group.initialized().unwrap_or_else(|| {
            let vtable = uws::vtable::make::<PipeSocket>();
            let event_loop = VirtualMachine::get().uws_loop();
            unsafe { group.init(event_loop, Some(vtable), core::ptr::null_mut()) }
        });
        let target = uws::ConnectTarget::Fd {
            fd: fd.native(),
            ipc: false,
        };
        let socket = unsafe {
            group.connect_with_ext::<usize, false>(uws::SocketKind::Dynamic, None, target, 0, 0)
        };
        let Ok(socket) = socket else {
            bun_sys::FdExt::close(fd);
            return false;
        };
        socket.set_timeout(0);
        self.socket
            .set(unsafe { uws::SocketCell::new(socket) });
        true
    }

    pub(crate) fn ensure_connected(
        &self,
        cx: &mut JsScope<'_>,
        url: &bun_core::String,
        fallback: Option<Spawn>,
    ) -> bool {
        if self.mode.get() != Mode::None && !self.dead.get() {
            return true;
        }
        if self.dead.get() {
            self.dead.set(false);
            self.ws.take();
            self.ws_open.set(false);
            self.ws_pending.borrow_mut().clear();
            self.received.borrow_mut().clear();
            self.unsent.borrow_mut().clear();
        }
        self.belongs_to(cx);
        self.mode.set(Mode::WebSocket);
        self.was_auto_detected.set(fallback.is_some());
        if let Some(fallback) = fallback {
            *self.fallback.borrow_mut() = fallback;
        }
        let Some(socket) = ChromeSocket::connect(&cx.heap, url) else {
            self.dead.set(true);
            self.mode.set(Mode::None);
            return false;
        };
        *self.ws.borrow_mut() = Some(socket);
        true
    }

    /// `id` 0: nothing waits for the response, and it is sent although the view may be closed meanwhile.
    pub(crate) fn send(&self, cx: &mut JsScope<'_>, id: u32, command: Command) {
        let mut frame = command.finish();
        if self.mode.get() == Mode::WebSocket {
            if self.ws_open.get() {
                self.send_frame(cx, &frame);
            } else {
                self.ws_pending.borrow_mut().push((id, frame));
            }
            return;
        }
        frame.push(0);
        self.write(&frame);
    }

    fn send_frame(&self, cx: &mut JsScope<'_>, frame: &[u8]) {
        let socket = self.ws.borrow().clone();
        if let Some(socket) = socket {
            socket.send(cx, &bun_core::String::clone_utf8(frame));
        }
    }

    fn write(&self, data: &[u8]) {
        if self.dead.get() || self.socket.get().is_detached() {
            return;
        }
        let mut unsent = self.unsent.borrow_mut();
        if !unsent.is_empty() {
            unsent.extend_from_slice(data);
            return;
        }
        let written = usize::try_from(self.socket.get().write(data)).unwrap_or(0);
        if written < data.len() {
            unsent.extend_from_slice(&data[written..]);
        }
    }

    fn on_writable(&self) {
        let mut unsent = self.unsent.borrow_mut();
        while !unsent.is_empty() {
            let written = usize::try_from(self.socket.get().write(&unsent)).unwrap_or(0);
            if written == 0 {
                return;
            }
            unsent.drain(..written);
        }
    }

    /// The whole messages are taken out before any is handled: a callback of the user can run the event loop.
    fn on_data(&self, data: &[u8]) {
        if self.dead.get() {
            return;
        }
        let messages: Vec<u8> = {
            let mut received = self.received.borrow_mut();
            let end = strings::last_index_of_char(data, 0)
                .map_or(0, |nul| received.len() + nul + 1);
            received.extend_from_slice(data);
            received.drain(..end).collect()
        };
        self.on_writable();
        if messages.is_empty() {
            return;
        }
        self.with_scope(|cx| {
            let vm = cx.global().bun_vm();
            let _turn = vm.event_loop().enter_scope();
            let mut rest = &messages[..];
            while let Some(nul) = strings::index_of_char_usize(rest, 0) {
                if !self.handle_and_report(cx, &rest[..nul]) {
                    break;
                }
                rest = &rest[nul + 1..];
            }
        });
    }

    /// `false` once the script is terminating.
    fn handle_and_report(&self, cx: &mut JsScope<'_>, message: &[u8]) -> bool {
        match self.handle_message(cx, message) {
            Ok(()) => true,
            Err(thrown) => {
                bun_jsc::task::report_error_or_terminate(cx.global(), thrown).is_ok()
            }
        }
    }

    fn on_pipe_closed(&self) {
        self.socket.detach();
        if !self.dead.get() {
            self.fail("Chrome process closed the pipe");
        }
    }

    /// The browser process has ended.
    pub(crate) fn on_browser_exit(&self, signal: i32) {
        if self.dead.get() {
            return;
        }
        if signal != 0 {
            self.fail(&format!("Chrome killed by signal {signal}"));
        } else {
            self.fail("Chrome exited");
        }
    }

    fn fail(&self, reason: &str) {
        let mut handled = false;
        self.with_scope(|cx| {
            handled = true;
            let vm = cx.global().bun_vm();
            let _turn = vm.event_loop().enter_scope();
            self.reject_all_and_mark_dead(cx, reason);
        });
        if !handled {
            self.mark_dead();
        }
    }

    fn mark_dead(&self) -> Vec<Rc<WebView>> {
        self.dead.set(true);
        let socket = self.socket.get();
        self.socket.detach();
        socket.close(uws::CloseCode::normal);
        self.ws.take();
        self.mode.set(Mode::None);
        self.ws_open.set(false);
        self.ws_pending.borrow_mut().clear();
        self.pending.borrow_mut().clear();
        self.sessions.borrow_mut().clear();
        let views = core::mem::take(&mut *self.views.borrow_mut());
        self.update_keep_alive();
        views.values().cloned().collect()
    }

    fn reject_all_and_mark_dead(&self, cx: &mut JsScope<'_>, reason: &str) {
        if self.dead.get() {
            return;
        }
        let views = self.mark_dead();
        if self.global.get().is_null() {
            return;
        }
        let error = error(cx.global(), reason);
        for view in views {
            view.reject_all(cx, error, false);
            view.closed.set(true);
        }
    }

    /// `bun test --isolate` retires `global`: its views close, their promises reject, a spawned Chrome dies. The caller
    /// runs the microtasks, once the file has stopped.
    fn retire(&self, global: &JSGlobalObject) {
        if !core::ptr::eq(self.global.get(), global) {
            return;
        }
        self.with_scope(|cx| {
            let vm = cx.global().bun_vm();
            let _turn = vm.event_loop().enter_scope_without_checkpoint();
            self.reject_all_and_mark_dead(cx, "WebView closed: its test file finished");
        });
        if !self.dead.get() {
            self.mark_dead();
        }
        chrome_process::Bun__Chrome__retire();
        self.global.set(core::ptr::null());
        *self.context.borrow_mut() = None;
    }

    /// The loop stays while there is a view or a response to come. The browser of the user is let go of with the last
    /// view, so that it no longer says that it is being debugged. A spawned one is ours and stays.
    pub(crate) fn update_keep_alive(&self) {
        let is_wanted = !self.views.borrow().is_empty() || !self.pending.borrow().is_empty();
        if is_wanted == self.keep_alive.is_active() || self.global.get().is_null() {
            return;
        }
        self.keep_alive.set_active(is_wanted);
        if !is_wanted && self.mode.get() == Mode::WebSocket && self.ws.borrow().is_some() {
            self.ws.take();
            self.ws_open.set(false);
            self.was_auto_detected.set(false);
            self.mode.set(Mode::None);
        }
    }

    pub(crate) fn expect(&self, id: u32, method: Method, slot: Slot, view: u32) {
        self.pending
            .borrow_mut()
            .insert(id, Pending { method, slot, view });
    }

    /// Takes `view` out of every table. Its JavaScript object may be gone.
    pub(crate) fn forget(&self, view: &WebView) {
        {
            let mut sessions = self.sessions.borrow_mut();
            let session = view.session.borrow();
            if sessions.get(&session[..]) == Some(&view.id) {
                sessions.remove(&session[..]);
            }
        }
        self.views.borrow_mut().remove(&view.id);
        self.update_keep_alive();
    }

    pub(crate) fn close(&self, cx: &mut JsScope<'_>, view: &WebView) {
        let error = error(cx.global(), "WebView closed");
        view.reject_all(cx, error, true);
        self.pending
            .borrow_mut()
            .retain(|_, pending| pending.view != view.id);
        let target = view.target.borrow().clone();
        if !target.is_empty() {
            let id = self.next_id();
            let command = Command::new(id, "Target.closeTarget", b"").bytes("targetId", &target);
            self.send(cx, 0, command);
        }
        self.forget(view);
    }

    fn handle_message(&self, cx: &mut JsScope<'_>, message: &[u8]) -> JsResult<()> {
        let id = json::id(message);
        if id != 0 {
            let result = json::field(message, "result");
            let error = json::field(message, "error");
            return self.handle_response(cx, id, result, error);
        }
        let method = json::string(json::field(message, "method"));
        let params = json::field(message, "params");
        let session = json::string(json::field(message, "sessionId"));
        self.handle_event(cx, method, params, session)
    }

    /// Rejects what `method` was part of. A failed navigation also ends `loading` and calls `onNavigationFailed`, but
    /// not the failure to fetch the title after the load. The promise settles before the callback runs, so the callback
    /// can navigate again.
    fn settle_failure(
        &self,
        cx: &mut JsScope<'_>,
        view: &WebView,
        slot: Slot,
        method: Method,
        error: JSValue,
    ) -> JsResult<()> {
        let navigation_failed = slot == Slot::Navigate && method != Method::PageTitle;
        if navigation_failed {
            view.loading.set(false);
        }
        view.settle(cx, slot, Err(error))?;
        if navigation_failed {
            view.call_on_navigation_failed(cx, error);
        }
        Ok(())
    }

    /// Sends the next step of a chain.
    fn then(
        &self,
        cx: &mut JsScope<'_>,
        id: u32,
        method: Method,
        slot: Slot,
        view: &WebView,
        command: Command,
    ) {
        self.expect(id, method, slot, view.id);
        self.send(cx, id, command);
    }

    fn handle_response(
        &self,
        cx: &mut JsScope<'_>,
        id: u32,
        result: &[u8],
        failure: &[u8],
    ) -> JsResult<()> {
        let Some(entry) = self.pending.borrow_mut().remove(&id) else {
            return Ok(());
        };
        let Pending { method, slot, .. } = entry;
        let Some(view) = self.view(entry.view) else {
            return Ok(());
        };

        if !failure.is_empty() {
            let message = json::string(json::field(failure, "message"));
            let message = core::str::from_utf8(message)
                .ok()
                .filter(|it| !it.is_empty())
                .unwrap_or("CDP error");
            let error = error(cx.global(), message);
            return self.settle_failure(cx, &view, slot, method, error);
        }
        match method {
            Method::TargetCreateTarget => {
                let target = json::string(json::field(result, "targetId")).to_vec();
                let id = self.next_id();
                let command = Command::new(id, "Target.attachToTarget", b"")
                    .bytes("targetId", &target)
                    .boolean("flatten", true);
                *view.target.borrow_mut() = target;
                self.then(cx, id, Method::TargetAttachToTarget, slot, &view, command);
            }
            Method::TargetAttachToTarget => {
                let session = json::string(json::field(result, "sessionId"));
                if session.is_empty() || !session.is_ascii() {
                    let error = error(cx.global(), "malformed attach response");
                    return self.settle_failure(cx, &view, slot, method, error);
                }
                *view.session.borrow_mut() = session.to_vec();
                self.sessions.borrow_mut().insert(session.to_vec(), view.id);
                self.update_keep_alive();
                let id = self.next_id();
                let command = Command::new(id, "Page.enable", session);
                self.then(cx, id, Method::PageEnable, slot, &view, command);
            }
            Method::PageEnable => {
                let session = view.session.borrow().clone();
                let id = self.next_id();
                let command = Command::new(id, "Runtime.enable", &session);
                self.send(cx, 0, command);
                let id = self.next_id();
                let url = view.pending_url.take();
                let command = Command::new(id, "Page.navigate", &session).text("url", &url);
                self.then(cx, id, Method::PageNavigate, slot, &view, command);
            }
            Method::PageNavigate => {
                let text = json::string(json::field(result, "errorText"));
                if !text.is_empty() {
                    let message = core::str::from_utf8(text)
                        .ok()
                        .filter(|it| !it.is_empty())
                        .unwrap_or("navigation failed");
                    let error = error(cx.global(), message);
                    return self.settle_failure(cx, &view, slot, method, error);
                }
            }
            Method::PageReload | Method::PageNavigateToHistoryEntry => {}
            Method::PageTitle => {
                let inner = json::field(result, "result");
                let title = json::string(json::field(inner, "value"));
                *view.title.borrow_mut() = title.to_vec();
                view.settle(cx, slot, Ok(JSValue::UNDEFINED))?;
            }
            Method::PageGetNavigationHistory => {
                let Some(history) = parse(cx.global(), result).filter(|it| it.is_object()) else {
                    let error = error(cx.global(), "malformed history response");
                    return view.settle(cx, slot, Err(error));
                };
                let current = member_number(cx.global(), history, "currentIndex")?.unwrap_or(0.0);
                let index = current + f64::from(view.history_delta.get());
                let entries = member(cx.global(), history, "entries")?.filter(|it| it.is_array());
                let entry = match entries {
                    Some(entries)
                        if index >= 0.0 && index < entries.get_length(cx.global())? as f64 =>
                    {
                        entries.get_index(cx.global(), index as u32)?
                    }
                    _ => return view.settle(cx, slot, Ok(JSValue::UNDEFINED)),
                };
                let entry_id = member_number(cx.global(), entry, "id")?.unwrap_or(0.0);
                let session = view.session.borrow().clone();
                let id = self.next_id();
                let command = Command::new(id, "Page.navigateToHistoryEntry", &session)
                    .int("entryId", entry_id as i64);
                self.then(cx, id, Method::PageNavigateToHistoryEntry, slot, &view, command);
            }
            Method::RuntimeEvaluate => {
                let details = json::field(result, "exceptionDetails");
                if !details.is_empty() {
                    let error = error_of_exception(cx.global(), details)?;
                    return view.settle(cx, slot, Err(error));
                }
                let inner = json::field(result, "result");
                let kind = json::string(json::field(inner, "type"));
                let value = json::field(inner, "value");
                let value = if value.is_empty() || kind == b"undefined" {
                    JSValue::UNDEFINED
                } else {
                    parse(cx.global(), value).unwrap_or(JSValue::UNDEFINED)
                };
                view.settle(cx, slot, Ok(value))?;
            }
            Method::PageCaptureScreenshot => {
                let data = json::string(json::field(result, "data"));
                match screenshot(cx, &view, data)? {
                    Ok(value) => view.settle(cx, slot, Ok(value))?,
                    Err(message) => {
                        let error = error(cx.global(), &message);
                        view.settle(cx, slot, Err(error))?;
                    }
                }
            }
            Method::InputDispatchMouseEvent
            | Method::InputDispatchKeyEvent
            | Method::InputInsertText
            | Method::EmulationSetDeviceMetricsOverride => {
                view.settle(cx, slot, Ok(JSValue::UNDEFINED))?;
            }
            Method::ScrollToSelectorEval => {
                let details = json::field(result, "exceptionDetails");
                if details.is_empty() {
                    view.settle(cx, slot, Ok(JSValue::UNDEFINED))?;
                } else {
                    let error = error_of_exception(cx.global(), details)?;
                    view.settle(cx, slot, Err(error))?;
                }
            }
            Method::ClickSelectorEval => {
                let details = json::field(result, "exceptionDetails");
                if !details.is_empty() {
                    let error = error_of_exception(cx.global(), details)?;
                    return view.settle(cx, slot, Err(error));
                }
                let inner = json::field(result, "result");
                let value = json::field(inner, "value");
                let Some((x, y)) = point(cx.global(), value)? else {
                    let error = error(cx.global(), "malformed click response");
                    return view.settle(cx, slot, Err(error));
                };
                let session = view.session.borrow().clone();
                let (button, modifiers, count) = view.selector_click.get();
                let id = self.next_id();
                let pressed = mouse_event(id, &session, "mousePressed", (x, y), button, count, modifiers);
                self.send(cx, 0, pressed);
                let id = self.next_id();
                let released = mouse_event(id, &session, "mouseReleased", (x, y), button, count, modifiers);
                self.then(cx, id, Method::InputDispatchMouseEvent, slot, &view, released);
            }
            Method::UserRaw => {
                let value = parse(cx.global(), result).unwrap_or(JSValue::UNDEFINED);
                view.settle(cx, slot, Ok(value))?;
            }
        }
        Ok(())
    }

    fn handle_event(
        &self,
        cx: &mut JsScope<'_>,
        method: &[u8],
        params: &[u8],
        session: &[u8],
    ) -> JsResult<()> {
        if session.is_empty() {
            if method != b"Target.detachedFromTarget" {
                return Ok(());
            }
            let session = json::string(json::field(params, "sessionId"));
            let Some(id) = self.sessions.borrow_mut().remove(session) else {
                return Ok(());
            };
            let view = self.views.borrow_mut().remove(&id);
            let Some(view) = view else {
                return Ok(());
            };
            let error = error(cx.global(), "page detached (crashed or closed)");
            view.reject_all(cx, error, false);
            self.pending
                .borrow_mut()
                .retain(|_, pending| pending.view != id);
            view.closed.set(true);
            self.update_keep_alive();
            return Ok(());
        }
        let Some(&id) = self.sessions.borrow().get(session) else {
            return Ok(());
        };
        let Some(view) = self.view(id) else {
            return Ok(());
        };

        match method {
            b"Page.frameNavigated" => {
                let frame = json::field(params, "frame");
                let url = json::string(json::field(frame, "url"));
                *view.url.borrow_mut() = url.to_vec();
                view.call_on_navigated(cx)?;
            }
            b"Page.loadEventFired" => {
                view.loading.set(false);
                let session = view.session.borrow().clone();
                let id = self.next_id();
                let command = Command::new(id, "Runtime.evaluate", &session)
                    .str("expression", "document.title")
                    .boolean("returnByValue", true);
                self.then(cx, id, Method::PageTitle, Slot::Navigate, &view, command);
            }
            b"Runtime.consoleAPICalled" => forward_console(cx, &view, params)?,
            _ => {
                let Ok(name) = core::str::from_utf8(method) else {
                    return Ok(());
                };
                if view.has_listeners(cx, name)? {
                    let data = parse(cx.global(), params).unwrap_or(JSValue::UNDEFINED);
                    view.fire(cx, name, data)?;
                }
            }
        }
        Ok(())
    }
}

/// `[x, y]`. A number too large for a double would parse as infinity, which no command can say.
fn point(global: &JSGlobalObject, value: &[u8]) -> JsResult<Option<(f64, f64)>> {
    if value.is_empty() {
        return Ok(None);
    }
    let Some(point) = parse(global, value).filter(|it| it.is_array()) else {
        return Ok(None);
    };
    if point.get_length(global)? != 2 {
        return Ok(None);
    }
    let (x, y) = (point.get_index(global, 0)?, point.get_index(global, 1)?);
    if !x.is_number() || !y.is_number() {
        return Ok(None);
    }
    let (x, y) = (x.as_number(), y.as_number());
    Ok((x.is_finite() && y.is_finite()).then_some((x, y)))
}

fn cdp_button(button: u8) -> &'static str {
    match button {
        1 => "right",
        2 => "middle",
        _ => "left",
    }
}

pub(crate) fn mouse_event(
    id: u32,
    session: &[u8],
    kind: &str,
    (x, y): (f64, f64),
    button: u8,
    count: u8,
    modifiers: u8,
) -> Command {
    Command::new(id, "Input.dispatchMouseEvent", session)
        .str("type", kind)
        .number("x", x)
        .number("y", y)
        .str("button", cdp_button(button))
        .int("clickCount", i64::from(count))
        .int("modifiers", i64::from(modifiers))
}

/// Writes `bytes` to a new POSIX shared memory object, which the caller of `screenshot()` unlinks. Before glibc 2.34
/// `shm_open` is in librt, which Bun does not link, and it opens a file in `/dev/shm`.
fn write_shared_memory(bytes: &[u8]) -> Result<String, String> {
    thread_local!(static LAST: Cell<u32> = const { Cell::new(0) });
    let sequence = LAST.with(|last| {
        last.set(last.get() + 1);
        last.get()
    });
    let name = format!("/bun-chrome-{}-{sequence}", std::process::id());
    let path = format!("/dev/shm{name}\0");
    let path = bun_core::ZStr::from_slice_with_nul(path.as_bytes());
    let flags = bun_sys::O::CREAT | bun_sys::O::RDWR | bun_sys::O::EXCL | bun_sys::O::NOFOLLOW;
    let describe = |step: &str, error: bun_sys::Error| {
        let text = core::str::from_utf8(error.name())
            .ok()
            .and_then(bun_core::coreutils_error_map::get_by_name)
            .unwrap_or("unknown error");
        format!("{step}: {text}")
    };
    let file = bun_sys::File::openat(bun_sys::Fd::cwd(), path.as_bytes(), flags, 0o600)
        .map_err(|error| describe("shm_open", error))?;
    if let Err(error) = file.write_all(bytes) {
        let _ = bun_sys::unlink(path);
        return Err(describe("write", error));
    }
    Ok(name)
}

/// What `screenshot()` resolves to, from the base64 of the image.
fn screenshot(
    cx: &mut JsScope<'_>,
    view: &WebView,
    data: &[u8],
) -> JsResult<Result<JSValue, String>> {
    let encoding = view.screenshot_encoding.get();
    if encoding == Encoding::Base64 {
        let text = bun_core::String::clone_utf8(data).to_js(cx.global())?;
        return Ok(Ok(text));
    }
    let Ok(decoded) = bun_base64::decode_alloc(data) else {
        return Ok(Err("screenshot: invalid base64".to_owned()));
    };
    Ok(Ok(match encoding {
        Encoding::Buffer => JSValue::create_buffer(cx.global(), decoded)?,
        Encoding::Shmem => {
            let size = decoded.len();
            let name = match write_shared_memory(&decoded) {
                Ok(name) => name,
                Err(message) => return Ok(Err(message)),
            };
            let global = cx.global();
            let object = JSValue::create_empty_object(global, 2);
            let name = bun_core::String::clone_utf8(name.as_bytes()).to_js(global)?;
            object.put(global, b"name", name);
            object.put(global, b"size", JSValue::js_number(size as f64));
            object
        }
        Encoding::Blob | Encoding::Base64 => {
            let mime = view.screenshot_format.get().mime_type();
            let blob = crate::webcore::blob::from_bytes_with_type(&decoded, CStrRef::from_slice_with_nul(mime));
            crate::generated_bindgen::blob::js_Blob::create(&cx.heap, blob)
                .as_value()
                .to_js()
        }
    }))
}

/// `Runtime.consoleAPICalled`: to the console of Bun, or to the function that was given as `console`.
fn forward_console(cx: &mut JsScope<'_>, view: &WebView, params: &[u8]) -> JsResult<()> {
    let is_global = view.console_is_global.get();
    let callback = view.on_console(cx);
    if !is_global && callback.is_none() {
        return Ok(());
    }
    let global = cx.global();
    let Some(params) = parse(global, params).filter(|it| it.is_object()) else {
        return Ok(());
    };
    let kind = member_text(global, params, "type")?.unwrap_or_default();
    let mut values = Vec::new();
    if let Some(args) = member(global, params, "args")?.filter(|it| it.is_array()) {
        let length = u32::try_from(args.get_length(global)?).unwrap_or(u32::MAX);
        for index in 0..length {
            let remote = args.get_index(global, index)?;
            if !remote.is_object() {
                values.push(JSValue::UNDEFINED);
                continue;
            }
            let value = member(global, remote, "value")?;
            values.push(match member_text(global, remote, "type")?.as_deref() {
                Some("string") => match value {
                    Some(value) => value,
                    None => bun_core::String::EMPTY.to_js(global)?,
                },
                Some("number") => value.filter(|it| it.is_number()).unwrap_or(JSValue::js_number(0.0)),
                Some("boolean") => value.unwrap_or(JSValue::FALSE),
                Some("undefined") => JSValue::UNDEFINED,
                Some("bigint" | "symbol") => member(global, remote, "description")?
                    .unwrap_or(bun_core::String::EMPTY.to_js(global)?),
                _ => remote,
            });
        }
    }
    if is_global {
        let level = match kind.as_str() {
            "error" | "assert" => MessageLevel::Error,
            "warning" => MessageLevel::Warning,
            "debug" => MessageLevel::Debug,
            "info" => MessageLevel::Info,
            _ => MessageLevel::Log,
        };
        message_with_type_and_level(MessageType::Log, level, global, &values);
        if global.has_exception() {
            return Err(bun_jsc::JsError::Thrown);
        }
        return Ok(());
    }
    let Some(callback) = callback else {
        return Ok(());
    };
    let kind = if kind.is_empty() { "log" } else { &kind };
    values.insert(0, bun_core::String::clone_utf8(kind.as_bytes()).to_js(global)?);
    callback.call(global, JSValue::UNDEFINED, &values)?;
    Ok(())
}

/// The browser process of `ChromeProcess.rs` ended.
#[unsafe(no_mangle)]
extern "C" fn Bun__Chrome__died(signo: i32) {
    transport().on_browser_exit(signo);
}

/// What `HostProcess.rs` calls when the host of the WebKit backend ends. Nothing starts one: that backend is not ported.
#[unsafe(no_mangle)]
extern "C" fn Bun__WebViewHost__childDied(_: i32) {}

/// The start of a host of the WebKit backend, by its environment variable.
#[cfg(target_os = "macos")]
#[unsafe(no_mangle)]
extern "C" fn Bun__WebView__hostMain(_: i32) -> ! {
    bun_core::Output::err_generic("{}", format_args!("{}", super::web_view::NO_WEBKIT));
    bun_core::Global::exit(1)
}

/// `retireWebViewsForTestIsolation` of `src/runtime/webview/JSWebView.cpp`.
#[unsafe(no_mangle)]
extern "C" fn Lokma__WebView__retireForTestIsolation(global: &JSGlobalObject) {
    transport().retire(global);
}

/// The WebSocket of [`ChromeSocket`] is open: send what waited for it. A view that was closed meanwhile creates no tab.
#[unsafe(export_name = "Bun__Bindgen__ChromeSocketNative__didOpen")]
extern "C" fn socket_did_open(global: &JSGlobalObject) {
    let transport = transport();
    transport.ws_open.set(true);
    let waiting = core::mem::take(&mut *transport.ws_pending.borrow_mut());
    JsScope::of(global, |cx| {
        for (id, frame) in waiting {
            if id != 0 && !transport.pending.borrow().contains_key(&id) {
                continue;
            }
            transport.send_frame(cx, &frame);
        }
    });
}

/// SAFETY: `utf8` points to `len` bytes, which live until this returns.
#[unsafe(export_name = "Bun__Bindgen__ChromeSocketNative__didReceive")]
unsafe extern "C" fn socket_did_receive(global: &JSGlobalObject, utf8: *const u8, len: usize) {
    let message: &[u8] = if len == 0 {
        &[]
    } else {
        unsafe { core::slice::from_raw_parts(utf8, len) }
    };
    JsScope::of(global, |cx| {
        transport().handle_and_report(cx, message);
    });
}

/// A connection to the Chrome of an auto-detected URL that never opened means a stale file: spawn a Chrome, and send it
/// what waited for the connection.
#[unsafe(export_name = "Bun__Bindgen__ChromeSocketNative__didClose")]
extern "C" fn socket_did_close(global: &JSGlobalObject, code: u16) {
    let transport = transport();
    let never_opened = !transport.ws_open.get();
    let was_auto_detected = transport.was_auto_detected.replace(false);
    transport.ws_open.set(false);
    transport.ws.take();
    JsScope::of(global, |cx| {
        if was_auto_detected && never_opened {
            transport.mode.set(Mode::None);
            let waiting = core::mem::take(&mut *transport.ws_pending.borrow_mut());
            let fallback = transport.fallback.borrow().clone();
            if transport.ensure_spawned(cx, &fallback) {
                for (id, mut frame) in waiting {
                    if id != 0 && !transport.pending.borrow().contains_key(&id) {
                        continue;
                    }
                    frame.push(0);
                    transport.write(&frame);
                }
                return;
            }
            transport.dead.set(false);
        }
        transport.reject_all_and_mark_dead(cx, &format!("Chrome WebSocket closed (code {code})"));
    });
}
