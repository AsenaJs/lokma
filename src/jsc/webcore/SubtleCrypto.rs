//! https://w3c.github.io/webcrypto/#subtlecrypto-interface

use bun_base64::url_safe_encode_len;
use bun_boringssl_sys::{AES_KEY_WRAP_BLOCK_SIZE, CipherDirection};
use bun_core::{EncodedSlice, RacyBytes, SensitiveBytes};
use bun_crypto::jwk::Members;
use bun_crypto::sign::SignMode;
use bun_crypto::webcrypto::{
    self, Algorithm, CipherOperation, DeriveBitsOperation, ExportedKey, GenerateKeyOperation,
    GeneratedKey, HashAlgorithm, ImportKeyOperation, JsonWebKey, KeyClass, KeyFormat, KeyUsage,
    KeyUsages, NormalizedAlgorithm, Operation, SignOperation,
};

use super::crypto_webidl::{
    AlgorithmIdentifier, ArgumentReader, check_allocation_limit, copy_bytes, parse_jwk,
    webcrypto_error, with_bytes_within_allocation_limit,
};
use super::{CryptoKey, DomContext};
use crate::bindgen::{BufferSource, JsHeap, JsLocal, JsScope, Result};
use crate::generated_bindgen::subtle_crypto::{
    CryptoKeyPair, EncapsulatedBits, EncapsulatedKey, js_SubtleCrypto,
};
use crate::{
    Completion, ErrorCode, JSObject, JSPromiseStrong, Job, JobContext, JsResult, JsThread,
};

pub struct SubtleCrypto;

type Args<'a> = &'a [JsLocal<'a>];

enum OperationOutput {
    Bytes(SensitiveBytes),
    Boolean(bool),
    Key(webcrypto::CryptoKey),
    KeyPair {
        public: webcrypto::CryptoKey,
        private: webcrypto::CryptoKey,
    },
    UnwrappedJwk(SensitiveBytes, ImportKeyOperation),
}

impl From<GeneratedKey> for OperationOutput {
    fn from(generated: GeneratedKey) -> Self {
        match generated {
            GeneratedKey::Secret(key) => Self::Key(key),
            GeneratedKey::Pair { public, private } => Self::KeyPair { public, private },
        }
    }
}

impl OperationOutput {
    /// An error of the import has no `cause`: why the parser failed depends on the bytes, which are secret.
    fn bytes_or_imported_key(
        bytes: SensitiveBytes,
        import_operation: Option<ImportKeyOperation>,
    ) -> webcrypto::Result<Self> {
        Ok(match import_operation {
            None => Self::Bytes(bytes),
            Some(import_operation) if import_operation.format == KeyFormat::Jwk => {
                Self::UnwrappedJwk(bytes, import_operation)
            }
            Some(import_operation) => {
                let key = import_operation.import_bytes(bytes[..].into());
                Self::Key(key.map_err(|error| webcrypto::Error {
                    cause: None,
                    ..error
                })?)
            }
        })
    }

    fn compute_digest(hash: HashAlgorithm, data: RacyBytes<'_>) -> Self {
        Self::Bytes(hash.md().digest(data).to_vec().into())
    }

    fn into_js<'a>(self, cx: &mut JsScope<'a>) -> Result<'a, JsLocal<'a>> {
        let heap = &cx.heap;
        Ok(match self {
            Self::Bytes(bytes) => {
                check_allocation_limit(heap, bytes.len(), "Output")?;
                (heap.create_array_buffer_from_vec(bytes.into_vec_without_zeroing())?).as_value()
            }
            Self::Boolean(value) => JsLocal::boolean(value),
            Self::Key(key) => CryptoKey::create(heap, key).as_value().as_value(),
            Self::KeyPair { public, private } => CryptoKeyPair {
                private_key: CryptoKey::create(heap, private),
                public_key: CryptoKey::create(heap, public),
            }
            .into_js(heap)?,
            Self::UnwrappedJwk(json, import_operation) => {
                let jwk = parse_jwk(cx, &json)?;
                let key = import_operation.import_jwk(&jwk);
                cx.heap.release(jwk)?;
                let key = key.map_err(|error| webcrypto_error(cx, error))?;
                CryptoKey::create(&cx.heap, key).as_value().as_value()
            }
        })
    }
}

