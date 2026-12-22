//! What mock functions share in one global object: their prototypes, the lists that `clearAllMocks()` and its
//! siblings walk, and the stubs of `vi`.

use core::cell::Cell;

use bun_jsc::{JSGlobalObject, JSValue, JsCell, JsClass as _, JsError, JsResult, Weak, WrapperGuard};

use super::engine;
use super::state::{MADE_BY_PRELOAD, Mock, VITEST};
use crate::generated_bindgen::mock::js_MockRealm as js;

/// The mocks that the three functions for all of them have to find.
#[derive(Copy, Clone, PartialEq, Eq)]
pub(super) enum List {
    /// Called, or had `.mock` read, since they were last cleared.
    Called = 0,
    /// The implementation or the mock name may differ from what `mockReset()` gives them.
    Configured = 1,
    Spies = 2,
}

impl List {
    fn bit(self) -> u8 {
        1 << self as u8
    }
}

#[derive(Default)]
pub(crate) struct MockRealm {
    /// Cleared when the first test starts. A preload, or a `beforeAll()` of one, can only run before that.
    preload_may_be_running: Cell<bool>,
    /// The states of the mocks in each list, held weakly.
    lists: [JsCell<Vec<Weak<()>>>; 3],
}

macro_rules! fields {
    ($($get:ident, $set:ident => $read:ident, $write:ident;)*) => {
        $(
            pub(super) fn $get(realm: JSValue) -> Option<JSValue> {
                js::$read(realm)
            }

            pub(super) fn $set(realm: JSValue, global: &JSGlobalObject, value: Option<JSValue>) {
                js::$write(realm, global, value.unwrap_or(JSValue::ZERO));
            }
        )*
    };
}

fields! {
    state_prototype, set_state_prototype => state_prototype_get_cached, state_prototype_set_cached;
    stubbed_envs, set_stubbed_envs => stubbed_envs_get_cached, stubbed_envs_set_cached;
    stubbed_globals, set_stubbed_globals => stubbed_globals_get_cached, stubbed_globals_set_cached;
    envs_of_preload, set_envs_of_preload => envs_of_preload_get_cached, envs_of_preload_set_cached;
    globals_of_preload, set_globals_of_preload => globals_of_preload_get_cached, globals_of_preload_set_cached;
    imports_by_promise, set_imports_by_promise => imports_by_promise_get_cached, imports_by_promise_set_cached;
    imports, set_imports => imports_get_cached, imports_set_cached;
}

fn payload(realm: &JSValue) -> WrapperGuard<'_, MockRealm> {
    realm.as_class_ref::<MockRealm>().expect("the realm of the mocks")
}

/// The realm of `global`, made with the prototypes on first use.
pub(super) fn of(global: &JSGlobalObject) -> JsResult<JSValue> {
    if let Some(realm) = engine::realm(global) {
        return Ok(realm);
    }
    let realm = MockRealm { preload_may_be_running: Cell::new(true), ..MockRealm::default() }.to_js(global);
    let function_prototype = super::methods::create_function_prototype(global)?;
    let state_prototype = super::methods::create_state_prototype(global)?;
    set_state_prototype(realm, global, Some(state_prototype));
    engine::set_realm(global, realm, function_prototype, state_prototype);
    Ok(realm)
}

pub(super) fn preload_may_be_running(realm: JSValue) -> bool {
    payload(&realm).preload_may_be_running.get()
}

pub(crate) fn will_run_test(global: &JSGlobalObject) -> JsResult<()> {
    let realm = of(global)?;
    payload(&realm).preload_may_be_running.set(false);
    Ok(())
}

pub(super) fn enter(global: &JSGlobalObject, mock: Mock, list: List) -> JsResult<()> {
    let state = mock.payload();
    if state.member.get() & list.bit() != 0 {
        return Ok(());
    }
    state.member.set(state.member.get() | list.bit());
    if state.queued.get() & list.bit() != 0 {
        return Ok(());
    }
    state.queued.set(state.queued.get() | list.bit());

    let realm = of(global)?;
    let weak = Weak::<()>::create_passive(mock.0, global);
    payload(&realm).lists[list as usize].with_mut(|mocks| {
        if mocks.len() >= 64 && mocks.len().is_power_of_two() {
            mocks.retain(|mock| mock.get().is_some());
        }
        mocks.push(weak);
    });
    Ok(())
}

