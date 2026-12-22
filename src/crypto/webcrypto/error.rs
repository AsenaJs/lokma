//! What a promise is rejected with.

use std::borrow::Cow;

use bun_alloc::AllocError;
use bun_boringssl_sys::{ERR_clear_error, ERR_get_error};

use crate::{CryptoErrorStore, OpensslError};

#[derive(Debug, Clone, Copy)]
pub enum ErrorKind {
    NotSupportedError,
    SyntaxError,
    InvalidAccessError,
    DataError,
    OperationError,
    /// JavaScript's own, which is not a `DOMException`.
    TypeError,
}

/// Only an ML-DSA or ML-KEM key that BoringSSL does not take, and a context string that is too long, have one.
#[derive(Debug)]
pub enum Cause {
    Openssl(OpensslError),
    /// `ERR_CRYPTO_OPERATION_FAILED`. Nothing in this crate makes it.
    OperationFailed(&'static str),
    /// `ERR_CRYPTO_INVALID_JWK`. Nothing in this crate makes it.
    InvalidJwk(&'static str),
    /// `ERR_INVALID_ARG_VALUE`. Nothing in this crate makes it.
    InvalidRawKey,
    /// `ERR_OUT_OF_RANGE`
    OutOfRange(&'static str),
}

#[derive(Debug, thiserror::Error)]
#[error("{message}")]
pub struct Error {
    pub kind: ErrorKind,
    pub message: Cow<'static, str>,
    pub cause: Option<Cause>,
}

pub type Result<T, E = Error> = core::result::Result<T, E>;

pub(super) const INVALID_KEY_DATA: &str = "Invalid keyData";
pub(super) const INVALID_KEY_TYPE: &str = "Invalid key type";
pub(super) const PRIVATE_KEY_REQUIRED: &str = "Key must be a private key";
pub(super) const PUBLIC_KEY_REQUIRED: &str = "Key must be a public key";
pub(super) const INVALID_FOR_KEY: &str =
    "The requested operation is not valid for the provided key";
pub(super) const NAMED_CURVE_MISMATCH: &str = "Named curve mismatch";
/// The C++ has both.
pub(super) const ALGORITHM_MISMATCH_CAPITALIZED: &str = "Key algorithm mismatch";
pub(super) const ALGORITHM_MISMATCH_LOWERCASE: &str = "key algorithm mismatch";

impl ErrorKind {
    #[cold]
    pub(super) fn with_message(self, message: impl Into<Cow<'static, str>>) -> Error {
        Error {
            kind: self,
            message: message.into(),
            cause: None,
        }
    }
}

impl Error {
    pub fn operation_failed() -> Self {
        ErrorKind::OperationError
            .with_message("The operation failed for an operation-specific reason")
    }

    #[cold]
    pub(super) fn operation_failed_with(cause: Cause) -> Self {
        Self {
            cause: Some(cause),
            ..Self::operation_failed()
        }
    }

    pub(super) fn not_supported() -> Self {
        ErrorKind::NotSupportedError.with_message("The algorithm is not supported")
    }

    pub(super) fn invalid_access() -> Self {
        ErrorKind::InvalidAccessError.with_message(INVALID_FOR_KEY)
    }

    pub(super) fn invalid_data() -> Self {
        ErrorKind::DataError
            .with_message("Data provided to an operation does not meet requirements")
    }

    pub(super) fn invalid_key_data() -> Self {
        ErrorKind::DataError.with_message(INVALID_KEY_DATA)
    }

    /// For ML-DSA and ML-KEM, whose cause is the oldest error that BoringSSL has queued, if it has one.
    #[cold]
    pub(super) fn invalid_akp_key_data() -> Self {
        let error = ERR_get_error();
        if error == 0 {
            return Self::invalid_key_data();
        }
        ERR_clear_error();
        Self {
            cause: Some(Cause::Openssl(
                CryptoErrorStore::from_primary_error(error).into_openssl_error(INVALID_KEY_DATA),
            )),
            ..Self::invalid_key_data()
        }
    }

    pub(super) fn input_too_large() -> Self {
        ErrorKind::OperationError.with_message("Input data is too large")
    }

    pub(super) fn unrecognized_algorithm_name() -> Self {
        ErrorKind::NotSupportedError.with_message("Unrecognized algorithm name")
    }
}

impl From<AllocError> for Error {
    fn from(_: AllocError) -> Self {
        Self::operation_failed()
    }
}

pub(super) fn ensure(condition: bool, kind: ErrorKind, message: &'static str) -> Result<()> {
    if condition {
        return Ok(());
    }
    Err(kind.with_message(message))
}
