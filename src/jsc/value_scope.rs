//! What holds the values that Rust was given.
//!
//! JavaScriptCore scans the stack, so there a scope is nothing. Under quickjs-ng every heap value that Rust gets is held
//! by the innermost open scope: that of the host function, that of the event loop, or one of these.

use crate::JSValue;

/// The values that Rust gets from here on can go away once this is dropped, but those that something else holds.
///
/// Scopes close in the reverse order. A loop that makes values opens one per item. What is still used after it goes
/// out through [`close_with`](Self::close_with).
#[must_use = "it closes when it is dropped"]
pub struct ValueScope {
    mark: usize,
    _not_send: core::marker::PhantomData<*mut ()>,
}

unsafe extern "C" {
    safe fn Lokma__Scope__open() -> usize;
    safe fn Lokma__Scope__close(mark: usize);
    safe fn Lokma__Scope__closeAndFinalize(mark: usize);
    safe fn Lokma__Scope__closeWith(mark: usize, value: JSValue) -> JSValue;
}

impl ValueScope {
    #[inline]
    pub fn open() -> Self {
        Self {
            mark: Lokma__Scope__open(),
            _not_send: core::marker::PhantomData,
        }
    }

    /// `value`, held by the scope around this one.
    #[inline]
    pub fn close_with(self, value: JSValue) -> JSValue {
        Lokma__Scope__closeWith(core::mem::ManuallyDrop::new(self).mark, value)
    }

    /// Runs the finalizers that wait, as when the outermost scope closes.
    pub(crate) fn close_and_finalize(self) {
        Lokma__Scope__closeAndFinalize(core::mem::ManuallyDrop::new(self).mark);
    }
}

impl Drop for ValueScope {
    #[inline]
    fn drop(&mut self) {
        Lokma__Scope__close(self.mark);
    }
}

/// As [`ValueScope::close_with`], for the result of a call.
#[inline(always)]
pub fn close_with_result(
    scope: ValueScope,
    result: crate::JsResult<JSValue>,
) -> crate::JsResult<JSValue> {
    result.map(|value| scope.close_with(value))
}
