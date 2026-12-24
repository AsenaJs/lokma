//! Modules that a trimmed executable does not find by a name of run time.

use bun_removable_features::{Feature, Removal, removal_of};

use crate::{ErrCode, JSGlobalObject, JSValue};

/// A name of run time finds a module that is nothing without its feature only if the program names it too, as in an
/// executable that Bun compiled. With `compile.trim.remove` the module stays, and its functions throw.
///
/// A runtime that was cut does not count as trimmed and never comes here (`src/lokma/cut/conditions.txt`).
#[inline(never)]
pub(super) fn error_if_unnamed(
    global: &JSGlobalObject,
    module: &[u8],
    code: ErrCode,
) -> Option<JSValue> {
    let feature = match module {
        b"bun:test" | b"node:test" => Feature::Test,
        b"bun:sqlite" | b"node:sqlite" => Feature::Sqlite,
        b"bun:ffi" => Feature::Ffi,
        _ => return None,
    };
    (removal_of(feature) == Removal::Unused).then(|| {
        let name = bstr::BStr::new(module);
        global
            .err(
                code,
                format_args!(
                    "Cannot load '{name}': it isn't in this executable. Import it by name somewhere in your program to keep it. (bun compile differs from bun run here: https://bun.com/docs/compiler/compatibility)"
                ),
            )
            .to_js()
    })
}

/// Whether `require("bun:test")` has to throw, and then the error is pending. The loader answers that name by itself.
#[unsafe(no_mangle)]
extern "C" fn Lokma__throwIfTestModuleIsUnnamed(global: &JSGlobalObject) -> bool {
    let is_trimmed = bun_removable_features::is_trimmed();
    let error = is_trimmed.then(|| error_if_unnamed(global, b"bun:test", ErrCode::MODULE_NOT_FOUND));
    let error = error.flatten();
    if let Some(error) = error {
        let _ = global.throw_value(error);
    }
    error.is_some()
}
