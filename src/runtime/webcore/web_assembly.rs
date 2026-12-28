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

/// Kept out of line, so that `--trim` can cut WebAssembly at the call. The C function takes the global of the realm and
/// throws where it gives no value.
#[inline(never)]
fn create(global: &JSGlobalObject) -> JsResult<JSValue> {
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

/// One count of a module that every clone of a `WebAssembly.Module` is made of, held since `share` and given back when
/// this is dropped. It may go to any thread: the engine counts a shared module atomically and never changes it.
struct SharedModule(core::ptr::NonNull<WasmModule>);

unsafe impl Send for SharedModule {}
unsafe impl Sync for SharedModule {}

impl Drop for SharedModule {
    fn drop(&mut self) {
        unsafe { Lokma__releaseWasmModule(self.0.as_ptr()) }
    }
}

impl Shared for SharedModule {
    /// Receiving only allocates, so the global of the heap may be used.
    fn to_js<'a>(&self, heap: &JsHeap<'a>) -> JsLocal<'a> {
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
