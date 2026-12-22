//! One connection of a `node:http` server, from the accept until it closes or leaves HTTP.

use core::cell::Cell;
use core::ffi::{c_int, c_void};
use core::ptr::NonNull;
use std::collections::VecDeque;

use bun_event_loop::{ContextId, Task, TaskTag, Taskable, task_tag};
use bun_jsc::bindgen::{JsLocal, JsScope, JsWrapper};
use bun_jsc::bun_string_jsc::create_utf8_for_js;
use bun_jsc::task::report_error_or_terminate;
use bun_jsc::virtual_machine::VirtualMachine;
use bun_jsc::{
    ArrayBuffer, JSGlobalObject, JSValue, JsCell, JsError, JsRef, JsResult, ScriptExecutionStatus,
    Strong, SysErrorJsc as _,
};
use bun_ptr::{RefPtr, RefPtrCellExt as _};
use bun_removable_features::removable_definition;
use bun_uws as uws;
use bun_uws::{CloseCode, State, us_socket_t};
use bun_uws_sys::Request;
use bun_uws_sys::node_http::{
    NodeHttpConnection, NodeHttpSocket, read_pause, web_socket_sent_everything,
};

use crate::generated_bindgen::node_http_response::js_NodeHTTPServerSocket as js;
use crate::server::node_http_response::NodeHTTPResponse;
use crate::socket::node_http_socket::{AcceptedSocketConfig, SocketHandleRef};
use crate::socket::socket_body::read_error_from_close_code;

/// `NodeHTTPServerSocket`, declared in `NodeHTTPResponse.bind.ts`. The connection's ext points at it.
#[derive(bun_ptr::RefCounted)]
pub(crate) struct NodeHTTPServerSocket {
    ref_count: bun_ptr::RefCount<Self>,
    /// `None` once the connection has closed or left HTTP.
    socket: Cell<Option<NonNull<us_socket_t>>>,
    is_ssl: bool,
    /// `socket.end()` was called. Later writes are dropped.
    ended: Cell<bool>,
    detaches_parser_after_read: Cell<bool>,
    peer_ended: Cell<bool>,
    close_read_error: Cell<c_int>,
    /// `req.socket._handle`, with the connection's ref on it.
    handle: JsCell<Option<SocketHandleRef>>,
    /// Strong while the connection has this as its socket data.
    pub(crate) this_value: JsRef,
    /// The response that answers on this connection now. Its object is in the field `currentResponse`.
    current_response: Cell<Option<RefPtr<NodeHTTPResponse>>>,
    /// The responses of requests that were parsed while an earlier response was owed, in arrival order.
    queued_responses: JsCell<VecDeque<QueuedResponse>>,
}

struct QueuedResponse {
    response: RefPtr<NodeHTTPResponse>,
    /// Its object.
    root: Strong,
    /// For [`NodeHttpConnection::begin_queued_response`].
    request_state: State,
}

impl NodeHTTPServerSocket {
    /// Makes the socket of `connection` and attaches it. One that has closed already stays unattached: it hears of no event.
    ///
    /// The socket data stays alive while it is set: the object holds a ref and is strong until `detach`, which follows
    /// `on_closed` or `leave_http`, and `finalize` clears it for a connection that outlives the heap.
    fn create(
        global: &JSGlobalObject,
        connection: NodeHttpConnection<'_>,
    ) -> (RefPtr<Self>, JSValue) {
        let is_open = !connection.is_closed();
        let this = RefPtr::new(Self {
            ref_count: bun_ptr::RefCount::init(),
            socket: Cell::new(is_open.then(|| NonNull::from(connection.socket()))),
            is_ssl: connection.is_ssl(),
            ended: Cell::new(false),
            detaches_parser_after_read: Cell::new(false),
            peer_ended: Cell::new(false),
            close_read_error: Cell::new(0),
            handle: JsCell::new(None),
            this_value: JsRef::empty(),
            current_response: Cell::new(None),
            queued_responses: JsCell::new(VecDeque::new()),
        });
        let wrapper = js::wrap(this.clone(), global);
        let value = wrapper.to_js();
        if is_open {
            wrapper.set_js_ref_strong(global);
            unsafe { connection.set_socket_data(this.as_ptr()) };
        } else {
            wrapper.set_js_ref_weak();
        }
        (this, value)
    }

