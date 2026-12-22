//! The users and the groups of the process.

use core::ffi::{CStr, c_char, c_int, c_void};
use std::ffi::CString;

use bun_core::EncodedSlice;
use bun_jsc::bindgen::{self, JsHeap, JsLocal, JsScope};
use bun_jsc::{ErrorCode, JSGlobalObject, JSValue, JsResult};

use super::process_errors::{throw_invalid_arg_type, throw_system_error};
use super::validators::validate_integer;

unsafe extern "C" {
    #[link_name = "getegid"]
    safe fn effective_group_of_process() -> libc::gid_t;
    /// Runs `function` while no thread is suspended, and hands back what it returned.
    fn Bun__callWithoutThreadSuspension(
        function: unsafe extern "C" fn(*mut c_void) -> c_int,
        context: *mut c_void,
    ) -> c_int;
}

pub(crate) fn getuid<'a>(_: &JsHeap<'a>) -> bindgen::Result<'a, u32> {
    Ok(bun_sys::c::getuid())
}

pub(crate) fn geteuid<'a>(_: &JsHeap<'a>) -> bindgen::Result<'a, u32> {
    Ok(bun_sys::c::geteuid())
}

pub(crate) fn getgid<'a>(_: &JsHeap<'a>) -> bindgen::Result<'a, u32> {
    Ok(bun_sys::c::getgid())
}

pub(crate) fn getegid<'a>(_: &JsHeap<'a>) -> bindgen::Result<'a, u32> {
    Ok(effective_group_of_process())
}

/// A libc that changes an identity signals every thread and waits for each to answer. A thread that the collector has
/// suspended cannot, so none may be suspended meanwhile.
///
/// `run` gets the address of `call`, which is on this frame until `Bun__callWithoutThreadSuspension` returns, and calls
/// it once.
fn call_without_thread_suspension<F: FnMut() -> c_int>(mut call: F) -> c_int {
    unsafe extern "C" fn run<F: FnMut() -> c_int>(context: *mut c_void) -> c_int {
        unsafe { (*context.cast::<F>())() }
    }
    unsafe { Bun__callWithoutThreadSuspension(run::<F>, (&raw mut call).cast()) }
}

/// The length of the buffer for the texts of an entry. A longer name matches none, and nss-systemd aborts on a very long one.
const ENTRY_TEXTS: usize = 8192;

/// libc stops reading at a NUL, so what follows one does not count.
fn name_for_libc(name: &bun_core::String) -> CString {
    let bytes = name.to_utf8();
    let end = bun_core::strings::index_of_char_usize(&bytes, 0).unwrap_or(bytes.len());
    CString::new(&bytes[..end]).unwrap_or_default()
}

/// The entry and the buffer outlive the call, and the pointer that is found is into `entry`.
fn find_user(name: &CStr) -> Option<u32> {
    let mut texts = [0 as c_char; ENTRY_TEXTS];
    let mut entry: libc::passwd = bun_core::ffi::zeroed();
    let mut found: *mut libc::passwd = core::ptr::null_mut();
    let result = unsafe {
        libc::getpwnam_r(
            name.as_ptr(),
            &raw mut entry,
            texts.as_mut_ptr(),
            texts.len(),
            &raw mut found,
        )
    };
    (result == 0 && !found.is_null()).then_some(entry.pw_uid)
}

/// As [`find_user`]. The call fills `entry` if it finds one.
fn find_group(name: &CStr) -> Option<u32> {
    let mut texts = [0 as c_char; ENTRY_TEXTS];
    let mut entry = core::mem::MaybeUninit::<libc::group>::uninit();
    let mut found: *mut libc::group = core::ptr::null_mut();
    let result = unsafe {
        libc::getgrnam_r(
            name.as_ptr(),
            entry.as_mut_ptr(),
            texts.as_mut_ptr(),
            texts.len(),
            &raw mut found,
        )
    };
    (result == 0 && !found.is_null()).then(|| unsafe { entry.assume_init_ref() }.gr_gid)
}

