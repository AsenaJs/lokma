//! Whether this executable was cut (`src/lokma/cut`). No cut one has the React Compiler. The parser asks before it hands a
//! function over, so that a build with `reactCompiler` in such a program ends with an error of the file, and a file without
//! such a function is built as ever.

pub const MESSAGE: &[u8] = b"the React Compiler was left out of this executable, as of every one that --sealed cuts. To keep it, build with --no-cut";

#[inline(never)]
pub fn is_left_out() -> bool {
    bun_removable_features::is_cut()
}
