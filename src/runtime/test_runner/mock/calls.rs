//! What a call and a `new` of a mock function do.

use core::sync::atomic::{AtomicU64, Ordering};

use bun_jsc::{self as jsc, JSGlobalObject, JSPromise, JSValue, JsError, JsResult};

use super::engine::{self, Intrinsic};
use super::realm::{self, List};
use super::state::{AUTOMOCK, Implementation, JEST, Kind, Mock, VITEST, define, get, string};

/// The order of calls across all mocks of the process.
static NEXT_INVOCATION_ID: AtomicU64 = AtomicU64::new(0);

fn next_invocation_id() -> JSValue {
    JSValue::js_number_from_uint64(NEXT_INVOCATION_ID.fetch_add(1, Ordering::Relaxed) + 1)
}

#[derive(Copy, Clone)]
pub(super) enum ResultType {
    Return,
    Throw,
    Incomplete,
}

impl ResultType {
    pub(super) fn text(self, global: &JSGlobalObject) -> JSValue {
        let texts = global.common_strings();
        match self {
            ResultType::Return => texts.mock_result_return(),
            ResultType::Throw => texts.mock_result_throw(),
            ResultType::Incomplete => texts.mock_result_incomplete(),
        }
    }
}

/// An entry of `mock.results` or of `mock.settledResults`.
pub(super) fn create_result(global: &JSGlobalObject, kind: JSValue, value: JSValue) -> JSValue {
    let result = JSValue::create_empty_object(global, 2);
    result.put(global, b"type", kind);
    result.put(global, b"value", value);
    result
}

fn complete_result(global: &JSGlobalObject, result: JSValue, kind: ResultType, value: JSValue) {
    result.put(global, b"type", kind.text(global));
    result.put(global, b"value", value);
}

/// The other kinds cannot throw and cannot observe their own "incomplete" result, so their final result is
/// recorded up front.
fn runs_script_or_throws(implementation: Implementation) -> bool {
    matches!(implementation.kind(), Kind::Call | Kind::ThrowValue)
}

fn value_of(global: &JSGlobalObject, implementation: Implementation, this_value: JSValue) -> JsResult<JSValue> {
    match implementation.kind() {
        Kind::ReturnThis => Ok(this_value),
        Kind::RejectedValue => {
            let reason = implementation.value();
            jsc::call_check_slow(global, || JSPromise::rejected_promise(global, reason).to_js())
        }
        _ => Ok(implementation.value()),
    }
}

/// Handles every kind: script that ran while the call was recorded may have reconfigured the mock, which changes
/// `implementation` in place.
fn run_implementation(
    global: &JSGlobalObject,
    implementation: Implementation,
    this_value: JSValue,
    arguments: &[JSValue],
) -> JsResult<JSValue> {
    match implementation.kind() {
        Kind::ThrowValue => Err(global.throw_value(implementation.value())),
        Kind::Call => {
            let function = implementation.value();
            if !function.is_callable() {
                return Err(global.throw_type_error(format_args!("Expected mock implementation to be callable")));
            }
            function.call(global, this_value, arguments)
        }
        _ => value_of(global, implementation, this_value),
    }
}

/// Appends to one of the arrays of `fn.mock` and returns it.
fn append(
    global: &JSGlobalObject,
    mock: Mock,
    array: Option<JSValue>,
    set: fn(Mock, &JSGlobalObject, Option<JSValue>),
    value: JSValue,
) -> JsResult<JSValue> {
    let array = match array {
        Some(array) => {
            array.push(global, value)?;
            array
        }
        None => {
            let array = JSValue::create_empty_array(global, 1)?;
            array.put_index(global, 0, value)?;
            set(mock, global, Some(array));
            array
        }
    };
    realm::enter(global, mock, List::Called)?;
    Ok(array)
}

/// Where `new` puts the object once it is known.
#[derive(Copy, Clone)]
struct Constructed {
    contexts: JSValue,
    instances: JSValue,
    context_index: u32,
    instance_index: u32,
}

impl Constructed {
    fn set_instance(self, global: &JSGlobalObject, instance: JSValue) -> JsResult<()> {
        self.contexts.put_index(global, self.context_index, instance)?;
        self.instances.put_index(global, self.instance_index, instance)
    }
}