    /// The object of the socket that `connection` has, or of a new one, for a connection that has not brought a request
    /// yet. `None` if a `Bun.serve` server accepted it. Script that `on_open` runs can replace the `config`.
    pub(crate) fn get_or_create(
        global: &JSGlobalObject,
        connection: NodeHttpConnection<'_>,
        config: &JsCell<Option<Box<AcceptedSocketConfig>>>,
    ) -> Option<JSValue> {
        if !connection.has_node_block() {
            return None;
        }
        if let Some(existing) = connection.socket_data::<Self>() {
            return existing.this_value.try_get();
        }
        let (this, value) = Self::create(global, connection);
        let handle = (config.get().as_ref())
            .map(|config| SocketHandleRef::accept_from_http(config, connection));
        this.handle.set(handle);
        this.with_handle(SocketHandleRef::on_open);
        Some(value)
    }

    /// Calls the request listener of a server for `request`. `created` is its response once there is one.
    ///
    /// uWS has counted this request if it has to wait, and every request waits while one does.
    pub(crate) fn dispatch_request(
        global: &JSGlobalObject,
        server: super::AnyServer,
        callback: JSValue,
        method: JSValue,
        request: &Request,
        connection: NodeHttpConnection<'_>,
        created: &mut Option<RefPtr<NodeHTTPResponse>>,
    ) -> JsResult<JSValue> {
        let parsed = request.parsed();
        let url = create_utf8_for_js(global, parsed.target())?;
        let method = if method.is_undefined_or_null() {
            create_utf8_for_js(global, parsed.method())?
        } else {
            method
        };
        let is_queued = connection.has_queued_responses();
        let new = NodeHTTPResponse::create(server, global, request, connection, !is_queued);
        *created = Some(new.response.clone());

        let is_ancient = parsed.is_http_1_0();
        let existing = connection
            .socket_data::<Self>()
            .and_then(|it| Some((it.this_value.try_get()?, it)));
        let (socket, is_new_socket, duplex) = match existing {
            Some((value, this)) => {
                if is_queued {
                    let request_state = connection.state_for_request(is_ancient);
                    this.queue_response(global, &new.response, request_state);
                } else {
                    this.set_current_response(global, value, &new.response);
                }
                (value, false, js::duplex_stream_get_cached(value))
            }
            None => {
                let (this, value) = Self::create(global, connection);
                this.set_current_response(global, value, &new.response);
                (value, true, None)
            }
        };
        let after_head = parsed.after_head();
        let head = if new.hands_off_head && !after_head.is_empty() {
            ArrayBuffer::create_buffer(global, after_head)?
        } else {
            JSValue::UNDEFINED
        };
        callback.call(
            global,
            JSValue::UNDEFINED,
            &[
                url,
                method,
                JSValue::js_number_from_uint64(new.dispatch_bits.into()),
                new.value,
                JSValue::js_boolean(new.has_body),
                socket,
                JSValue::js_boolean(is_new_socket),
                duplex.unwrap_or(JSValue::UNDEFINED),
                JSValue::js_boolean(is_ancient),
                head,
                JSValue::js_boolean(is_queued),
            ],
        )
    }

    /// The object, while the connection is attached to it.
    pub(crate) fn object_of(connection: NodeHttpConnection<'_>) -> Option<JSValue> {
        connection.socket_data::<Self>()?.this_value.try_get()
    }

