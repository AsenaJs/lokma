//! Marks for what no linker sees: which tags of the central dispatchers are ever made.
//!
//! `dispatch::run_task`, `dispatch::fire_timer` and `dispatch::__bun_run_io` have an arm for every tag,
//! so the relocations of a link say that every arm is used. A mark is a relocation without effect (`R_X86_64_NONE`, `R_AARCH64_NONE`) against
//! [`lokma_made_task`], [`lokma_made_timer`] or [`lokma_made_poll`], with the tag as its addend. It stands in the section
//! of the code that makes a value with the tag, adds no byte to that code, and survives inlining.
//! Whoever cuts a program reads them: an arm is needed only if a section that stays marks its tag.
//!
//! Mach-O has no such relocation. On macOS arm64 a mark is a record in the section `__DWARF,__lokma_marks`, which the linker
//! leaves in the object: three words with the place of the mark, the address of the table and the tag.
//!
//! Other targets have no marks. The classes that Rust asks for by number are marked
//! by the generated code, with a mark against the record of the class (`bindgen-emit.ts`).

#![no_std]

/// What the marks of [`task_is_made!`] refer to. Nothing reads it.
#[unsafe(no_mangle)]
pub static lokma_made_task: u8 = 0;

/// What the marks of [`timer_is_made`] refer to. Nothing reads it.
#[unsafe(no_mangle)]
pub static lokma_made_timer: u8 = 0;

/// What the marks of [`poll_is_made!`] refer to. Nothing reads it.
#[unsafe(no_mangle)]
pub static lokma_made_poll: u8 = 0;

/// `made!(table, tag)`: the relocation itself. The `unsafe` around it is for the assembler
/// directive, which emits no instruction and touches no memory and no flag.
#[doc(hidden)]
#[macro_export]
macro_rules! made {
    ($table:path, $tag:expr) => {{
        #[cfg(all(target_arch = "aarch64", target_os = "linux"))]
        unsafe {
            core::arch::asm!(
                ".reloc ., R_AARCH64_NONE, {} + {}",
                sym $table,
                const $tag,
                options(nomem, nostack, preserves_flags),
            )
        };
        #[cfg(all(target_arch = "x86_64", target_os = "linux"))]
        unsafe {
            core::arch::asm!(
                ".reloc ., R_X86_64_NONE, {} + {}",
                sym $table,
                const $tag,
                options(nomem, nostack, preserves_flags),
            )
        };
        #[cfg(all(target_arch = "aarch64", target_os = "macos"))]
        unsafe {
            core::arch::asm!(
                "2:",
                ".pushsection __DWARF,__lokma_marks,regular,debug",
                ".p2align 3",
                ".quad 2b",
                ".quad {}",
                ".quad {}",
                ".popsection",
                sym $table,
                const $tag as u64,
                options(nomem, nostack, preserves_flags),
            )
        };
    }};
}

/// Marks a task tag as made. The tag is a constant, a generic type's `TAG` included.
#[macro_export]
macro_rules! task_is_made {
    ($tag:expr) => {
        $crate::made!($crate::lokma_made_task, $tag)
    };
}

/// Marks a tag of the owner of a file poll as made. `dispatch::__bun_run_io` has arms for tags that nothing marks: those
/// stay in every program.
#[macro_export]
macro_rules! poll_is_made {
    ($tag:expr) => {
        $crate::made!($crate::lokma_made_poll, $tag)
    };
}

macro_rules! timers {
    ($tag:ident, $($n:literal)*) => {
        match $tag {
            $($n => made!(lokma_made_timer, $n),)*
            _ => {}
        }
    };
}

/// Marks a timer tag as made.
///
/// The tag is a value: where the compiler knows it after inlining, one mark is left of the whole
/// match, and where it does not, every tag is marked. So inline the constructors that pass it on.
#[inline(always)]
pub fn timer_is_made(tag: u8) {
    timers!(tag,
        0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31
        32 33 34 35 36 37 38 39 40 41 42 43 44 45 46 47 48 49 50 51 52 53 54 55 56 57 58 59 60 61 62 63
    );
}
