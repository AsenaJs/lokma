//! The emitter that `process` is, and that the functions of its prototype lay under `_events` of any other receiver.
//!
//! Unlike `EventEmitter` of `node:events` it takes the same function any number of times, emits no `removeListener`, and
//! reports what a listener throws as uncaught.

use core::cell::{Cell, OnceCell, RefCell};

use bun_collections::smallvec::SmallVec;
use bun_core::WTFString;
use bun_jsc::bindgen::{
    Error, JsHeap, JsHidden, JsLocal, JsPayload as _, JsScope, JsStructure, JsWrapper, Result,
    Slots, to_js,
};
use bun_jsc::webcore::WeakDomContext;
use bun_jsc::webcore::kept_values::{KeepsValues, Kept, Slot};
use bun_jsc::{ErrorCode, JSAtomString, JSObject, JSString, JSValue, JsResult};

use crate::generated_bindgen::node_process::js_EventEmitter as js;

const DEFAULT_MAX_LISTENERS: u32 = 10;

pub(crate) struct EventEmitter {
    context: WeakDomContext,
    listeners: OnceCell<Box<Listeners>>,
    max_listeners: Cell<u32>,
    /// It is `process`, whose native code follows which events have listeners.
    tells_of_changes: bool,
}

type Emitter<'a> = JsWrapper<'a, EventEmitter>;

#[derive(Default)]
struct Listeners {
    /// In the order of `eventNames()`.
    groups: RefCell<SmallVec<[Group; 1]>>,
    next_id: Cell<u64>,
    kept: Kept,
}

struct Group {
    name: Name,
    /// Not empty.
    listeners: SmallVec<[Listener; 1]>,
}

#[derive(Clone)]
enum Name {
    String(WTFString),
    Symbol { address: usize, slot: Slot },
}

impl Name {
    fn string(&self) -> Option<WTFString> {
        match self {
            Self::String(atom) => Some(atom.clone()),
            Self::Symbol { .. } => None,
        }
    }
}

#[derive(Clone, Copy)]
struct Listener {
    id: u64,
    /// The address of what is in `slot`.
    callback: usize,
    slot: Slot,
    once: bool,
}

/// What a caller names an event with.
#[derive(Clone, Copy)]
enum EventKey<'a> {
    String(JsLocal<'a, JSAtomString>),
    Symbol(JsLocal<'a>),
    /// From native code.
    Ascii(&'a [u8]),
}

impl<'a> EventKey<'a> {
    fn of(cx: &mut JsScope<'a>, value: JsLocal<'a>) -> JsResult<Self> {
        if value.to_js().is_symbol() {
            return Ok(Self::Symbol(value));
        }
        Ok(Self::String(value.to_atom_string(cx)?))
    }

    fn is(self, name: &Name) -> bool {
        match (self, name) {
            (Self::String(it), Name::String(atom)) => it.atom() == atom.get() as usize,
            (Self::Symbol(it), Name::Symbol { address, .. }) => it.address() == *address,
            (Self::Ascii(it), Name::String(atom)) => {
                bun_core::String::from_wtf(atom.clone()).eq_ascii(it)
            }
            _ => false,
        }
    }

    fn is_error(self, heap: &JsHeap<'a>) -> bool {
        match self {
            Self::String(it) => it.upcast::<JSString>().eq_ascii(heap, b"error"),
            Self::Ascii(it) => it == b"error",
            Self::Symbol(_) => false,
        }
    }

    fn to_name(self, this: Emitter<'a>, cx: &mut JsScope<'a>, kept: &Kept) -> Result<'a, Name> {
        Ok(match self {
            Self::String(it) => Name::String(it.to_atom()),
            Self::Symbol(it) => Name::Symbol {
                address: it.address(),
                slot: kept.keep(this, &cx.heap, it)?,
            },
            Self::Ascii(it) => {
                let string = cx.heap.create_latin1_string(it).as_value();
                Name::String(string.to_atom_string(cx)?.to_atom())
            }
        })
    }
}

impl Listeners {
    fn release<'a>(&self, this: Emitter<'a>, heap: &JsHeap<'a>, group: &Group) {
        for listener in &group.listeners {
            self.kept.release(this, heap, listener.slot);
        }
        if let Name::Symbol { slot, .. } = group.name {
            self.kept.release(this, heap, slot);
        }
    }
}

