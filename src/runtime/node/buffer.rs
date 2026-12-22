use bun_core::EncodedSlice;

use crate::node::Encoding;
use crate::webcore::encoding::{self as encoder, dispatch_encoding};

/// Fills `buf` with `str` in `encoding`, over and over. False if `str` encodes to no bytes.
pub(crate) fn fill(str: &EncodedSlice, buf: &mut [u8], encoding: Encoding) -> bool {
    if str.is_empty() {
        return true;
    }

    // Per Node docs, `'ascii'` on encode is equivalent to `'latin1'` (verbatim
    // byte copy, no 7-bit masking). The shared write_u8::<Ascii> helper masks
    // because the ascii decode path reuses it; fold ascii → latin1 here so
    // Buffer.fill(str, 'ascii') / Buffer.alloc(n, str, 'ascii') match Node.
    let encoding = if matches!(encoding, Encoding::Ascii) {
        Encoding::Latin1
    } else {
        encoding
    };

    // encoder::write_u8/write_u16 take the encoding as a const-generic
    // `u8` (stable-Rust workaround for `adt_const_params`) — `dispatch_encoding!`
    // expands the runtime `encoding` into nine monomorphized arms.
    // `ALLOW_PARTIAL_WRITE = true`: Node's `Fill` (node_buffer.cc) copies
    // `min(encodedLength, fillLength)` raw bytes of the encoding, so the
    // repeat loop below always doubles a seed equal to the full encoding.
    let written = if str.is_16bit() {
        let s = str.utf16_slice();
        dispatch_encoding!(encoding, {
            Encoding::Ucs2 => encoder::write_u16::<{ Encoding::Utf16le as u8 }, true>(s, buf),
        }, |E| encoder::write_u16::<E, true>(s, buf))
    } else {
        let s = str.slice();
        dispatch_encoding!(encoding, {
            Encoding::Ucs2 => encoder::write_u8::<{ Encoding::Utf16le as u8 }, true>(s, buf),
        }, |E| encoder::write_u8::<E, true>(s, buf))
    };

    if written == 0 && !str.is_empty() {
        return false;
    }

    match written {
        0 => return true,
        1 => {
            let b = buf[0];
            buf.fill(b);
            return true;
        }
        #[cfg(target_os = "macos")]
        4 => {
            bun_sys::c::memset_pattern::<4>(buf);
            return true;
        }
        #[cfg(target_os = "macos")]
        8 => {
            bun_sys::c::memset_pattern::<8>(buf);
            return true;
        }
        #[cfg(target_os = "macos")]
        16 => {
            bun_sys::c::memset_pattern::<16>(buf);
            return true;
        }
        _ => {}
    }

    bun_node_buffer::repeat_prefix(buf, written);
    true
}
