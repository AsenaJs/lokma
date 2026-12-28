//! What `Bun.secrets` does with the Secret Service, through libsecret, and on macOS with the Keychain.
//!
//! libsecret and GLib are loaded when a secret is first asked for, so a program that never asks needs neither.

use core::ffi::{CStr, c_char, c_int, c_void};
use std::sync::OnceLock;

#[cfg(target_os = "macos")]
pub mod keychain;

#[repr(C)]
struct GError {
    domain: u32,
    code: c_int,
    message: *mut c_char,
}

#[repr(C)]
struct Attribute {
    name: *const c_char,
    kind: c_int,
}

#[repr(C)]
struct Schema {
    name: *const c_char,
    flags: c_int,
    attributes: [Attribute; 32],
    reserved: c_int,
    reserved_pointers: [*mut c_void; 7],
}

/// SAFETY: nothing writes to the one schema, and what it points to is `'static`.
unsafe impl Sync for Schema {}

const STRING_ATTRIBUTE: c_int = 0;

const fn attribute(name: *const c_char) -> Attribute {
    Attribute {
        name,
        kind: STRING_ATTRIBUTE,
    }
}

static SCHEMA: Schema = {
    let mut attributes = [const { attribute(core::ptr::null()) }; 32];
    attributes[0] = attribute(c"service".as_ptr());
    attributes[1] = attribute(c"account".as_ptr());
    Schema {
        name: c"com.oven-sh.bun.Secret".as_ptr(),
        flags: 0,
        attributes,
        reserved: 0,
        reserved_pointers: [core::ptr::null_mut(); 7],
    }
};

type ErrorFree = unsafe extern "C" fn(*mut GError);
type PasswordStore = unsafe extern "C" fn(
    *const Schema,
    *const c_char,
    *const c_char,
    *const c_char,
    *mut c_void,
    *mut *mut GError,
    ...
) -> c_int;
type PasswordLookup =
    unsafe extern "C" fn(*const Schema, *mut c_void, *mut *mut GError, ...) -> *mut c_char;
type PasswordClear =
    unsafe extern "C" fn(*const Schema, *mut c_void, *mut *mut GError, ...) -> c_int;
type PasswordFree = unsafe extern "C" fn(*mut c_char);

/// Why the Secret Service did not do it.
#[derive(Debug, PartialEq, Eq)]
pub struct Failure {
    pub message: Vec<u8>,
    /// The code of the `GError`, or 0 if there was none.
    pub code: i32,
}

impl Failure {
    fn new(message: &str) -> Self {
        Self {
            message: message.into(),
            code: 0,
        }
    }
}

/// The libraries can not be loaded.
pub fn unavailable() -> Failure {
    Failure::new("libsecret not available")
}

/// The functions of libsecret and GLib that are used.
pub struct Libsecret {
    error_free: ErrorFree,
    store: PasswordStore,
    lookup: PasswordLookup,
    clear: PasswordClear,
    password_free: PasswordFree,
}

/// SAFETY of the call: the names are those of GLib and libsecret, or a stand-in of a test, and loading them is sound.
fn open(name: &CStr, flags: c_int) -> Option<*mut c_void> {
    let handle = unsafe { libc::dlopen(name.as_ptr(), flags) };
    (!handle.is_null()).then_some(handle)
}

/// SAFETY: `T` is the type of the function pointer that `name` is in the library of `handle`.
unsafe fn symbol<T: Copy>(handle: *mut c_void, name: &CStr) -> Option<T> {
    const { assert!(size_of::<T>() == size_of::<*mut c_void>()) };
    let address = unsafe { libc::dlsym(handle, name.as_ptr()) };
    if address.is_null() {
        return None;
    }
    Some(unsafe { core::mem::transmute_copy::<*mut c_void, T>(&address) })
}

impl Libsecret {
    /// The first of `glib` that loads, and `secret`. The libraries stay loaded.
    ///
    /// SAFETY: they are GLib and libsecret, or have functions of the same names and types.
    pub unsafe fn load(glib: &[&CStr], secret: &CStr) -> Option<Self> {
        let glib = glib
            .iter()
            .find_map(|name| open(name, libc::RTLD_LAZY | libc::RTLD_GLOBAL))?;
        let secret = open(secret, libc::RTLD_LAZY | libc::RTLD_LOCAL)?;
        unsafe {
            Some(Self {
                error_free: symbol(glib, c"g_error_free")?,
                store: symbol(secret, c"secret_password_store_sync")?,
                lookup: symbol(secret, c"secret_password_lookup_sync")?,
                clear: symbol(secret, c"secret_password_clear_sync")?,
                password_free: symbol(secret, c"secret_password_free")?,
            })
        }
    }

