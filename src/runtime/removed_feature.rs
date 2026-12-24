use bun_jsc::{JSGlobalObject, JSValue, JsError};
use bun_removable_features::Feature;

unsafe extern "C" {
    safe fn Bun__throwForRemovedFeature(global: &JSGlobalObject, feature: u16) -> JSValue;
    safe fn Bun__createStandInForRemovedInstance(
        global: &JSGlobalObject,
        constructor: JSValue,
    ) -> JSValue;
}

pub(crate) fn stand_in_for_removed_instance(
    global: &JSGlobalObject,
    constructor: JSValue,
) -> JSValue {
    Bun__createStandInForRemovedInstance(global, constructor)
}

pub(crate) fn throw_for_removed_feature(global: &JSGlobalObject, feature: Feature) -> JsError {
    Bun__throwForRemovedFeature(global, feature.index());
    JsError::Thrown
}

fn throws_for(global: &JSGlobalObject, feature: Feature) -> bool {
    let is_gone = bun_removable_features::is_removed(feature);
    if is_gone {
        let _ = throw_for_removed_feature(global, feature);
    }
    is_gone
}

/// Whether `new Bun.ModuleGraph()` has to throw, and then the error is pending.
#[unsafe(no_mangle)]
extern "C" fn Lokma__throwIfModuleGraphIsRemoved(global: &JSGlobalObject) -> bool {
    throws_for(global, Feature::ModuleGraph)
}

/// The same for `CString(0)`, which asks nothing else of `bun:ffi`.
#[unsafe(no_mangle)]
extern "C" fn Lokma__throwIfFfiIsRemoved(global: &JSGlobalObject) -> bool {
    throws_for(global, Feature::Ffi)
}