enum SubtleCryptoJob {
    Digest(HashAlgorithm, SensitiveBytes),
    GenerateKey(GenerateKeyOperation),
    Cipher(CipherOperation, SensitiveBytes, Option<ImportKeyOperation>),
    Sign(SignOperation, SensitiveBytes),
    Verify {
        operation: SignOperation,
        signature: SensitiveBytes,
        data: SensitiveBytes,
    },
    DeriveBits(DeriveBitsOperation, Option<ImportKeyOperation>),
    Running,
    Done(webcrypto::Result<OperationOutput>),
}

impl SubtleCryptoJob {
    fn compute(self) -> webcrypto::Result<OperationOutput> {
        match self {
            Self::Digest(hash, data) => Ok(OperationOutput::compute_digest(hash, data[..].into())),
            Self::GenerateKey(operation) => operation.run().map(OperationOutput::from),
            Self::Cipher(operation, data, import_operation) => {
                OperationOutput::bytes_or_imported_key(operation.run(&data)?, import_operation)
            }
            Self::Sign(operation, data) => operation
                .sign(&data)
                .map(|it| OperationOutput::Bytes(it.into())),
            Self::Verify {
                operation,
                signature,
                data,
            } => operation
                .verify(&signature, &data)
                .map(OperationOutput::Boolean),
            Self::DeriveBits(operation, import_operation) => {
                OperationOutput::bytes_or_imported_key(operation.run()?, import_operation)
            }
            Self::Running => unreachable!(),
            Self::Done(output) => output,
        }
    }

    fn schedule<'a>(self, cx: &mut JsScope<'a>) -> JsLocal<'a> {
        let promise = JSPromiseStrong::init(cx.global());
        let value = JsLocal::new(&cx.heap, promise.value());
        match self {
            Self::Done(_) => Job::<Self>::run_inline(&cx.js_thread(), self, promise),
            _ => Job::<Self>::schedule(&cx.js_thread(), self, promise),
        }
        value
    }
}

impl JobContext for SubtleCryptoJob {
    type OffThread = Self;
    type Js = JSPromiseStrong;

    fn run(this: &mut Self, done: Completion<Self>) -> Option<Completion<Self>> {
        let job = core::mem::replace(this, Self::Running);
        *this = Self::Done(job.compute());
        Some(done)
    }

    fn then(this: Self, mut promise: JSPromiseStrong, cx: &JsThread<'_>) -> JsResult<()> {
        let Self::Done(output) = this else {
            unreachable!("the event loop releases a cancelled job instead of completing it");
        };
        JsScope::of(cx.global(), |cx| {
            let promise = promise.swap();
            let object = JsLocal::new(&cx.heap, promise.to_js()).downcast::<JSObject>();
            let cx = (object.and_then(|it| cx.in_realm_of(it))).expect("a promise has a realm");
            match output
                .map_err(|error| webcrypto_error(cx, error))
                .and_then(|it| it.into_js(cx))
            {
                Ok(value) => promise.resolve(cx.global(), value.to_js()),
                Err(error) => {
                    let error = error.into_value(cx)?.to_js();
                    promise.reject_with_async_stack(cx.global(), Ok(error))
                }
            }
        })
    }
}

/// Stays pending in a context that has stopped.
fn resolved_promise_unless_stopped<'a>(
    cx: &mut JsScope<'a>,
    value: JsLocal<'a>,
) -> Result<'a, JsLocal<'a>> {
    let context = DomContext::current(&cx.heap);
    let is_stopped = context.is_stopped() || context.is_js_execution_forbidden();
    let mut promise = JSPromiseStrong::init(cx.global());
    let result = JsLocal::new(&cx.heap, promise.value());
    if !is_stopped {
        promise.resolve(cx.global(), value.to_js())?;
    }
    Ok(result)
}

fn promise_from_output<'a>(
    cx: &mut JsScope<'a>,
    output: webcrypto::Result<OperationOutput>,
) -> Result<'a, JsLocal<'a>> {
    let value = output
        .map_err(|error| webcrypto_error(cx, error))?
        .into_js(cx)?;
    resolved_promise_unless_stopped(cx, value)
}

enum KeyDataArgument<'a, 'k> {
    Bytes(JsLocal<'a, BufferSource>),
    Jwk(&'k JsonWebKey),
}

/// The last three arguments of a method that makes a key.
struct NewKeyArguments<'a> {
    algorithm: AlgorithmIdentifier<'a>,
    is_extractable: bool,
    usages: KeyUsages,
}

impl<'a> NewKeyArguments<'a> {
    fn parse(cx: &mut JsScope<'a>, args: &mut ArgumentReader<'a>) -> Result<'a, Self> {
        Ok(Self {
            algorithm: args.next().to_algorithm_identifier(cx)?,
            is_extractable: args.next().to_boolean(),
            usages: args.next().to_key_usages(cx)?,
        })
    }