impl EventEmitter {
    fn new(context: WeakDomContext, tells_of_changes: bool) -> Self {
        Self {
            context,
            listeners: OnceCell::new(),
            max_listeners: Cell::new(DEFAULT_MAX_LISTENERS),
            tells_of_changes,
        }
    }

    pub(crate) fn for_process(heap: &JsHeap<'_>) -> Self {
        Self::new(WeakDomContext::of_realm(heap), true)
    }

    fn table(&self) -> &Listeners {
        self.listeners.get_or_init(Box::default)
    }

    fn position(&self, key: EventKey<'_>) -> Option<(&Listeners, usize)> {
        let table = self.listeners.get()?;
        let index = (table.groups.borrow().iter()).position(|it| key.is(&it.name))?;
        Some((table, index))
    }

    fn count(&self, key: EventKey<'_>) -> u32 {
        self.position(key).map_or(0, |(table, index)| {
            table.groups.borrow()[index].listeners.len() as u32
        })
    }

    fn did_change<'a>(
        &self,
        this: Emitter<'a>,
        cx: &mut JsScope<'a>,
        name: Option<WTFString>,
        is_added: bool,
    ) -> Result<'a, ()> {
        let Some(name) = name.filter(|_| self.tells_of_changes) else {
            return Ok(());
        };
        let name = cx.heap.create_string(bun_core::String::from_wtf(name))?;
        js::did_change_listeners(this.to_js(), cx.global(), name.to_js(), is_added)?;
        Ok(())
    }

    /// It does not call `did_change`, to which the string that it returns goes.
    fn add<'a>(
        &self,
        this: Emitter<'a>,
        cx: &mut JsScope<'a>,
        key: EventKey<'a>,
        callback: JsLocal<'a, JSObject>,
        once: bool,
        prepend: bool,
    ) -> Result<'a, Option<WTFString>> {
        let table = self.table();
        let slot = table.kept.keep(this, &cx.heap, callback.as_value())?;
        let listener = Listener {
            id: table.next_id.replace(table.next_id.get() + 1),
            callback: callback.address(),
            slot,
            once,
        };
        let index = match self.position(key) {
            Some((_, index)) => index,
            None => {
                let name = key.to_name(this, cx, &table.kept);
                let name = name.inspect_err(|_| table.kept.release(this, &cx.heap, slot))?;
                let mut groups = table.groups.borrow_mut();
                groups.push(Group {
                    name,
                    listeners: SmallVec::new(),
                });
                groups.len() - 1
            }
        };
        let mut groups = table.groups.borrow_mut();
        let group = &mut groups[index];
        if prepend {
            group.listeners.insert(0, listener);
        } else {
            group.listeners.push(listener);
        }
        Ok(group.name.string())
    }

    /// The last listener of `key` that `matches`.
    fn remove<'a>(
        &self,
        this: Emitter<'a>,
        cx: &mut JsScope<'a>,
        key: EventKey<'a>,
        matches: impl Fn(&Listener) -> bool,
    ) -> Result<'a, ()> {
        let Some((table, index)) = self.position(key) else {
            return Ok(());
        };
        let mut groups = table.groups.borrow_mut();
        let group = &mut groups[index];
        let Some(found) = group.listeners.iter().rposition(matches) else {
            return Ok(());
        };
        let removed = group.listeners.remove(found);
        let name = group.name.string();
        let emptied = group.listeners.is_empty().then(|| groups.remove(index));
        drop(groups);
        table.kept.release(this, &cx.heap, removed.slot);
        if let Some(emptied) = &emptied {
            table.release(this, &cx.heap, emptied);
        }
        self.did_change(this, cx, name, false)
    }

    fn remove_all_of<'a>(
        &self,
        this: Emitter<'a>,
        cx: &mut JsScope<'a>,
        key: EventKey<'a>,
    ) -> Result<'a, ()> {
        let Some((table, index)) = self.position(key) else {
            return Ok(());
        };
        let group = table.groups.borrow_mut().remove(index);
        table.release(this, &cx.heap, &group);
        self.did_change(this, cx, group.name.string(), false)
    }

    fn remove_all<'a>(&self, this: Emitter<'a>, cx: &mut JsScope<'a>) -> Result<'a, ()> {
        js::clear_receiver(this);
        let Some(table) = self.listeners.get() else {
            return Ok(());
        };
        let groups = table.groups.take();
        for group in &groups {
            table.release(this, &cx.heap, group);
        }
        for group in &groups {
            self.did_change(this, cx, group.name.string(), false)?;
        }
        Ok(())
    }

    /// Calls the listeners that the event has now, those that are removed meanwhile too. Whether there was a function
    /// among them.
    fn fire<'a>(
        &self,
        this: Emitter<'a>,
        cx: &mut JsScope<'a>,
        key: EventKey<'a>,
        args: &[JsLocal<'a>],
    ) -> Result<'a, bool> {
        if self.context.is_destroyed() {
            return Ok(false);
        }
        let Some((table, index)) = self.position(key) else {
            if key.is_error(&cx.heap)
                && let [error, ..] = *args
                && let Some(receiver) =
                    js::receiver(this, &cx.heap).and_then(JsLocal::downcast::<JSObject>)
                && let Some(realm) = cx.in_realm_of(receiver)
            {
                realm.report(Error::from_value(error))?;
            }
            return Ok(false);
        };
        let listeners: SmallVec<[Listener; 4]> =
            (table.groups.borrow()[index].listeners.iter().copied()).collect();
        let first = Kept::get(this, &cx.heap, listeners[0].slot);
        let others = match listeners.len() as u32 - 1 {
            0 => None,
            count => {
                let slots = cx.heap.try_create_slots::<JSValue>(count);
                let slots = slots.ok_or(bun_alloc::AllocError)?;
                for (index, listener) in (0..).zip(&listeners[1..]) {
                    if let Some(callback) = Kept::get(this, &cx.heap, listener.slot) {
                        slots.set(&cx.heap, index, callback);
                    }
                }
                Some(slots)
            }
        };
        let receiver = js::receiver(this, &cx.heap).unwrap_or(JsLocal::UNDEFINED);
        let mut fired = false;
        for (index, listener) in (0u32..).zip(&listeners) {
            let callback = match index.checked_sub(1) {
                None => first,
                Some(index) => others.and_then(|it| it.get(index)),
            };
            let Some(callback) = callback else { continue };
            if listener.once {
                self.remove(this, cx, key, |it| it.id == listener.id)?;
            }
            let Some(function) = callback.as_callable() else {
                continue;
            };
            if self.context.is_js_execution_forbidden() {
                break;
            }
            let Some(object) = callback.downcast::<JSObject>() else {
                continue;
            };
            let Some(realm) = cx.in_realm_of(object) else {
                continue;
            };
            fired = true;
            function.call_or_report(realm, receiver, args)?;
        }
        Ok(fired)
    }

    /// `this_value` itself, what it has under `_events`, or a new one that is laid there.
    fn of_receiver<'a>(
        cx: &mut JsScope<'a>,
        this_value: JsLocal<'a>,
        operation: &str,
    ) -> Result<'a, Emitter<'a>> {
        let Some(object) = this_value.downcast::<JSObject>() else {
            return Err(cx.heap.error_with_code(
                ErrorCode::INVALID_THIS,
                format_args!("Can only call EventEmitter.{operation} on instances of EventEmitter"),
            ));
        };
        if let Some(this) = this_value.as_wrapper::<Self>() {
            return Ok(this);
        }
        let events = object.get_named(cx, "_events")?;
        if let Some(this) = events.as_wrapper::<Self>() {
            return Ok(this);
        }
        let this = Self::new(WeakDomContext::current(&cx.heap), false).into_js(&cx.heap);
        js::set_receiver(this, &cx.heap, this_value);
        js::define_as_events_of(this.to_js(), cx.global(), this_value.to_js())?;
        Ok(this)
    }

    fn listen<'a>(
        this_value: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        args: &[JsLocal<'a>],
        operation: &str,
        once: bool,
        prepend: bool,
    ) -> Result<'a, JsLocal<'a>> {
        let this = Self::of_receiver(cx, this_value, operation)?;
        let [event, listener, ..] = *args else {
            return Err(missing_arguments(&cx.heap));
        };
        let key = EventKey::of(cx, event)?;
        let emitter = this.payload_guard();
        emitter.fire(
            this,
            cx,
            EventKey::Ascii(b"newListener"),
            &[event, listener],
        )?;
        if !listener.is_undefined_or_null() {
            let Some(callback) = listener.downcast::<JSObject>() else {
                return Err(not_an_object(&cx.heap, "addListener"));
            };
            let name = emitter.add(this, cx, key, callback, once, prepend)?;
            emitter.did_change(this, cx, name, true)?;
        }
        js::set_receiver(this, &cx.heap, this_value);
        Ok(this_value)
    }

    fn read_default_max_listeners(&self, cx: &mut JsScope<'_>) -> JsResult<()> {
        let constructor = js::get_constructor(cx.global());
        let Some(constructor) = JsLocal::new(&cx.heap, constructor).downcast::<JSObject>() else {
            return Ok(());
        };
        let value = constructor.get_named_if_exists(cx, "defaultMaxListeners")?;
        let max = value.and_then(JsLocal::as_int32);
        if let Some(max) = max.and_then(|it| u32::try_from(it).ok()) {
            self.max_listeners.set(max);
        }
        Ok(())
    }

    pub(crate) fn constructor<'a>(
        cx: &mut JsScope<'a>,
        structure: JsStructure<'a, Self>,
    ) -> Result<'a, Emitter<'a>> {
        let context = WeakDomContext::of_realm(&cx.heap);
        let this = structure.create(&cx.heap, Self::new(context, false));
        this.payload_guard().read_default_max_listeners(cx)?;
        Ok(this)
    }

    pub(crate) fn call<'a>(cx: &mut JsScope<'a>) -> Result<'a, Emitter<'a>> {
        let this = Self::new(WeakDomContext::of_realm(&cx.heap), false).into_js(&cx.heap);
        this.payload_guard().read_default_max_listeners(cx)?;
        Ok(this)
    }

    pub(crate) fn add_listener<'a>(
        this_value: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        args: &[JsLocal<'a>],
    ) -> Result<'a, JsLocal<'a>> {
        Self::listen(this_value, cx, args, "addListener", false, false)
    }

    pub(crate) fn once<'a>(
        this_value: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        args: &[JsLocal<'a>],
    ) -> Result<'a, JsLocal<'a>> {
        Self::listen(this_value, cx, args, "once", true, false)
    }

    pub(crate) fn prepend_listener<'a>(
        this_value: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        args: &[JsLocal<'a>],
    ) -> Result<'a, JsLocal<'a>> {
        Self::listen(this_value, cx, args, "prependListener", false, true)
    }

    pub(crate) fn prepend_once_listener<'a>(
        this_value: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        args: &[JsLocal<'a>],
    ) -> Result<'a, JsLocal<'a>> {
        Self::listen(this_value, cx, args, "prependOnceListener", true, true)
    }

    pub(crate) fn remove_listener<'a>(
        this_value: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        args: &[JsLocal<'a>],
    ) -> Result<'a, JsLocal<'a>> {
        let this = Self::of_receiver(cx, this_value, "removeListener")?;
        let [event, ref rest @ ..] = *args else {
            return Err(missing_arguments(&cx.heap));
        };
        let key = EventKey::of(cx, event)?;
        let emitter = this.payload_guard();
        let Some(&listener) = rest.first() else {
            emitter.remove_all_of(this, cx, key)?;
            return Ok(this_value);
        };
        if !listener.is_undefined_or_null() {
            let Some(callback) = listener.downcast::<JSObject>() else {
                return Err(not_an_object(&cx.heap, "removeListener"));
            };
            emitter.remove(this, cx, key, |it| it.callback == callback.address())?;
        }
        js::set_receiver(this, &cx.heap, this_value);
        Ok(this_value)
    }

    pub(crate) fn remove_all_listeners<'a>(
        this_value: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        args: &[JsLocal<'a>],
    ) -> Result<'a, JsLocal<'a>> {
        let this = Self::of_receiver(cx, this_value, "removeAllListeners")?;
        let emitter = this.payload_guard();
        let Some(&event) = args.first() else {
            emitter.remove_all(this, cx)?;
            return Ok(this_value);
        };
        let key = EventKey::of(cx, event)?;
        emitter.remove_all_of(this, cx, key)?;
        js::set_receiver(this, &cx.heap, this_value);
        Ok(this_value)
    }

    pub(crate) fn emit<'a>(
        this_value: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        args: &[JsLocal<'a>],
    ) -> Result<'a, JsLocal<'a>> {
        let this = Self::of_receiver(cx, this_value, "emit")?;
        let [event, ref rest @ ..] = *args else {
            return Err(missing_arguments(&cx.heap));
        };
        let key = EventKey::of(cx, event)?;
        let fired = this.payload_guard().fire(this, cx, key, rest)?;
        Ok(JsLocal::boolean(fired))
    }

    pub(crate) fn event_names<'a>(
        this_value: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        _: &[JsLocal<'a>],
    ) -> Result<'a, JsLocal<'a>> {
        let this = Self::of_receiver(cx, this_value, "eventNames")?;
        let emitter = this.payload_guard();
        let names: SmallVec<[Name; 8]> = emitter.listeners.get().map_or_else(SmallVec::new, |it| {
            it.groups
                .borrow()
                .iter()
                .map(|it| it.name.clone())
                .collect()
        });
        let names = cx.heap.create_array(names, |heap, name| match name {
            Name::String(atom) => heap
                .create_string(bun_core::String::from_wtf(atom))
                .map(JsLocal::as_value),
            Name::Symbol { slot, .. } => {
                Ok(Kept::get(this, heap, slot).unwrap_or(JsLocal::UNDEFINED))
            }
        })?;
        Ok(names.as_value())
    }

    pub(crate) fn listener_count<'a>(
        this_value: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        args: &[JsLocal<'a>],
    ) -> Result<'a, JsLocal<'a>> {
        let this = Self::of_receiver(cx, this_value, "listeners")?;
        let [event, ..] = *args else {
            return Err(missing_arguments(&cx.heap));
        };
        let key = EventKey::of(cx, event)?;
        let count = this.payload_guard().count(key);
        Ok(JsLocal::number(f64::from(count)))
    }

    pub(crate) fn listeners<'a>(
        this_value: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        args: &[JsLocal<'a>],
    ) -> Result<'a, JsLocal<'a>> {
        let this = Self::of_receiver(cx, this_value, "listeners")?;
        let [event, ..] = *args else {
            return Err(missing_arguments(&cx.heap));
        };
        let key = EventKey::of(cx, event)?;
        let emitter = this.payload_guard();
        let slots: SmallVec<[Slot; 8]> =
            (emitter.position(key)).map_or_else(SmallVec::new, |(table, index)| {
                let groups = table.groups.borrow();
                groups[index].listeners.iter().map(|it| it.slot).collect()
            });
        let callbacks = (slots.into_iter()).filter_map(|it| Kept::get(this, &cx.heap, it));
        Ok(cx.heap.create_array(callbacks, to_js::any)?.as_value())
    }

    pub(crate) fn set_max_listeners<'a>(
        this_value: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        args: &[JsLocal<'a>],
    ) -> Result<'a, JsLocal<'a>> {
        let this = Self::of_receiver(cx, this_value, "setMaxListeners")?;
        let [max, ..] = *args else {
            return Ok(JsLocal::UNDEFINED);
        };
        if !max.to_js().is_number() {
            return Err(cx
                .heap
                .type_error(format_args!("The maxListeners argument must be a number")));
        }
        let max = bun_ast::known_value::to_int32(max.to_js().as_number());
        this.payload_guard().max_listeners.set(max.cast_unsigned());
        Ok(JsLocal::UNDEFINED)
    }

    pub(crate) fn get_max_listeners<'a>(
        this_value: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        _: &[JsLocal<'a>],
    ) -> Result<'a, JsLocal<'a>> {
        let this = Self::of_receiver(cx, this_value, "getMaxListeners")?;
        let max = this.payload_guard().max_listeners.get();
        Ok(JsLocal::number(f64::from(max)))
    }

    pub(crate) fn has_listeners(&self, name: &[u8]) -> bool {
        self.position(EventKey::Ascii(name)).is_some()
    }

    pub(crate) fn count_listeners(&self, name: &[u8]) -> u32 {
        self.count(EventKey::Ascii(name))
    }

    pub(crate) fn install_listener<'a>(
        &self,
        this: Emitter<'a>,
        cx: &mut JsScope<'a>,
        name: &'a [u8],
        listener: JsLocal<'a>,
    ) -> Result<'a, ()> {
        let Some(callback) = listener.downcast::<JSObject>() else {
            return Ok(());
        };
        self.add(this, cx, EventKey::Ascii(name), callback, false, false)?;
        js::set_receiver(this, &cx.heap, this.as_value().as_value());
        Ok(())
    }

    pub(crate) fn emit_none<'a>(
        &self,
        this: Emitter<'a>,
        cx: &mut JsScope<'a>,
        name: &'a [u8],
    ) -> Result<'a, JsLocal<'a>> {
        let fired = self.fire(this, cx, EventKey::Ascii(name), &[])?;
        Ok(JsLocal::boolean(fired))
    }

    pub(crate) fn emit_one<'a>(
        &self,
        this: Emitter<'a>,
        cx: &mut JsScope<'a>,
        name: &'a [u8],
        value: JsLocal<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let fired = self.fire(this, cx, EventKey::Ascii(name), &[value])?;
        Ok(JsLocal::boolean(fired))
    }

    pub(crate) fn emit_two<'a>(
        &self,
        this: Emitter<'a>,
        cx: &mut JsScope<'a>,
        name: &'a [u8],
        first: JsLocal<'a>,
        second: JsLocal<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let fired = self.fire(this, cx, EventKey::Ascii(name), &[first, second])?;
        Ok(JsLocal::boolean(fired))
    }
}

