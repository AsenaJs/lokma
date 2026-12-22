//! JSC bridges for S3 signing errors. The pure error-code/message tables
//! stay in `s3_signing/`; the `*JSGlobalObject`-taking variants live here.

use bstr::BStr;
use bun_core::EncodedSlice;
use bun_jsc::bun_string_jsc;
use bun_jsc::virtual_machine::VirtualMachine;
use bun_jsc::{ErrorCode, JSGlobalObject, JSPromise, JSValue, JsError, JsResult};
use bun_s3_signing::Error as SignError;
use bun_s3_signing::error::{
    self as s3_error, ErrorCodeAndMessage, get_sign_error_code_and_message, get_sign_error_message,
};

pub(crate) use s3_error::S3Error;

/// The code and the message of `err`. An endpoint without a host has the message that the environment loader made.
pub(crate) fn sign_error_code_and_message(err: SignError) -> ErrorCodeAndMessage {
    let mut error = get_sign_error_code_and_message(err);
    if err == SignError::EndpointHasNoHost
        && let Some(message) = VirtualMachine::get().env_loader().s3_endpoint_error()
    {
        error.message = message;
    }
    error
}

pub(crate) fn get_js_sign_error(err: SignError, global_this: &JSGlobalObject) -> JSValue {
    match err {
        SignError::MissingCredentials => global_this
            .err(
                ErrorCode::S3_MISSING_CREDENTIALS,
                format_args!("{}", get_sign_error_message(SignError::MissingCredentials)),
            )
            .to_js(),
        SignError::InvalidMethod => global_this
            .err(
                ErrorCode::S3_INVALID_METHOD,
                format_args!("{}", get_sign_error_message(SignError::InvalidMethod)),
            )
            .to_js(),
        SignError::InvalidPath => global_this
            .err(
                ErrorCode::S3_INVALID_PATH,
                format_args!("{}", get_sign_error_message(SignError::InvalidPath)),
            )
            .to_js(),
        SignError::InvalidEndpoint | SignError::EndpointHasNoHost => global_this
            .err(
                ErrorCode::S3_INVALID_ENDPOINT,
                format_args!("{}", BStr::new(sign_error_code_and_message(err).message)),
            )
            .to_js(),
        SignError::InvalidSessionToken => global_this
            .err(
                ErrorCode::S3_INVALID_SESSION_TOKEN,
                format_args!("{}", get_sign_error_message(SignError::InvalidSessionToken)),
            )
            .to_js(),
        _ => global_this
            .err(
                ErrorCode::S3_INVALID_SIGNATURE,
                format_args!("{}", get_sign_error_message(SignError::SignError)),
            )
            .to_js(),
    }
}

pub(crate) fn throw_sign_error(err: SignError, global_this: &JSGlobalObject) -> JsError {
    match err {
        SignError::MissingCredentials => global_this
            .err(
                ErrorCode::S3_MISSING_CREDENTIALS,
                format_args!("{}", get_sign_error_message(SignError::MissingCredentials)),
            )
            .throw(),
        SignError::InvalidMethod => global_this
            .err(
                ErrorCode::S3_INVALID_METHOD,
                format_args!("{}", get_sign_error_message(SignError::InvalidMethod)),
            )
            .throw(),
        SignError::InvalidPath => global_this
            .err(
                ErrorCode::S3_INVALID_PATH,
                format_args!("{}", get_sign_error_message(SignError::InvalidPath)),
            )
            .throw(),
        SignError::InvalidEndpoint | SignError::EndpointHasNoHost => global_this
            .err(
                ErrorCode::S3_INVALID_ENDPOINT,
                format_args!("{}", BStr::new(sign_error_code_and_message(err).message)),
            )
            .throw(),
        SignError::InvalidSessionToken => global_this
            .err(
                ErrorCode::S3_INVALID_SESSION_TOKEN,
                format_args!("{}", get_sign_error_message(SignError::InvalidSessionToken)),
            )
            .throw(),
        _ => global_this
            .err(
                ErrorCode::S3_INVALID_SIGNATURE,
                format_args!("{}", get_sign_error_message(SignError::SignError)),
            )
            .throw(),
    }
}

