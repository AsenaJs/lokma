//! Text straight from Latin-1 bytes, without a string of Bun on the way.

use crate::{JSGlobalObject, JSValue, JsResult};

unsafe extern "C" {
    fn lk_text_of_latin1(
        global_object: &JSGlobalObject,
        bytes: *const u8,
        length: usize,
    ) -> JSValue;
}

/// The bytes as a string. They are copied once, so no other copy of them is left in memory.
pub fn text_of_latin1(global_object: &JSGlobalObject, bytes: &[u8]) -> JsResult<JSValue> {
    crate::from_js_host_call(global_object, || unsafe {
        lk_text_of_latin1(global_object, bytes.as_ptr(), bytes.len())
    })
}