    /// The uWS connection, which can be closed. The socket is only freed once the tick ends, and `on_closed` and `leave_http`
    /// clear the field before uWS lets go of it.
    fn connection(&self) -> Option<NodeHttpConnection<'_>> {
        let socket = self.socket.get()?;
        Some(unsafe { NodeHttpConnection::new(self.is_ssl, &*socket.as_ptr()) })
    }

    fn open_connection(&self) -> Option<NodeHttpConnection<'_>> {
        self.connection().filter(|it| !it.is_closed())
    }

    /// The socket of a connection for code that has only its `us_socket_t`, as an `InternalSocket::UwsHttp`, which is replaced
    /// when the connection closes or leaves HTTP. `None` if it is closed.
    fn of_open(ssl: bool, socket: &us_socket_t) -> Option<RefPtr<Self>> {
        let connection = unsafe { NodeHttpConnection::new(ssl, socket) };
        let this = connection.socket_data::<Self>()?;
        this.open_connection().is_some().then_some(this)
    }

    /// Script can let go of the handle meanwhile.
    fn with_handle(&self, f: impl FnOnce(&SocketHandleRef)) -> bool {
        let handle = self.handle.get().clone();
        handle.as_ref().map(f).is_some()
    }

    pub(crate) fn current_response(&self) -> Option<RefPtr<NodeHTTPResponse>> {
        self.current_response.cloned()
    }

    /// A close does not reach the response that leaves the slot, so the connection is taken back from it first.
    fn set_current_response(
        &self,
        global: &JSGlobalObject,
        this_value: JSValue,
        response: &RefPtr<NodeHTTPResponse>,
    ) {
        if let Some(replaced) = self.current_response()
            && replaced.as_ptr() != response.as_ptr()
        {
            replaced.take_back_connection(replaced.wrapper());
            let written = replaced.get_bytes_written() as u64;
            self.with_handle(|handle| handle.add_bytes_written(written));
        }
        self.current_response.set(Some(response.clone()));
        js::current_response_set_cached(this_value, global, response.wrapper());
    }

    fn queue_response(
        &self,
        global: &JSGlobalObject,
        response: &RefPtr<NodeHTTPResponse>,
        request_state: State,
    ) {
        let queued = QueuedResponse {
            response: response.clone(),
            root: Strong::create(response.wrapper(), global),
            request_state,
        };
        self.queued_responses
            .with_mut(|queue| queue.push_back(queued));
    }

    /// Makes the response that has waited longest the current one. False if that isn't `response`.
    ///
    /// It takes the slot before the state is reset, because the response in flight leaves its last bytes in the buffer.
    pub(crate) fn start_response(
        connection: NodeHttpConnection<'_>,
        global: &JSGlobalObject,
        response: &RefPtr<NodeHTTPResponse>,
    ) -> bool {
        let Some(this) = Self::of_open(connection.is_ssl(), connection.socket()) else {
            return false;
        };
        let is_next = (this.queued_responses.get().front())
            .is_some_and(|next| next.response.as_ptr() == response.as_ptr());
        let Some(this_value) = this.this_value.try_get().filter(|_| is_next) else {
            return false;
        };
        this.set_current_response(global, this_value, response);
        let next = this.queued_responses.with_mut(VecDeque::pop_front);
        if let Some(next) = next {
            connection.begin_queued_response(next.request_state);
        }
        true
    }

    /// Tells the current response and every queued one that the connection is gone.
    fn notify_responses_of_close(&self) {
        if let Some(response) = self.current_response() {
            response.on_abort(response.wrapper());
        }
        while let Some(queued) = self.queued_responses.with_mut(VecDeque::pop_front) {
            queued.response.on_abort(queued.root.get());
        }
    }

    /// The handle's 'close', which comes after the HTTP side has heard of it.
    fn close_handle(&self, runs_script: bool) {
        if let Some(handle) = self.handle.replace(None) {
            handle.on_close(self.close_read_error.get(), runs_script);
        }
    }

    fn detach(&self) {
        self.close_handle(false);
        if let Some(value) = self.this_value.try_get() {
            let global = VirtualMachine::get().global();
            js::duplex_stream_set_cached(value, global, JSValue::ZERO);
            js::current_response_set_cached(value, global, JSValue::ZERO);
        }
        self.current_response.set(None);
        drop(self.queued_responses.replace(VecDeque::new()));
        self.this_value.downgrade();
    }

    /// Whether script can run for this connection.
    fn is_script_running(vm: &VirtualMachine, this_value: JSValue) -> bool {
        vm.script_execution_status() == ScriptExecutionStatus::Running
            && !(vm.test_isolation_enabled.get()
                && this_value.is_from_retired_test_isolation_realm())
    }

    /// The end of `on_closed`, from the event loop.
    pub(crate) fn finish_close(&self) -> JsResult<()> {
        let vm = VirtualMachine::get();
        let global = vm.global();
        let called = self
            .this_value
            .try_get()
            .and_then(|value| Some((value, js::callback_get_cached(value)?)));
        let Some((value, callback)) = called else {
            self.notify_responses_of_close();
            self.detach();
            return Ok(());
        };
        if Self::is_script_running(vm, value) {
            self.notify_responses_of_close();
            if global.has_exception() {
                self.detach();
                return Err(JsError::Thrown);
            }
            if let Err(error) = callback.call(global, value, &[]) {
                report_error_or_terminate(global, error)
                    .map_err(|stopped| stopped.throw(global))?;
            }
            self.close_handle(true);
        }
        self.detach();
        Ok(())
    }

    /// Sends the response bytes that are not in the uWS buffer: the zero-copy tail of a `res.write()`, and the cork buffer.
    /// A raw write or a FIN then goes out behind them.
    fn flush_response_bytes_ahead(&self) {
        let Some(connection) = self.open_connection() else {
            return;
        };
        if let Some(response) = self.current_response() {
            response.spill_pending_write();
        }
        connection.uncork();
    }

    /// The reads or the unsent bytes changed: tells the response in flight, whose request can be parked.
    fn update_parked(&self) {
        let Some(connection) = self.open_connection() else {
            return;
        };
        if !connection.has_fully_drained() {
            connection.set_parked(false);
        }
        if let Some(response) = self.current_response() {
            response.update_parked();
        }
    }

    /// The bytes of a response that has not ended go out first: Node has given them to the kernel by then. While uWS parses the
    /// connection, it delivers the rest of the read before it closes. The close is forceful, because `CloseCode::normal` waits
    /// for a close_notify that a half-open peer never sends.
    fn close(&self) {
        let Some(connection) = self.connection() else {
            return;
        };
        if !connection.is_closed() {
            let state = connection.state();
            if !connection.is_shut_down()
                && state.is_http_write_called()
                && !state.is_http_end_called()
            {
                connection.uncork();
            }
        }
        if !connection.is_closed() && connection.close_after_message_if_parsing() {
            return;
        }
        connection.socket().close(CloseCode::fast_shutdown);
    }

    /// `HTTP_NODE_PARSING_STOPPED`: Node frees the parser of a socket whose 'close' was emitted.
    pub(crate) fn stop_parsing(&self, _: &mut JsScope<'_>) {
        if let Some(connection) = self.open_connection() {
            connection.add_state(State::HTTP_NODE_PARSING_STOPPED);
        }
    }

    /// The handle gets the bytes of every read before the parser does, like after Node's `parser.unconsume()`.
    fn set_raw_reads_enabled(connection: NodeHttpConnection<'_>, enabled: bool) {
        let bit = State::HTTP_NODE_RAW_READS;
        if enabled {
            connection.add_state(bit);
        } else {
            connection.change_state(bit, State::empty());
        }
    }

    /// 'connect' or 'upgrade' has the socket, and responses ahead of that request are still owed: every read goes to the
    /// handle, and only its own pause holds the reads.
    fn detach_parser_now(&self, rest_of_read_taken: bool) {
        let Some(connection) = self.open_connection() else {
            return;
        };
        connection.add_state(State::HTTP_NODE_PARSING_STOPPED);
        Self::set_raw_reads_enabled(connection, true);
        if rest_of_read_taken {
            connection.give_up_rest_of_read();
        }
        connection.add_state(State::HTTP_NODE_PARSER_DETACHED);
        connection.resume_reads(read_pause::BODY | read_pause::PARKED | read_pause::FLOOD);
    }

    fn detach_parser_if_due(&self) {
        if self.detaches_parser_after_read.get() {
            self.detach_parser_now(false);
        }
    }

    /// `socket.end()`: true if uWS shuts down later, behind the buffered response.
    fn shutdown_after_response_drains(&self) -> bool {
        let Some(connection) = self.open_connection().filter(|it| !it.is_shut_down()) else {
            return false;
        };
        self.flush_response_bytes_ahead();
        let has_unsent = connection.buffered_amount() != 0;
        connection.add_state(if has_unsent {
            State::HTTP_CONNECTION_CLOSE | State::HTTP_NODE_SHUTDOWN_AFTER_DRAIN
        } else {
            State::HTTP_NODE_HALF_CLOSED
        });
        has_unsent
    }

    /// `socket.end()` with nothing left to send: the FIN goes out now, and the reads go on until the peer's.
    ///
    /// With kqueue the reads are paused and resumed around it, or macOS 26 does not deliver the peer's close. The resume is
    /// after the shutdown, so that the change does not delete the one-shot filter that reports the end of the write side.
    /// For a socket that paused its reads, the resume that ends that pause does it.
    fn half_close(&self) {
        let Some(connection) = self.open_connection() else {
            return;
        };
        let cycles_reads = cfg!(any(target_os = "macos", target_os = "freebsd"))
            && connection.read_pause_reasons() & read_pause::SOCKET == 0;
        if cycles_reads {
            connection.pause_reads(read_pause::SOCKET);
        }
        connection.socket().shutdown();
        if !connection.is_closed() {
            connection.end_flood_pause_if_drained();
        }
        if cycles_reads && !connection.is_closed() {
            connection.resume_reads(read_pause::SOCKET);
        }
    }

    /// Hands the connection to the handle for good, for the request of the current response. False if it is closed or ending.
    ///
    /// SAFETY: `socket`, which every later connection of this socket comes from, is cleared before the connection
    /// leaves HTTP, and the copy that leaves is not used again.
    fn leave_http_now(&self, rest_of_read_taken: bool) -> bool {
        if self.open_connection().is_none() || self.handle.get().is_none() {
            return false;
        }
        self.flush_response_bytes_ahead();
        let open = self.open_connection().filter(|it| !it.is_shut_down());
        let (Some(connection), false) = (open, self.ended.get()) else {
            return false;
        };
        let mut response_bytes_written = 0;
        if let Some(response) = self.current_response() {
            response.take_back_connection(response.wrapper());
            response_bytes_written = response.get_bytes_written() as u64;
        }
        for queued in self.queued_responses.replace(VecDeque::new()) {
            queued.response.take_back_connection(queued.root.get());
        }
        let Some(handle) = self.handle.replace(None) else {
            return false;
        };
        self.socket.set(None);
        unsafe {
            connection.leave_http(rest_of_read_taken, |socket, leftovers| {
                handle.leave_http(socket, leftovers, response_bytes_written);
            });
        }
        self.detach();
        true
    }

    /// The object is collected. A VM that ends drops the task of `on_closed` without running it.
    pub(crate) fn finalize(&self) {
        self.close_handle(false);
        if let Some(connection) = self.connection() {
            connection.clear_socket_data();
            self.socket.set(None);
        }
        self.current_response.set(None);
        drop(self.queued_responses.replace(VecDeque::new()));
    }

    /// The `us_socket_t`, for `setSocketOptions()` of `bun:internal-for-testing`.
    pub(crate) fn us_socket(&self) -> Option<*mut us_socket_t> {
        self.socket.get().map(NonNull::as_ptr)
    }
}

