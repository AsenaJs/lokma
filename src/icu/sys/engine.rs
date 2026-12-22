//! What the JavaScript engine has tables for.

unsafe extern "C" {
    /// Whether the General_Category is a mark. `bun_core` asks the same function.
    safe fn Bun__isMark(code_point: u32) -> bool;
}

pub(crate) fn is_mark(c: u32) -> bool {
    Bun__isMark(c)
}
