//! Terminal visible-width helpers (`bun.strings.visible`), for console.table column sizing
//! (`ConsoleObject.rs`), the markdown ANSI renderer (`md/ansi_renderer.rs`) and the CLI. The
//! implementation is in `bun_text`.

pub mod visible {
    pub mod width {
        pub mod exclude_ansi_colors {
            pub use bun_text::{utf8_index_at_width, utf8_width as utf8};

            /// Visible terminal width of Latin-1 bytes, treating ANSI escape
            /// sequences as zero-width.
            pub(crate) fn latin1(input: &[u8], ambiguous_as_wide: bool) -> usize {
                bun_text::latin1_width(input, false, ambiguous_as_wide)
            }

            /// Visible terminal width of a UTF-16 string, treating ANSI escape
            /// sequences as zero-width.
            pub(crate) fn utf16(input: &[u16], ambiguous_as_wide: bool) -> usize {
                bun_text::utf16_width(input, false, ambiguous_as_wide)
            }
        }
    }
}
