//! The functions of `node:diagnostics_channel` that native code publishes through. A realm has
//! one only while somebody is subscribed to a channel behind it.

use crate::bindgen::{JsHeap, JsLocal};
use crate::strong::Optional as Strong;
use crate::{JSGlobalObject, JSValue, JsCell};

unsafe extern "C" {
    safe fn Bun__VM__hasCompiledCode(global: &JSGlobalObject) -> bool;
}

/// Same values as `Bun::DiagnosticsHook` in `DiagnosticsHook.h`.
#[repr(u8)]
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum DiagnosticsHook {
    ConsoleLog,
    ConsoleInfo,
    ConsoleDebug,
    ConsoleWarn,
    ConsoleError,
    ModuleRequire,
    ModuleImport,
    ProcessExecve,
    SqliteQuery,
    Request,
    WebSocket,
}

impl DiagnosticsHook {
    const COUNT: usize = Self::WebSocket as usize + 1;

    fn of_name(name: &[u8]) -> Option<Self> {
        Some(match name {
            b"console.log" => Self::ConsoleLog,
            b"console.info" => Self::ConsoleInfo,
            b"console.debug" => Self::ConsoleDebug,
            b"console.warn" => Self::ConsoleWarn,
            b"console.error" => Self::ConsoleError,
            b"module.require" => Self::ModuleRequire,
            b"module.import" => Self::ModuleImport,
            b"process.execve" => Self::ProcessExecve,
            b"sqlite.db.query" => Self::SqliteQuery,
            b"undici:request" => Self::Request,
            b"undici:websocket" => Self::WebSocket,
            _ => return None,
        })
    }
}

/// The hooks of every realm of a VM that has one. Each is a root, so this is emptied before the VM
/// goes and when test isolation replaces the global object.
#[derive(Default)]
pub(crate) struct DiagnosticsHooks(JsCell<Vec<RealmHooks>>);

struct RealmHooks {
    global: usize,
    functions: [Strong; DiagnosticsHook::COUNT],
}

impl DiagnosticsHooks {
    fn get(&self, global: &JSGlobalObject, which: DiagnosticsHook) -> Option<JSValue> {
        let address = core::ptr::from_ref(global).addr();
        let realm = self.0.get().iter().find(|realm| realm.global == address)?;
        realm.functions[which as usize].get()
    }

    fn set(&self, global: &JSGlobalObject, which: DiagnosticsHook, function: Option<JSValue>) {
        let address = core::ptr::from_ref(global).addr();
        self.0.with_mut(|realms| {
            let index = match realms.iter().position(|realm| realm.global == address) {
                Some(index) => index,
                None if function.is_none() => return,
                None => {
                    realms.push(RealmHooks {
                        global: address,
                        functions: Default::default(),
                    });
                    realms.len() - 1
                }
            };
            let slot = &realms[index].functions[which as usize];
            match function {
                Some(function) => slot.set(global, function),
                None => slot.clear(),
            }
            if !realms[index].functions.iter().any(Strong::has) {
                realms.swap_remove(index);
            }
        });
    }

    pub(crate) fn clear(&self) {
        self.0.set(Vec::new());
    }
}

/// What publishes to the channels behind `which`, while they have subscribers.
pub fn hook(global: &JSGlobalObject, which: DiagnosticsHook) -> Option<JSValue> {
    global
        .bun_vm()
        .rare_data
        .get()?
        .diagnostics_hooks
        .get(global, which)
}

/// `setHook()` of `node:diagnostics_channel`: what native code publishes through under `name`, or
/// nothing to take it back. Compiled code counts on the methods of the global console to run no
/// code but that of their operands, so it gets no console hook.
///
/// The `unsafe` use of the global object only roots a value, which runs no JavaScript.
pub fn set_hook<'a>(heap: &JsHeap<'a>, name: &[u8], function: JsLocal<'a>) {
    let global = unsafe { heap.global() };
    if name.starts_with(b"console.") && Bun__VM__hasCompiledCode(global) {
        return;
    }
    if let Some(which) = DiagnosticsHook::of_name(name) {
        let function = Some(function.to_js()).filter(|function| function.is_object());
        global
            .bun_vm()
            .rare_data()
            .diagnostics_hooks
            .set(global, which, function);
    }
}

/// [`hook`] for C and C++: the empty value when there is none.
#[unsafe(no_mangle)]
pub extern "C" fn Bun__diagnosticsHook(global: &JSGlobalObject, which: DiagnosticsHook) -> JSValue {
    hook(global, which).unwrap_or_default()
}
