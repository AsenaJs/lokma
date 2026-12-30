//! The addresses in single instructions of arm64, and the code of the stubs there.
//!
//! An address is in two instructions: ADRP has the page of 4096 bytes, and an addition, a load or a store has the 12 bits
//! below. ADRP alone therefore does not say where a reference leads, and [`crate::Reference::addend`] does.

use crate::{Error, ReferenceKind};

pub(crate) const STUB_BYTES: usize = 12;
const PAGE: u64 = 4096;
/// `x0`, the first argument of `lokma_cut_call`.
const FIRST_ARGUMENT: u32 = 0;
/// `x2`, the third argument of `lokma_cut_throw`.
const THIRD_ARGUMENT: u32 = 2;
const BRANCH: u32 = 0x1400_0000;
const ADRP: u32 = 0x9000_0000;
const ADD_IMMEDIATE: u32 = 0x9100_0000;

/// Where the bits of an address stand in an instruction.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Field {
    /// So many bits from this one on, with the distance in instructions.
    Instructions { low: u32, bits: u32 },
    /// The 21 bits of ADR, a distance in bytes, or of ADRP, one in pages.
    Split,
    /// The 12 bits from the tenth on, in units of `1 << scale` bytes.
    Low { scale: u32 },
}

/// The field that a reference of `kind` has in `word`. `None` if `word` is not an instruction of that kind.
fn field_of(kind: ReferenceKind, word: u32) -> Option<Field> {
    let is = |mask: u32, value: u32| word & mask == value;
    let distance = |low, bits| Field::Instructions { low, bits };
    Some(match kind {
        ReferenceKind::Branch26 if is(0x7C00_0000, BRANCH) => distance(0, 26),
        ReferenceKind::Branch19 if is(0xFF00_0000, 0x5400_0000) || is(0x7E00_0000, 0x3400_0000) => {
            distance(5, 19)
        }
        ReferenceKind::Branch14 if is(0x7E00_0000, 0x3600_0000) => distance(5, 14),
        ReferenceKind::Literal19 if is(0x3B00_0000, 0x1800_0000) => distance(5, 19),
        ReferenceKind::Adr21 if is(0x9F00_0000, 0x1000_0000) => Field::Split,
        ReferenceKind::Page21 | ReferenceKind::ToUnmovedPage21 if is(0x9F00_0000, ADRP) => {
            Field::Split
        }
        ReferenceKind::Offset12 if is(0x7FC0_0000, 0x1100_0000) => Field::Low { scale: 0 },
        ReferenceKind::Offset12 if is(0x3B00_0000, 0x3900_0000) => {
            let is_vector_of_16 = is(0xC480_0000, 0x0480_0000);
            Field::Low {
                scale: if is_vector_of_16 { 4 } else { word >> 30 },
            }
        }
        _ => return None,
    })
}

const fn mask(bits: u32) -> u32 {
    (1 << bits) - 1
}

/// The value of the lowest `bits` of `value`, whose highest is the sign.
fn signed(value: u32, bits: u32) -> i64 {
    let shift = 32 - bits;
    i64::from((value << shift).cast_signed() >> shift)
}

/// What the processor makes of the reference in the instruction `word` at `place`: the address it leads to, of ADRP the
/// page, and of the 12 bits below nothing but them.
pub(crate) fn read(kind: ReferenceKind, word: u32, place: u64) -> Result<u64, Error> {
    Ok(
        match field_of(kind, word).ok_or(Error::NotAnInstruction(place))? {
            Field::Instructions { low, bits } => {
                place.wrapping_add_signed(signed(word >> low, bits) * 4)
            }
            Field::Split => {
                let distance = signed((word >> 5 & mask(19)) << 2 | word >> 29 & 3, 21);
                if kind == ReferenceKind::Adr21 {
                    place.wrapping_add_signed(distance)
                } else {
                    (place & !(PAGE - 1)).wrapping_add_signed(distance * PAGE as i64)
                }
            }
            Field::Low { scale } => u64::from(word >> 10 & mask(12)) << scale,
        },
    )
}

/// The bits of `word` that do not belong to its reference.
pub(crate) fn without_address(kind: ReferenceKind, word: u32) -> Option<u32> {
    Some(match field_of(kind, word)? {
        Field::Instructions { low, bits } => word & !(mask(bits) << low),
        Field::Split => word & 0x9F00_001F,
        Field::Low { .. } => word & !(mask(12) << 10),
    })
}