/// What uWS reports.
impl NodeHttpSocket for NodeHTTPServerSocket {
    fn on_closed(this: &RefPtr<Self>, read_error: c_int, peer_ended: bool) {
        this.with_handle(SocketHandleRef::forget_connection);
        this.socket.set(None);
        this.close_read_error.set(read_error);
        this.peer_ended.set(peer_ended);
        if let Some(response) = this.current_response() {
            response.set_closed();
        }
        for queued in this.queued_responses.get() {
            queued.response.set_closed();
        }
        let vm = VirtualMachine::get();
        let has_callback = (this.this_value.try_get())
            .is_some_and(|value| js::callback_get_cached(value).is_some());
        if !has_callback || vm.is_shutting_down() {
            this.notify_responses_of_close();
            this.detach();
            return;
        }
        vm.enqueue_task(Task::new::<Self>(this.clone()));
    }

    fn on_drain(this: &RefPtr<Self>) {
        this.with_handle(SocketHandleRef::on_writable);
    }

    fn on_raw_read(this: &RefPtr<Self>, data: &[u8]) {
        this.with_handle(|handle| handle.on_data(data));
    }

    fn on_read_parsed(this: &RefPtr<Self>) {
        if this.open_connection().is_none() {
            return;
        }
        this.detach_parser_if_due();
        if let Some(response) = this.current_response() {
            response.on_read_parsed();
        }
    }

