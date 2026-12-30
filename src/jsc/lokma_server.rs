//! The default export of an entry point in a program that was cut without the parser. Such a program does not run the text of
//! `bun:main`, which would hand a server to `Bun.serve`.

use crate::virtual_machine::VirtualMachine;
use crate::{JSGlobalObject, JSInternalPromise, JSPromise, JsResult};
use bun_core::String;

unsafe extern "C" {
    safe fn Lokma__runsWithoutParser(global: &JSGlobalObject) -> bool;
    safe fn Lokma__throwIfEntryServes(global: &JSGlobalObject, entry: &String) -> bool;
}

/// Gives a rejected promise in place of `loaded` if the entry point exports something that `bun:main` would serve. The build keeps
/// the server for every entry point that may do so, and what it has not seen must not go without a word.
pub(crate) fn refuse_what_nobody_serves<'a>(
    vm: &'a VirtualMachine,
    loaded: &'a JSInternalPromise,
) -> JsResult<&'a JSInternalPromise> {
    let global = vm.global();
    let is_loaded = loaded.status() == crate::js_promise::Status::Fulfilled;
    let (true, true, Some(main)) = (is_loaded, Lokma__runsWithoutParser(global), vm.main()) else {
        return Ok(loaded);
    };
    if !Lokma__throwIfEntryServes(global, &bun_core::StringView::from_bytes(main)) {
        return Ok(loaded);
    }
    let rejected = JSPromise::rejected_promise_with_caught_exception(global, crate::JsError::Thrown)?;
    rejected.set_handled();
    vm.set_pending_internal_promise(Some(rejected));
    Ok(rejected)
}
