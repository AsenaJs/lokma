//! What C asks before it answers for a part that a build can leave out.

use super::throw_for_removed_feature;
use bun_jsc::{JSGlobalObject, JsResult};
use bun_removable_features::Feature;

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

/// The error for `part`, which every cut leaves out (`never` in `src/lokma/cut/conditions.txt`), before native code comes to it
/// and ends the program.
pub(crate) fn throw_if_cut(global: &JSGlobalObject, part: &str) -> JsResult<()> {
    if !bun_removable_features::is_cut() {
        return Ok(());
    }
    Err(global.throw_type_error(format_args!(
        "{part} was left out of this executable, as of every one that --sealed cuts. To keep it, build with --no-cut"
    )))
}
