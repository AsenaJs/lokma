//! What `node:v8` asks the engine.

use bun_core::StringView;

pub(crate) fn is_string_one_byte_representation(content: &StringView<'_>) -> bool {
    content.is_8bit()
}
