//! Values that an object of a generated class keeps alive: the first in an internal field of its own, the others in slots.

use core::cell::Cell;

use crate::JSValue;
use crate::bindgen::{JsHeap, JsHidden, JsLocal, JsWrapper, Result, Slots};

const FEW_SLOTS: u32 = 4;

/// Where the object keeps a value: 0 is `firstKept`, the others are in `otherKept`.
#[derive(Clone, Copy)]
pub struct Slot(u32);

/// The internal fields `firstKept` and `otherKept` of a class.
pub trait KeepsValues: Sized {
    fn first_kept<'a>(this: JsWrapper<'a, Self>, heap: &JsHeap<'a>) -> Option<JsLocal<'a>>;
    fn set_first_kept<'a>(this: JsWrapper<'a, Self>, heap: &JsHeap<'a>, value: JsLocal<'a>);
    fn clear_first_kept(this: JsWrapper<'_, Self>);
    fn other_kept<'a>(
        this: JsWrapper<'a, Self>,
        heap: &JsHeap<'a>,
    ) -> Option<JsHidden<'a, Slots<JSValue>>>;
    fn set_other_kept<'a>(
        this: JsWrapper<'a, Self>,
        heap: &JsHeap<'a>,
        slots: JsHidden<'a, Slots<JSValue>>,
    );
    fn clear_other_kept(this: JsWrapper<'_, Self>);
}

/// Which slots of an object are taken. It is part of its struct.
#[derive(Default)]
pub struct Kept {
    first_is_taken: Cell<bool>,
    others_taken: Cell<u32>,
    /// An index in `otherKept`. What is there is the index of the next free one, or nothing if none from here on has been used.
    first_free: Cell<u32>,
}

impl Kept {
    pub fn keep<'a, T: KeepsValues>(
        &self,
        this: JsWrapper<'a, T>,
        heap: &JsHeap<'a>,
        value: JsLocal<'a>,
    ) -> Result<'a, Slot> {
        if !self.first_is_taken.replace(true) {
            T::set_first_kept(this, heap, value);
            return Ok(Slot(0));
        }
        let index = self.first_free.get();
        let slots = match T::other_kept(this, heap) {
            Some(slots) if index < slots.count() => slots,
            full => Self::grow(this, heap, full)?,
        };
        let next = slots.get(index).and_then(JsLocal::as_int32);
        (self.first_free).set(next.map_or(index + 1, i32::cast_unsigned));
        self.others_taken.update(|it| it + 1);
        slots.set(heap, index, value);
        Ok(Slot(index + 1))
    }

    #[cold]
    fn grow<'a, T: KeepsValues>(
        this: JsWrapper<'a, T>,
        heap: &JsHeap<'a>,
        full: Option<JsHidden<'a, Slots<JSValue>>>,
    ) -> Result<'a, JsHidden<'a, Slots<JSValue>>> {
        let count = full.map_or(0, JsHidden::count);
        let slots = heap.try_create_slots((count * 2).max(FEW_SLOTS));
        let slots = slots.ok_or(bun_alloc::AllocError)?;
        for index in 0..count {
            if let Some(value) = full.and_then(|it| it.get(index)) {
                slots.set(heap, index, value);
            }
        }
        T::set_other_kept(this, heap, slots);
        Ok(slots)
    }

    pub fn get<'a, T: KeepsValues>(
        this: JsWrapper<'a, T>,
        heap: &JsHeap<'a>,
        slot: Slot,
    ) -> Option<JsLocal<'a>> {
        match slot.0.checked_sub(1) {
            None => T::first_kept(this, heap),
            Some(index) => T::other_kept(this, heap)?.get(index),
        }
    }

    pub fn replace<'a, T: KeepsValues>(
        this: JsWrapper<'a, T>,
        heap: &JsHeap<'a>,
        slot: Slot,
        value: JsLocal<'a>,
    ) {
        let Some(index) = slot.0.checked_sub(1) else {
            return T::set_first_kept(this, heap, value);
        };
        if let Some(slots) = T::other_kept(this, heap) {
            slots.set(heap, index, value);
        }
    }

    pub fn release<'a, T: KeepsValues>(
        &self,
        this: JsWrapper<'a, T>,
        heap: &JsHeap<'a>,
        slot: Slot,
    ) {
        let Some(index) = slot.0.checked_sub(1) else {
            self.first_is_taken.set(false);
            return T::clear_first_kept(this);
        };
        let Some(slots) = T::other_kept(this, heap) else {
            return;
        };
        self.others_taken.update(|it| it - 1);
        if self.others_taken.get() == 0 && slots.count() > FEW_SLOTS {
            self.first_free.set(0);
            return T::clear_other_kept(this);
        }
        let next = self.first_free.replace(index);
        slots.set(heap, index, JsLocal::int32(next.cast_signed()));
    }
}