impl KeepsValues for EventEmitter {
    fn first_kept<'a>(this: Emitter<'a>, heap: &JsHeap<'a>) -> Option<JsLocal<'a>> {
        js::first_kept(this, heap)
    }

    fn set_first_kept<'a>(this: Emitter<'a>, heap: &JsHeap<'a>, value: JsLocal<'a>) {
        js::set_first_kept(this, heap, value);
    }

    fn clear_first_kept(this: Emitter<'_>) {
        js::clear_first_kept(this);
    }

    fn other_kept<'a>(
        this: Emitter<'a>,
        heap: &JsHeap<'a>,
    ) -> Option<JsHidden<'a, Slots<JSValue>>> {
        js::other_kept(this, heap)
    }

    fn set_other_kept<'a>(
        this: Emitter<'a>,
        heap: &JsHeap<'a>,
        slots: JsHidden<'a, Slots<JSValue>>,
    ) {
        js::set_other_kept(this, heap, slots);
    }

    fn clear_other_kept(this: Emitter<'_>) {
        js::clear_other_kept(this);
    }
}

#[cold]
fn missing_arguments<'a>(heap: &JsHeap<'a>) -> Error<'a> {
    heap.error_with_code(
        ErrorCode::MISSING_ARGS,
        format_args!("Not enough arguments"),
    )
}

#[cold]
fn not_an_object<'a>(heap: &JsHeap<'a>, operation: &str) -> Error<'a> {
    heap.error_with_code(
        ErrorCode::INVALID_ARG_TYPE,
        format_args!("Argument 2 ('listener') to EventEmitter.{operation} must be an object"),
    )
}
