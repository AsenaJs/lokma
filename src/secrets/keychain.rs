//! What `Bun.secrets` does with the Keychain of macOS. A port of `src/jsc/bindings/SecretsDarwin.cpp`.
//!
//! Security and Core Foundation are loaded when a secret is first asked for, so a program that never asks needs neither.

use core::ffi::{CStr, c_char, c_void};
use std::sync::OnceLock;

use crate::{Failure, open, symbol};

type Ref = *const c_void;

const UTF8: u32 = 0x0800_0100;

/// The results of the Security framework that are told apart.
pub mod status {
    pub const USER_CANCELED: i32 = -128;
    pub const READ_ONLY_ATTRIBUTE: i32 = -25243;
    pub const NOT_AVAILABLE: i32 = -25291;
    pub const AUTH_FAILED: i32 = -25293;
    pub const DUPLICATE_ITEM: i32 = -25299;
    pub const ITEM_NOT_FOUND: i32 = -25300;
    pub const INTERACTION_NOT_ALLOWED: i32 = -25308;
    pub const INTERACTION_REQUIRED: i32 = -25315;
}

/// The functions and constants of the two frameworks that are used.
pub struct Keychain {
    release: unsafe extern "C" fn(Ref),
    string_create: unsafe extern "C" fn(Ref, *const c_char, u32) -> Ref,
    string_read: unsafe extern "C" fn(Ref, *mut c_char, isize, u32) -> u8,
    string_length: unsafe extern "C" fn(Ref) -> isize,
    string_most_bytes: unsafe extern "C" fn(isize, u32) -> isize,
    data_create: unsafe extern "C" fn(Ref, *const u8, isize) -> Ref,
    data_bytes: unsafe extern "C" fn(Ref) -> *const u8,
    data_length: unsafe extern "C" fn(Ref) -> isize,
    dictionary_create: unsafe extern "C" fn(Ref, isize, Ref, Ref) -> Ref,
    dictionary_add: unsafe extern "C" fn(Ref, Ref, Ref),
    item_add: unsafe extern "C" fn(Ref, *mut Ref) -> i32,
    item_find: unsafe extern "C" fn(Ref, *mut Ref) -> i32,
    item_update: unsafe extern "C" fn(Ref, Ref) -> i32,
    item_delete: unsafe extern "C" fn(Ref) -> i32,
    error_message: unsafe extern "C" fn(i32, *mut c_void) -> Ref,
    access_create: unsafe extern "C" fn(Ref, Ref, *mut Ref) -> i32,
    key_callbacks: Ref,
    value_callbacks: Ref,
    yes: Ref,
    class: Ref,
    generic_password: Ref,
    attribute_service: Ref,
    attribute_account: Ref,
    attribute_access: Ref,
    value_data: Ref,
    return_data: Ref,
}

/// SAFETY: the functions may be called from every thread, and the constants are never written.
unsafe impl Send for Keychain {}
/// SAFETY: as for `Send`.
unsafe impl Sync for Keychain {}

/// An object of Core Foundation that is ours, released when it is dropped.
struct Owned<'a> {
    keychain: &'a Keychain,
    object: Ref,
}

impl Drop for Owned<'_> {
    /// SAFETY of the body: the object is not null and one reference to it is ours.
    fn drop(&mut self) {
        unsafe { (self.keychain.release)(self.object) };
    }
}

/// The value of the constant `name`, which is a reference to an object.
///
/// SAFETY: `handle` is a framework in which `name` is a variable that holds a reference.
unsafe fn constant(handle: *mut c_void, name: &CStr) -> Option<Ref> {
    unsafe { Some(*symbol::<*const Ref>(handle, name)?) }
}