/// Only clears the bit. The handle stays and is skipped, because to take it out costs a search.
pub(super) fn leave(mock: Mock, list: List) {
    let state = mock.payload();
    state.member.set(state.member.get() & !list.bit());
}

/// Empties the list and gives `apply` each mock that was in it, the latest first. A mock that stays has to enter
/// again, and script that `apply` runs fills the new list. An error does not stop the walk: the first one is
/// thrown at the end.
fn for_each_in(
    global: &JSGlobalObject,
    list: List,
    mut apply: impl FnMut(Mock) -> JsResult<()>,
) -> JsResult<()> {
    let Some(realm) = engine::realm(global) else {
        return Ok(());
    };
    let handles = payload(&realm).lists[list as usize].replace(Vec::new());
    let mocks = JSValue::create_empty_array(global, 0)?;
    let mut length = 0;
    for handle in &handles {
        if let Some(state) = handle.get() {
            let state_payload = Mock(state);
            let queued = state_payload.payload().queued.get();
            state_payload.payload().queued.set(queued & !list.bit());
            mocks.put_index(global, length, state)?;
            length += 1;
        }
    }

    let mut first_error = None;
    for index in (0..length).rev() {
        let mock = Mock(mocks.get_index(global, index)?);
        if mock.payload().member.get() & list.bit() == 0 {
            continue;
        }
        leave(mock, list);
        if let Err(error) = apply(mock) {
            keep_first_error(global, &mut first_error, error)?;
        }
    }
    throw_kept(global, first_error)
}

/// Takes a thrown error off the engine, so the work can go on. A termination passes through.
pub(super) fn keep_first_error(global: &JSGlobalObject, first: &mut Option<JSValue>, error: JsError) -> JsResult<()> {
    if error == JsError::Terminated {
        return Err(error);
    }
    let exception = global.take_exception(error);
    if exception.is_termination_exception() {
        return Err(global.throw_value(exception));
    }
    first.get_or_insert(exception);
    Ok(())
}

pub(super) fn throw_kept(global: &JSGlobalObject, first: Option<JSValue>) -> JsResult<()> {
    match first {
        Some(exception) => Err(global.throw_value(exception)),
        None => Ok(()),
    }
}

/// `vi.restoreAllMocks()` keeps a spy's calls and implementation.
pub(crate) fn restore_all(global: &JSGlobalObject) -> JsResult<()> {
    for_each_in(global, List::Spies, |spy| spy.clear_spy(global, !spy.has_trait(VITEST)))
}

pub(crate) fn clear_all(global: &JSGlobalObject) -> JsResult<()> {
    for_each_in(global, List::Called, |mock| mock.clear(global))
}

pub(crate) fn reset_all(global: &JSGlobalObject) -> JsResult<()> {
    clear_all(global)?;
    for_each_in(global, List::Configured, |mock| mock.reset_configuration(global))
}

fn has_spies(global: &JSGlobalObject) -> bool {
    engine::realm(global).is_some_and(|realm| !payload(&realm).lists[List::Spies as usize].with_mut(|spies| spies.is_empty()))
}

/// The next test file shares the global object, so this file's spies and recorded calls have to go. Configured
/// mocks stay registered, because a module shared with the next file may own them.
pub(crate) fn did_finish_test_file(global: &JSGlobalObject) -> JsResult<()> {
    let spies_of_preload = JSValue::create_empty_array(global, 0)?;
    let mut preload_length = 0;
    let mut first_error = None;
    while has_spies(global) {
        let walked = for_each_in(global, List::Spies, |spy| {
            if spy.has_trait(MADE_BY_PRELOAD) {
                spies_of_preload.put_index(global, preload_length, spy.0)?;
                preload_length += 1;
                return Ok(());
            }
            if let Err(error) = spy.clear_spy(global, !spy.has_trait(VITEST)) {
                spy.did_uninstall(global);
                return Err(error);
            }
            Ok(())
        });
        if let Err(error) = walked {
            keep_first_error(global, &mut first_error, error)?;
        }
    }
    for index in (0..preload_length).rev() {
        let spy = Mock(spies_of_preload.get_index(global, index)?);
        if spy.spy_target().is_some() {
            enter(global, spy, List::Spies)?;
        }
    }

    for_each_in(global, List::Called, |mock| {
        if mock.has_trait(MADE_BY_PRELOAD) { enter(global, mock, List::Called) } else { mock.clear(global) }
    })?;
    throw_kept(global, first_error)
}
