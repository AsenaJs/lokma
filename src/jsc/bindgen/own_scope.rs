//! A scope for a part of a native function. Lokma's own: `src/quickjs/glue/bindgen.c` has the other half.

use super::{JsHeap, JsScope};
use crate::JsResult;

unsafe extern "C" {
    safe fn Bun__Bindgen__openScope(heap: &JsHeap<'_>) -> usize;
    /// `mark` is what the opening gave. Lets go of the values of the scope and runs the finalizers of addons that
    /// waited for that: one can throw.
    fn Bun__Bindgen__closeScope(heap: &JsHeap<'_>, mark: usize);
}

impl<'a> JsScope<'a> {
    /// Runs `call` and lets go of the values that it has made, so that an addon whose string native code has read can
    /// throw here and not when the native function returns. `R` borrows nothing, so no value of `call` is in the result.
    ///
    /// Closing is `unsafe` because it takes the mark of the innermost open scope: it is the one that was opened here,
    /// and those that `call` has opened are closed.
    pub(crate) fn in_own_scope<R: 'static>(
        &mut self,
        call: impl FnOnce(&mut Self) -> JsResult<R>,
    ) -> JsResult<R> {
        let mark = Bun__Bindgen__openScope(&self.heap);
        let result = call(self);
        let close = || unsafe { Bun__Bindgen__closeScope(&self.heap, mark) };
        let Ok(result) = result else {
            close();
            return result;
        };
        self.heap.unless_thrown(close)?;
        Ok(result)
    }
}
