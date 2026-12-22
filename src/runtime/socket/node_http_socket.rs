//! `req.socket._handle` of a node:http server: a `TCPSocket` / `TLSSocket` over `InternalSocket::UwsHttp` until `leave_http` adopts the `us_socket_t`.

use core::ffi::{c_int, c_void};
use core::mem::ManuallyDrop;
use std::rc::Rc;

use bun_jsc::virtual_machine::VirtualMachine;
use bun_jsc::{JSGlobalObject, JSValue, JsResult};
use bun_ptr::{AsCtxPtr as _, RefPtr};
use bun_uws::{self as uws, SocketOwnerRef, SocketWithOwner, UnownedSocket, us_socket_t};
use bun_uws_sys::node_http::{Leftovers, NodeHttpConnection, prepare_for_web_socket};
use bun_websocket::deflate::Params;

use super::{Handlers, NewSocket, SocketFlags, TCPSocket, TLSSocket};
use crate::dispatch::fold;
use crate::server::node_http_server_socket::WebSocketHandleClosed;
use crate::server::{AnyServer, NodeHTTPResponse, NodeHTTPServerSocket, ServerWebSocket};

type Transport<'a, const SSL: bool> = uws::NewSocketHandler<'a, SSL>;

/// What the handle of each connection of one node:http server starts with, as a `Listener` has it for its connections.
pub(crate) struct AcceptedSocketConfig {
    pub(crate) handlers: Rc<Handlers>,
    /// `ALPNProtocols`, in wire format.
    pub(crate) protos: Option<Box<[u8]>>,
    /// The handle's first `data`, where node:net's `open` handler finds its accept function. The server wrapper's `socketData` slot keeps it alive.
    pub(crate) data: JSValue,
}

impl<const SSL: bool> NewSocket<SSL> {
    /// The handle of an open connection of the server that `config` is for, with the connection's ref on it, which
    /// `connection_ref` does not drop. `forget_connection` detaches the transport, or `leave_http` makes the socket its own.
    fn accept_from_http(
        config: &AcceptedSocketConfig,
        connection: NodeHttpConnection<'_>,
    ) -> RefPtr<Self> {
        let this = Self::new(Some(Rc::clone(&config.handlers)));
        let connection_ref = ManuallyDrop::new(SocketOwnerRef::new(Some(this.clone())));
        let transport = unsafe { Transport::from_uws_http(connection.socket()) };
        unsafe { SocketWithOwner::new(&connection_ref, transport) }.attach();
        this.protos.set(config.protos.clone());
        this.update_flags(|f| {
            f.set(
                SocketFlags::REJECT_UNAUTHORIZED,
                SSL && connection.rejects_unauthorized(),
            );
            f.insert(
                SocketFlags::NO_DELAY
                    | SocketFlags::HELD_BY_SERVER
                    | SocketFlags::BELONGS_TO_NODE_NET,
            );
        });
        let global = config.handlers.global_object;
        Self::data_set_cached(this.get_this_value(&global), &global, config.data);
        unsafe { RefPtr::from_raw(this.as_ptr()) }
    }

    /// The connection, while uWS owns it: `accept_from_http` attached the socket, and it is replaced when the connection closes
    /// or leaves HTTP.
    fn http_connection(&self) -> Option<NodeHttpConnection<'_>> {
        match self.socket.get().socket {
            uws::InternalSocket::UwsHttp(s) => Some(unsafe { NodeHttpConnection::new(SSL, s) }),
            _ => None,
        }
    }

    /// Bytes read from the connection, after TLS decryption. uWS counts them while it owns the connection.
    pub(crate) fn total_bytes_read(&self) -> u64 {
        self.http_connection()
            .map_or_else(|| self.bytes_read.get(), NodeHttpConnection::bytes_read)
    }

    /// What `socket.write()` wrote and the bodies of the finished responses, plus the body of the response that has the connection while uWS owns it.
    pub(crate) fn total_bytes_written(&self) -> u64 {
        let of_response = (self.http_connection())
            .and_then(response_on)
            .map_or(0, |response| response.get_bytes_written() as u64);
        self.bytes_written.get() + of_response
    }

    /// The bytes that the kernel hasn't taken yet, sealed TLS records too. uWS holds them while it owns the connection, and the response that has it counts the tail that it sends from the caller's buffer too.
    pub(crate) fn write_queue_size(&self) -> u64 {
        let Some(connection) = self.http_connection() else {
            return self.buffered_data_for_node_net.get().len() as u64
                + u64::from(self.socket.get().ssl_spill_len());
        };
        let of_response =
            response_on(connection).map_or(0, |response| response.get_buffered_amount());
        connection.buffered_amount().max(of_response) + u64::from(connection.spill_len())
    }

    /// uWS has let go of `s`, which is open, and has destructed its ext: nothing here may ask the `UwsHttp` transport. `unsent` is what uWS accepted and the kernel hasn't taken.
    fn leave_http(
        self: RefPtr<Self>,
        s: UnownedSocket<'_>,
        unsent: &[u8],
        reads_paused: bool,
        bytes_read: u64,
        response_bytes_written: u64,
    ) {
        self.bytes_read.set(bytes_read);
        self.bytes_written
            .set(self.bytes_written.get() + response_bytes_written);
        let handlers = self.get_handlers();
        let vm = VirtualMachine::get();
        let loop_ = vm.uws_loop();
        let group = vm
            .client_socket_groups_in(vm.context_of(handlers.context()))
            .bun_connect_group::<SSL>(loop_);
        let adopted = group.adopt(s, self.clone());
        debug_assert!(adopted, "the caller checks that the socket is open");
        self.update_flags(|f| f.remove(SocketFlags::HELD_BY_SERVER));
        if self.ref_pollref_on_connect.get() {
            self.poll_ref.ref_(bun_io::js_vm_ctx());
        }
        // Every reason but the handle's own pause, which is node:net's full buffer, belonged to the HTTP connection.
        if reads_paused && !self.flags.get().contains(SocketFlags::IS_PAUSED) {
            self.socket.get().resume_stream();
        }
        if !unsent.is_empty() {
            self.buffered_data_for_node_net
                .with_mut(|queued| bun_core::handle_oom(queued.append_slice(unsent)));
            fold(self.on_writable());
        }
    }
}