/// What [`read`] gives for an instruction that leads to `address`.
pub(crate) fn seen(kind: ReferenceKind, address: u64) -> u64 {
    match kind {
        ReferenceKind::Page21 | ReferenceKind::ToUnmovedPage21 => address & !(PAGE - 1),
        ReferenceKind::Offset12 => address & (PAGE - 1),
        _ => address,
    }
}

/// The instruction `word`, at its new `place`, with a reference to `address`. The 12 bits below a page are taken of any
/// address that has them.
pub(crate) fn write(
    kind: ReferenceKind,
    word: u32,
    place: u64,
    address: u64,
) -> Result<u32, Error> {
    let far = Error::OutOfReach(place);
    let within = |distance: i64, bits: u32| {
        let limit = 1_i64 << (bits - 1);
        (-limit..limit)
            .contains(&distance)
            .then_some(distance as u32 & mask(bits))
    };
    Ok(
        match field_of(kind, word).ok_or(Error::NotAnInstruction(place))? {
            Field::Instructions { low, bits } => {
                let distance = address.wrapping_sub(place).cast_signed();
                let field = within(distance >> 2, bits)
                    .filter(|_| distance & 3 == 0)
                    .ok_or(far)?;
                word & !(mask(bits) << low) | field << low
            }
            Field::Split => {
                let distance = if kind == ReferenceKind::Adr21 {
                    address.wrapping_sub(place).cast_signed()
                } else {
                    (address & !(PAGE - 1))
                        .wrapping_sub(place & !(PAGE - 1))
                        .cast_signed()
                        / PAGE as i64
                };
                let field = within(distance, 21).ok_or(far)?;
                word & 0x9F00_001F | (field & 3) << 29 | field >> 2 << 5
            }
            Field::Low { scale } => {
                let low = (address & (PAGE - 1)) as u32;
                if low & mask(scale) != 0 {
                    return Err(far);
                }
                word & !(mask(12) << 10) | low >> scale << 10
            }
        },
    )
}

/// The code at `start` that hands the address of `name` to the function at `aim`: to `lokma_cut_throw` if it `throws`, and
/// otherwise to `lokma_cut_call`.
pub(crate) fn stub(
    throws: bool,
    start: u64,
    name: u64,
    aim: u64,
) -> Result<[u8; STUB_BYTES], Error> {
    let register = if throws {
        THIRD_ARGUMENT
    } else {
        FIRST_ARGUMENT
    };
    let words = [
        write(ReferenceKind::Page21, ADRP | register, start, name)?,
        write(
            ReferenceKind::Offset12,
            ADD_IMMEDIATE | register << 5 | register,
            start + 4,
            name,
        )?,
        write(ReferenceKind::Branch26, BRANCH, start + 8, aim)?,
    ];
    let mut code = [0; STUB_BYTES];
    for (bytes, word) in code.chunks_exact_mut(4).zip(words) {
        bytes.copy_from_slice(&word.to_le_bytes());
    }
    Ok(code)
}

#[cfg(test)]
mod tests {
    use super::*;
    use ReferenceKind::{
        Adr21, Branch14, Branch19, Branch26, Literal19, Offset12, Page21, ToUnmovedPage21,
    };

    const PLACE: u64 = 0x1_0000_4008;

    /// Instructions as `llvm-mc` writes them, at [`PLACE`], with where they lead.
    const KNOWN: [(ReferenceKind, u32, u64); 19] = [
        (Branch26, 0x9400_0002, PLACE + 8),
        (Branch26, 0x17FF_FFFF, PLACE - 4),
        (Branch19, 0x5400_0040, PLACE + 8),
        (Branch19, 0x54FF_FFE1, PLACE - 4),
        (Branch19, 0xB400_0040, PLACE + 8),
        (Branch19, 0x35FF_FFE3, PLACE - 4),
        (Branch14, 0x3608_0040, PLACE + 8),
        (Branch14, 0xB7FF_FFE3, PLACE - 4),
        (Adr21, 0x7000_0000, PLACE + 3),
        (Adr21, 0x10FF_FFE1, PLACE - 4),
        (Literal19, 0x5800_0041, PLACE + 8),
        (Literal19, 0x9CFF_FFE1, PLACE - 4),
        (Page21, 0xB000_0001, 0x1_0000_5000),
        (ToUnmovedPage21, 0xF0FF_FFE8, 0x1_0000_3000),
        (Offset12, 0x9102_0C41, 0x83),
        (Offset12, 0xF940_0841, 0x10),
        (Offset12, 0xB900_0C41, 0xC),
        (Offset12, 0x3DC0_0441, 0x10),
        (Offset12, 0x3940_0C41, 3),
    ];