    fn to_import_operation(
        &self,
        cx: &mut JsScope<'a>,
        format: KeyFormat,
    ) -> Result<'a, ImportKeyOperation> {
        Ok(ImportKeyOperation {
            format,
            algorithm: self.algorithm.normalize(cx, Operation::ImportKey)?,
            is_extractable: self.is_extractable,
            usages: self.usages,
        })
    }
}

fn normalize_wrap_algorithm<'a>(
    cx: &mut JsScope<'a>,
    algorithm: AlgorithmIdentifier<'a>,
) -> Result<'a, NormalizedAlgorithm> {
    match algorithm.normalize_deferring_error(cx, Operation::WrapOrUnwrapKey)? {
        Ok(normalized) => Ok(normalized),
        Err(_) => algorithm.normalize(cx, Operation::EncryptOrDecrypt),
    }
}

fn run_or_schedule_cipher<'a>(
    cx: &mut JsScope<'a>,
    operation: CipherOperation,
    data: SensitiveBytes,
    import_operation: Option<ImportKeyOperation>,
) -> Result<'a, JsLocal<'a>> {
    let should_run_off_thread = operation.should_run_off_thread();
    let job = SubtleCryptoJob::Cipher(operation, data, import_operation);
    if should_run_off_thread {
        return Ok(job.schedule(cx));
    }
    promise_from_output(cx, job.compute())
}

fn cipher_or_wrap<'a>(
    cx: &mut JsScope<'a>,
    direction: CipherDirection,
    algorithm: NormalizedAlgorithm,
    key: &webcrypto::CryptoKey,
    data: SensitiveBytes,
    import_operation: Option<ImportKeyOperation>,
) -> Result<'a, JsLocal<'a>> {
    let operation = CipherOperation::new(direction, algorithm, key, data.len())
        .map_err(|error| webcrypto_error(cx, error))?;
    run_or_schedule_cipher(cx, operation, data, import_operation)
}

fn encrypt_or_decrypt<'a>(
    cx: &mut JsScope<'a>,
    args: Args<'a>,
    direction: CipherDirection,
) -> Result<'a, JsLocal<'a>> {
    let (method, usage) = match direction {
        CipherDirection::Encrypt => ("encrypt", KeyUsage::Encrypt),
        CipherDirection::Decrypt => ("decrypt", KeyUsage::Decrypt),
    };
    let mut args = ArgumentReader::new(&cx.heap, method, args, 3)?;
    let algorithm = args.next().to_algorithm_identifier(cx)?;
    let key = args.next().to_crypto_key(&cx.heap)?;
    let data = args.next().to_buffer_source(&cx.heap)?;
    let algorithm = algorithm.normalize(cx, Operation::EncryptOrDecrypt)?;
    let data = copy_bytes(&cx.heap, data)?;
    key.check_algorithm_and_usage(algorithm.identifier, usage)
        .map_err(|error| webcrypto_error(cx, error))?;
    cipher_or_wrap(cx, direction, algorithm, &key, data, None)
}

fn create_jwk_within_allocation_limit<'a>(
    heap: &JsHeap<'a>,
    members: &Members<'_>,
) -> Result<'a, JsLocal<'a>> {
    for bytes in members.iter().filter_map(|(_, value)| value.as_bytes()) {
        check_allocation_limit(heap, url_safe_encode_len(bytes), "Output")?;
    }
    heap.create_jwk(members)
}