pub(super) fn materialize_instances(global: &JSGlobalObject, mock: Mock) -> JsResult<()> {
    if mock.instances().is_some() {
        return Ok(());
    }
    let contexts = mock.contexts();
    let length = match contexts {
        Some(contexts) => contexts.get_length(global)? as u32,
        None => 0,
    };
    let instances = JSValue::create_empty_array(global, length as usize)?;
    if let Some(contexts) = contexts {
        for index in 0..length {
            instances.put_index(global, index, contexts.get_direct_index(global, index)?)?;
        }
    }
    mock.set_instances(global, Some(instances));
    Ok(())
}

struct Invocation<'a> {
    arguments: JSValue,
    this_value: JSValue,
    id: JSValue,
    result: JSValue,
    global: &'a JSGlobalObject,
}

impl Invocation<'_> {
    fn record(&self, mock: Mock, of_new: bool) -> JsResult<Option<Constructed>> {
        let global = self.global;
        realm::enter(global, mock, List::Called)?;
        if of_new {
            materialize_instances(global, mock)?;
        }
        append(global, mock, mock.calls(), Mock::set_calls, self.arguments)?;
        let contexts = append(global, mock, mock.contexts(), Mock::set_contexts, self.this_value)?;
        let context_index = contexts.get_length(global)?.saturating_sub(1) as u32;
        let mut constructed = None;
        if of_new || mock.instances().is_some() {
            let instances = append(global, mock, mock.instances(), Mock::set_instances, self.this_value)?;
            if of_new {
                let instance_index = instances.get_length(global)?.saturating_sub(1) as u32;
                constructed = Some(Constructed { contexts, instances, context_index, instance_index });
            }
        }
        append(global, mock, mock.invocation_call_order(), Mock::set_invocation_call_order, self.id)?;
        append(global, mock, mock.results(), Mock::set_results, self.result)?;
        Ok(constructed)
    }
}

fn next_implementation(
    global: &JSGlobalObject,
    mock: Mock,
    prototype_mock: Option<Mock>,
) -> JsResult<Option<Implementation>> {
    let implementation = mock.take_next_implementation(global)?;
    match (implementation, prototype_mock) {
        (None, Some(prototype_mock)) => prototype_mock.take_next_implementation(global),
        _ => Ok(implementation),
    }
}

/// Runs `body` and records how it ended. A termination is not recorded.
fn record_outcome(
    global: &JSGlobalObject,
    result: JSValue,
    body: impl FnOnce() -> JsResult<(JSValue, JSValue)>,
) -> JsResult<JSValue> {
    match body() {
        Ok((returned, recorded)) => {
            complete_result(global, result, ResultType::Return, recorded);
            Ok(returned)
        }
        Err(JsError::Terminated) => Err(JsError::Terminated),
        Err(error) => {
            let exception = global.take_exception(error);
            if !exception.is_termination_exception() {
                let thrown = exception.to_error().unwrap_or(JSValue::UNDEFINED);
                complete_result(global, result, ResultType::Throw, thrown);
            }
            Err(global.throw_value(exception))
        }
    }
}

fn arguments_array(global: &JSGlobalObject, arguments: &[JSValue]) -> JsResult<JSValue> {
    JSValue::create_array_from_slice(global, arguments)
}

pub(super) fn call(global: &JSGlobalObject, mock: Mock, this_value: JSValue, arguments: &[JSValue]) -> JsResult<JSValue> {
    let this_value = engine::strict_this(global, this_value);
    let recorded_arguments = arguments_array(global, arguments)?;

    let prototype_mock = mock.prototype_mock();
    let implementation = next_implementation(global, mock, prototype_mock)?;

    let pending = implementation.filter(|implementation| runs_script_or_throws(*implementation));
    let mut returned = JSValue::UNDEFINED;
    if let (Some(implementation), None) = (implementation, pending) {
        returned = value_of(global, implementation, this_value)?;
    }

    let kind = if pending.is_some() { ResultType::Incomplete } else { ResultType::Return };
    let result = create_result(global, kind.text(global), returned);
    let invocation = Invocation {
        arguments: recorded_arguments,
        this_value,
        id: next_invocation_id(),
        result,
        global,
    };
    invocation.record(mock, false)?;
    if let Some(prototype_mock) = prototype_mock {
        invocation.record(prototype_mock, false)?;
    }

    let Some(implementation) = pending else {
        return Ok(returned);
    };
    record_outcome(global, result, || {
        let returned = run_implementation(global, implementation, this_value, arguments)?;
        Ok((returned, returned))
    })
}