    fn on_parse_failed(this: &RefPtr<Self>) {
        this.detach_parser_if_due();
    }

    /// Every read restarts the socket's inactivity timer, and no listener hears of this one.
    fn on_unheard_read(this: &RefPtr<Self>) {
        let vm = VirtualMachine::get();
        let global = vm.global();
        let Some(duplex) = (this.this_value.try_get())
            .filter(|&value| Self::is_script_running(vm, value))
            .and_then(js::duplex_stream_get_cached)
        else {
            return;
        };
        let _entered = vm.enter_event_loop_scope();
        let restart_timer = || -> JsResult<JSValue> {
            match duplex.get(global, "_unrefTimer")? {
                Some(unref_timer) if unref_timer.is_callable() => {
                    unref_timer.call(global, duplex, &[])
                }
                _ => {
                    let message = format_args!("socket._unrefTimer is not a function");
                    Err(global.throw_type_error(message))
                }
            }
        };
        if let Err(error) = restart_timer() {
            let _ = report_error_or_terminate(global, error);
        }
    }

    /// `onclose(socket, head)`: the connection is open, and it is the socket's from here on. One that is ending stays, with its
    /// parser detached.
    fn on_upgrade_body_ended(this: &RefPtr<Self>, head: &[u8]) {
        if this.handle.get().is_none() {
            return;
        }
        let vm = VirtualMachine::get();
        let global = vm.global();
        let Some(value) = this.this_value.try_get() else {
            return;
        };
        let callback = js::callback_get_cached(value);
        let duplex = js::duplex_stream_get_cached(value);
        if !this.leave_http_now(false) {
            if this.open_connection().is_none() {
                return;
            }
            this.detach_parser_now(true);
        }
        let (Some(callback), Some(duplex)) = (callback, duplex) else {
            return;
        };
        if !Self::is_script_running(vm, value) {
            return;
        }
        let _entered = vm.enter_event_loop_scope();
        let called = ArrayBuffer::create_buffer(global, head)
            .and_then(|head| callback.call(global, value, &[duplex, head]));
        if let Err(error) = called {
            let _ = report_error_or_terminate(global, error);
        }
    }