impl SubtleCrypto {
    pub(crate) fn encrypt<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        encrypt_or_decrypt(cx, args, CipherDirection::Encrypt)
    }

    pub(crate) fn decrypt<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        encrypt_or_decrypt(cx, args, CipherDirection::Decrypt)
    }

    pub(crate) fn sign<'a>(&self, cx: &mut JsScope<'a>, args: Args<'a>) -> Result<'a, JsLocal<'a>> {
        let mut args = ArgumentReader::new(&cx.heap, "sign", args, 3)?;
        let algorithm = args.next().to_algorithm_identifier(cx)?;
        let key = args.next().to_crypto_key(&cx.heap)?;
        let data = args.next().to_buffer_source(&cx.heap)?;
        let algorithm = algorithm.normalize(cx, Operation::SignOrVerify)?;
        let data = copy_bytes(&cx.heap, data)?;
        let operation = SignOperation::new(SignMode::Sign, algorithm, &key)
            .map_err(|error| webcrypto_error(cx, error))?;
        Ok(SubtleCryptoJob::Sign(operation, data).schedule(cx))
    }

    pub(crate) fn verify<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let mut args = ArgumentReader::new(&cx.heap, "verify", args, 4)?;
        let algorithm = args.next().to_algorithm_identifier(cx)?;
        let key = args.next().to_crypto_key(&cx.heap)?;
        let signature = args.next().to_buffer_source(&cx.heap)?;
        let data = args.next().to_buffer_source(&cx.heap)?;
        let algorithm = algorithm.normalize(cx, Operation::SignOrVerify)?;
        let signature = copy_bytes(&cx.heap, signature)?;
        let data = copy_bytes(&cx.heap, data)?;
        let job = SubtleCryptoJob::Verify {
            operation: SignOperation::new(SignMode::Verify, algorithm, &key)
                .map_err(|error| webcrypto_error(cx, error))?,
            signature,
            data,
        };
        Ok(job.schedule(cx))
    }

    /// The promise settles in a task of its own, however short the input is.
    pub(crate) fn digest<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        /// As in WebKit's `CryptoAlgorithmSHA*`.
        const MIN_DIGEST_BYTES_OFF_THREAD: usize = 64;
        let mut args = ArgumentReader::new(&cx.heap, "digest", args, 2)?;
        let algorithm = args.next().to_algorithm_identifier(cx)?;
        let data = args.next();
        if !data.is_fixed_unshared_buffer_source() {
            let expected = "of type ArrayBuffer, Buffer, TypedArray, or DataView";
            return Err(cx.invalid_arg_type(&"data", expected, data.value));
        }
        let data = data.to_buffer_source(&cx.heap)?;
        let hash = algorithm.normalize_hash(cx)?;
        let digest = data.with_racy_bytes(&cx.heap, |data| {
            webcrypto::check_data_length(data.len())?;
            Ok((data.len() < MIN_DIGEST_BYTES_OFF_THREAD)
                .then(|| OperationOutput::compute_digest(hash, data)))
        });
        let job = match digest.map_err(|error| webcrypto_error(cx, error))? {
            Some(digest) => SubtleCryptoJob::Done(Ok(digest)),
            None => SubtleCryptoJob::Digest(hash, copy_bytes(&cx.heap, data)?),
        };
        Ok(job.schedule(cx))
    }

    pub(crate) fn generate_key<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let mut args = ArgumentReader::new(&cx.heap, "generateKey", args, 3)?;
        let key_args = NewKeyArguments::parse(cx, &mut args)?;
        let algorithm = key_args.algorithm.normalize(cx, Operation::GenerateKey)?;
        let operation =
            GenerateKeyOperation::new(&algorithm, key_args.is_extractable, key_args.usages)
                .map_err(|error| webcrypto_error(cx, error))?;
        if operation.should_run_off_thread() {
            return Ok(SubtleCryptoJob::GenerateKey(operation).schedule(cx));
        }
        promise_from_output(cx, operation.run().map(OperationOutput::from))
    }

    pub(crate) fn derive_key<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let mut args = ArgumentReader::new(&cx.heap, "deriveKey", args, 5)?;
        let algorithm = args.next().to_algorithm_identifier(cx)?;
        let base_key = args.next().to_crypto_key(&cx.heap)?;
        let key_args = NewKeyArguments::parse(cx, &mut args)?;
        let algorithm = algorithm.normalize(cx, Operation::DeriveBits)?;
        let import_operation = key_args.to_import_operation(cx, KeyFormat::RawSecret)?;
        let length_algorithm = key_args.algorithm.normalize(cx, Operation::GetKeyLength)?;
        let operation = base_key
            .check_as_base_key(algorithm.identifier, KeyUsage::DeriveKey)
            .and_then(|()| {
                DeriveBitsOperation::new(algorithm, &base_key, length_algorithm.get_key_length()?)
            });
        Ok(SubtleCryptoJob::DeriveBits(
            operation.map_err(|error| webcrypto_error(cx, error))?,
            Some(import_operation),
        )
        .schedule(cx))
    }

    pub(crate) fn derive_bits<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let mut args = ArgumentReader::new(&cx.heap, "deriveBits", args, 2)?;
        let algorithm = args.next().to_algorithm_identifier(cx)?;
        let base_key = args.next().to_crypto_key(&cx.heap)?;
        let length = Some(args.next()).filter(|it| !it.value.is_undefined_or_null());
        let length = length.map(|it| it.to_unsigned_long(cx)).transpose()?;
        let algorithm = algorithm.normalize(cx, Operation::DeriveBits)?;
        let operation = base_key
            .check_as_base_key(algorithm.identifier, KeyUsage::DeriveBits)
            .and_then(|()| DeriveBitsOperation::new(algorithm, &base_key, length));
        Ok(SubtleCryptoJob::DeriveBits(
            operation.map_err(|error| webcrypto_error(cx, error))?,
            None,
        )
        .schedule(cx))
    }

    /// The members of a JWK are read only for the format `jwk`.
    pub(crate) fn import_key<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let mut args = ArgumentReader::new(&cx.heap, "importKey", args, 5)?;
        let format = args.next().to_key_format(cx)?;
        let key_data = args.next();
        let mut jwk = None;
        if format != KeyFormat::Jwk && !key_data.is_array_buffer_or_view() {
            let message = EncodedSlice::latin1(
                b"Failed to execute 'importKey' on 'SubtleCrypto': 2nd argument is not instance of ArrayBuffer, Buffer, TypedArray, or DataView.",
            );
            return Err((cx.heap).coded_type_error(ErrorCode::INVALID_ARG_TYPE, [message]));
        }
        let key_data = if format != KeyFormat::Jwk || key_data.is_buffer_source() {
            KeyDataArgument::Bytes(key_data.to_buffer_source(&cx.heap)?)
        } else {
            KeyDataArgument::Jwk(jwk.insert(key_data.to_json_web_key(cx)?))
        };
        let import_operation =
            NewKeyArguments::parse(cx, &mut args)?.to_import_operation(cx, format)?;
        let key = match key_data {
            KeyDataArgument::Jwk(jwk) => import_operation.import_jwk(jwk),
            KeyDataArgument::Bytes(_) if format == KeyFormat::Jwk => {
                return Err(cx.heap.type_error(format_args!("Type error")));
            }
            KeyDataArgument::Bytes(buffer) => {
                with_bytes_within_allocation_limit(&cx.heap, buffer, |bytes| {
                    import_operation.import_bytes(bytes)
                })?
            }
        };
        cx.heap.release(jwk)?;
        promise_from_output(cx, key.map(OperationOutput::Key))
    }

    pub(crate) fn export_key<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let mut args = ArgumentReader::new(&cx.heap, "exportKey", args, 2)?;
        let format = args.next().to_key_format(cx)?;
        let key = args.next().to_crypto_key(&cx.heap)?;
        let exported = match webcrypto::export_key(format, &key)
            .map_err(|error| webcrypto_error(cx, error))?
        {
            ExportedKey::Bytes(bytes) => OperationOutput::Bytes(bytes).into_js(cx)?,
            ExportedKey::Jwk(members) => create_jwk_within_allocation_limit(&cx.heap, &members)?,
        };
        resolved_promise_unless_stopped(cx, exported)
    }

    /// The note in step 13 of <https://w3c.github.io/webcrypto/#SubtleCrypto-method-wrapKey> is why a JWK is padded.
    /// It is made and written as an object of the program, so an inherited `toJSON` runs.
    pub(crate) fn wrap_key<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let mut args = ArgumentReader::new(&cx.heap, "wrapKey", args, 4)?;
        let format = args.next().to_key_format(cx)?;
        let key = args.next().to_crypto_key(&cx.heap)?;
        let wrapping_key = args.next().to_crypto_key(&cx.heap)?;
        let algorithm = args.next().to_algorithm_identifier(cx)?;
        let algorithm = normalize_wrap_algorithm(cx, algorithm)?;
        (wrapping_key.check_algorithm_and_usage(algorithm.identifier, KeyUsage::WrapKey))
            .map_err(|error| webcrypto_error(cx, error))?;
        let data = match webcrypto::export_key(format, &key)
            .map_err(|error| webcrypto_error(cx, error))?
        {
            ExportedKey::Bytes(bytes) => bytes,
            ExportedKey::Jwk(members) => {
                let block_size = match algorithm.identifier {
                    Algorithm::AesKw => AES_KEY_WRAP_BLOCK_SIZE,
                    _ => 1,
                };
                let jwk = create_jwk_within_allocation_limit(&cx.heap, &members)?;
                let json = jwk.to_js().json_stringify_fast(cx.global())?;
                let mut json = json.to_utf8().to_vec();
                json.resize(json.len().next_multiple_of(block_size), b' ');
                json.into()
            }
        };
        let operation = CipherOperation::new(
            CipherDirection::Encrypt,
            algorithm,
            &wrapping_key,
            data.len(),
        );
        let operation = operation.map_err(|error| webcrypto_error(cx, error))?;
        run_or_schedule_cipher(cx, operation, data, None)
    }

    pub(crate) fn unwrap_key<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let mut args = ArgumentReader::new(&cx.heap, "unwrapKey", args, 7)?;
        let format = args.next().to_key_format(cx)?;
        let wrapped_key = args.next().to_buffer_source(&cx.heap)?;
        let unwrapping_key = args.next().to_crypto_key(&cx.heap)?;
        let algorithm = args.next().to_algorithm_identifier(cx)?;
        let key_args = NewKeyArguments::parse(cx, &mut args)?;
        let wrapped_key = copy_bytes(&cx.heap, wrapped_key)?;
        let algorithm = normalize_wrap_algorithm(cx, algorithm)?;
        let import_operation = key_args.to_import_operation(cx, format)?;
        (unwrapping_key.check_algorithm_and_usage(algorithm.identifier, KeyUsage::UnwrapKey))
            .and_then(|()| import_operation.check_format())
            .map_err(|error| webcrypto_error(cx, error))?;
        cipher_or_wrap(
            cx,
            CipherDirection::Decrypt,
            algorithm,
            &unwrapping_key,
            wrapped_key,
            Some(import_operation),
        )
    }

    pub(crate) fn get_public_key<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let mut args = ArgumentReader::new(&cx.heap, "getPublicKey", args, 2)?;
        let key = args.next().to_crypto_key(&cx.heap)?;
        let usages = args.next().to_key_usages(cx)?;
        let public = key.get_public_key(usages);
        promise_from_output(cx, public.map(OperationOutput::Key))
    }

    pub(crate) fn encapsulate_bits<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let mut args = ArgumentReader::new(&cx.heap, "encapsulateBits", args, 2)?;
        let algorithm = args.next().to_algorithm_identifier(cx)?;
        let encapsulation_key = args.next().to_crypto_key(&cx.heap)?;
        let algorithm = algorithm
            .normalize(cx, Operation::EncapsulateOrDecapsulate)?
            .identifier;
        let (ciphertext, shared_key) =
            webcrypto::encapsulate(algorithm, &encapsulation_key, KeyUsage::EncapsulateBits)
                .map_err(|error| webcrypto_error(cx, error))?;
        let bits = EncapsulatedBits {
            shared_key: (cx.heap)
                .create_array_buffer_from_vec(shared_key.into_vec_without_zeroing())?,
            ciphertext: cx.heap.create_array_buffer_from_vec(ciphertext)?,
        }
        .into_js(&cx.heap)?;
        resolved_promise_unless_stopped(cx, bits)
    }

    pub(crate) fn encapsulate_key<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let mut args = ArgumentReader::new(&cx.heap, "encapsulateKey", args, 5)?;
        let algorithm = args.next().to_algorithm_identifier(cx)?;
        let encapsulation_key = args.next().to_crypto_key(&cx.heap)?;
        let key_args = NewKeyArguments::parse(cx, &mut args)?;
        let algorithm = algorithm
            .normalize(cx, Operation::EncapsulateOrDecapsulate)?
            .identifier;
        let import_operation = key_args.to_import_operation(cx, KeyFormat::RawSecret)?;
        let (ciphertext, shared_key) =
            webcrypto::encapsulate(algorithm, &encapsulation_key, KeyUsage::EncapsulateKey)
                .map_err(|error| webcrypto_error(cx, error))?;
        let shared_key = import_operation
            .import_bytes(shared_key[..].into())
            .map_err(|error| webcrypto_error(cx, error))?;
        let encapsulated = EncapsulatedKey {
            ciphertext: cx.heap.create_array_buffer_from_vec(ciphertext)?,
            shared_key: CryptoKey::create(&cx.heap, shared_key),
        }
        .into_js(&cx.heap)?;
        resolved_promise_unless_stopped(cx, encapsulated)
    }

    pub(crate) fn decapsulate_bits<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let mut args = ArgumentReader::new(&cx.heap, "decapsulateBits", args, 3)?;
        let algorithm = args.next().to_algorithm_identifier(cx)?;
        let decapsulation_key = args.next().to_crypto_key(&cx.heap)?;
        let ciphertext = args.next().to_buffer_source(&cx.heap)?;
        let algorithm = algorithm
            .normalize(cx, Operation::EncapsulateOrDecapsulate)?
            .identifier;
        let shared_key = with_bytes_within_allocation_limit(&cx.heap, ciphertext, |ciphertext| {
            let usage = KeyUsage::DecapsulateBits;
            webcrypto::decapsulate(algorithm, &decapsulation_key, usage, ciphertext)
        })?;
        promise_from_output(cx, shared_key.map(OperationOutput::Bytes))
    }

    pub(crate) fn decapsulate_key<'a>(
        &self,
        cx: &mut JsScope<'a>,
        args: Args<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let mut args = ArgumentReader::new(&cx.heap, "decapsulateKey", args, 6)?;
        let algorithm = args.next().to_algorithm_identifier(cx)?;
        let decapsulation_key = args.next().to_crypto_key(&cx.heap)?;
        let ciphertext = args.next().to_buffer_source(&cx.heap)?;
        let key_args = NewKeyArguments::parse(cx, &mut args)?;
        let algorithm = algorithm
            .normalize(cx, Operation::EncapsulateOrDecapsulate)?
            .identifier;
        let import_operation = key_args.to_import_operation(cx, KeyFormat::RawSecret)?;
        let shared_key = with_bytes_within_allocation_limit(&cx.heap, ciphertext, |ciphertext| {
            let usage = KeyUsage::DecapsulateKey;
            webcrypto::decapsulate(algorithm, &decapsulation_key, usage, ciphertext)
        })?;
        promise_from_output(
            cx,
            shared_key
                .and_then(|it| OperationOutput::bytes_or_imported_key(it, Some(import_operation))),
        )
    }

    /// https://wicg.github.io/webcrypto-modern-algos/#SubtleCrypto-method-supports
    ///
    /// Operation by operation as `SubtleCrypto::supports` of the C++ did it: an algorithm is only
    /// normalized, nothing is validated.
    fn supports<'a>(cx: &mut JsScope<'a>, args: Args<'a>) -> Result<'a, bool> {
        let mut args = ArgumentReader::new(&cx.heap, "supports", args, 2)?;
        let operation = args.next().to_dom_string(cx)?;
        let algorithm = args.next().to_algorithm_identifier(cx)?;
        let has_last = args.has_next();
        let last = args.next();
        let Some(operation) =
            operation.with_first_characters(&cx.heap, SupportsOperation::from_name)?
        else {
            return Ok(false);
        };
        let mut length = None;
        match operation {
            SupportsOperation::DeriveKey => {
                let derived_key_algorithm = last.to_algorithm_identifier(cx)?;
                if derived_key_algorithm
                    .normalize_or_none(cx, Operation::ImportKey)?
                    .is_none()
                {
                    return Ok(false);
                }
                let derived_key_algorithm =
                    derived_key_algorithm.normalize_or_none(cx, Operation::GetKeyLength)?;
                let Some(Ok(key_length)) = derived_key_algorithm.map(|it| it.get_key_length())
                else {
                    return Ok(false);
                };
                return supports_derive_bits(cx, algorithm, key_length);
            }
            SupportsOperation::WrapKey => {
                let wrapped_key_algorithm = last.to_algorithm_identifier(cx)?;
                if !supports_export_key(cx, wrapped_key_algorithm)? {
                    return Ok(false);
                }
            }
            SupportsOperation::UnwrapKey => {
                let wrapped_key_algorithm = last.to_algorithm_identifier(cx)?;
                if wrapped_key_algorithm
                    .normalize_or_none(cx, Operation::ImportKey)?
                    .is_none()
                {
                    return Ok(false);
                }
            }
            SupportsOperation::DeriveBits => {
                if has_last && !last.value.to_js().is_null() {
                    length = Some(last.to_wrapping_unsigned_long(cx)?);
                }
            }
            SupportsOperation::GetPublicKey => {
                let algorithm = algorithm.normalize_or_none(cx, Operation::ImportKey)?;
                return Ok(algorithm.is_some_and(|it| it.identifier.is_asymmetric()));
            }
            SupportsOperation::EncapsulateOrDecapsulateKey => {
                let shared_key_algorithm = last.to_algorithm_identifier(cx)?;
                let shared_key_algorithm =
                    shared_key_algorithm.normalize_or_none(cx, Operation::ImportKey)?;
                if !shared_key_algorithm.is_some_and(|it| it.can_import_raw_secret()) {
                    return Ok(false);
                }
            }
            SupportsOperation::Digest
            | SupportsOperation::ExportKey
            | SupportsOperation::Normalize(_) => {}
        }
        match operation {
            SupportsOperation::Digest => Ok(algorithm.normalize_hash_or_none(cx)?.is_some()),
            SupportsOperation::ExportKey => supports_export_key(cx, algorithm),
            SupportsOperation::DeriveBits => supports_derive_bits(cx, algorithm, length),
            SupportsOperation::WrapKey | SupportsOperation::UnwrapKey => Ok(algorithm
                .normalize_or_none(cx, Operation::WrapOrUnwrapKey)?
                .is_some()
                || algorithm
                    .normalize_or_none(cx, Operation::EncryptOrDecrypt)?
                    .is_some()),
            SupportsOperation::EncapsulateOrDecapsulateKey => Ok(algorithm
                .normalize_or_none(cx, Operation::EncapsulateOrDecapsulate)?
                .is_some()),
            SupportsOperation::Normalize(operation) => {
                let Some(normalized) = algorithm.normalize_or_none(cx, operation)? else {
                    return Ok(false);
                };
                if !matches!(operation, Operation::GenerateKey)
                    || normalized.identifier != Algorithm::Hmac
                {
                    return Ok(true);
                }
                let with_length = algorithm.normalize_or_none(cx, Operation::GetKeyLength)?;
                Ok(with_length.is_some_and(|it| it.get_key_length().is_ok()))
            }
            SupportsOperation::DeriveKey | SupportsOperation::GetPublicKey => unreachable!(),
        }
    }
}

