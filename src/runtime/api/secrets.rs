//! `Bun.secrets`: the arguments, and the jobs that ask the Secret Service on the work pool.

use core::ffi::CStr;

use bun_core::{Utf8Bytes, strings};
use bun_jsc::bindgen::{JsLocal, JsScope};
use bun_jsc::{ErrorCode, JSGlobalObject, JSPromiseStrong, JSValue, JsResult};
use bun_secrets::Failure;
#[cfg(not(target_os = "macos"))]
use bun_secrets::Libsecret;
#[cfg(target_os = "macos")]
use bun_secrets::keychain::{Keychain, status};

/// A NUL-terminated string that is cleared when it is dropped.
struct Sensitive(Vec<u8>);

impl Sensitive {
    fn new(bytes: &[u8]) -> Self {
        let mut owned = Vec::with_capacity(bytes.len() + 1);
        owned.extend_from_slice(bytes);
        owned.push(0);
        Self(owned)
    }

    /// The text of `value`. A copy that was made to transcode it is cleared too.
    fn of(value: JSValue, global: &JSGlobalObject) -> JsResult<Self> {
        let mut bytes = value.to_utf8(global)?;
        let text = Self::new(&bytes);
        if let Utf8Bytes::Owned(transcoded) = &mut bytes {
            bun_alloc::secure_zero(transcoded);
        }
        Ok(text)
    }

    fn is_empty(&self) -> bool {
        self.0.len() <= 1
    }

    fn contains_nul(&self) -> bool {
        CStr::from_bytes_with_nul(&self.0).is_err()
    }

    fn as_c_str(&self) -> &CStr {
        CStr::from_bytes_until_nul(&self.0).unwrap_or_default()
    }
}

impl Drop for Sensitive {
    fn drop(&mut self) {
        bun_alloc::secure_zero(&mut self.0);
    }
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Operation {
    Get,
    Set,
    Delete,
}

struct Request {
    service: Sensitive,
    account: Sensitive,
    password: Sensitive,
    /// Only the Keychain knows this.
    #[cfg_attr(not(target_os = "macos"), expect(dead_code))]
    is_open_to_all: bool,
}

enum Outcome {
    Password(Option<Sensitive>),
    Stored,
    Deleted(bool),
}

struct SecretsJob {
    operation: Operation,
    request: Request,
    result: Option<Result<Outcome, Failure>>,
}

impl SecretsJob {
    #[cfg(target_os = "macos")]
    fn ask(&self) -> Result<Outcome, Failure> {
        let keychain = Keychain::system().ok_or_else(|| Failure {
            message: b"Security framework not available".to_vec(),
            code: 0,
        })?;
        let service = self.request.service.as_c_str();
        let account = self.request.account.as_c_str();
        match self.operation {
            Operation::Get => keychain
                .get(service, account, Sensitive::new)
                .map(Outcome::Password),
            Operation::Set => {
                let password = self.request.password.as_c_str();
                keychain
                    .set(service, account, password, self.request.is_open_to_all)
                    .map(|()| Outcome::Stored)
            }
            Operation::Delete => keychain.delete(service, account).map(Outcome::Deleted),
        }
    }

    #[cfg(not(target_os = "macos"))]
    fn ask(&self) -> Result<Outcome, Failure> {
        let libsecret = Libsecret::system().ok_or_else(bun_secrets::unavailable)?;
        let service = self.request.service.as_c_str();
        let account = self.request.account.as_c_str();
        match self.operation {
            Operation::Get => libsecret
                .get(service, account, Sensitive::new)
                .map(Outcome::Password),
            Operation::Set => libsecret
                .set(service, account, self.request.password.as_c_str())
                .map(|()| Outcome::Stored),
            Operation::Delete => libsecret.delete(service, account).map(Outcome::Deleted),
        }
    }
}

impl bun_jsc::JobContext for SecretsJob {
    type OffThread = Self;
    type Js = JSPromiseStrong;

    fn run(this: &mut Self, done: bun_jsc::Completion<Self>) -> Option<bun_jsc::Completion<Self>> {
        this.result = Some(this.ask());
        Some(done)
    }

