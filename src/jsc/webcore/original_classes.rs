use crate::bindgen::{JsHeap, JsLocal};
use crate::generated_bindgen::domurl::{js_URL, js_URLSearchParams};
use crate::generated_bindgen::event::{js_CloseEvent, js_ErrorEvent};
use crate::generated_bindgen::event_target::js_AbortSignal;
use crate::generated_bindgen::fetch_headers::js_Headers;
use crate::generated_bindgen::message_port::js_MessageEvent;

/// The constructors of the classes of this crate that `node-fetch` and `undici` hand out: as
/// the engine made them, whatever the program has done to `globalThis`.
pub struct OriginalClasses<'a> {
    pub headers: JsLocal<'a>,
    pub url: JsLocal<'a>,
    pub abort_signal: JsLocal<'a>,
    pub url_search_params: JsLocal<'a>,
    pub close_event: JsLocal<'a>,
    pub error_event: JsLocal<'a>,
    pub message_event: JsLocal<'a>,
}

impl<'a> OriginalClasses<'a> {
    pub fn of(heap: &JsHeap<'a>) -> Self {
        Self {
            headers: js_Headers::constructor(heap),
            url: js_URL::constructor(heap),
            abort_signal: js_AbortSignal::constructor(heap),
            url_search_params: js_URLSearchParams::constructor(heap),
            close_event: js_CloseEvent::constructor(heap),
            error_event: js_ErrorEvent::constructor(heap),
            message_event: js_MessageEvent::constructor(heap),
        }
    }
}
