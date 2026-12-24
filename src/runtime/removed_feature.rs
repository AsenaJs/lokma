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

/// Whether `new Bun.ModuleGraph()` has to throw, and then the error is pending.
#[unsafe(no_mangle)]
extern "C" fn Lokma__throwIfModuleGraphIsRemoved(global: &JSGlobalObject) -> bool {
    let is_gone = bun_removable_features::is_removed(Feature::ModuleGraph);
    if is_gone {
        let _ = throw_for_removed_feature(global, Feature::ModuleGraph);
    }
    is_gone
}