impl Keychain {
    /// The system's frameworks, or `None` if they do not load. They stay loaded.
    pub fn system() -> Option<&'static Self> {
        static SYSTEM: OnceLock<Option<Keychain>> = OnceLock::new();
        SYSTEM.get_or_init(Self::load).as_ref()
    }

    /// SAFETY of the body: every name has the type of its field in Apple's headers.
    fn load() -> Option<Self> {
        let flags = libc::RTLD_LAZY | libc::RTLD_LOCAL;
        let core = open(
            c"/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation",
            flags,
        )?;
        let security = open(c"/System/Library/Frameworks/Security.framework/Security", flags)?;
        unsafe {
            Some(Self {
                release: symbol(core, c"CFRelease")?,
                string_create: symbol(core, c"CFStringCreateWithCString")?,
                string_read: symbol(core, c"CFStringGetCString")?,
                string_length: symbol(core, c"CFStringGetLength")?,
                string_most_bytes: symbol(core, c"CFStringGetMaximumSizeForEncoding")?,
                data_create: symbol(core, c"CFDataCreate")?,
                data_bytes: symbol(core, c"CFDataGetBytePtr")?,
                data_length: symbol(core, c"CFDataGetLength")?,
                dictionary_create: symbol(core, c"CFDictionaryCreateMutable")?,
                dictionary_add: symbol(core, c"CFDictionaryAddValue")?,
                item_add: symbol(security, c"SecItemAdd")?,
                item_find: symbol(security, c"SecItemCopyMatching")?,
                item_update: symbol(security, c"SecItemUpdate")?,
                item_delete: symbol(security, c"SecItemDelete")?,
                error_message: symbol(security, c"SecCopyErrorMessageString")?,
                access_create: symbol(security, c"SecAccessCreate")?,
                key_callbacks: symbol(core, c"kCFTypeDictionaryKeyCallBacks")?,
                value_callbacks: symbol(core, c"kCFTypeDictionaryValueCallBacks")?,
                yes: constant(core, c"kCFBooleanTrue")?,
                class: constant(security, c"kSecClass")?,
                generic_password: constant(security, c"kSecClassGenericPassword")?,
                attribute_service: constant(security, c"kSecAttrService")?,
                attribute_account: constant(security, c"kSecAttrAccount")?,
                attribute_access: constant(security, c"kSecAttrAccess")?,
                value_data: constant(security, c"kSecValueData")?,
                return_data: constant(security, c"kSecReturnData")?,
            })
        }
    }

    /// `None` if there is no object. A null one is never wrapped: `CFRelease` ends the process for it.
    fn own(&self, object: Ref) -> Option<Owned<'_>> {
        (!object.is_null()).then(|| Owned {
            keychain: self,
            object,
        })
    }

    /// SAFETY of the body: the text is NUL-terminated. A null allocator is the default one, here and below.
    fn string(&self, text: &CStr) -> Option<Owned<'_>> {
        self.own(unsafe { (self.string_create)(core::ptr::null(), text.as_ptr(), UTF8) })
    }

    /// SAFETY of the body: the callbacks are those for objects of Core Foundation.
    fn dictionary(&self) -> Option<Owned<'_>> {
        self.own(unsafe {
            (self.dictionary_create)(core::ptr::null(), 0, self.key_callbacks, self.value_callbacks)
        })
    }

    /// The dictionary keeps a reference to `value`.
    ///
    /// SAFETY of the body: the dictionary is mutable and ours, and `key` and `value` are objects of Core Foundation: the
    /// callers pass constants of the frameworks and objects that they own.
    fn add(&self, dictionary: &Owned<'_>, key: Ref, value: Ref) {
        unsafe { (self.dictionary_add)(dictionary.object, key, value) };
    }

    /// What names a secret.
    fn query(&self, service: &CStr, account: &CStr) -> Option<Owned<'_>> {
        let service = self.string(service)?;
        let account = self.string(account)?;
        let query = self.dictionary()?;
        self.add(&query, self.class, self.generic_password);
        self.add(&query, self.attribute_account, account.object);
        self.add(&query, self.attribute_service, service.object);
        Some(query)
    }

    /// The text of the system for a result.
    ///
    /// SAFETY of the body: the string is one of Core Foundation, and the buffer has the length that is passed.
    fn message(&self, status: i32) -> Vec<u8> {
        let Some(message) = self.own(unsafe { (self.error_message)(status, core::ptr::null_mut()) })
        else {
            return Vec::new();
        };
        let mut text = unsafe {
            let most = (self.string_most_bytes)((self.string_length)(message.object), UTF8);
            vec![0u8; usize::try_from(most).unwrap_or(0) + 1]
        };
        let is_read = unsafe {
            (self.string_read)(
                message.object,
                text.as_mut_ptr().cast(),
                text.len() as isize,
                UTF8,
            )
        };
        let length = text.iter().position(|&byte| byte == 0).unwrap_or(0);
        text.truncate(if is_read == 0 { 0 } else { length });
        text
    }

    fn check(&self, status: i32) -> Result<(), Failure> {
        if status == 0 {
            return Ok(());
        }
        let mut message = self.message(status);
        if matches!(status, status::NOT_AVAILABLE | status::READ_ONLY_ATTRIBUTE)
            && (message.is_empty() || contains(&message, b"Write permissions error"))
        {
            message = b"Keychain access denied. In CI environments, use {allowUnrestrictedAccess: true} option.".to_vec();
        }
        Err(Failure {
            message,
            code: status,
        })
    }

    /// An empty `password` removes the secret, and it is no failure if there is none. With `is_open_to_all` every program
    /// may read it without a question to the user.
    ///
    /// SAFETY of the calls: every object is alive, and the results are written to places of their type.
    pub fn set(
        &self,
        service: &CStr,
        account: &CStr,
        password: &CStr,
        is_open_to_all: bool,
    ) -> Result<(), Failure> {
        if password.is_empty() {
            return self.delete(service, account).map(drop);
        }
        let bytes = password.to_bytes();
        let data = self.own(unsafe {
            (self.data_create)(core::ptr::null(), bytes.as_ptr(), bytes.len() as isize)
        });
        let (Some(query), Some(data)) = (self.query(service, account), data) else {
            return Err(Failure::new("Failed to create query or password data"));
        };
        self.add(&query, self.value_data, data.object);
        if is_open_to_all && let Some(description) = self.string(c"Bun secrets access") {
            let mut access = core::ptr::null();
            let created = unsafe {
                (self.access_create)(description.object, core::ptr::null(), &raw mut access)
            };
            if let Some(access) = self.own(access)
                && created == 0
            {
                self.add(&query, self.attribute_access, access.object);
            }
        }
        let mut result = unsafe { (self.item_add)(query.object, core::ptr::null_mut()) };
        if result == status::DUPLICATE_ITEM {
            let (Some(existing), Some(change)) = (self.query(service, account), self.dictionary())
            else {
                return Err(Failure::new("Failed to create update dictionary"));
            };
            self.add(&change, self.value_data, data.object);
            result = unsafe { (self.item_update)(existing.object, change.object) };
        }
        self.check(result)
    }

    /// `use_password` gets the secret.
    ///
    /// SAFETY of the body: the query asks for data, so what is found is an object of data, which stays as it is while it
    /// is ours. The pointer of empty data can be null.
    pub fn get<R>(
        &self,
        service: &CStr,
        account: &CStr,
        use_password: impl FnOnce(&[u8]) -> R,
    ) -> Result<Option<R>, Failure> {
        let Some(query) = self.query(service, account) else {
            return Err(Failure::new("Failed to create query"));
        };
        self.add(&query, self.return_data, self.yes);
        let mut found = core::ptr::null();
        let result = unsafe { (self.item_find)(query.object, &raw mut found) };
        let found = self.own(found);
        if result == status::ITEM_NOT_FOUND {
            return Ok(None);
        }
        self.check(result)?;
        let Some(found) = found else {
            return Ok(None);
        };
        let bytes = unsafe { (self.data_bytes)(found.object) };
        let length = unsafe { (self.data_length)(found.object) };
        if bytes.is_null() || length <= 0 {
            return Ok(Some(use_password(&[])));
        }
        Ok(Some(use_password(unsafe {
            core::slice::from_raw_parts(bytes, length as usize)
        })))
    }

    /// Whether there was one.
    ///
    /// SAFETY of the call: the query is alive.
    pub fn delete(&self, service: &CStr, account: &CStr) -> Result<bool, Failure> {
        let Some(query) = self.query(service, account) else {
            return Err(Failure::new("Failed to create query"));
        };
        let result = unsafe { (self.item_delete)(query.object) };
        if result == status::ITEM_NOT_FOUND {
            return Ok(false);
        }
        self.check(result).map(|()| true)
    }
}

fn contains(text: &[u8], part: &[u8]) -> bool {
    text.windows(part.len()).any(|window| window == part)
}
