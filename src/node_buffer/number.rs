/// ECMAScript `ToInt32`.
pub fn to_int32(number: f64) -> i32 {
    const TWO_32: f64 = 4_294_967_296.0;
    if !number.is_finite() {
        return 0;
    }
    number.trunc().rem_euclid(TWO_32) as u32 as i32
}

/// ECMAScript `ToUint32`.
pub fn to_uint32(number: f64) -> u32 {
    to_int32(number) as u32
}

/// The smallest and largest integer of `width` bytes, for `width` 1 to 6.
pub fn int_range(width: usize, signed: bool) -> (f64, f64) {
    let bits = 8 * width as i32;
    if signed {
        let half = 2f64.powi(bits - 1);
        (-half, half - 1.0)
    } else {
        (0.0, 2f64.powi(bits) - 1.0)
    }
}

/// Node's `checkInt`: NaN is in every range.
pub fn is_in_int_range(number: f64, width: usize, signed: bool) -> bool {
    let (min, max) = int_range(width, signed);
    !(number > max || number < min)
}

/// The integer of 1 to 6 bytes that `bytes` holds.
pub fn read_int(bytes: &[u8], little_endian: bool, signed: bool) -> f64 {
    let width = bytes.len();
    let mut bits = 0u64;
    for (i, &byte) in bytes.iter().enumerate() {
        let place = if little_endian { i } else { width - 1 - i };
        bits |= u64::from(byte) << (8 * place);
    }
    if signed && width > 0 {
        let shift = 64 - 8 * width as u32;
        ((bits << shift) as i64 >> shift) as f64
    } else {
        bits as f64
    }
}

/// Stores `number` into `destination`, 1 to 6 bytes, the way `lib/internal/buffer.js` computes them:
/// the low 32 bits are `ToInt32(value)`, the third byte of three is `Math.floor(value * 2 ** -16)`, the
/// bytes above four are `ToInt32(Math.floor(value * 2 ** -32))`.
pub fn write_int(destination: &mut [u8], number: f64, little_endian: bool) {
    let width = destination.len().min(6);
    let mut bytes = [0u8; 8];
    match width {
        3 => {
            bytes[..2].copy_from_slice(&to_uint32(number).to_le_bytes()[..2]);
            bytes[2] = to_uint32((number / 65536.0).floor()) as u8;
        }
        5 | 6 => {
            bytes[..4].copy_from_slice(&to_uint32(number).to_le_bytes());
            let high = to_uint32((number / 4_294_967_296.0).floor()).to_le_bytes();
            bytes[4..width].copy_from_slice(&high[..width - 4]);
        }
        _ => bytes[..4].copy_from_slice(&to_uint32(number).to_le_bytes()),
    }
    for (i, out) in destination.iter_mut().take(width).enumerate() {
        *out = bytes[if little_endian { i } else { width - 1 - i }];
    }
}