    fn on_handshake(
        this: &RefPtr<Self>,
        success: c_int,
        verify_error: uws::us_bun_verify_error_t<'_>,
    ) {
        this.with_handle(|handle| handle.on_handshake(success, verify_error));
    }

    fn on_peer_ended(this: &RefPtr<Self>) -> bool {
        this.with_handle(SocketHandleRef::on_end)
    }

    /// If both sides have ended, no later event would close the socket.
    fn half_close_after_drain(this: &RefPtr<Self>) {
        let Some(connection) = this.connection() else {
            return;
        };
        let peer_ended = connection.state().contains(State::HTTP_NODE_PEER_ENDED);
        connection.add_state(State::HTTP_NODE_HALF_CLOSED);
        this.half_close();
        if peer_ended && this.open_connection().is_some() {
            this.close();
        }
    }
}

/// [`NodeHTTPServerSocket::finish_close`].
impl Taskable for NodeHTTPServerSocket {
    const TAG: TaskTag = task_tag::NodeHTTPServerSocketClosed;
    type Payload = RefPtr<Self>;
    fn release_unrun(this: RefPtr<Self>) {
        this.detach();
    }
    /// The callback carries its own.
    fn context(_: &RefPtr<Self>) -> ContextId {
        ContextId::NONE
    }
}

/// What `src/js/node/_http_server.ts` calls.
impl NodeHTTPServerSocket {
    fn field(value: Option<JSValue>, if_empty: JSValue) -> JSValue {
        value.unwrap_or(if_empty)
    }

    pub(crate) fn get_onclose(&self, this_value: JsWrapper<'_, Self>) -> JSValue {
        let callback = js::callback_get_cached(this_value.to_js());
        Self::field(
            callback.map(JSValue::without_async_context),
            JSValue::UNDEFINED,
        )
    }

    /// The callback continues the `Bun.ModuleGraph` whose script set it, if one did.
    pub(crate) fn set_onclose(
        &self,
        this_value: JsWrapper<'_, Self>,
        cx: &mut JsScope<'_>,
        value: JsLocal<'_>,
    ) {
        let (this_value, global, value) = (this_value.to_js(), cx.global(), value.to_js());
        if value.is_undefined_or_null() {
            js::callback_set_cached(this_value, global, JSValue::ZERO);
        } else if value.is_callable() {
            js::callback_set_cached(
                this_value,
                global,
                value.with_graph_context_if_needed(global),
            );
        }
    }

    pub(crate) fn get_response(&self, this_value: JsWrapper<'_, Self>) -> JSValue {
        Self::field(
            js::current_response_get_cached(this_value.to_js()),
            JSValue::NULL,
        )
    }

    pub(crate) fn get_duplex(&self, this_value: JsWrapper<'_, Self>) -> JSValue {
        Self::field(
            js::duplex_stream_get_cached(this_value.to_js()),
            JSValue::NULL,
        )
    }

    pub(crate) fn set_duplex(
        &self,
        this_value: JsWrapper<'_, Self>,
        cx: &mut JsScope<'_>,
        value: JsLocal<'_>,
    ) {
        let value = value.to_js();
        let stored = if value.is_object() {
            value
        } else {
            JSValue::ZERO
        };
        js::duplex_stream_set_cached(this_value.to_js(), cx.global(), stored);
    }

    pub(crate) fn get_closed(&self) -> bool {
        self.open_connection().is_none()
    }

    pub(crate) fn get_peer_ended(&self) -> bool {
        self.peer_ended.get()
    }

    /// The error of the read that closed the connection: `read ECONNRESET` for a peer's RST.
    pub(crate) fn get_close_error(&self, cx: &mut JsScope<'_>) -> JSValue {
        match self.close_read_error.get() {
            0 => JSValue::UNDEFINED,
            code => read_error_from_close_code(code).to_js(cx.global()),
        }
    }

