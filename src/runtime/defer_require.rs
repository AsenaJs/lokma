//! For the VMs that run a linter's or a formatter's configuration and plugins: what a popular package requires is loaded
//! when it is used. See `src/js_parser/lower/defer_requires.rs`.

use core::cell::Cell;

use bun_js_parser::lower::defer_requires::is_in_known_package;
use bun_jsc::JSGlobalObject;
use bun_jsc::virtual_machine::VirtualMachine;
use bun_removable_features::{Feature, is_removed, removable_body_behind_value};

use crate::typescript_front;

unsafe extern "C" {
    /// src/quickjs/glue/lint_plugins.c
    fn Bun__Lint__deferRequires(global: &JSGlobalObject, source: *const u8, len: usize) -> bool;
}

thread_local! {
    /// See [`typescript_front`]
    static WANTS_WHOLE: Cell<bool> = const { Cell::new(false) };
}

#[unsafe(no_mangle)]
extern "C" fn Bun__hasChangedRequireExtensions(global: &JSGlobalObject) -> bool {
    has_changed_extensions(global.bun_vm())
}

/// For src/quickjs/glue/lint_plugins.c.
///
/// # Safety
/// `path_len` bytes lie at `path`, or none do and `path` may be anything.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__Lint__isInKnownPackage(path: *const u8, path_len: usize) -> bool {
    is_in_known_package(unsafe { bun_core::ffi::slice(path, path_len) })
}

#[unsafe(no_mangle)]
extern "C" fn Bun__Lint__setWantsWhole(value: bool) {
    WANTS_WHOLE.set(value);
}

fn has_changed_extensions(vm: &VirtualMachine) -> bool {
    vm.has_mutated_built_in_extensions.get() > 0 || vm.commonjs_custom_extensions.get().len() > 0
}

/// A hook on `require` gets to see the code, and can save what it makes of it for other runtimes, so with one nothing
/// waits.
fn is_enabled(vm: &VirtualMachine) -> bool {
    if !vm.transpiler.get().options.defers_requires {
        return false;
    }
    if has_changed_extensions(vm) {
        vm.transpiler
            .with_mut(|it| it.options.defers_requires = false);
        return false;
    }
    true
}

/// Call it with the lock of `vm`, whose options are final.
pub(crate) fn enable(vm: &VirtualMachine) {
    if !is_removed(Feature::LintModuleLoading) {
        removable_body_behind_value!(LintModuleLoading, { start(vm) })
    }
}

/// The script stays for as long as the program runs, so it may be lent to the engine.
fn start(vm: &VirtualMachine) {
    if vm.debugger.get().is_some()
        || bun_core::env_var::feature_flag::BUN_FEATURE_FLAG_DISABLE_DEFERRED_REQUIRE::get()
            == Some(true)
    {
        return;
    }
    let source = include_bytes!("defer_require.js");
    if !unsafe { Bun__Lint__deferRequires(vm.global(), source.as_ptr(), source.len()) } {
        return;
    }
    vm.transpiler
        .with_mut(|it| it.options.defers_requires = true);
    vm.transpiler_store.enabled.set(false);
}

/// The code to load in place of the file at `path`, if it is one that has a stand-in.
pub(crate) fn stand_in_of(vm: &VirtualMachine, path: &[u8]) -> Option<Vec<u8>> {
    if !typescript_front::is_typescript(path) || !is_enabled(vm) || WANTS_WHOLE.take() {
        return None;
    }
    let text = bun_sys::File::read_from(bun_sys::Fd::cwd(), path).ok()?;
    typescript_front::front_of(&text)
}
