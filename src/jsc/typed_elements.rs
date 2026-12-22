//! Whether the elements of one run of bytes occur in another, in order and with gaps, as
//! `assert.partialDeepStrictEqual` asks of typed arrays. Elements are equal if `Object.is` says so.

#[derive(Clone, Copy)]
pub(crate) enum ElementKind {
    /// Equal if the bytes are.
    Bits {
        width: usize,
    },
    Float16,
    Float32,
    Float64,
}

impl ElementKind {
    fn width(self) -> usize {
        match self {
            ElementKind::Bits { width } => width,
            ElementKind::Float16 => 2,
            ElementKind::Float32 => 4,
            ElementKind::Float64 => 8,
        }
    }

    /// Any two NaNs are the same value, whatever their bits.
    fn is_nan(self, element: &[u8]) -> bool {
        match self {
            ElementKind::Bits { .. } => false,
            ElementKind::Float16 => element.first_chunk().is_some_and(|bytes| {
                let bits = u16::from_ne_bytes(*bytes);
                bits & 0x7C00 == 0x7C00 && bits & 0x03FF != 0
            }),
            ElementKind::Float32 => element
                .first_chunk()
                .is_some_and(|bytes| f32::from_ne_bytes(*bytes).is_nan()),
            ElementKind::Float64 => element
                .first_chunk()
                .is_some_and(|bytes| f64::from_ne_bytes(*bytes).is_nan()),
        }
    }

    fn same(self, a: &[u8], b: &[u8]) -> bool {
        a == b || (self.is_nan(a) && self.is_nan(b))
    }
}

/// Bytes after the last whole element are not looked at.
pub(crate) fn contains_in_order(actual: &[u8], expected: &[u8], kind: ElementKind) -> bool {
    let width = kind.width();
    let count = actual.len() / width;
    let wanted = expected.len() / width;
    if wanted > count {
        return false;
    }
    let mut elements = actual.chunks_exact(width);
    let mut taken = 0;
    for (index, want) in expected.chunks_exact(width).enumerate() {
        let last = count - wanted + index;
        loop {
            if taken > last {
                return false;
            }
            let Some(element) = elements.next() else {
                return false;
            };
            taken += 1;
            if kind.same(element, want) {
                break;
            }
        }
    }
    true
}
