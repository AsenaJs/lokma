//! What a `node:http` server asks of the connections that uWS parses, and what uWS tells it about them.

use core::ffi::{c_int, c_void};
use core::marker::PhantomData;
use core::mem::{ManuallyDrop, MaybeUninit};
use core::ptr::NonNull;

use bun_core::ffi::FfiSlice;
use bun_core::vec::BorrowedBuf;
use bun_http1::{BodyFraming, ResponseHead, Texts};
use bun_ptr::{AnyRefCounted, RefPtr};

use crate::response::{Http1Response, State, StoredResponse};
use crate::{UnownedSocket, UsIoVec, us_bun_verify_error_t, us_socket_t};

/// Why the reads of a connection are paused: `READ_PAUSE_*` in HttpResponseData.h.
pub mod read_pause {
    /// The reader of the request body is full.
    pub const BODY: u8 = 1;
    /// Pipelined requests wait behind the response in flight.
    pub const PARKED: u8 = 2;
    /// Responses are backed up.
    pub const FLOOD: u8 = 4;
    /// The JavaScript socket stopped reading.
    pub const SOCKET: u8 = 8;
}

/// The owner of the JavaScript side of a connection. uWS calls it with a ref of its own.
pub trait NodeHttpSocket: AnyRefCounted + Sized + 'static {
    /// `read_error` is 0, or the error of the read that failed. `peer_ended`: the peer sent its FIN first.
    fn on_closed(this: &RefPtr<Self>, read_error: c_int, peer_ended: bool);
    fn on_drain(this: &RefPtr<Self>);
    fn on_raw_read(this: &RefPtr<Self>, data: &[u8]);
    fn on_read_parsed(this: &RefPtr<Self>);
    fn on_parse_failed(this: &RefPtr<Self>);
    fn on_unheard_read(this: &RefPtr<Self>);
    fn on_upgrade_body_ended(this: &RefPtr<Self>, head: &[u8]);
    fn on_handshake(this: &RefPtr<Self>, success: c_int, verify_error: us_bun_verify_error_t<'_>);
    fn on_peer_ended(this: &RefPtr<Self>) -> bool;
    fn half_close_after_drain(this: &RefPtr<Self>);
}

/// `uWS::NodeHttpSocketHooks` in HttpContextData.h.
#[repr(C)]
pub struct NodeHttpSocketHooks {
    on_closed: unsafe extern "C" fn(*mut c_void, c_int, bool),
    on_drain: unsafe extern "C" fn(*mut c_void),
    on_raw_read: unsafe extern "C" fn(*mut c_void, *const u8, c_int),
    on_read_parsed: unsafe extern "C" fn(*mut c_void),
    on_parse_failed: unsafe extern "C" fn(*mut c_void),
    on_unheard_read: unsafe extern "C" fn(*mut c_void),
    on_upgrade_body_ended: unsafe extern "C" fn(*mut c_void, *const u8, usize),
    on_handshake: unsafe extern "C" fn(*mut c_void, c_int, us_bun_verify_error_t<'_>),
    on_peer_ended: unsafe extern "C" fn(*mut c_void) -> bool,
    half_close_after_drain: unsafe extern "C" fn(*mut c_void),
}

struct HooksOf<T>(PhantomData<T>);

/// SAFETY of each function: the first argument is what [`NodeHttpConnection::set_socket_data`] was given, which is alive
/// for as long as it is set. The bytes are valid for the call.
impl<T: NodeHttpSocket> HooksOf<T> {
    const HOOKS: NodeHttpSocketHooks = NodeHttpSocketHooks {
        on_closed: Self::on_closed,
        on_drain: Self::on_drain,
        on_raw_read: Self::on_raw_read,
        on_read_parsed: Self::on_read_parsed,
        on_parse_failed: Self::on_parse_failed,
        on_unheard_read: Self::on_unheard_read,
        on_upgrade_body_ended: Self::on_upgrade_body_ended,
        on_handshake: Self::on_handshake,
        on_peer_ended: Self::on_peer_ended,
        half_close_after_drain: Self::half_close_after_drain,
    };

