use std::borrow::Cow;

/// The number that the property name `name` is, when it is an array index: decimal digits without a leading zero, at
/// most 4294967294.
pub fn array_index(name: &[u8]) -> Option<u32> {
    if !matches!(name, [b'0'] | [b'1'..=b'9', ..]) {
        return None;
    }
    let mut value: u32 = 0;
    for &byte in name {
        if !byte.is_ascii_digit() {
            return None;
        }
        value = value.checked_mul(10)?.checked_add(u32::from(byte - b'0'))?;
    }
    (value != u32::MAX).then_some(value)
}

pub enum ColumnIdentifier {
    Name(Vec<u8>),
    Index(u32),
    /// A later column has this name too, so a row object leaves this one out.
    Duplicate(Vec<u8>),
}

impl ColumnIdentifier {
    pub fn init(bytes: Cow<'_, [u8]>) -> Self {
        if let Some(index) = array_index(&bytes) {
            return Self::Index(index);
        }

        Self::Name(match bstr::ByteSlice::to_str_lossy(&*bytes) {
            Cow::Owned(replaced) => replaced.into_bytes(),
            Cow::Borrowed(_) => bytes.into_owned(),
        })
    }
}