    /// The FIN of `socket.end()` has left. It waits for bytes that are still queued.
    pub(crate) fn get_fin_sent(&self) -> bool {
        self.ended.get()
            && self
                .open_connection()
                .is_some_and(NodeHttpConnection::is_shut_down)
    }

    pub(crate) fn get_may_close_late(&self) -> bool {
        self.is_ssl
            && self
                .open_connection()
                .is_some_and(|it| !(it.is_shut_down() && it.has_fully_drained()))
    }

    pub(crate) fn do_close(&self, _: &mut JsScope<'_>) {
        if self.open_connection().is_some() {
            self.close();
        }
    }

    pub(crate) fn leave_http(&self, _: &mut JsScope<'_>, rest_of_read_taken: JsLocal<'_>) -> bool {
        self.leave_http_now(rest_of_read_taken.to_js() == JSValue::TRUE)
    }

    /// An accepted Upgrade request has a body. It is delivered through the request, and the connection leaves HTTP behind its
    /// last chunk.
    pub(crate) fn leave_http_after_body(&self, _: &mut JsScope<'_>) {
        if let Some(connection) = self.open_connection() {
            Self::set_raw_reads_enabled(connection, false);
            connection.add_state(State::HTTP_NODE_LEAVE_AFTER_BODY);
        }
    }

    pub(crate) fn set_raw_reads(&self, _: &mut JsScope<'_>, enabled: JsLocal<'_>) {
        if let Some(connection) = self.open_connection() {
            Self::set_raw_reads_enabled(connection, enabled.to_js() == JSValue::TRUE);
        }
    }

    /// The options are checked, but script can assign the properties of the server later.
    pub(crate) fn is_request_timed_out(
        &self,
        _: &mut JsScope<'_>,
        headers_timeout: f64,
        request_timeout: f64,
    ) -> bool {
        let milliseconds = |timeout: f64| {
            if timeout.is_finite() {
                timeout as u64
            } else {
                0
            }
        };
        let (headers, request) = (milliseconds(headers_timeout), milliseconds(request_timeout));
        self.open_connection()
            .is_some_and(|it| it.is_request_timed_out(headers, request))
    }

    pub(crate) fn detach_parser(&self, _: &mut JsScope<'_>, rest_of_read_taken: JsLocal<'_>) {
        self.detach_parser_now(rest_of_read_taken.to_js() == JSValue::TRUE);
    }

    /// The program took the reads from the parser, which finishes the read it is in, like llhttp.
    pub(crate) fn detach_parser_after_read(&self, _: &mut JsScope<'_>) {
        let finishes_read = !self.ended.get()
            && self
                .open_connection()
                .is_some_and(NodeHttpConnection::notify_when_read_parsed);
        if finishes_read {
            self.detaches_parser_after_read.set(true);
        } else {
            self.detach_parser_now(false);
        }
    }

    /// Node's `parser.finish()`, for the socket's 'end' listener. Returns whether the stream ended inside a message.
    pub(crate) fn finish_parsing(&self, _: &mut JsScope<'_>) -> bool {
        self.open_connection()
            .is_some_and(NodeHttpConnection::finish_parsing)
    }

    pub(crate) fn close_if_idle(&self, _: &mut JsScope<'_>) -> bool {
        self.open_connection()
            .is_some_and(NodeHttpConnection::close_if_idle)
    }

    /// `Object.defineProperties()` would read three descriptors for each connection.
    pub(crate) fn copy_accessors(
        &self,
        cx: &mut JsScope<'_>,
        to: JsLocal<'_>,
        from: JsLocal<'_>,
    ) -> JsResult<()> {
        unsafe extern "C" {
            safe fn NodeHTTPServer__copyAccessors(
                global: &JSGlobalObject,
                to: JSValue,
                from: JSValue,
            );
        }
        let global = cx.global();
        bun_jsc::from_js_host_call_generic(global, || {
            NodeHTTPServer__copyAccessors(global, to.to_js(), from.to_js())
        })
    }
}

/// What `req.socket._handle` asks of a connection that uWS owns: `InternalSocket::UwsHttp` in src/uws_sys/socket.rs, a layer
/// below this one.
mod handle_calls {
    use super::*;

    /// SAFETY: `data` is valid for `len` bytes.
    #[unsafe(no_mangle)]
    unsafe extern "C" fn Bun__NodeHTTPServerSocket__write(
        socket: &us_socket_t,
        ssl: bool,
        data: *const u8,
        len: usize,
    ) {
        removable_definition!(NodeHttp, Bun__NodeHTTPServerSocket__write);
        let Some(this) = NodeHTTPServerSocket::of_open(ssl, socket) else {
            return;
        };
        if this.ended.get() {
            return;
        }
        this.flush_response_bytes_ahead();
        if let Some(connection) = this.connection() {
            connection.write(unsafe { bun_core::ffi::slice(data, len) });
        }
        this.update_parked();
    }

