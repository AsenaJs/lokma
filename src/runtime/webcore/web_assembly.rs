//! What Rust does for the engine's WebAssembly (`src/quickjs/glue/webassembly.c`): the global `WebAssembly` behind the
//! check of `--trim`, and the module of a `WebAssembly.Module` that a structured clone hands on.

use bun_jsc::bindgen::{JsHeap, JsLocal};
use bun_jsc::webcore_types::serializable::Shared;
use bun_jsc::{JSGlobalObject, JSValue, JsResult};

bun_opaque::opaque_handle! {
    /// `JSWasmModule` of quickjs.h: a compiled module that belongs to no runtime.
    struct WasmModule;
}

unsafe extern "C" {
    fn lk_web_assembly_create(global: &JSGlobalObject) -> JSValue;
    safe fn Lokma__isWasmModule(value: JSValue) -> bool;
    safe fn Lokma__shareWasmModule(value: JSValue) -> *mut WasmModule;
    safe fn Lokma__receiveWasmModule(global: &JSGlobalObject, module: *mut WasmModule) -> JSValue;
    fn Lokma__releaseWasmModule(module: *mut WasmModule);
}

#[inline(never)] // --trim cuts WebAssembly at the call.
fn create(global: &JSGlobalObject) -> JsResult<JSValue> {
    // SAFETY: it throws where it gives no value.
    bun_jsc::call_zero_is_throw(global, || unsafe { lk_web_assembly_create(global) })
}

/// The row of `WebAssembly` among the globals of a realm.
#[unsafe(no_mangle)]
pub(crate) extern "C" fn Bun__WebAssembly__object(global: &JSGlobalObject) -> JSValue {
    bun_jsc::to_js_host_call(global, || {
        bun_removable_features::call_removable_or!(
            WebAssembly,
            Throw,
            {
                Err(crate::removed_feature::throw_for_removed_feature(
                    global,
                    bun_removable_features::Feature::WebAssembly,
                ))
            },
            create,
            global
        )
    })
}

pub(crate) fn is_module(value: JSValue) -> bool {
    Lokma__isWasmModule(value)
}

/// One count of a module that every clone of a `WebAssembly.Module` is made of.
struct SharedModule(core::ptr::NonNull<WasmModule>);

// SAFETY: the engine counts a shared module atomically and never changes it.
unsafe impl Send for SharedModule {}
// SAFETY: as above.
unsafe impl Sync for SharedModule {}

impl Drop for SharedModule {
    fn drop(&mut self) {
        // SAFETY: this count is held since `share`.
        unsafe { Lokma__releaseWasmModule(self.0.as_ptr()) }
    }
}

impl Shared for SharedModule {
    fn to_js<'a>(&self, heap: &JsHeap<'a>) -> JsLocal<'a> {
        // SAFETY: it only allocates.
        let global = unsafe { heap.global() };
        let value = Lokma__receiveWasmModule(global, self.0.as_ptr());
        JsLocal::new(heap, if value.is_empty() { JSValue::UNDEFINED } else { value })
    }
}

/// `None` if `value` is no `WebAssembly.Module`.
pub(crate) fn share(value: JSValue) -> Option<Box<dyn Shared>> {
    let module = core::ptr::NonNull::new(Lokma__shareWasmModule(value))?;
    Some(Box::new(SharedModule(module)))
}