    unsafe fn of(data: *mut c_void) -> RefPtr<T> {
        unsafe { RefPtr::init_ref(data.cast()) }
    }

    unsafe extern "C" fn on_closed(data: *mut c_void, read_error: c_int, peer_ended: bool) {
        T::on_closed(&unsafe { Self::of(data) }, read_error, peer_ended)
    }

    unsafe extern "C" fn on_drain(data: *mut c_void) {
        T::on_drain(&unsafe { Self::of(data) })
    }

    unsafe extern "C" fn on_raw_read(data: *mut c_void, bytes: *const u8, len: c_int) {
        let len = usize::try_from(len).unwrap_or(0);
        T::on_raw_read(&unsafe { Self::of(data) }, unsafe {
            bun_core::ffi::slice(bytes, len)
        })
    }

    unsafe extern "C" fn on_read_parsed(data: *mut c_void) {
        T::on_read_parsed(&unsafe { Self::of(data) })
    }

    unsafe extern "C" fn on_parse_failed(data: *mut c_void) {
        T::on_parse_failed(&unsafe { Self::of(data) })
    }

    unsafe extern "C" fn on_unheard_read(data: *mut c_void) {
        T::on_unheard_read(&unsafe { Self::of(data) })
    }

    unsafe extern "C" fn on_upgrade_body_ended(data: *mut c_void, head: *const u8, len: usize) {
        T::on_upgrade_body_ended(&unsafe { Self::of(data) }, unsafe {
            bun_core::ffi::slice(head, len)
        })
    }

    unsafe extern "C" fn on_handshake(
        data: *mut c_void,
        success: c_int,
        verify_error: us_bun_verify_error_t<'_>,
    ) {
        T::on_handshake(&unsafe { Self::of(data) }, success, verify_error)
    }

    unsafe extern "C" fn on_peer_ended(data: *mut c_void) -> bool {
        T::on_peer_ended(&unsafe { Self::of(data) })
    }

    unsafe extern "C" fn half_close_after_drain(data: *mut c_void) {
        T::half_close_after_drain(&unsafe { Self::of(data) })
    }
}

/// The hooks for [`App::enable_node_http`](crate::app::App::enable_node_http).
pub fn hooks<T: NodeHttpSocket>() -> &'static NodeHttpSocketHooks {
    const { &HooksOf::<T>::HOOKS }
}

/// What an HTTP connection leaves to the next owner of its socket.
#[repr(C)]
pub struct Leftovers<'a> {
    /// What was accepted for sending and the kernel hasn't taken.
    pub unsent: FfiSlice<'a>,
    pub bytes_read: u64,
    pub reads_paused: bool,
}

/// An open connection of a `node:http` server that uWS owns. Its ext is a `uWS::NodeHttpResponseData`.
#[derive(Clone, Copy)]
#[repr(transparent)]
pub struct NodeHttpConnection<'a>(Http1Response<'a>);

impl<'a> NodeHttpConnection<'a> {
    /// SAFETY: uWS accepted `socket` for an HTTP server whose TLS is `ssl`, and the connection has not left HTTP.
    pub unsafe fn new(ssl: bool, socket: &'a us_socket_t) -> Self {
        Self(Http1Response(ssl, socket))
    }

    pub fn is_ssl(self) -> bool {
        self.0.0
    }

