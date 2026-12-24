//! Text that stays in 16 bits, as JavaScriptCore keeps what it decodes from UTF-16.

use super::{JsHeap, JsLocal, Result};
use crate::{JSGlobalObject, JSString, JSValue};

/// The same text, held in 16 bits.
pub fn widened(global_object: &JSGlobalObject, text: JSValue) -> JSValue {
    unsafe extern "C" {
        safe fn lk_widened(global_object: &JSGlobalObject, text: JSValue) -> JSValue;
    }
    lk_widened(global_object, text)
}

impl<'a> JsHeap<'a> {
    /// [`Self::create_utf16_string_from_vec`], for a string that stays in 16 bits.
    #[inline]
    pub fn create_wide_string_from_vec(
        &self,
        utf16: Vec<u16>,
    ) -> Result<'a, JsLocal<'a, JSString>> {
        let global = self.global_object();
        crate::bun_string_jsc::try_owned_utf16_into_js(global, utf16)
            .map(|text| JsLocal::from_raw(widened(global, text)))
            .ok_or_else(|| self.string_too_long())
    }
}