/// A real `Error` whose prototype is one object of the realm that inherits from `Error.prototype`. It has
/// `name: "S3Error"`, `code` and, if there is one, `path`. `code` and `path` cannot be deleted.
pub(crate) fn s3_error_to_js(
    err: &S3Error,
    global_object: &JSGlobalObject,
    path: Option<&[u8]>,
) -> JSValue {
    let value = global_object.create_error_instance(format_args!("{}", BStr::new(err.message)));
    if describe_s3_error(value, global_object, err).is_err()
        && !global_object.clear_exception_except_termination()
    {
        return value;
    }
    let code = (!err.code.is_empty()).then_some(err.code);
    for (name, text, enumerable) in [("code", code, false), ("path", path, true)] {
        let Some(text) = text else { continue };
        let defined = bun_string_jsc::create_utf8_for_js(global_object, text).is_ok_and(|text| {
            Bun__JSObject__putNonConfigurable(
                global_object,
                value,
                &EncodedSlice::latin1(name.as_bytes()),
                text,
                enumerable,
            )
        });
        if !defined && !global_object.clear_exception_except_termination() {
            break;
        }
    }
    value
}

fn describe_s3_error(value: JSValue, global: &JSGlobalObject, err: &S3Error) -> JsResult<()> {
    if err.message.is_empty() {
        value.delete_property(global, "message")?;
    }
    let rare = global.bun_vm().rare_data();
    let cached = (rare.s3_error_prototype.get())
        .filter(|_| core::ptr::eq(rare.s3_error_prototype_global.get(), global));
    let prototype = match cached {
        Some(prototype) => prototype,
        None => {
            let prototype = JSValue::create_empty_object(global, 0);
            bun_jsc::cpp::Bun__JSValue__setPrototypeDirect(
                prototype,
                value.get_prototype(global)?,
                global,
            )?;
            rare.s3_error_prototype.set(global, prototype);
            rare.s3_error_prototype_global.set(global);
            prototype
        }
    };
    bun_jsc::cpp::Bun__JSValue__setPrototypeDirect(value, prototype, global)?;
    value.put_non_enumerable(
        global,
        "name",
        bun_string_jsc::create_utf8_for_js(global, b"S3Error")?,
    );
    Ok(())
}

unsafe extern "C" {
    safe fn Bun__JSObject__putNonConfigurable(
        global: &JSGlobalObject,
        object: JSValue,
        name: &EncodedSlice<'_>,
        value: JSValue,
        enumerable: bool,
    ) -> bool;
}

/// Like `to_js` but populates the error's stack trace with async frames from
/// the given promise's await chain. Use when rejecting from an HTTP
/// callback at the top of the event loop.
pub(crate) fn s3_error_to_js_with_async_stack(
    err: &S3Error,
    global_object: &JSGlobalObject,
    path: Option<&[u8]>,
    promise: &JSPromise,
) -> JSValue {
    let value = s3_error_to_js(err, global_object, path);
    value.attach_async_stack_from_promise(global_object, promise);
    value
}

/// Method-syntax extension over [`S3Error`] so call sites in `S3File` /
/// `blob::Store` can use the spelling `err.to_js_with_async_stack(…)`.
/// Forwards to the free fn above; returns `JsResult` because the consuming
/// `JSPromiseStrong::reject` takes `JsResult<JSValue>`.
pub(crate) trait S3ErrorJsc {
    fn to_js_with_async_stack(
        &self,
        global_object: &JSGlobalObject,
        path: Option<&[u8]>,
        promise: &JSPromise,
    ) -> bun_jsc::JsResult<JSValue>;
}
impl S3ErrorJsc for S3Error<'_> {
    #[inline]
    fn to_js_with_async_stack(
        &self,
        global_object: &JSGlobalObject,
        path: Option<&[u8]>,
        promise: &JSPromise,
    ) -> bun_jsc::JsResult<JSValue> {
        Ok(s3_error_to_js_with_async_stack(
            self,
            global_object,
            path,
            promise,
        ))
    }
}
