//! Fields for a [`JSValue`] that is neither in a class's `internalFields` nor a [`Strong`](crate::Strong).
//!
//! JavaScriptCore finds what is on the stack by itself, and its weak values are cleared by convention. quickjs-ng
//! counts references, so there a field says whether it holds one: [`HeldValue`] does, [`UnrootedValue`] does not.

use core::cell::Cell;

use crate::JSValue;

#[cfg(bun_engine_quickjs)]
unsafe extern "C" {
    safe fn Lokma__JSValue__retain(value: JSValue);
    safe fn Lokma__JSValue__release(value: JSValue);
    safe fn Lokma__JSValue__own(value: JSValue) -> JSValue;
}

/// `value`, which something holds now, held by the innermost [`ValueScope`](crate::ValueScope) too.
#[cfg(bun_engine_quickjs)]
#[inline]
pub(crate) fn hold_in_scope(value: JSValue) -> JSValue {
    Lokma__JSValue__own(value)
}

/// Puts `value` in a slot that holds a reference, in the place of `previous`.
#[cfg(bun_engine_quickjs)]
#[inline]
pub(crate) fn replace_reference(slot: &mut JSValue, value: JSValue) {
    Lokma__JSValue__retain(value);
    Lokma__JSValue__release(core::mem::replace(slot, value));
}

/// A field of a struct that stays on the stack. It keeps its value alive.
pub struct HeldValue(Cell<JSValue>);

impl HeldValue {
    #[inline]
    pub const fn empty() -> Self {
        Self(Cell::new(JSValue::ZERO))
    }

    #[inline]
    pub fn new(value: JSValue) -> Self {
        let this = Self::empty();
        this.set(value);
        this
    }

    #[inline]
    pub fn is_empty(&self) -> bool {
        self.peek().is_empty()
    }

    /// Alive for as long as the field does not change.
    #[inline]
    pub fn peek(&self) -> JSValue {
        self.0.get()
    }
}

#[cfg(not(bun_engine_quickjs))]
impl HeldValue {
    #[inline]
    pub fn get(&self) -> JSValue {
        self.0.get()
    }

    #[inline]
    pub fn set(&self, value: JSValue) {
        self.0.set(value);
    }
}

#[cfg(bun_engine_quickjs)]
impl HeldValue {
    #[inline]
    pub fn get(&self) -> JSValue {
        hold_in_scope(self.0.get())
    }

    #[inline]
    pub fn set(&self, value: JSValue) {
        Lokma__JSValue__retain(value);
        Lokma__JSValue__release(self.0.replace(value));
    }
}

#[cfg(bun_engine_quickjs)]
impl Drop for HeldValue {
    #[inline]
    fn drop(&mut self) {
        Lokma__JSValue__release(self.0.get());
    }
}

/// A field that does not keep its value alive: something else does, or the finalizer of the value clears it.
///
/// quickjs-ng frees an object at once, and its finalizer runs later. Until then the field reads as empty.
#[cfg(not(bun_engine_quickjs))]
pub struct UnrootedValue(Cell<JSValue>);

#[cfg(not(bun_engine_quickjs))]
impl UnrootedValue {
    #[inline]
    pub fn new(value: JSValue) -> Self {
        Self(Cell::new(value))
    }

    #[inline]
    pub fn get(&self) -> JSValue {
        self.0.get()
    }

    /// To compare with. It can be dead.
    #[inline]
    pub(crate) fn identity(&self) -> JSValue {
        self.0.get()
    }

    #[inline]
    pub fn set(&self, value: JSValue) {
        self.0.set(value);
    }

    /// For the finalizer of the value.
    #[inline]
    pub fn clear_collected(&self) {
        self.0.set(JSValue::ZERO);
    }
}

/// A field that does not keep its value alive: something else does, or the finalizer of the value clears it.
///
/// quickjs-ng frees an object at once, and its finalizer runs later. Until then the field reads as empty.
#[cfg(bun_engine_quickjs)]
pub struct UnrootedValue {
    value: Cell<JSValue>,
    /// Of `value`, unless that is no cell.
    weak: Cell<Option<crate::bindgen::OwnedWeakImpl>>,
}

#[cfg(bun_engine_quickjs)]
impl UnrootedValue {
    pub fn new(value: JSValue) -> Self {
        let this = Self {
            value: Cell::new(JSValue::ZERO),
            weak: Cell::new(None),
        };
        this.set(value);
        this
    }

    pub fn get(&self) -> JSValue {
        let weak = self.weak.take();
        let value = weak.as_ref().map_or(self.value.get(), |it| it.value());
        self.weak.set(weak);
        value
    }

    /// To compare with. It can be dead.
    #[inline]
    pub(crate) fn identity(&self) -> JSValue {
        self.value.get()
    }

    pub fn set(&self, value: JSValue) {
        self.value.set(value);
        self.weak
            .set((value.is_cell()).then(|| crate::bindgen::OwnedWeakImpl::new(value)));
    }

    /// For the finalizer of the value. Another object can have been stored since that one died.
    pub fn clear_collected(&self) {
        if self.get().is_empty() {
            self.set(JSValue::ZERO);
        }
    }
}

impl UnrootedValue {
    /// Leaves it empty.
    #[inline]
    pub fn take(&self) -> JSValue {
        let value = self.get();
        self.set(JSValue::ZERO);
        value
    }
}