/// What the `ws` package negotiated for one connection. `handshake` is the whole 101 response head.
pub(crate) struct WebSocketUpgrade<'a> {
    pub(crate) websocket: JSValue,
    pub(crate) handlers: JSValue,
    pub(crate) handshake: &'a [u8],
    pub(crate) behavior: uws::WebSocketBehavior,
    pub(crate) deflate_params: Option<Params>,
}

fn response_on(connection: NodeHttpConnection<'_>) -> Option<RefPtr<NodeHTTPResponse>> {
    connection
        .socket_data::<NodeHTTPServerSocket>()?
        .current_response()
}

impl<const SSL: bool> NewSocket<SSL> {
    /// The open `us_socket_t` of a connection that `server_handlers`' server accepted and that has left HTTP with nothing queued.
    fn socket_for_web_socket(
        &self,
        server_handlers: Option<&Rc<Handlers>>,
    ) -> Option<&us_socket_t> {
        let accepted_by_server = matches!(
            (self.handlers.get(), server_handlers),
            (Some(own), Some(servers)) if Rc::ptr_eq(own, servers)
        );
        let socket = self.socket.get();
        self.own_connected_socket().filter(|_| {
            accepted_by_server
                && !socket.is_closed()
                && !socket.is_shutdown()
                && self.buffered_data_for_node_net.get().len() == 0
        })
    }

    /// Makes the connection a WebSocket of `server` for the `ws` package. Returns the `ServerWebSocket`, or `None` with nothing written.
    pub(crate) fn become_web_socket(
        &self,
        global: &JSGlobalObject,
        server: AnyServer,
        server_handlers: Option<&Rc<Handlers>>,
        upgrade: &WebSocketUpgrade<'_>,
    ) -> JsResult<Option<JSValue>> {
        if server.terminated() || self.socket_for_web_socket(server_handlers).is_none() {
            return Ok(None);
        }
        server.init_ws_package_handlers(global, upgrade.handlers)?;
        // That read properties of an object, which can run script.
        let Some(s) = self.socket_for_web_socket(server_handlers) else {
            return Ok(None);
        };
        // SAFETY: its ext holds only the ref on this socket. `forget_web_socket` detaches it.
        let adopted =
            unsafe { adopt_into_web_socket(SSL, s, self.as_ctx_ptr().cast(), server, upgrade) };
        let Some(ws) = adopted else {
            return Ok(None);
        };
        self.update_flags(|f| f.insert(SocketFlags::HELD_BY_SERVER));
        self.bytes_written
            .set(self.bytes_written.get() + upgrade.handshake.len() as u64);
        // The server holds the event loop for its WebSockets.
        self.poll_ref.unref(bun_io::js_vm_ctx());
        if self.flags.get().contains(SocketFlags::IS_PAUSED) {
            self.update_flags(|f| f.remove(SocketFlags::IS_PAUSED));
            self.socket.get().resume_stream();
        }
        Ok(Some(ws))
    }
}

/// SAFETY: `s` is from `socket_for_web_socket`. Its ext holds only the ref on `handle`, which the WebSocket keeps as its socket data. `None` with nothing written.
unsafe fn adopt_into_web_socket(
    ssl: bool,
    s: &us_socket_t,
    handle: *mut c_void,
    server: AnyServer,
    upgrade: &WebSocketUpgrade<'_>,
) -> Option<JSValue> {
    let handler = server.ws_package_handler()?;
    let context = server.ws_package_context(upgrade.behavior)?;
    let ws = ServerWebSocket::init_for_ws_package(handler.get(), upgrade.websocket).payload_guard();
    // SAFETY: the caller's contract. `context` is for `WsPackageSocket`, a transparent wrapper of the type of `ws`.
    // `ws` is rooted by `init` until `on_close`, then by the stack frame of any event that `Close` is nested in.
    unsafe {
        let on_closed = if ssl {
            WebSocketHandleClosed::on_adopted_web_socket_closed::<true>
        } else {
            WebSocketHandleClosed::on_adopted_web_socket_closed::<false>
        };
        prepare_for_web_socket(s, handle, on_closed);
        let user_data = ws.as_ptr().cast();
        context.adopt(s, ssl, user_data, upgrade.deflate_params, upgrade.handshake);
    }
    Some(ws.to_js())
}