    fn then(
        mut this: Self,
        mut promise: JSPromiseStrong,
        cx: &bun_jsc::JsThread<'_>,
    ) -> JsResult<()> {
        let global = cx.global();
        match this.result.take().expect("run sets it") {
            Ok(Outcome::Password(Some(password))) => {
                let value = bun_jsc::bun_string_jsc::create_utf8_for_js(
                    global,
                    password.as_c_str().to_bytes(),
                );
                match value {
                    Ok(value) => promise.resolve(global, value),
                    Err(err) => promise.reject(global, Err(err)),
                }
            }
            Ok(Outcome::Password(None)) => promise.resolve(global, JSValue::NULL),
            Ok(Outcome::Stored) => promise.resolve(global, JSValue::UNDEFINED),
            Ok(Outcome::Deleted(deleted)) => promise.resolve(global, JSValue::from(deleted)),
            Err(failure) => {
                let message = bstr::BStr::new(&failure.message);
                let code = code_of(&failure);
                let error = if failure.code != 0 {
                    code.fmt(global, format_args!("{message} (code: {})", failure.code))
                } else {
                    code.fmt(global, format_args!("{message}"))
                };
                promise.reject(global, Ok(error))
            }
        }
    }
}

#[cfg(not(target_os = "macos"))]
fn code_of(_: &Failure) -> ErrorCode {
    ErrorCode::SECRETS_PLATFORM_ERROR
}

/// As `Error::toJS` of `src/jsc/bindings/JSSecrets.cpp`.
#[cfg(target_os = "macos")]
fn code_of(failure: &Failure) -> ErrorCode {
    match failure.code {
        status::INTERACTION_NOT_ALLOWED => ErrorCode::SECRETS_INTERACTION_NOT_ALLOWED,
        status::AUTH_FAILED => ErrorCode::SECRETS_AUTH_FAILED,
        status::INTERACTION_REQUIRED => ErrorCode::SECRETS_INTERACTION_REQUIRED,
        status::USER_CANCELED => ErrorCode::SECRETS_USER_CANCELED,
        status::ITEM_NOT_FOUND => ErrorCode::SECRETS_NOT_FOUND,
        status::NOT_AVAILABLE | status::READ_ONLY_ATTRIBUTE => ErrorCode::SECRETS_ACCESS_DENIED,
        _ => ErrorCode::SECRETS_PLATFORM_ERROR,
    }
}

fn invalid_type(global: &JSGlobalObject, message: &str) -> bun_jsc::JsError {
    global
        .err(ErrorCode::INVALID_ARG_TYPE, format_args!("{message}"))
        .throw()
}

/// The value of `options.persist` is checked and not used: the Secret Service has nothing like it.
fn check_persist(global: &JSGlobalObject, options: JSValue) -> JsResult<()> {
    let Some(persist) = options.get_if_property_exists(global, b"persist")? else {
        return Ok(());
    };
    if persist.is_string_literal() {
        let persist = persist.to_utf8(global)?;
        if strings::eql(&persist, b"local") || strings::eql(&persist, b"enterprise") {
            return Ok(());
        }
    }
    Err(global
        .err(
            ErrorCode::INVALID_ARG_VALUE,
            format_args!("The property 'options.persist' must be one of: `local`, `enterprise`"),
        )
        .throw())
}

fn read_options(
    global: &JSGlobalObject,
    operation: Operation,
    options: Option<JSValue>,
) -> JsResult<Request> {
    let Some(options) = options.filter(|options| options.is_object()) else {
        return Err(invalid_type(global, "Expected options to be an object"));
    };

    let service = options.get_if_property_exists(global, b"service")?;
    let name = options.get_if_property_exists(global, b"name")?;
    let (Some(service), Some(name)) = (
        service.filter(|value| value.is_string_literal()),
        name.filter(|value| value.is_string_literal()),
    ) else {
        return Err(invalid_type(global, "Expected service and name to be strings"));
    };

    let mut password = Sensitive::new(b"");
    let mut is_open_to_all = false;
    if operation == Operation::Set {
        match options.get_if_property_exists(global, b"value")? {
            Some(value) if value.is_string_literal() => password = Sensitive::of(value, global)?,
            Some(value) if !value.is_null() => {
                return Err(invalid_type(global, "Expected 'value' to be a string"));
            }
            _ => {
                return Err(invalid_type(
                    global,
                    "Expected 'value' to be a string. To delete the secret, call secrets.delete instead.",
                ));
            }
        }
        is_open_to_all = options
            .get_if_property_exists(global, b"allowUnrestrictedAccess")?
            .is_some_and(JSValue::to_boolean);
        check_persist(global, options)?;
    }

    Ok(Request {
        service: Sensitive::of(service, global)?,
        account: Sensitive::of(name, global)?,
        password,
        is_open_to_all,
    })
}

fn read_request(
    global: &JSGlobalObject,
    operation: Operation,
    values: &[JSValue],
) -> JsResult<Request> {
    let positional = match operation {
        Operation::Get => 2,
        Operation::Set | Operation::Delete => 3,
    };
    let request = if values.len() >= positional
        && values[..positional]
            .iter()
            .all(|value| value.is_string_literal())
    {
        Request {
            service: Sensitive::of(values[0], global)?,
            account: Sensitive::of(values[1], global)?,
            password: match values.get(2) {
                Some(&value) if positional == 3 => Sensitive::of(value, global)?,
                _ => Sensitive::new(b""),
            },
            is_open_to_all: false,
        }
    } else {
        read_options(global, operation, values.first().copied())?
    };

    if request.service.is_empty() || request.account.is_empty() {
        return Err(invalid_type(global, "Expected service and name to not be empty"));
    }
    if request.service.contains_nul()
        || request.account.contains_nul()
        || request.password.contains_nul()
    {
        return Err(global
            .err(
                ErrorCode::INVALID_ARG_VALUE,
                format_args!("Expected service, name, and value to be strings without null bytes"),
            )
            .throw());
    }
    Ok(request)
}

fn schedule(
    cx: &mut JsScope<'_>,
    operation: Operation,
    values: &[JSValue],
) -> JsResult<JSValue> {
    let request = read_request(cx.global(), operation, values)?;
    let thread = cx.js_thread();
    let promise = JSPromiseStrong::init(thread.global());
    let value = promise.value();
    bun_jsc::Job::<SecretsJob>::schedule(
        &thread,
        SecretsJob {
            operation,
            request,
            result: None,
        },
        promise,
    );
    Ok(value)
}

pub(crate) fn get<'a>(cx: &mut JsScope<'a>, values: &'a [JsLocal<'a>]) -> JsResult<JSValue> {
    if values.is_empty() {
        return Err(invalid_type(cx.global(), "secrets.get requires an options object"));
    }
    schedule(cx, Operation::Get, JsLocal::to_js_slice(values))
}

pub(crate) fn set<'a>(cx: &mut JsScope<'a>, values: &'a [JsLocal<'a>]) -> JsResult<JSValue> {
    schedule(cx, Operation::Set, JsLocal::to_js_slice(values))
}

pub(crate) fn delete<'a>(cx: &mut JsScope<'a>, values: &'a [JsLocal<'a>]) -> JsResult<JSValue> {
    if values.is_empty() {
        return Err(invalid_type(cx.global(), "secrets.delete requires an options object"));
    }
    schedule(cx, Operation::Delete, JsLocal::to_js_slice(values))
}