    #[test]
    fn known_instructions_lead_where_the_assembler_says() {
        for (kind, word, address) in KNOWN {
            assert_eq!(read(kind, word, PLACE), Ok(address), "{word:#x}");
            assert_eq!(write(kind, word, PLACE, address), Ok(word), "{word:#x}");
        }
    }

    #[test]
    fn an_instruction_that_moves_changes_only_its_address() {
        for (kind, word, _) in KNOWN {
            for (place, address) in [
                (0x1_0020_0000, 0x1_0020_1230),
                (0x1_0020_2004, 0x1_0020_0FF0),
            ] {
                let new = write(kind, word, place, address).unwrap();
                assert_eq!(read(kind, new, place), Ok(seen(kind, address)), "{word:#x}");
                let old = read(kind, word, PLACE).unwrap();
                assert_eq!(write(kind, new, PLACE, old), Ok(word));
                assert_eq!(without_address(kind, new), without_address(kind, word));
            }
        }
    }

    #[test]
    fn what_does_not_reach_is_refused() {
        let far = Err(Error::OutOfReach(PLACE));
        assert_eq!(write(Branch26, 0x9400_0000, PLACE, PLACE + (1 << 27)), far);
        assert_eq!(write(Branch26, 0x9400_0000, PLACE, PLACE + 2), far);
        assert!(write(Branch26, 0x9400_0000, PLACE, PLACE + (1 << 27) - 4).is_ok());
        assert!(write(Branch26, 0x9400_0000, PLACE, PLACE - (1 << 27)).is_ok());
        assert_eq!(write(Branch19, 0x5400_0000, PLACE, PLACE + (1 << 20)), far);
        assert_eq!(write(Branch14, 0x3600_0000, PLACE, PLACE + (1 << 15)), far);
        assert_eq!(write(Adr21, 0x1000_0000, PLACE, PLACE + (1 << 20)), far);
        assert_eq!(write(Page21, ADRP, PLACE, PLACE + (1 << 33)), far);
        assert_eq!(write(Offset12, 0xF940_0841, PLACE, 0x14), far);
    }

    #[test]
    fn another_instruction_is_refused() {
        let nop = 0xD503_201F;
        for (kind, ..) in KNOWN {
            assert_eq!(read(kind, nop, PLACE), Err(Error::NotAnInstruction(PLACE)));
            assert_eq!(
                write(kind, nop, PLACE, PLACE),
                Err(Error::NotAnInstruction(PLACE))
            );
        }
        let shifted_addition = 0x9140_0400;
        assert!(read(Offset12, shifted_addition, PLACE).is_err());
        assert!(read(Page21, 0x1000_0000, PLACE).is_err());
        assert_eq!(without_address(Branch26, nop), None);
        assert_ne!(without_address(Offset12, 0x9102_0C41), without_address(Offset12, 0x9102_0C42));
        assert!(read(Adr21, ADRP, PLACE).is_err());
    }

    #[test]
    fn a_stub_hands_the_name_to_its_function() {
        for (throws, register) in [(true, 2), (false, 0)] {
            let code = stub(throws, PLACE, 0x1_0123_4567, 0x1_0000_0100).unwrap();
            let word = |at: usize| u32::from_le_bytes(code[at..at + 4].try_into().unwrap());
            assert_eq!(read(Page21, word(0), PLACE), Ok(0x1_0123_4000));
            assert_eq!(read(Offset12, word(4), PLACE + 4), Ok(0x567));
            assert_eq!(read(Branch26, word(8), PLACE + 8), Ok(0x1_0000_0100));
            assert_eq!(
                [word(0) & 31, word(4) & 31, word(4) >> 5 & 31],
                [register; 3]
            );
            assert_eq!(word(8) >> 26, 5);
        }
    }
}