    /// A parse stops at the FIN and reports no end of the read, so a parser that is to be detached then is detached now.
    #[unsafe(no_mangle)]
    extern "C" fn Bun__NodeHTTPServerSocket__shutdown(socket: &us_socket_t, ssl: bool) {
        removable_definition!(NodeHttp, Bun__NodeHTTPServerSocket__shutdown);
        let Some(this) = NodeHTTPServerSocket::of_open(ssl, socket) else {
            return;
        };
        if this.ended.replace(true) {
            return;
        }
        this.detach_parser_if_due();
        if !this.shutdown_after_response_drains() {
            this.half_close();
        }
    }

    #[unsafe(no_mangle)]
    extern "C" fn Bun__NodeHTTPServerSocket__close(socket: &us_socket_t, ssl: bool, code: c_int) {
        removable_definition!(NodeHttp, Bun__NodeHTTPServerSocket__close);
        let Some(this) = NodeHTTPServerSocket::of_open(ssl, socket) else {
            return;
        };
        if code == CloseCode::failure as c_int {
            socket.close(CloseCode::failure);
            return;
        }
        if this
            .connection()
            .is_some_and(closes_behind_pending_shutdown)
        {
            return;
        }
        this.close();
    }

    /// `destroySoon()`, in the writable event that sent the bytes the FIN waited for: the response hears of that event first.
    /// With the FIN out, that event was the last, and only sealed TLS records can still hold the close back.
    fn closes_behind_pending_shutdown(connection: NodeHttpConnection<'_>) -> bool {
        let state = connection.state();
        if !state.contains(State::HTTP_NODE_SHUTDOWN_AFTER_DRAIN) || !connection.has_fully_drained()
        {
            return false;
        }
        if state.contains(State::HTTP_NODE_HALF_CLOSED) {
            return connection.close_waits_for_spill();
        }
        connection.change_state(
            State::HTTP_NODE_SHUTDOWN_AFTER_DRAIN,
            State::HTTP_NODE_CLOSE_AFTER_DRAIN,
        );
        true
    }

    #[unsafe(no_mangle)]
    extern "C" fn Bun__NodeHTTPServerSocket__setReadsPaused(
        socket: &us_socket_t,
        ssl: bool,
        paused: bool,
    ) {
        removable_definition!(NodeHttp, Bun__NodeHTTPServerSocket__setReadsPaused);
        let Some(this) = NodeHTTPServerSocket::of_open(ssl, socket) else {
            return;
        };
        if let Some(connection) = this.connection() {
            if paused {
                connection.pause_reads(read_pause::SOCKET);
            } else {
                connection.resume_reads(read_pause::SOCKET);
            }
        }
        this.update_parked();
    }
}

/// The close of the WebSocket that the `ws` package made of a connection. Its close handler runs right behind
/// `on_adopted_web_socket_closed`, and ws.ts has to hear it before the socket's 'close'.
pub(crate) struct WebSocketHandleClosed(SocketHandleRef);

impl WebSocketHandleClosed {
    /// SAFETY: `handle` is the ref that `prepare_for_web_socket` was given, on a `NewSocket<SSL>`.
    pub(crate) unsafe extern "C" fn on_adopted_web_socket_closed<const SSL: bool>(
        handle: *mut c_void,
        socket: &us_socket_t,
    ) {
        let handle = unsafe { SocketHandleRef::from_raw(SSL, handle) };
        handle.forget_web_socket(web_socket_sent_everything(SSL, socket));
        let vm = VirtualMachine::get();
        if vm.is_shutting_down() {
            handle.on_close(0, false);
            return;
        }
        vm.enqueue_task(Task::from_boxed(Box::new(Self(handle))));
    }

    pub(crate) fn run(self) {
        let vm = VirtualMachine::get();
        self.0.on_close(
            0,
            vm.script_execution_status() == ScriptExecutionStatus::Running,
        );
    }
}

impl bun_event_loop::BoxedTask for WebSocketHandleClosed {
    const TAG: TaskTag = task_tag::NodeHTTPWebSocketClosed;
    fn release_unrun(self: Box<Self>) {
        self.0.on_close(0, false);
    }
    /// The handlers of the handle enter theirs.
    fn context(&self) -> ContextId {
        ContextId::NONE
    }
}