    pub fn socket(self) -> &'a us_socket_t {
        self.0.1
    }

    /// SAFETY: as for [`StoredResponse::new`].
    pub unsafe fn stored_response(self) -> StoredResponse {
        unsafe { StoredResponse::new(self.0.into()) }
    }

    /// `bun --hot` can give a `node:http` server the listener of a `Bun.serve` server, whose connections have a smaller ext.
    pub fn has_node_block(self) -> bool {
        c::uws_node_http_has_block(&self.0)
    }

    /// What [`set_socket_data`](Self::set_socket_data) was given. `T` is the type that the app has the [`hooks`] of.
    pub fn socket_data<T: NodeHttpSocket>(self) -> Option<RefPtr<T>> {
        let data = NonNull::new(c::uws_node_http_socket_data(&self.0))?;
        Some(unsafe { RefPtr::init_ref(data.as_ptr().cast()) })
    }

    /// SAFETY: `data` is a live `T`, and it is replaced or cleared before it is freed. The app has the [`hooks`] of `T`.
    pub unsafe fn set_socket_data<T: NodeHttpSocket>(self, data: *mut T) {
        c::uws_node_http_set_socket_data(&self.0, data.cast());
    }

    pub fn clear_socket_data(self) {
        c::uws_node_http_set_socket_data(&self.0, core::ptr::null_mut());
    }

    pub fn state(self) -> State {
        c::uws_res_state(&self.0)
    }

    pub fn change_state(self, cleared: State, set: State) {
        c::uws_node_http_change_state(&self.0, cleared, set);
    }

    pub fn add_state(self, set: State) {
        self.change_state(State::empty(), set);
    }

    pub fn is_closed(self) -> bool {
        self.socket().is_closed()
    }

    pub fn is_shut_down(self) -> bool {
        self.socket().is_shutdown()
    }

    /// What the head that was just parsed says about its response, for [`begin_queued_response`](Self::begin_queued_response).
    pub fn state_for_request(self, is_ancient: bool) -> State {
        c::uws_node_http_state_for_request(&self.0, is_ancient)
    }

    /// Requests were dispatched whose responses wait for the connection.
    pub fn has_queued_responses(self) -> bool {
        c::uws_node_http_has_queued_responses(&self.0)
    }

    pub fn begin_queued_response(self, request_state: State) {
        c::uws_node_http_begin_queued_response(&self.0, request_state);
    }

    /// `trailers`: `name: value\r\n` lines, for between the last chunk and the final CRLF of the response in flight.
    pub fn set_response_trailers(self, trailers: &[u8]) {
        c::uws_node_http_set_response_trailers(&self.0, &UsIoVec::new(trailers));
    }

    pub fn pause_reads(self, reason: u8) {
        c::uws_node_http_pause_reads(&self.0, reason);
    }

    pub fn resume_reads(self, reasons: u8) {
        c::uws_node_http_resume_reads(&self.0, reasons);
    }

    pub fn read_pause_reasons(self) -> u8 {
        c::uws_node_http_read_pause_reasons(&self.0)
    }

    pub fn end_flood_pause_if_drained(self) {
        c::uws_node_http_end_flood_pause_if_drained(&self.0);
    }

    /// The program has what follows the head in the read that is being parsed.
    pub fn give_up_rest_of_read(self) {
        c::uws_node_http_give_up_rest_of_read(&self.0);
    }

    pub fn set_parked(self, parked: bool) {
        c::uws_node_http_set_parked(&self.0, parked);
    }

    /// uWS is parsing a read of this connection, further up the stack.
    pub fn is_parsing(self) -> bool {
        c::uws_node_http_is_parsing(&self.0)
    }

    /// Asks for [`NodeHttpSocket::on_read_parsed`]. False if no read of this connection is being parsed: the state of its body is exact.
    pub fn notify_when_read_parsed(self) -> bool {
        let is_parsing = self.is_parsing();
        if is_parsing {
            self.add_state(State::HTTP_NODE_NOTIFY_READ_PARSED);
        }
        is_parsing
    }

    /// Node's `parser.finish()`. Returns whether the stream ended inside a message. The connection can be closed then.
    pub fn finish_parsing(self) -> bool {
        c::uws_node_http_finish_parsing(&self.0)
    }

    /// Returns whether it closed the connection.
    pub fn close_if_idle(self) -> bool {
        c::uws_node_http_close_if_idle(&self.0)
    }

    pub fn close_after_message_if_parsing(self) -> bool {
        c::uws_res_close_after_message_if_parsing(&self.0, false)
    }

    /// After TLS decryption.
    pub fn bytes_read(self) -> u64 {
        c::uws_node_http_bytes_read(&self.0)
    }

    /// Whether the request that is being received has taken longer than a timeout, where 0 is none. Says so once per message.
    pub fn is_request_timed_out(self, headers_timeout_ms: u64, request_timeout_ms: u64) -> bool {
        c::uws_node_http_is_request_timed_out(&self.0, headers_timeout_ms, request_timeout_ms)
    }

    pub fn buffered_amount(self) -> u64 {
        c::uws_res_get_buffered_amount(&self.0)
    }

    pub fn has_fully_drained(self) -> bool {
        c::uws_res_has_fully_drained(&self.0)
    }

    /// Sealed TLS records that the kernel hasn't taken.
    pub fn spill_len(self) -> u32 {
        self.socket().ssl_spill_pending()
    }

    pub fn close_waits_for_spill(self) -> bool {
        c::us_socket_ssl_close_waits_for_spill(self.socket()) != 0
    }

    pub fn rejects_unauthorized(self) -> bool {
        c::us_socket_rejects_unauthorized(self.socket()) != 0
    }

    pub fn uncork(self) {
        c::uws_res_uncork(&self.0);
    }

    /// uWS buffers what the kernel doesn't take.
    pub fn write(self, data: &[u8]) {
        c::uws_res_write_informational(&self.0, &UsIoVec::new(data));
    }

    /// Ends the connection's time as HTTP and hands its socket to `next`, which gives it its next owner at once.
    /// The socket data of the connection is gone. C++ calls `next` once, through `call`, which reads it out of the context.
    ///
    /// SAFETY: no copy of this connection is used from the moment `next` runs: every one of them points at the
    /// destructed socket data.
    pub unsafe fn leave_http<F>(self, rest_of_read_taken: bool, next: F)
    where
        F: FnOnce(UnownedSocket<'_>, Leftovers<'_>),
    {
        /// SAFETY: `context` is the `F` below, which is read once.
        unsafe extern "C" fn call<F: FnOnce(UnownedSocket<'_>, Leftovers<'_>)>(
            context: *mut c_void,
            socket: UnownedSocket<'_>,
            leftovers: Leftovers<'_>,
        ) {
            let next = unsafe { context.cast::<F>().read() };
            next(socket, leftovers);
        }
        let mut next = ManuallyDrop::new(next);
        let context = (&raw mut next).cast();
        unsafe { c::uws_node_http_leave(&self.0, rest_of_read_taken, context, call::<F>) };
    }

    /// Writes `head` and what follows it, which JavaScript has not begun yet, where a single copy does it.
    /// False: nothing was written.
    pub fn try_write_response<'t>(
        self,
        head: &mut ResponseHead<'t, impl Texts<'t>>,
        body: &[u8],
        part: BodyPart,
    ) -> bool {
        let mut state = self.state() | state_of(head);
        let framed_otherwise = State::HTTP_WRITE_CALLED
            | State::HTTP_END_CALLED
            | State::HTTP_CONNECTION_CLOSE
            | State::HTTP_WROTE_TRANSFER_ENCODING_HEADER
            | State::HTTP_ANCIENT_REQUEST
            | State::HTTP_FRAMING_DECIDED
            | State::HTTP_NODE_HAS_RESPONSE_TRAILERS;
        if state.intersects(framed_otherwise) || c::uws_node_http_has_sent_body(&self.0) {
            return false;
        }
        let has_length = state.contains(State::HTTP_WROTE_CONTENT_LENGTH_HEADER);
        if let BodyPart::First = part {
            if !has_length {
                return false;
            }
            state |= State::HTTP_WRITE_CALLED;
        }
        let mut digits = bun_core::fmt::ItoaBuf::new();
        let length: [&[u8]; 3] = if has_length {
            [b""; 3]
        } else {
            let digits = bun_core::fmt::itoa(&mut digits, body.len());
            [b"Content-Length: ", digits, b"\r\n"]
        };
        let len = head.len() + length.iter().map(|it| it.len()).sum::<usize>() + 2 + body.len();
        let Some(room) = self.reserve_in_cork_buffer(len) else {
            return false;
        };
        state |= State::HTTP_WROTE_CONTENT_LENGTH_HEADER | State::HTTP_FRAMING_DECIDED;
        self.change_state(
            State::HTTP_BODY_MASK,
            state.difference(State::HTTP_BODY_MASK),
        );
        let mut out = BorrowedBuf::from(room);
        head.write_to(out.unfilled());
        for piece in length {
            out.unfilled().append(piece);
        }
        out.unfilled().append(b"\r\n");
        out.unfilled().append(body);
        if let BodyPart::First = part {
            c::uws_res_reset_timeout(&self.0);
        }
        true
    }

    /// Writes `head` ahead of a body that uWS frames.
    ///
    /// SAFETY: the socket that is corked is open: the one caller asks `is_closed` first.
    pub fn write_head<'t>(self, head: &mut ResponseHead<'t, impl Texts<'t>>) {
        if !c::uws_res_is_corked(&self.0) && self.buffered_amount() == 0 {
            unsafe { c::uws_socket_cork(self.socket()) };
        }
        if let Some(room) = self.reserve_in_cork_buffer(head.len()) {
            self.add_state(state_of(head));
            head.write_to(BorrowedBuf::from(room).unfilled());
            return;
        }
        let (rendered, state) = render_head(head);
        self.send_head(&rendered, state);
    }

    /// `head` and `state` are from [`render_head`].
    pub fn send_head(self, head: &[u8], state: State) {
        self.add_state(state);
        self.write(head);
    }

    /// Ends a response of which every byte is in the cork buffer. Returns whether some of them are still to be sent.
    pub fn finish_in_cork_buffer(self, body_len: usize) -> bool {
        c::uws_node_http_finish_in_cork_buffer(&self.0, body_len);
        !self.is_closed() && !self.has_fully_drained()
    }

    /// `None`: the socket isn't corked, has bytes queued, or there isn't as much room. uWS has given the bytes to this call, and
    /// sends them after the caller has filled them.
    fn reserve_in_cork_buffer(self, len: usize) -> Option<&'a mut [MaybeUninit<u8>]> {
        let room = NonNull::new(c::uws_node_http_reserve_in_cork_buffer(&self.0, len))?;
        Some(unsafe { core::slice::from_raw_parts_mut(room.as_ptr(), len) })
    }
}

