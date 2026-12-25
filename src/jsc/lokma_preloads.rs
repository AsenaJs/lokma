//! The `preload` of a Worker in an executable that was cut.

use bun_core::String;

unsafe extern "C" {
    safe fn Lokma__hasPreloads() -> bool;
}

pub(crate) fn are_there() -> bool {
    Lokma__hasPreloads()
}

/// What `new Worker` throws where they are not.
pub(crate) fn left_out() -> String {
    String::static_(
        "preload of a Worker was left out of this executable because the program doesn't ask for it by name. To keep it, build with --keep=q:preload and with the file as another entry point",
    )
}
