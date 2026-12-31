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

/// What `process.dlopen` asks first. True with the error pending, if native addons are not in the executable.
#[unsafe(no_mangle)]
extern "C" fn Lokma__throwsWithoutNativeAddons(global: &JSGlobalObject) -> bool {
    let is_removed = bun_removable_features::is_removed(Feature::NativeAddons);
    if is_removed {
        let _ = throw_for_removed_feature(global, Feature::NativeAddons);
    }
    is_removed
}

pub(crate) fn throw_for_removed_feature(global: &JSGlobalObject, feature: Feature) -> JsError {
    Bun__throwForRemovedFeature(global, feature.index());
    JsError::Thrown
}

#[path = "lokma_removed_parts.rs"]
mod parts;
pub(crate) use parts::{PartOfOptions, has_secure_context, refuse_build_without_bundler, refuse_ipc_without_channel, refuse_left_out_channel, throw_if_cut};
