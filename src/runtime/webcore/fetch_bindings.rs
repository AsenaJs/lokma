//! The classes behind `node-fetch` and `undici`, as the engine made them.

use bun_jsc::bindgen::{JsHeap, JsLocal, Result};
use bun_jsc::webcore::OriginalClasses;
use bun_jsc::{JSGlobalObject, JSValue};

use crate::generated_bindgen::blob::js_Blob;
use crate::generated_bindgen::form_data::js_FormData;
use crate::generated_bindgen::response::{js_Request, js_Response};
use crate::generated_bindgen::web_socket::js_WebSocket;

unsafe extern "C" {
    safe fn Bun__JSDOMFile__constructor(global: &JSGlobalObject) -> JSValue;
}

/// The constructors of `Response`, `Request`, `Blob` and `File`.
///
/// The `unsafe` use of the global object only creates constructors, which runs no JavaScript.
fn lazy_classes<'a>(heap: &JsHeap<'a>) -> [JsLocal<'a>; 4] {
    let global = unsafe { heap.global() };
    [
        js_Response::get_constructor(global),
        js_Request::get_constructor(global),
        js_Blob::get_constructor(global),
        Bun__JSDOMFile__constructor(global),
    ]
    .map(|class| JsLocal::new(heap, class))
}

pub(crate) fn node_fetch<'a>(heap: &JsHeap<'a>) -> Result<'a, JsLocal<'a>> {
    let [response, request, blob, file] = lazy_classes(heap);
    let headers = OriginalClasses::of(heap).headers;
    let form_data = js_FormData::constructor(heap);
    array(heap, [response, request, blob, headers, form_data, file])
}

pub(crate) fn undici<'a>(heap: &JsHeap<'a>) -> Result<'a, JsLocal<'a>> {
    let [response, request, _, file] = lazy_classes(heap);
    let classes = OriginalClasses::of(heap);
    array(
        heap,
        [
            response,
            request,
            classes.headers,
            js_FormData::constructor(heap),
            file,
            classes.url,
            classes.abort_signal,
            classes.url_search_params,
            js_WebSocket::constructor(heap),
            classes.close_event,
            classes.error_event,
            classes.message_event,
        ],
    )
}

fn array<'a, const N: usize>(
    heap: &JsHeap<'a>,
    classes: [JsLocal<'a>; N],
) -> Result<'a, JsLocal<'a>> {
    let array = heap.create_array(classes, |_, class| Ok(class))?;
    Ok(array.as_value())
}