/// How much of the body goes out with the head.
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum BodyPart {
    Whole,
    First,
}

/// For a response that waits for the connection.
pub fn render_head<'t>(head: &mut ResponseHead<'t, impl Texts<'t>>) -> (Vec<u8>, State) {
    (head.to_vec(), state_of(head))
}

/// What `HttpResponseData::state` gains with `head`. `ServerResponse` decides `Date` and `Connection`, so uWS adds none.
fn state_of<'t>(head: &ResponseHead<'t, impl Texts<'t>>) -> State {
    let mut state = State::HTTP_STATUS_CALLED
        | State::HTTP_WROTE_DATE_HEADER
        | State::HTTP_WROTE_CONNECTION_HEADER;
    if let Some(framing) = head.framing() {
        state |= State::HTTP_FRAMING_DECIDED
            | match framing {
                BodyFraming::Chunked => State::HTTP_BODY_CHUNKED,
                BodyFraming::UntilClose => State::HTTP_BODY_UNTIL_CLOSE,
                BodyFraming::NoBody => State::HTTP_BODY_MASK,
            };
    }
    state.set(
        State::HTTP_WROTE_CONTENT_LENGTH_HEADER,
        head.has_content_length(),
    );
    state.set(
        State::HTTP_WROTE_TRANSFER_ENCODING_HEADER,
        head.has_transfer_encoding(),
    );
    state
}