/// The object that `new` makes for a mock that does not construct, as `new` on a plain function would.
fn create_from_new_target(global: &JSGlobalObject, new_target: JSValue) -> JsResult<JSValue> {
    let mut prototype = get(global, new_target, "prototype")?;
    if !prototype.is_object() {
        prototype = engine::intrinsic(global, Intrinsic::ObjectPrototype);
    }
    engine::create_object(global, prototype)
}

pub(super) fn construct(
    global: &JSGlobalObject,
    mock: Mock,
    new_target: JSValue,
    arguments: &[JSValue],
) -> JsResult<JSValue> {
    let recorded_arguments = arguments_array(global, arguments)?;

    let prototype_mock = mock.prototype_mock();
    let implementation = next_implementation(global, mock, prototype_mock)?;

    let constructor = implementation
        .filter(|implementation| implementation.kind() == Kind::Call)
        .map(Implementation::value);
    mock.set_prototype_parent(global, constructor)?;
    let is_vitest = mock.has_trait(VITEST);
    let constructor = constructor.filter(|constructor| {
        constructor.is_constructor() && (is_vitest || !engine::is_plain_function(*constructor))
    });

    let this_value = match constructor {
        Some(_) => JSValue::UNDEFINED,
        None => create_from_new_target(global, new_target)?,
    };

    let result = create_result(global, ResultType::Incomplete.text(global), JSValue::UNDEFINED);
    let invocation = Invocation {
        arguments: recorded_arguments,
        this_value,
        id: next_invocation_id(),
        result,
        global,
    };
    let constructed = invocation.record(mock, true)?;
    let constructed_by_prototype = match prototype_mock {
        Some(prototype_mock) => invocation.record(prototype_mock, true)?,
        None => None,
    };

    let mut instance = this_value;
    let returned = record_outcome(global, result, || {
        let returned = match (constructor, implementation) {
            (Some(constructor), _) => engine::construct(global, constructor, arguments, new_target)?,
            (None, Some(implementation)) => run_implementation(global, implementation, this_value, arguments)?,
            (None, None) => JSValue::UNDEFINED,
        };
        if returned.is_object() {
            instance = returned;
        }
        if mock.has_trait(AUTOMOCK) {
            mock_instance_methods(global, mock, instance)?;
        }
        Ok((instance, if is_vitest { instance } else { returned }))
    })?;

    if constructor.is_some() {
        if let Some(constructed) = constructed {
            constructed.set_instance(global, returned)?;
        }
        if let Some(constructed) = constructed_by_prototype {
            constructed.set_instance(global, returned)?;
        }
    }
    Ok(returned)
}

/// Gives an instance of an automocked class a mock of its own for every method, which also records into the
/// method mock of the class prototype.
fn mock_instance_methods(global: &JSGlobalObject, mock: Mock, instance: JSValue) -> JsResult<()> {
    let prototype = get(global, mock.function(), "prototype")?;
    if !prototype.is_object() {
        return Ok(());
    }
    let constructor = string(global, "constructor")?;
    let keys = engine::own_keys(global, prototype)?;
    for index in 0..keys.get_length(global)? {
        let key = keys.get_index(global, index as u32)?;
        if key.is_string() && key.is_strict_equal(constructor, global)? {
            continue;
        }
        let Some(descriptor) = engine::own_descriptor(global, prototype, key)? else {
            continue;
        };
        if !descriptor.is_data() {
            continue;
        }
        let method = descriptor.value;
        let Some(prototype_mock) = Mock::of(method) else {
            continue;
        };
        if engine::get(global, instance, key)? != method {
            continue;
        }

        let own = Mock::create(global, prototype_mock.has_trait(VITEST))?;
        if prototype_mock.has_trait(JEST) {
            own.add_trait(JEST);
        }
        own.copy_name_and_length(global, method)?;
        own.set_prototype_mock_field(global, Some(prototype_mock.0));
        engine::put(global, instance, key, own.function(), false)?;
    }
    Ok(())
}

/// `mock.prototype = value`, whatever the attributes of the property.
pub(super) fn set_prototype_property(global: &JSGlobalObject, mock: Mock, value: JSValue) -> JsResult<()> {
    define(global, mock.function(), "prototype", value, engine::DONT_ENUM | engine::DONT_DELETE)
}