    /// The system's libraries, or `None` if there are none.
    pub fn system() -> Option<&'static Self> {
        static SYSTEM: OnceLock<Option<Libsecret>> = OnceLock::new();
        SYSTEM
            .get_or_init(|| {
                unsafe {
                    Self::load(
                        &[c"libglib-2.0.so.0", c"libglib-2.0.so"],
                        c"libsecret-1.so.0",
                    )
                }
            })
            .as_ref()
    }

    /// The `GError` that a call has set, which is freed.
    ///
    /// SAFETY of the body: libsecret has set it, so it is a `GError` with a NUL-terminated message or none, it is
    /// ours and nothing refers to it once it is read.
    fn take(&self, error: *mut GError) -> Result<(), Failure> {
        if error.is_null() {
            return Ok(());
        }
        let failure = unsafe {
            let message = (*error).message;
            Failure {
                message: if message.is_null() {
                    Vec::new()
                } else {
                    CStr::from_ptr(message).to_bytes().to_vec()
                },
                code: (*error).code,
            }
        };
        unsafe { (self.error_free)(error) };
        Err(failure)
    }

    /// An empty `password` removes the secret, and it is no failure if there is none.
    ///
    /// SAFETY of the calls, here and in `get` and `delete`: the strings are NUL-terminated, and the variable
    /// arguments are pairs of a name of the schema and a string, ended by NULL.
    pub fn set(&self, service: &CStr, account: &CStr, password: &CStr) -> Result<(), Failure> {
        if password.is_empty() {
            return self.delete(service, account).map(drop);
        }
        let label = [service.to_bytes(), b"/", account.to_bytes(), b"\0"].concat();
        let mut error = core::ptr::null_mut();
        let stored = unsafe {
            (self.store)(
                &raw const SCHEMA,
                core::ptr::null(),
                label.as_ptr().cast(),
                password.as_ptr(),
                core::ptr::null_mut(),
                &raw mut error,
                c"service".as_ptr(),
                service.as_ptr(),
                c"account".as_ptr(),
                account.as_ptr(),
                core::ptr::null::<c_char>(),
            )
        };
        self.take(error)?;
        if stored == 0 {
            return Err(Failure::new("Failed to store password"));
        }
        Ok(())
    }

    /// `use_password` gets the secret, which is then cleared and freed.
    ///
    /// SAFETY of the body: libsecret gives a NUL-terminated string that is ours until it is freed. The slice that
    /// `use_password` gets is gone before the string is written to, and it is freed once.
    pub fn get<R>(
        &self,
        service: &CStr,
        account: &CStr,
        use_password: impl FnOnce(&[u8]) -> R,
    ) -> Result<Option<R>, Failure> {
        let mut error = core::ptr::null_mut();
        let password = unsafe {
            (self.lookup)(
                &raw const SCHEMA,
                core::ptr::null_mut(),
                &raw mut error,
                c"service".as_ptr(),
                service.as_ptr(),
                c"account".as_ptr(),
                account.as_ptr(),
                core::ptr::null::<c_char>(),
            )
        };
        let outcome = self.take(error);
        if password.is_null() {
            return outcome.map(|()| None);
        }
        let length = unsafe { CStr::from_ptr(password) }.count_bytes();
        let value =
            outcome.map(|()| use_password(unsafe { core::slice::from_raw_parts(password.cast(), length) }));
        unsafe {
            bun_alloc::secure_zero(core::slice::from_raw_parts_mut(password.cast(), length));
            (self.password_free)(password);
        }
        value.map(Some)
    }

    /// Whether there was one.
    pub fn delete(&self, service: &CStr, account: &CStr) -> Result<bool, Failure> {
        let mut error = core::ptr::null_mut();
        let cleared = unsafe {
            (self.clear)(
                &raw const SCHEMA,
                core::ptr::null_mut(),
                &raw mut error,
                c"service".as_ptr(),
                service.as_ptr(),
                c"account".as_ptr(),
                account.as_ptr(),
                core::ptr::null::<c_char>(),
            )
        };
        self.take(error)?;
        Ok(cleared != 0)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CString;
    use std::path::PathBuf;
    use std::process::Command;

    fn stand_in() -> &'static (Libsecret, CString) {
        static STAND_IN: OnceLock<(Libsecret, CString)> = OnceLock::new();
        STAND_IN.get_or_init(|| {
            let source = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("tests/standin.c");
            let library = std::env::current_exe()
                .expect("the path of the test")
                .with_file_name(format!("libsecret-standin-{}.so", std::process::id()));
            let compiler = std::env::var_os("CC").unwrap_or_else(|| "cc".into());
            let status = Command::new(compiler)
                .args(["-shared", "-fPIC", "-o"])
                .arg(&library)
                .arg(&source)
                .status()
                .expect("a C compiler");
            assert!(status.success());
            let path = CString::new(library.into_os_string().into_encoded_bytes()).expect("a path");
            let loaded = unsafe { Libsecret::load(&[&path], &path) }.expect("the stand-in loads");
            (loaded, path)
        })
    }

    /// How many passwords and errors the stand-in has given and not got back, on this thread.
    fn outstanding() -> i32 {
        let (_, path) = stand_in();
        let handle = open(path, libc::RTLD_LAZY).expect("loaded");
        let count: unsafe extern "C" fn() -> c_int =
            unsafe { symbol(handle, c"standin_outstanding") }.expect("defined");
        unsafe { count() }
    }

    fn get(service: &CStr, account: &CStr) -> Result<Option<Vec<u8>>, Failure> {
        stand_in().0.get(service, account, <[u8]>::to_vec)
    }

    #[test]
    fn set_get_replace_delete() {
        let secrets = &stand_in().0;
        let (service, account) = (c"round trip", c"name");
        assert_eq!(get(service, account), Ok(None));
        assert_eq!(secrets.delete(service, account), Ok(false));
        assert_eq!(secrets.set(service, account, c"first"), Ok(()));
        assert_eq!(get(service, account), Ok(Some(b"first".to_vec())));
        assert_eq!(secrets.set(service, account, c"z\xc3\xbcr \xf0\x9f\x98\x80"), Ok(()));
        assert_eq!(get(service, account), Ok(Some(b"z\xc3\xbcr \xf0\x9f\x98\x80".to_vec())));
        assert_eq!(get(service, c"another"), Ok(None));
        assert_eq!(secrets.delete(service, account), Ok(true));
        assert_eq!(get(service, account), Ok(None));
        assert_eq!(outstanding(), 0);
    }

    #[test]
    fn long_names() {
        let secrets = &stand_in().0;
        let service = CString::new("s".repeat(400)).expect("no NUL");
        let account = CString::new("a".repeat(400)).expect("no NUL");
        assert_eq!(secrets.set(&service, &account, c"value"), Ok(()));
        assert_eq!(get(&service, &account), Ok(Some(b"value".to_vec())));
        assert_eq!(secrets.delete(&service, &account), Ok(true));
        assert_eq!(outstanding(), 0);
    }

    #[test]
    fn empty_password_removes() {
        let secrets = &stand_in().0;
        let (service, account) = (c"empty", c"name");
        assert_eq!(secrets.set(service, account, c""), Ok(()));
        assert_eq!(secrets.set(service, account, c"value"), Ok(()));
        assert_eq!(secrets.set(service, account, c""), Ok(()));
        assert_eq!(get(service, account), Ok(None));
        assert_eq!(outstanding(), 0);
    }

    #[test]
    fn errors_of_the_service() {
        let secrets = &stand_in().0;
        let failure = || Failure {
            message: b"the service is broken".to_vec(),
            code: 7,
        };
        assert_eq!(get(c"broken", c"name"), Err(failure()));
        assert_eq!(secrets.set(c"broken", c"name", c"value"), Err(failure()));
        assert_eq!(secrets.set(c"broken", c"name", c""), Err(failure()));
        assert_eq!(secrets.delete(c"broken", c"name"), Err(failure()));
        assert_eq!(
            secrets.set(c"refused", c"name", c"value"),
            Err(Failure::new("Failed to store password"))
        );
        assert_eq!(outstanding(), 0);
    }

    #[test]
    fn no_library() {
        assert!(unsafe { Libsecret::load(&[c"/nonexistent/glib.so"], c"/nonexistent/secret.so") }.is_none());
    }
}