/// The connection's ref on its handle. Script can release it: clone a borrow before script runs.
#[derive(Clone)]
pub(crate) enum SocketHandleRef {
    Tcp(RefPtr<TCPSocket>),
    Tls(RefPtr<TLSSocket>),
}

macro_rules! with_handle {
    ($handle:expr, |$this:ident| $body:expr) => {
        match $handle {
            SocketHandleRef::Tcp($this) => $body,
            SocketHandleRef::Tls($this) => $body,
        }
    };
}

/// What uWS and the HTTP side of a connection tell the handle.
impl SocketHandleRef {
    pub(crate) fn accept_from_http(
        config: &AcceptedSocketConfig,
        connection: NodeHttpConnection<'_>,
    ) -> Self {
        if connection.is_ssl() {
            Self::Tls(TLSSocket::accept_from_http(config, connection))
        } else {
            Self::Tcp(TCPSocket::accept_from_http(config, connection))
        }
    }

    /// SAFETY: `handle` is a ref on a `NewSocket` whose `SSL` is `ssl`, which the result takes over.
    pub(crate) unsafe fn from_raw(ssl: bool, handle: *mut c_void) -> Self {
        unsafe {
            if ssl {
                Self::Tls(RefPtr::from_raw(handle.cast()))
            } else {
                Self::Tcp(RefPtr::from_raw(handle.cast()))
            }
        }
    }

    /// node:net's accept path, which emits 'connection'. A listener can close the connection.
    pub(crate) fn on_open(&self) {
        with_handle!(self.clone(), |this| fold(this.on_open()))
    }

    /// uWS has sent all that it buffered for the connection.
    pub(crate) fn on_writable(&self) {
        with_handle!(self.clone(), |this| fold(this.on_writable()))
    }

    /// A read that the JS socket gets before the HTTP parser does.
    pub(crate) fn on_data(&self, data: &[u8]) {
        with_handle!(self.clone(), |this| fold(this.on_data(data)))
    }

    pub(crate) fn on_end(&self) {
        with_handle!(self.clone(), |this| fold(this.on_end()))
    }

    /// The TLS handshake ended. The socket can be closed when this returns.
    pub(crate) fn on_handshake(
        &self,
        success: c_int,
        verify_error: uws::us_bun_verify_error_t<'_>,
    ) {
        if let Self::Tls(this) = self {
            fold(this.clone().on_handshake(success, verify_error));
        }
    }

    /// Another response takes the connection from one that wrote `bytes` of body.
    pub(crate) fn add_bytes_written(&self, bytes: u64) {
        with_handle!(self, |this| this
            .bytes_written
            .set(this.bytes_written.get() + bytes))
    }

    /// uWS closed the connection and is about to free the `us_socket_t`. JavaScript hears of it in `on_close`.
    pub(crate) fn forget_connection(&self) {
        with_handle!(self, |this| {
            this.bytes_read.set(this.total_bytes_read());
            this.bytes_written.set(this.total_bytes_written());
            this.socket.detach()
        })
    }

    /// The WebSocket that `become_web_socket` made of the connection closed.
    pub(crate) fn forget_web_socket(&self, sent_everything: bool) {
        with_handle!(self, |this| {
            this.update_flags(|f| f.set(SocketFlags::CLOSED_WITH_ALL_DATA_SENT, sent_everything));
            this.socket.detach();
            // `on_close` comes after the socket is freed.
            this.forget_socket_without_close_event()
        })
    }

    pub(crate) fn on_close(self, read_error: c_int, runs_script: bool) {
        with_handle!(self, |this| {
            this.socket.detach();
            this.update_flags(|f| f.remove(SocketFlags::HELD_BY_SERVER));
            if !runs_script {
                this.update_flags(|f| f.insert(SocketFlags::CLOSED_SILENTLY));
            }
            fold(this.on_close(Transport::default(), read_error))
        })
    }

    /// The ext slot of `socket` takes over the connection's ref. The connection is open, and has just left HTTP.
    pub(crate) fn leave_http(
        self,
        socket: UnownedSocket<'_>,
        leftovers: Leftovers<'_>,
        response_bytes_written: u64,
    ) {
        with_handle!(self, |this| this.leave_http(
            socket,
            leftovers.unsent.as_slice(),
            leftovers.reads_paused,
            leftovers.bytes_read,
            response_bytes_written
        ))
    }
}

/// The HTTP side of a connection that uWS owns, a `NodeHTTPServerSocket`. `None` for every other socket.
pub(crate) fn http_connection_of<const SSL: bool>(socket: &NewSocket<SSL>) -> Option<JSValue> {
    NodeHTTPServerSocket::object_of(socket.http_connection()?)
}