/// The name of a user, copied while `texts` is there.
fn find_name_of_user(id: u32) -> Option<CString> {
    let mut texts = [0 as c_char; ENTRY_TEXTS];
    let mut entry: libc::passwd = bun_core::ffi::zeroed();
    let mut found: *mut libc::passwd = core::ptr::null_mut();
    unsafe {
        let result = libc::getpwuid_r(
            id,
            &raw mut entry,
            texts.as_mut_ptr(),
            texts.len(),
            &raw mut found,
        );
        (result == 0 && !found.is_null()).then(|| CStr::from_ptr(entry.pw_name).to_owned())
    }
}

#[derive(Clone, Copy)]
enum Database {
    Users,
    Groups,
}

impl Database {
    fn find(self, name: &CStr) -> Option<u32> {
        match self {
            Database::Users => find_user(name),
            Database::Groups => find_group(name),
        }
    }

    const fn message(self) -> &'static [u8] {
        match self {
            Database::Users => b"User identifier does not exist: ",
            Database::Groups => b"Group identifier does not exist: ",
        }
    }
}

/// The number of a name.
fn resolve_name<'a>(
    cx: &mut JsScope<'a>,
    database: Database,
    value: JSValue,
) -> bindgen::Result<'a, u32> {
    let name = value.to_bun_string(cx.global())?;
    let found = if name.length() < ENTRY_TEXTS {
        database.find(&name_for_libc(&name))
    } else {
        None
    };
    found.ok_or_else(|| {
        let parts = [
            EncodedSlice::latin1(database.message()),
            name.to_encoded_slice(),
        ];
        cx.heap
            .error_with_code_of_parts(ErrorCode::UNKNOWN_CREDENTIAL, parts)
    })
}

/// `setuid()` and the three like it: a number, or the name of a user or a group.
fn change_id<'a>(
    cx: &mut JsScope<'a>,
    syscall: &'static str,
    database: Database,
    id: JsLocal<'a>,
    change: unsafe extern "C" fn(u32) -> c_int,
) -> bindgen::Result<'a, i32> {
    let value = id.to_js();
    let id = if value.is_number() {
        let range = 0..=i64::from(i32::MAX);
        validate_integer(cx.global(), value, "id", range)? as u32
    } else if value.is_string_literal() {
        resolve_name(cx, database, value)?
    } else {
        let expected = "of type number or string";
        return Err(throw_invalid_arg_type(cx.global(), "id", expected, value).into());
    };
    let result = call_with_id(change, id);
    if result != 0 {
        return Err(throw_system_error(cx.global(), syscall, bun_sys::last_errno()).into());
    }
    Ok(result)
}

/// `change` is one of the four functions of libc that take an id by value.
fn call_with_id(change: unsafe extern "C" fn(u32) -> c_int, id: u32) -> c_int {
    call_without_thread_suspension(|| unsafe { change(id) })
}

pub(crate) fn setuid<'a>(cx: &mut JsScope<'a>, id: JsLocal<'a>) -> bindgen::Result<'a, i32> {
    change_id(cx, "setuid", Database::Users, id, libc::setuid)
}

pub(crate) fn seteuid<'a>(cx: &mut JsScope<'a>, id: JsLocal<'a>) -> bindgen::Result<'a, i32> {
    change_id(cx, "seteuid", Database::Users, id, libc::seteuid)
}

pub(crate) fn setgid<'a>(cx: &mut JsScope<'a>, id: JsLocal<'a>) -> bindgen::Result<'a, i32> {
    change_id(cx, "setgid", Database::Groups, id, libc::setgid)
}

pub(crate) fn setegid<'a>(cx: &mut JsScope<'a>, id: JsLocal<'a>) -> bindgen::Result<'a, i32> {
    change_id(cx, "setegid", Database::Groups, id, libc::setegid)
}

/// The first call writes nothing and counts, and the second writes no more than the list has room for.
fn read_groups() -> Option<Vec<libc::gid_t>> {
    let count = unsafe { libc::getgroups(0, core::ptr::null_mut()) };
    let mut groups = vec![0; usize::try_from(count).ok()?];
    let count = unsafe { libc::getgroups(count, groups.as_mut_ptr()) };
    groups.truncate(usize::try_from(count).ok()?);
    Some(groups)
}

pub(crate) fn getgroups(cx: &mut JsScope<'_>) -> JsResult<JSValue> {
    let global = cx.global();
    let Some(groups) = read_groups() else {
        return Err(throw_system_error(
            global,
            "getgroups",
            bun_sys::last_errno(),
        ));
    };
    JSValue::create_array_from_iter(global, groups.into_iter(), |group| {
        Ok(JSValue::js_number(f64::from(group)))
    })
}