/// `SubtleCrypto.supports()`, which works only on the constructor itself.
pub(crate) fn supports<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    args: Args<'a>,
) -> Result<'a, bool> {
    if this_value.to_js() != js_SubtleCrypto::constructor(&cx.heap).to_js() {
        let message = "Value of \"this\" must be of type SubtleCrypto constructor";
        let message = EncodedSlice::latin1(message.as_bytes());
        return Err((cx.heap).coded_type_error(ErrorCode::INVALID_THIS, [message]));
    }
    SubtleCrypto::supports(cx, args)
}

#[derive(Clone, Copy)]
enum SupportsOperation {
    Digest,
    GetPublicKey,
    DeriveBits,
    DeriveKey,
    WrapKey,
    UnwrapKey,
    EncapsulateOrDecapsulateKey,
    ExportKey,
    Normalize(Operation),
}

impl SupportsOperation {
    fn from_name(name: &[u8]) -> Option<Self> {
        Some(match name {
            b"digest" => Self::Digest,
            b"getPublicKey" => Self::GetPublicKey,
            b"deriveBits" => Self::DeriveBits,
            b"deriveKey" => Self::DeriveKey,
            b"wrapKey" => Self::WrapKey,
            b"unwrapKey" => Self::UnwrapKey,
            b"encapsulateKey" | b"decapsulateKey" => Self::EncapsulateOrDecapsulateKey,
            b"encapsulateBits" | b"decapsulateBits" => {
                Self::Normalize(Operation::EncapsulateOrDecapsulate)
            }
            b"encrypt" | b"decrypt" => Self::Normalize(Operation::EncryptOrDecrypt),
            b"sign" | b"verify" => Self::Normalize(Operation::SignOrVerify),
            b"generateKey" => Self::Normalize(Operation::GenerateKey),
            b"importKey" => Self::Normalize(Operation::ImportKey),
            b"exportKey" => Self::ExportKey,
            _ => return None,
        })
    }
}

/// Every algorithm that imports a key exports it too, except the key derivation functions.
fn supports_export_key<'a>(
    cx: &mut JsScope<'a>,
    algorithm: AlgorithmIdentifier<'a>,
) -> Result<'a, bool> {
    let algorithm = algorithm.normalize_or_none(cx, Operation::ImportKey)?;
    Ok(algorithm.is_some_and(|it| !matches!(it.identifier.key_class(), KeyClass::Kdf)))
}

fn supports_derive_bits<'a>(
    cx: &mut JsScope<'a>,
    algorithm: AlgorithmIdentifier<'a>,
    length: Option<u32>,
) -> Result<'a, bool> {
    let algorithm = algorithm.normalize_or_none(cx, Operation::DeriveBits)?;
    Ok(algorithm.is_some_and(|it| webcrypto::can_derive_bits(&it, length)))
}
