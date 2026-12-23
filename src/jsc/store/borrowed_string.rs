//! A store over the characters of a string: a body that is a string becomes a `Blob` without a copy.

use bun_core::WTFStringImplExt as _;

use super::{Bytes, Data, RefPtr, Storage, Store};

impl Bytes {
    /// A store that reads the bytes of `string` without a copy, or `None` if there are none, they would have to be
    /// converted, or the string belongs to its thread. The bytes are read-only.
    pub fn borrow_string(string: &bun_core::WTFString) -> Option<RefPtr<Store>> {
        let is_shared =
            string.length() != 0 && string.can_use_as_utf8() && string.is_thread_isolated();
        is_shared.then(|| {
            let bytes = Self::new(Storage::String(string.clone()));
            RefPtr::new(Store::new(
                Data::Bytes(bytes),
                bun_http_types::MimeType::NONE,
            ))
        })
    }
}