/// How many groups a call takes.
const MOST_GROUPS: u64 = 64;

/// "It must be >= 0 and <= 64", with the list as what was received
#[cold]
fn throw_too_many_groups(global: &JSGlobalObject, groups: JSValue) -> bun_jsc::JsError {
    match JSGlobalObject::inspect_for_error_message(global, groups) {
        Ok(received) => global
            .err(
                ErrorCode::OUT_OF_RANGE,
                format_args!(
                    "The value of \"groups.length\" is out of range. It must be >= 0 and <= {MOST_GROUPS}. Received {received}"
                ),
            )
            .throw(),
        Err(error) => error,
    }
}

pub(crate) fn setgroups<'a>(cx: &mut JsScope<'a>, groups: JsLocal<'a>) -> bindgen::Result<'a, i32> {
    cx.validate_array(groups, c"groups")?;
    let list = groups.to_js();
    if !list.is_array() {
        return Err(cx
            .throw_invalid_arg_instance(c"groups", c"Array", groups)
            .into());
    }
    let count = list.get_length(cx.global())?;
    if count > MOST_GROUPS {
        return Err(throw_too_many_groups(cx.global(), list).into());
    }
    let mut ids: Vec<libc::gid_t> = Vec::with_capacity(count as usize);
    for index in 0..count as u32 {
        let item = list.get_index(cx.global(), index)?;
        let name = format!("groups[{index}]");
        ids.push(if item.is_number() {
            let range = 0..=i64::from(u32::MAX);
            validate_integer(cx.global(), item, &name, range)? as u32
        } else if item.is_string_literal() {
            resolve_name(cx, Database::Groups, item)?
        } else {
            let expected = "of type number or string";
            return Err(throw_invalid_arg_type(cx.global(), &name, expected, item).into());
        });
    }
    let result = set_groups_of_process(&ids);
    if result != 0 {
        return Err(throw_system_error(cx.global(), "setgid", bun_sys::last_errno()).into());
    }
    Ok(result)
}

/// libc reads `ids.len()` ids.
fn set_groups_of_process(ids: &[libc::gid_t]) -> c_int {
    call_without_thread_suspension(|| unsafe { libc::setgroups(ids.len() as _, ids.as_ptr()) })
}

/// As Node.js, which takes a name or a `uint32`.
fn check_id(global: &JSGlobalObject, name: &str, value: JSValue) -> JsResult<()> {
    if value.is_number() {
        validate_integer(global, value, name, 0..=i64::from(u32::MAX))?;
    } else if !value.is_string_literal() {
        let expected = "one of type number or string";
        return Err(throw_invalid_arg_type(global, name, expected, value));
    }
    Ok(())
}

pub(crate) fn initgroups<'a>(
    cx: &mut JsScope<'a>,
    user: JsLocal<'a>,
    extra_group: JsLocal<'a>,
) -> bindgen::Result<'a, ()> {
    let (user, extra_group) = (user.to_js(), extra_group.to_js());
    check_id(cx.global(), "user", user)?;
    check_id(cx.global(), "extraGroup", extra_group)?;
    let group = if extra_group.is_number() {
        extra_group.to_number(cx.global())? as u32
    } else {
        resolve_name(cx, Database::Groups, extra_group)?
    };
    let name = if user.is_number() {
        let id = user.to_number(cx.global())? as u32;
        find_name_of_user(id).ok_or_else(|| {
            let message = format_args!("User identifier does not exist: {id}");
            cx.heap
                .error_with_code(ErrorCode::UNKNOWN_CREDENTIAL, message)
        })?
    } else {
        let name = user.to_bun_string(cx.global())?;
        name_for_libc(&name)
    };
    if initialize_groups(&name, group) != 0 {
        return Err(throw_system_error(cx.global(), "initgroups", bun_sys::last_errno()).into());
    }
    Ok(())
}

/// libc reads `name` up to its NUL.
fn initialize_groups(name: &CStr, group: u32) -> c_int {
    call_without_thread_suspension(|| unsafe { libc::initgroups(name.as_ptr(), group as _) })
}