/// Prepares the ext of a socket for a WebSocket. `on_closed` gets `handle` when the WebSocket has closed.
///
/// SAFETY: the ext holds nothing that has to be dropped, and has the size of a `node:http` connection's.
pub unsafe fn prepare_for_web_socket(
    socket: &us_socket_t,
    handle: *mut c_void,
    on_closed: unsafe extern "C" fn(*mut c_void, &us_socket_t),
) {
    unsafe { c::uws_node_http_prepare_for_web_socket(socket, handle, on_closed) }
}

/// Whether the kernel took everything that the WebSocket on `socket` queued before it closed.
pub fn web_socket_sent_everything(ssl: bool, socket: &us_socket_t) -> bool {
    c::uws_res_has_fully_drained(&Http1Response(ssl, socket))
        && c::us_socket_ssl_spill_dropped(socket) == 0
}

mod c {
    use super::*;
    pub(super) use crate::response::c::{
        uws_res_close_after_message_if_parsing, uws_res_get_buffered_amount,
        uws_res_has_fully_drained, uws_res_is_corked, uws_res_reset_timeout, uws_res_state,
        uws_res_uncork, uws_res_write_informational,
    };

    unsafe extern "C" {
        pub(super) safe fn uws_node_http_has_block(res: &Http1Response) -> bool;
        pub(super) safe fn uws_node_http_socket_data(res: &Http1Response) -> *mut c_void;
        pub(super) safe fn uws_node_http_set_socket_data(res: &Http1Response, data: *mut c_void);
        pub(super) safe fn uws_node_http_change_state(
            res: &Http1Response,
            cleared: State,
            set: State,
        );
        pub(super) safe fn uws_node_http_state_for_request(
            res: &Http1Response,
            is_ancient: bool,
        ) -> State;
        pub(super) safe fn uws_node_http_has_queued_responses(res: &Http1Response) -> bool;
        pub(super) safe fn uws_node_http_begin_queued_response(
            res: &Http1Response,
            request_state: State,
        );
        pub(super) safe fn uws_node_http_set_response_trailers(
            res: &Http1Response,
            trailers: &UsIoVec,
        );
        pub(super) safe fn uws_node_http_pause_reads(res: &Http1Response, reason: u8);
        pub(super) safe fn uws_node_http_resume_reads(res: &Http1Response, reasons: u8);
        pub(super) safe fn uws_node_http_read_pause_reasons(res: &Http1Response) -> u8;
        pub(super) safe fn uws_node_http_end_flood_pause_if_drained(res: &Http1Response);
        pub(super) safe fn uws_node_http_give_up_rest_of_read(res: &Http1Response);
        pub(super) safe fn uws_node_http_set_parked(res: &Http1Response, parked: bool);
        pub(super) safe fn uws_node_http_is_parsing(res: &Http1Response) -> bool;
        pub(super) safe fn uws_node_http_finish_parsing(res: &Http1Response) -> bool;
        pub(super) safe fn uws_node_http_close_if_idle(res: &Http1Response) -> bool;
        pub(super) safe fn uws_node_http_bytes_read(res: &Http1Response) -> u64;
        pub(super) safe fn uws_node_http_is_request_timed_out(
            res: &Http1Response,
            headers_timeout_ms: u64,
            request_timeout_ms: u64,
        ) -> bool;
        /// SAFETY: `socket` is open, or the caller uncorks it before uSockets frees it.
        pub(super) fn uws_socket_cork(socket: &us_socket_t);
        pub(super) safe fn uws_node_http_has_sent_body(res: &Http1Response) -> bool;
        pub(super) safe fn uws_node_http_reserve_in_cork_buffer(
            res: &Http1Response,
            len: usize,
        ) -> *mut MaybeUninit<u8>;
        pub(super) safe fn uws_node_http_finish_in_cork_buffer(
            res: &Http1Response,
            body_len: usize,
        );
        pub(super) fn uws_node_http_leave(
            res: &Http1Response,
            rest_of_read_taken: bool,
            context: *mut c_void,
            next: unsafe extern "C" fn(*mut c_void, UnownedSocket<'_>, Leftovers<'_>),
        );
        pub(super) fn uws_node_http_prepare_for_web_socket(
            socket: &us_socket_t,
            handle: *mut c_void,
            on_closed: unsafe extern "C" fn(*mut c_void, &us_socket_t),
        );
        pub(super) safe fn us_socket_ssl_spill_dropped(socket: &us_socket_t) -> c_int;
        pub(super) safe fn us_socket_ssl_close_waits_for_spill(socket: &us_socket_t) -> c_int;
        pub(super) safe fn us_socket_rejects_unauthorized(socket: &us_socket_t) -> c_int;
    }
}
