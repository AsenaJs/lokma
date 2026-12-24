//! Text straight from bytes, in the width that it has there. JavaScriptCore keeps what it decodes from UTF-16 in 16 bits, also where 8 would do.

use super::{JsHeap, JsLocal, Result};
use crate::{JSGlobalObject, JSString, JSValue, JsResult};

unsafe extern "C" {
    fn lk_text_of_bytes(
        global_object: &JSGlobalObject,
        bytes: *const u8,
        length: usize,
        is_wide: bool,
    ) -> JSValue;
}

/// The bytes as Latin-1.
pub fn text_of_latin1(global_object: &JSGlobalObject, bytes: &[u8]) -> JsResult<JSValue> {
    crate::from_js_host_call(global_object, || unsafe {
        lk_text_of_bytes(global_object, bytes.as_ptr(), bytes.len(), false)
    })
}

/// The bytes as UTF-16 of this machine, held in 16 bits. The last one of an odd number is left out.
pub fn text_of_utf16(global_object: &JSGlobalObject, bytes: &[u8]) -> JsResult<JSValue> {
    crate::from_js_host_call(global_object, || unsafe {
        lk_text_of_bytes(global_object, bytes.as_ptr(), bytes.len() / 2, true)
    })
}

impl<'a> JsHeap<'a> {
    /// [`Self::create_utf16_string_from_vec`], for a string that stays in 16 bits.
    #[inline]
    pub fn create_wide_string_from_vec(
        &self,
        utf16: Vec<u16>,
    ) -> Result<'a, JsLocal<'a, JSString>> {
        if utf16.is_empty() || utf16.iter().any(|&unit| unit > 0xff) {
            return self.create_utf16_string_from_vec(utf16);
        }
        let global = self.global_object();
        let text = crate::from_js_host_call(global, || unsafe {
            lk_text_of_bytes(global, utf16.as_ptr().cast(), utf16.len(), true)
        })?;
        Ok(JsLocal::from_raw(text))
    }
}
