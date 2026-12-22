#include "root.h"

#include "ErrorCode+List.h"
#include "JavaScriptCore/Error.h"
#include "JSMockFunction.h"
#include <JavaScriptCore/JSPromise.h>
#include "ZigGlobalObject.h"
#include <JavaScriptCore/InternalFunction.h>
#include <JavaScriptCore/FunctionPrototype.h>
#include <JavaScriptCore/ObjectConstructor.h>
#include <JavaScriptCore/ArrayConstructor.h>
#include "ExtendedDOMClientIsoSubspaces.h"
#include "ExtendedDOMIsoSubspaces.h"
#include "BunClientData.h"
#include <JavaScriptCore/LazyProperty.h>
#include <JavaScriptCore/JSCJSValueInlines.h>
#include <JavaScriptCore/LazyPropertyInlines.h>
#include <JavaScriptCore/GetterSetter.h>
#include <JavaScriptCore/JSModuleNamespaceObject.h>
#include <JavaScriptCore/ObjectPrototypeInlines.h>
#include <JavaScriptCore/PropertyNameArray.h>
#include <JavaScriptCore/RegExpPrototype.h>
#include <JavaScriptCore/CustomGetterSetter.h>
#include <JavaScriptCore/IdentifierInlines.h>
#include "JavaScriptCore/AOTHost.h"
#if ENABLE(AOT)
#include <JavaScriptCore/JSPromiseReaction.h>
#endif
#include "BunPlugin.h"
#include "BunProcess.h"
#include "BunCompiledModules.h"
#include "NodeVM.h"
#include "ErrorCode.h"
#include "headers.h"

extern "C" JSC::EncodedJSValue Bun__Mock__call(JSC::JSGlobalObject*, JSC::EncodedJSValue state, JSC::EncodedJSValue thisValue, const JSC::EncodedJSValue* arguments, size_t count);
extern "C" JSC::EncodedJSValue Bun__Mock__construct(JSC::JSGlobalObject*, JSC::EncodedJSValue state, JSC::EncodedJSValue newTarget, const JSC::EncodedJSValue* arguments, size_t count);
extern "C" JSC::EncodedJSValue Bun__Mock__mockObject(Zig::GlobalObject*, JSC::EncodedJSValue exports, bool spy, bool leaveOriginalAlone);
extern "C" JSC::EncodedJSValue Bun__Mock__didStartDynamicImport(Zig::GlobalObject*, JSC::EncodedJSValue import, JSC::EncodedJSValue key);

namespace Bun {

using namespace JSC;

JSC_DECLARE_HOST_FUNCTION(jsMockFunctionCall);
JSC_DECLARE_HOST_FUNCTION(jsMockFunctionConstruct);

// Returns a data property's value, an accessor's raw GetterSetter / CustomGetterSetter cell, or empty if there's no own property.
static JSValue getOwnPropertyStorage(JSGlobalObject* globalObject, JSObject* object, PropertyName key, unsigned& attributes)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);

    PropertySlot slot(object, PropertySlot::InternalMethodType::GetOwnProperty);
    bool found = object->methodTable()->getOwnPropertySlot(object, globalObject, key, slot);
    RETURN_IF_EXCEPTION(scope, {});
    if (!found)
        return {};

    attributes = slot.attributes();
    if (slot.isAccessor())
        return slot.getterSetter();
    if (slot.isValue())
        RELEASE_AND_RETURN(scope, slot.getValue(globalObject, key));

    JSValue custom = object->getDirect(vm, key, attributes);
    if (!custom && !object->staticPropertiesReified()) {
        object->reifyAllStaticProperties(globalObject);
        RETURN_IF_EXCEPTION(scope, {});
        custom = object->getDirect(vm, key, attributes);
    }
    return custom;
}

// A function of compiled code is not a JSFunction.
static bool isJSFunctionOrCompiledCallee(JSObject* object)
{
#if ENABLE(AOT)
    if (object->vm().hasCompiledCode() && JSC::AOT::CompiledCallee::isCompiledCallee(object))
        return true;
#endif
    return object->inherits<JSC::JSFunction>();
}

JSObject* processEnvOfImportMetaEnvForTests(JSGlobalObject*, JSObject*);

// Script never sees what putDirect() stores on a Proxy, or on a node:vm global for a key that the contextified object has.
static bool isModuleNamespace(JSObject* object)
{
#if ENABLE(AOT)
    if (JSC::AOT::isModuleNamespace(object))
        return true;
#endif
    return object->inherits<JSModuleNamespaceObject>();
}

static bool isOpaqueProperty(JSGlobalObject* globalObject, JSObject* object, PropertyName key)
{
    if (!object->structure()->typeInfo().prohibitsPropertyCaching()) [[likely]]
        return false;
    if (auto* contextGlobal = dynamicDowncast<NodeVMGlobalObject>(object)) {
        JSObject* contextified = contextGlobal->contextifiedObject();
        return contextified && contextified->hasOwnProperty(globalObject, key);
    }
    return object->type() == ProxyObjectType;
}

// Lets a spy replace a property of a locked built-in. No JavaScript may run meanwhile, and the traps of an opaque object are JavaScript.
class ThroughLockOfBuiltins {
public:
    ThroughLockOfBuiltins(VM& vm, bool isOpaque)
    {
        if (!isOpaque)
            m_allow.emplace(vm);
    }

private:
    std::optional<JSC::AllowLazyMaterializationOfImmutableProperties> m_allow;
};

static void putOwnPropertyStorage(JSGlobalObject* globalObject, JSObject* object, PropertyName key, JSValue storage, unsigned attributes, bool isOpaque)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);

    if (isOpaque) {
        PropertyDescriptor descriptor;
        if (attributes & PropertyAttribute::Accessor)
            descriptor.setAccessorDescriptor(uncheckedDowncast<GetterSetter>(storage), attributes);
        else
            descriptor.setDescriptor(storage, attributes);
        scope.release();
        object->methodTable()->defineOwnProperty(object, globalObject, key, descriptor, true);
    } else if (attributes & PropertyAttribute::Accessor) {
        scope.release();
        object->putDirectAccessor(globalObject, key, uncheckedDowncast<GetterSetter>(storage), attributes);
    } else if (attributes & PropertyAttribute::CustomAccessorOrValue) {
        // putDirectCustomAccessor() asserts that the property is new.
        {
            VM::DeletePropertyModeScope deleteNonConfigurable(vm, VM::DeletePropertyMode::IgnoreConfigurable);
            JSCell::deleteProperty(object, globalObject, key);
        }
        RETURN_IF_EXCEPTION(scope, );
        object->putDirectCustomAccessor(vm, key, storage, attributes);
    } else if (auto index = parseIndex(key)) {
        scope.release();
        object->putDirectIndex(globalObject, *index, storage, attributes, PutDirectIndexLikePutDirect);
    } else {
        object->putDirect(vm, key, storage, attributes);
    }
}

class JSMockFunction final : public JSC::InternalFunction {
public:
    using Base = JSC::InternalFunction;
    static constexpr unsigned StructureFlags = Base::StructureFlags;

    static JSMockFunction* create(JSC::VM& vm, JSC::Structure* structure, JSC::JSValue state)
    {
        JSMockFunction* function = new (NotNull, JSC::allocateCell<JSMockFunction>(vm)) JSMockFunction(vm, structure);
        function->finishCreation(vm);
        function->m_state.set(vm, function, state);
        // Do not forget to set the original name: https://github.com/oven-sh/bun/issues/8794
        function->m_originalName.set(vm, function, Bun::commonStrings(vm).mockedFunctionString());
        return function;
    }

    static Structure* createStructure(VM& vm, JSGlobalObject* globalObject, JSValue prototype)
    {
        return Bun::createClassStructure(vm, globalObject, prototype, JSC::TypeInfo(InternalFunctionType, StructureFlags), info());
    }

    DECLARE_INFO;
    DECLARE_VISIT_CHILDREN;

    template<typename, JSC::SubspaceAccess mode>
    static JSC::GCClient::IsoSubspace* subspaceFor(JSC::VM& vm)
    {
        if constexpr (mode == JSC::SubspaceAccess::Concurrently)
            return nullptr;
        return WebCore::subspaceForImpl<JSMockFunction, UseCustomHeapCellType::No>(vm, BUN_SUBSPACE_SLOTS(m_clientSubspaceForJSMockFunction, m_subspaceForJSMockFunction));
    }

    JSC::JSValue state() const { return m_state.get(); }

    void setName(JSString* name)
    {
        auto& vm = this->vm();

        // Do not forget to set the original name: https://github.com/oven-sh/bun/issues/8794
        m_originalName.set(vm, this, name);

        this->putDirect(vm, vm.propertyNames->name, name, JSC::PropertyAttribute::DontEnum | JSC::PropertyAttribute::ReadOnly);
    }

private:
    JSMockFunction(JSC::VM& vm, JSC::Structure* structure)
        : Base(vm, structure, jsMockFunctionCall, jsMockFunctionConstruct)
    {
    }

    JSC::WriteBarrier<JSC::Unknown> m_state;
};

template<typename Visitor>
void JSMockFunction::visitChildrenImpl(JSCell* cell, Visitor& visitor)
{
    JSMockFunction* fn = uncheckedDowncast<JSMockFunction>(cell);
    ASSERT_GC_OBJECT_INHERITS(fn, info());
    Base::visitChildren(fn, visitor);
    visitor.append(fn->m_state);
}

DEFINE_VISIT_CHILDREN(JSMockFunction);

const ClassInfo JSMockFunction::s_info = { "Mock"_s, &Base::s_info, nullptr, nullptr, CREATE_METHOD_TABLE(JSMockFunction) };

static const EncodedJSValue* argumentsOf(CallFrame* callframe)
{
    return reinterpret_cast<const EncodedJSValue*>(callframe->addressOfArgumentsStart());
}

JSC_DEFINE_HOST_FUNCTION(jsMockFunctionCall, (JSGlobalObject * globalObject, CallFrame* callframe))
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    auto* fn = dynamicDowncast<JSMockFunction>(callframe->jsCallee());
    if (!fn) [[unlikely]] {
        throwTypeError(globalObject, scope, "Expected callee to be mock function"_s);
        return {};
    }
    RELEASE_AND_RETURN(scope, Bun__Mock__call(globalObject, JSValue::encode(fn->state()), JSValue::encode(callframe->thisValue()), argumentsOf(callframe), callframe->argumentCount()));
}

JSC_DEFINE_HOST_FUNCTION(jsMockFunctionConstruct, (JSGlobalObject * globalObject, CallFrame* callframe))
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    auto* fn = dynamicDowncast<JSMockFunction>(callframe->jsCallee());
    if (!fn) [[unlikely]] {
        throwTypeError(globalObject, scope, "Expected callee to be mock function"_s);
        return {};
    }
    RELEASE_AND_RETURN(scope, Bun__Mock__construct(globalObject, JSValue::encode(fn->state()), JSValue::encode(callframe->newTarget()), argumentsOf(callframe), callframe->argumentCount()));
}

JSMockModule JSMockModule::create(JSC::JSGlobalObject* globalObject)
{
    JSMockModule mock;
    mock.mockModuleStructure.initLater(
        [](const JSC::LazyProperty<JSC::JSGlobalObject, JSC::Structure>::Initializer& init) {
            Structure* implementation = createModuleMockStructure(init.vm, init.owner, jsNull());
            init.set(implementation);
        });
    return mock;
}

template<typename Visitor> void JSMockModule::visit(Visitor& visitor)
{
#define VISIT_JSMOCKMODULE_GC_MEMBER(T, name) \
    name.visit(visitor);
    FOR_EACH_JSMOCKMODULE_GC_MEMBER(VISIT_JSMOCKMODULE_GC_MEMBER)
#undef VISIT_JSMOCKMODULE_GC_MEMBER
    visitor.append(realm);
    visitor.append(mockFunctionStructure);
    visitor.append(statePrototype);
}

template void JSMockModule::visit(JSC::AbstractSlotVisitor&);
template void JSMockModule::visit(JSC::SlotVisitor&);

enum class AutomockKind : uint8_t {
    Keep,
    Array,
    Object,
    Module,
    Function,
};

// JSC inlines all 5 KB of objectPrototypeToString() into every caller.
__attribute__((minsize)) NEVER_INLINE JSString* objectPrototypeToStringOutOfLine(JSGlobalObject* globalObject, JSValue value)
{
    return JSC::objectPrototypeToString(globalObject, value);
}

static AutomockKind automockKindOf(JSGlobalObject* globalObject, JSValue value)
{
    auto scope = DECLARE_THROW_SCOPE(globalObject->vm());

    if (!value.isObject() || dynamicDowncast<JSMockFunction>(value))
        return AutomockKind::Keep;
    // A global object has no Symbol.toStringTag that would make the check below keep it.
    if (asObject(value)->isGlobalObject() || asObject(value)->type() == JSC::GlobalProxyType)
        return AutomockKind::Keep;

    bool isArray = JSC::isArray(globalObject, value);
    RETURN_IF_EXCEPTION(scope, AutomockKind::Keep);
    if (isArray)
        return AutomockKind::Array;

    // Goes by Object.prototype.toString(), so a Map, Date, Promise or instance with a Symbol.toStringTag is kept as it is.
    JSString* tag = objectPrototypeToStringOutOfLine(globalObject, value);
    if (scope.exception()) [[unlikely]] {
        // A Symbol.toStringTag getter may throw when it's read on the prototype itself. Treat that as no tag.
        if (!scope.tryClearException())
            return AutomockKind::Keep;
        tag = std::get<JSString*>(JSC::inferBuiltinTag(globalObject, asObject(value)));
        RETURN_IF_EXCEPTION(scope, AutomockKind::Keep);
    }
    auto tagView = tag->view(globalObject);
    RETURN_IF_EXCEPTION(scope, AutomockKind::Keep);

    if (tagView.data == "[object Object]"_s)
        return AutomockKind::Object;
    if (tagView.data == "[object Module]"_s)
        return AutomockKind::Module;
    if (value.isCallable() && tagView->contains("Function"_s))
        return AutomockKind::Function;
    return AutomockKind::Keep;
}

#if ENABLE(AOT)
// Plain Bun waits for a promise of the loader, which settles ahead of the one that the program has. Compiled code has the promise that is waited for: the reaction
// runs ahead of the program's and behind those of earlier calls, and whether anybody handles a rejection is left as it is.
static void reactAheadOfProgram(VM& vm, JSGlobalObject* globalObject, JSPromise* import, JSPromise* promise, JSFunction* didSettle)
{
    auto isOfEarlierCall = [didSettle](JSPromiseReaction* reaction) {
        auto* full = dynamicDowncast<JSFullPromiseReaction>(reaction);
        auto* function = full ? dynamicDowncast<JSFunction>(full->onFulfilled()) : nullptr;
        return function && function->isHostFunction() && function->nativeFunction() == didSettle->nativeFunction();
    };
    bool wasHandled = import->isHandled();
    import->performPromiseThenWithContext(vm, globalObject, didSettle, didSettle, jsUndefined(), promise);
    if (!wasHandled)
        import->setFlags(import->flags() & ~JSPromise::isHandledFlag);

    // The latest reaction stands first in the list, and runs last.
    auto* reaction = uncheckedDowncast<JSPromiseReaction>(import->payloadCell());
    JSPromiseReaction* firstOfProgram = nullptr;
    for (JSPromiseReaction* earlier = reaction->next(); earlier; earlier = earlier->next()) {
        if (!isOfEarlierCall(earlier))
            firstOfProgram = earlier;
    }
    if (!firstOfProgram)
        return;
    import->setPackedCell(vm, import->flags(), reaction->next());
    reaction->setNext(vm, firstOfProgram->next());
    firstOfProgram->setNext(vm, reaction);
}
#endif

// Reads `process.env` every time, because tests replace it with a copy.
static JSObject* processEnv(Zig::GlobalObject* globalObject)
{
    auto& vm = getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);

    JSValue env = globalObject->processObject()->get(globalObject, Identifier::fromString(vm, "env"_s));
    RETURN_IF_EXCEPTION(scope, nullptr);
    if (JSObject* object = env.getObject())
        return object;
    return globalObject->processEnvObject();
}

JSC::JSValue mockObject(Zig::GlobalObject* globalObject, JSC::JSValue exports, bool spy, bool leaveOriginalAlone)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    auto result = Bun__Mock__mockObject(globalObject, JSValue::encode(exports), spy, leaveOriginalAlone);
    RETURN_IF_EXCEPTION(scope, {});
    return JSValue::decode(result);
}

void didStartDynamicImport(Zig::GlobalObject* globalObject, JSPromise* import, const String& key)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    Bun__Mock__didStartDynamicImport(globalObject, JSValue::encode(import), JSValue::encode(key.isNull() ? jsUndefined() : jsString(getVM(globalObject), key)));
    RETURN_IF_EXCEPTION(scope, );
}

} // namespace Bun

using namespace Bun;
using namespace JSC;

struct JSMockDescriptor {
    uint32_t kind;
    uint32_t attributes;
    EncodedJSValue value;
    EncodedJSValue getter;
    EncodedJSValue setter;
};

static Identifier propertyKeyOf(JSGlobalObject* globalObject, EncodedJSValue key)
{
    return JSValue::decode(key).toPropertyKey(globalObject);
}

static JSObject* objectOf(EncodedJSValue object)
{
    return asObject(JSValue::decode(object));
}

extern "C" EncodedJSValue JSMock__realm(JSGlobalObject* globalObject)
{
    return JSValue::encode(defaultGlobalObject(globalObject)->mockModule.realm.get());
}

extern "C" void JSMock__setRealm(JSGlobalObject* globalObject, EncodedJSValue realm, EncodedJSValue functionPrototype, EncodedJSValue statePrototype)
{
    auto& vm = getVM(globalObject);
    auto* owner = defaultGlobalObject(globalObject);
    auto& mockModule = owner->mockModule;
    mockModule.mockFunctionStructure.set(vm, owner, JSMockFunction::createStructure(vm, owner, JSValue::decode(functionPrototype)));
    mockModule.statePrototype.set(vm, owner, JSValue::decode(statePrototype));
    mockModule.realm.set(vm, owner, JSValue::decode(realm));
}

extern "C" EncodedJSValue JSMock__createFunction(JSGlobalObject* globalObject, EncodedJSValue state)
{
    auto* structure = defaultGlobalObject(globalObject)->mockModule.mockFunctionStructure.get();
    return JSValue::encode(JSMockFunction::create(getVM(globalObject), structure, JSValue::decode(state)));
}

extern "C" EncodedJSValue JSMock__stateOf(EncodedJSValue value)
{
    JSValue decoded = JSValue::decode(value);
    auto* mock = decoded && decoded.isCell() ? dynamicDowncast<JSMockFunction>(decoded.asCell()) : nullptr;
    return JSValue::encode(mock ? mock->state() : JSValue());
}

extern "C" void JSMock__setName(JSGlobalObject*, EncodedJSValue function, EncodedJSValue name)
{
    uncheckedDowncast<JSMockFunction>(JSValue::decode(function))->setName(asString(JSValue::decode(name)));
}

extern "C" EncodedJSValue JSMock__createObject(JSGlobalObject* globalObject, EncodedJSValue prototype)
{
    JSValue parent = JSValue::decode(prototype);
    if (parent.isObject())
        return JSValue::encode(constructEmptyObject(globalObject, asObject(parent)));
    return JSValue::encode(constructEmptyObject(getVM(globalObject), globalObject->nullPrototypeObjectStructure()));
}

extern "C" EncodedJSValue JSMock__strictThis(JSGlobalObject* globalObject, EncodedJSValue thisValue)
{
    // Calling a host function through a bare identifier passes the scope it was found in as `this`, which must never reach script.
    return JSValue::encode(JSValue::decode(thisValue).toThis(globalObject, ECMAMode::strict()));
}

extern "C" EncodedJSValue JSMock__toPropertyKey(JSGlobalObject* globalObject, EncodedJSValue value)
{
    auto& vm = getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    Identifier key = propertyKeyOf(globalObject, value);
    RETURN_IF_EXCEPTION(scope, {});
    RELEASE_AND_RETURN(scope, JSValue::encode(identifierToJSValue(vm, key)));
}

extern "C" EncodedJSValue JSMock__get(JSGlobalObject* globalObject, EncodedJSValue object, EncodedJSValue key)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    Identifier name = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, {});
    RELEASE_AND_RETURN(scope, JSValue::encode(JSValue::decode(object).get(globalObject, name)));
}

extern "C" void JSMock__put(JSGlobalObject* globalObject, EncodedJSValue object, EncodedJSValue key, EncodedJSValue value, bool isStrict)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    Identifier name = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, );
    JSObject* target = objectOf(object);
    PutPropertySlot slot(target, isStrict);
    scope.release();
    target->methodTable()->put(target, globalObject, name, JSValue::decode(value), slot);
}

extern "C" bool JSMock__hasProperty(JSGlobalObject* globalObject, EncodedJSValue object, EncodedJSValue key)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    Identifier name = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, false);
    RELEASE_AND_RETURN(scope, objectOf(object)->hasProperty(globalObject, name));
}

extern "C" EncodedJSValue JSMock__getOwnValue(JSGlobalObject* globalObject, EncodedJSValue object, EncodedJSValue key)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    Identifier name = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, {});
    JSObject* target = objectOf(object);
    PropertySlot slot(target, PropertySlot::InternalMethodType::GetOwnProperty);
    bool exists = target->methodTable()->getOwnPropertySlot(target, globalObject, name, slot);
    RETURN_IF_EXCEPTION(scope, {});
    if (!exists)
        return {};
    RELEASE_AND_RETURN(scope, JSValue::encode(slot.getValue(globalObject, name)));
}

extern "C" EncodedJSValue JSMock__ownKeys(JSGlobalObject* globalObject, EncodedJSValue object)
{
    auto& vm = getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSObject* target = objectOf(object);
    PropertyNameArrayBuilder keys(vm, PropertyNameMode::StringsAndSymbols, PrivateSymbolMode::Exclude);
    target->methodTable()->getOwnPropertyNames(target, globalObject, keys, DontEnumPropertiesMode::Include);
    RETURN_IF_EXCEPTION(scope, {});
    JSArray* array = constructEmptyArray(globalObject, nullptr);
    RETURN_IF_EXCEPTION(scope, {});
    unsigned index = 0;
    for (const auto& key : keys) {
        array->putDirectIndex(globalObject, index++, identifierToJSValue(vm, key));
        RETURN_IF_EXCEPTION(scope, {});
    }
    return JSValue::encode(array);
}

extern "C" bool JSMock__getOwnPropertyDescriptor(JSGlobalObject* globalObject, EncodedJSValue object, EncodedJSValue key, JSMockDescriptor* out)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    Identifier name = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, false);
    PropertyDescriptor descriptor;
    bool found = objectOf(object)->getOwnPropertyDescriptor(globalObject, name, descriptor);
    RETURN_IF_EXCEPTION(scope, false);
    if (!found)
        return false;
    out->attributes = descriptor.attributes();
    if (descriptor.isAccessorDescriptor()) {
        out->kind = 2;
        out->getter = JSValue::encode(descriptor.getter() ? descriptor.getter() : jsUndefined());
        out->setter = JSValue::encode(descriptor.setter() ? descriptor.setter() : jsUndefined());
    } else {
        out->kind = 1;
        out->value = JSValue::encode(descriptor.value() ? descriptor.value() : jsUndefined());
    }
    return true;
}

extern "C" void JSMock__defineOwnProperty(JSGlobalObject* globalObject, EncodedJSValue object, EncodedJSValue key, const JSMockDescriptor* from)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    Identifier name = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, );
    PropertyDescriptor descriptor;
    if (from->kind == 2) {
        descriptor.setGetter(JSValue::decode(from->getter));
        descriptor.setSetter(JSValue::decode(from->setter));
    } else {
        descriptor.setValue(JSValue::decode(from->value));
        descriptor.setWritable(!(from->attributes & PropertyAttribute::ReadOnly));
    }
    descriptor.setEnumerable(!(from->attributes & PropertyAttribute::DontEnum));
    descriptor.setConfigurable(!(from->attributes & PropertyAttribute::DontDelete));
    JSObject* target = objectOf(object);
    scope.release();
    target->methodTable()->defineOwnProperty(target, globalObject, name, descriptor, true);
}

extern "C" void JSMock__deleteProperty(JSGlobalObject* globalObject, EncodedJSValue object, EncodedJSValue key)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    Identifier name = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, );
    scope.release();
    JSCell::deleteProperty(objectOf(object), globalObject, name);
}

extern "C" EncodedJSValue JSMock__getOwnPropertyStorage(JSGlobalObject* globalObject, EncodedJSValue object, EncodedJSValue key, uint32_t* attributes)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    Identifier name = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, {});
    unsigned storageAttributes = 0;
    JSValue storage = getOwnPropertyStorage(globalObject, objectOf(object), name, storageAttributes);
    RETURN_IF_EXCEPTION(scope, {});
    *attributes = storageAttributes;
    return JSValue::encode(storage);
}

extern "C" void JSMock__putOwnPropertyStorage(JSGlobalObject* globalObject, EncodedJSValue object, EncodedJSValue key, EncodedJSValue storage, uint32_t attributes, bool isOpaque)
{
    auto& vm = getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    Identifier name = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, );
    ThroughLockOfBuiltins throughLock(vm, isOpaque);
    scope.release();
    putOwnPropertyStorage(globalObject, objectOf(object), name, JSValue::decode(storage), attributes, isOpaque);
}

extern "C" EncodedJSValue JSMock__createAccessor(JSGlobalObject* globalObject, EncodedJSValue getter, EncodedJSValue setter)
{
    return JSValue::encode(GetterSetter::create(getVM(globalObject), globalObject, JSValue::decode(getter), JSValue::decode(setter)));
}

extern "C" bool JSMock__accessorContains(EncodedJSValue accessor, EncodedJSValue value, bool asGetter)
{
    auto* cell = dynamicDowncast<GetterSetter>(JSValue::decode(accessor));
    JSValue wanted = JSValue::decode(value);
    return cell && (JSValue(cell->getter()) == wanted || (!asGetter && JSValue(cell->setter()) == wanted));
}

extern "C" void JSMock__removeOwnProperty(JSGlobalObject* globalObject, EncodedJSValue object, EncodedJSValue key, bool isOpaque)
{
    auto& vm = getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    Identifier name = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, );
    JSObject* target = objectOf(object);
    ThroughLockOfBuiltins throughLock(vm, isOpaque);
    scope.release();
    if (!isOpaque && target->inherits<NodeVMGlobalObject>()) {
        // NodeVMGlobalObject::deleteProperty() deletes from the contextified object, where the spy never was.
        DeletePropertySlot slot;
        NodeVMGlobalObject::Base::deleteProperty(target, globalObject, name, slot);
    } else {
        JSCell::deleteProperty(target, globalObject, name);
    }
}

extern "C" void JSMock__setArrayLength(JSGlobalObject* globalObject, EncodedJSValue array, uint32_t length)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    scope.release();
    uncheckedDowncast<JSArray>(JSValue::decode(array))->setLength(globalObject, length, true);
}

extern "C" EncodedJSValue JSMock__intrinsic(JSGlobalObject* globalObject, uint8_t which)
{
    auto& vm = getVM(globalObject);
    switch (which) {
    case 0:
        return JSValue::encode(globalObject->objectPrototype());
    case 1:
        return JSValue::encode(globalObject->functionPrototype());
    case 2:
        return JSValue::encode(globalObject->regExpPrototype());
    case 3:
        return JSValue::encode(identifierToJSValue(vm, vm.propertyNames->toStringTagSymbol));
    default:
        return JSValue::encode(identifierToJSValue(vm, vm.propertyNames->disposeSymbol));
    }
}

extern "C" void JSMock__setPrototype(JSGlobalObject* globalObject, EncodedJSValue object, EncodedJSValue prototype)
{
    auto& vm = getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    scope.release();
    objectOf(object)->setPrototype(vm, globalObject, JSValue::decode(prototype));
}

extern "C" uint8_t JSMock__functionKind(EncodedJSValue value)
{
    JSObject* object = JSValue::decode(value).getObject();
    return object && isJSFunctionOrCompiledCallee(object) ? 1 : 0;
}

extern "C" EncodedJSValue JSMock__intrinsicName(JSGlobalObject* globalObject, EncodedJSValue function)
{
    auto& vm = getVM(globalObject);
    JSValue value = JSValue::decode(function);
    WTF::String name;
#if ENABLE(AOT)
    if (JSObject* callee = value.getObject(); callee && vm.hasCompiledCode() && JSC::AOT::CompiledCallee::isCompiledCallee(callee)) {
        name = JSC::AOT::closureDeclaredName(callee);
    } else
#endif
        if (auto* fn = dynamicDowncast<JSFunction>(value)) {
        name = fn->name(vm);
        // `const f = () => {}` and `{ f: () => {} }` only have an ecmaName().
        if (name.isEmpty() && !fn->isHostFunction())
            name = fn->jsExecutable()->ecmaName().string();
    } else if (auto* fn = dynamicDowncast<InternalFunction>(value)) {
        name = fn->name();
    } else {
        name = "mockConstructor"_s;
    }
    return JSValue::encode(jsString(vm, name.isNull() ? emptyString() : name));
}

extern "C" bool JSMock__isPlainFunction(EncodedJSValue value)
{
    JSValue constructor = JSValue::decode(value);
    CallData constructData = getConstructData(constructor);
    bool isPlainFunction = constructData.type == CallData::Type::JS && !constructData.js.functionExecutable->isClassConstructorFunction();
#if ENABLE(AOT)
    isPlainFunction |= constructor && constructor.isCell() && constructor.asCell()->vm().hasCompiledCode() && JSC::AOT::declaredAs(constructor.asCell()) == JSC::AOT::DeclaredAs::Function;
#endif
    return isPlainFunction;
}

extern "C" EncodedJSValue JSMock__construct(JSGlobalObject* globalObject, EncodedJSValue constructor, const EncodedJSValue* arguments, size_t count, EncodedJSValue newTarget)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    MarkedArgumentBuffer args;
    for (size_t i = 0; i < count; ++i)
        args.append(JSValue::decode(arguments[i]));
    if (args.hasOverflowed()) [[unlikely]] {
        throwOutOfMemoryError(globalObject, scope);
        return {};
    }
    JSValue function = JSValue::decode(constructor);
    auto constructData = getConstructData(function);
    RELEASE_AND_RETURN(scope, JSValue::encode(JSC::construct(globalObject, function, constructData, args, JSValue::decode(newTarget))));
}

extern "C" EncodedJSValue JSMock__spyTarget(JSGlobalObject* lexicalGlobalObject, EncodedJSValue objectValue, EncodedJSValue key)
{
    auto& vm = getVM(lexicalGlobalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);

    auto* globalObject = dynamicDowncast<Zig::GlobalObject>(lexicalGlobalObject);
    if (!globalObject) [[unlikely]] {
        throwVMError(lexicalGlobalObject, scope, "Cannot run spyOn from a different global context"_s);
        return {};
    }
    Identifier propertyKey = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, {});

    JSObject* object = objectOf(objectValue);
    if (object->type() == JSC::JSType::GlobalProxyType)
        object = uncheckedDowncast<JSC::JSGlobalProxy>(object)->target();

    // A WebAssembly GC object's Structure can't change, so the direct stores below would abort.
    if (object->type() == JSC::JSType::WebAssemblyGCObjectType) {
        throwTypeError(globalObject, scope, "spyOn(target, prop) does not support WebAssembly GC objects"_s);
        return {};
    }

    // A node:vm global reads a key that the contextified object inherits from that object, but says it has no such key. So spy there.
    if (auto* contextGlobal = dynamicDowncast<NodeVMGlobalObject>(object)) {
        if (JSObject* contextified = contextGlobal->contextifiedObject()) {
            bool isOwn = contextified->hasOwnProperty(globalObject, propertyKey);
            RETURN_IF_EXCEPTION(scope, {});
            bool isInherited = !isOwn && contextified->hasProperty(globalObject, propertyKey);
            RETURN_IF_EXCEPTION(scope, {});
            if (isInherited)
                object = contextified;
        }
    }

    // In tests `import.meta.env` is backed by `process.env`, so spy there.
    if (object->structure()->typeInfo().prohibitsPropertyCaching()) [[unlikely]] {
        if (JSObject* env = processEnvOfImportMetaEnvForTests(globalObject, object))
            object = env;
        RETURN_IF_EXCEPTION(scope, {});
    }

    // A module mock's exports are read live from the object its factory returned, so spy on that object.
#if ENABLE(AOT)
    while (globalObject->aotInstance()) {
        JSObject* exports = Bun::compiledMockExportHolder(globalObject, object, propertyKey);
        RETURN_IF_EXCEPTION(scope, {});
        if (!exports)
            break;
        object = exports;
    }
#endif
    while (auto* moduleNamespaceObject = dynamicDowncast<JSModuleNamespaceObject>(object)) {
        JSObject* exports = Bun::objectHoldingExportOfModuleMock(globalObject, moduleNamespaceObject, propertyKey);
        RETURN_IF_EXCEPTION(scope, {});
        if (!exports)
            break;
        object = exports;
    }
    return JSValue::encode(object);
}

extern "C" void JSMock__materializeGetter(JSGlobalObject* globalObject, EncodedJSValue objectValue, EncodedJSValue key)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    Identifier propertyKey = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, );
    JSObject* object = objectOf(objectValue);

    // A builtin module's lazy export (fs.ReadStream) is an accessor until its first read. Read it, then spy on the value.
    PropertySlot probe(object, PropertySlot::InternalMethodType::HasProperty);
    bool has = object->getPropertySlot(globalObject, propertyKey, probe);
    RETURN_IF_EXCEPTION(scope, );
    if (has && probe.isAccessor() && probe.slotBase() == object) {
        JSObject* getter = probe.getterSetter()->getter();
        // A getter in C++ (Map.prototype.size) asks its receiver, which a prototype is not.
        auto* function = dynamicDowncast<JSFunction>(getter);
        if (Zig::isBunDefinedGetter(getter) && !(function && function->isNonBoundHostFunction())) {
            scope.release();
            probe.getValue(globalObject, propertyKey);
        }
    }
}

extern "C" uint8_t JSMock__lookupProperty(JSGlobalObject* globalObject, EncodedJSValue objectValue, EncodedJSValue key, uint32_t* attributes, EncodedJSValue* value)
{
    auto& vm = getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    Identifier propertyKey = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, 0);
    JSObject* object = objectOf(objectValue);

    PropertySlot slot(object, PropertySlot::InternalMethodType::HasProperty);
    bool hasValue = object->getPropertySlot(globalObject, propertyKey, slot);
    RETURN_IF_EXCEPTION(scope, 0);
    // A String object's indices and `length` are own properties, but come without a slotBase().
    bool isOwn = hasValue && (!slot.slotBase() || slot.slotBase() == object);
    // An object of compiled code has what its layout lacks, such as an index key, in a second object, which is then the slotBase().
    if (hasValue && !isOwn && vm.hasCompiledCode()) [[unlikely]] {
        isOwn = object->hasOwnProperty(globalObject, propertyKey);
        RETURN_IF_EXCEPTION(scope, 0);
    }
    *attributes = hasValue ? slot.attributes() : 0;
    if (hasValue && slot.isValue() && !slot.isTaintedByOpaqueObject()) {
        JSValue held = slot.getValue(globalObject, propertyKey);
        RETURN_IF_EXCEPTION(scope, 0);
        *value = JSValue::encode(held);
    }
    return (hasValue ? 1 : 0) | (isOwn ? 2 : 0) | (hasValue && slot.isValue() ? 4 : 0);
}

extern "C" bool JSMock__isOpaqueProperty(JSGlobalObject* globalObject, EncodedJSValue object, EncodedJSValue key)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    Identifier name = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, false);
    RELEASE_AND_RETURN(scope, isOpaqueProperty(globalObject, objectOf(object), name));
}

extern "C" void JSMock__checkSpyIsAllowed([[maybe_unused]] JSGlobalObject* globalObject, [[maybe_unused]] EncodedJSValue objectValue, [[maybe_unused]] EncodedJSValue key)
{
#if ENABLE(AOT)
    auto& vm = getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    if (!vm.hasCompiledCode())
        return;
    Identifier propertyKey = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, );
    JSObject* object = objectOf(objectValue);
    PropertySlot slot(object, PropertySlot::InternalMethodType::GetOwnProperty);
    bool hasValue = false;
    if (object->type() != JSC::JSType::ProxyObjectType) {
        hasValue = object->methodTable()->getOwnPropertySlot(object, globalObject, propertyKey, slot);
        RETURN_IF_EXCEPTION(scope, );
    }

    // The lock of a built-in object lists the members that a program could change. A member that the language makes read-only and not configurable is not listed, and putDirect asks no attribute.
    constexpr unsigned fixedByLanguage = PropertyAttribute::ReadOnly | PropertyAttribute::DontDelete;
    bool isFixedMember = hasValue && slot.slotBase() == object && (slot.attributes() & fixedByLanguage) == fixedByLanguage;
    bool isLocked = object->structure()->mayHaveImmutableProperties();
    bool isFixedMemberOfLockedObject = isFixedMember && isLocked && !JSC::AOT::isMemberUnlockedForTests(object, propertyKey.impl());
    // A constructor need not be locked for compiled code to take its `prototype` or a constant on it for what the realm was created with.
    bool isFixedMemberOfOpenObject = isFixedMember && !isLocked && JSC::AOT::isMemberFoldedAsConstant(object, propertyKey.impl());
    if (object->structure()->isImmutableProperty(propertyKey.impl()) || isFixedMemberOfLockedObject || isFixedMemberOfOpenObject || JSC::AOT::rejectsOwnPropertyOnLibraryFunction(object, propertyKey.impl())) {
        String message = JSC::AOT::rejectedSpyMessage(globalObject, object, propertyKey.impl());
        if (message.isNull())
            message = makeString("Cannot spy on '"_s, String(propertyKey.impl()), "' because this property of a built-in object is read-only in a compiled executable. Spy on a function of your own that calls it (https://bun.com/docs/compiler/compatibility#built-in-objects-are-read-only)"_s);
        throwTypeError(globalObject, scope, message);
    }
#endif
}

extern "C" bool JSMock__isModuleNamespace(EncodedJSValue value)
{
    JSObject* object = JSValue::decode(value).getObject();
    return object && isModuleNamespace(object);
}

extern "C" bool JSMock__replaceExport(JSGlobalObject* globalObject, EncodedJSValue objectValue, EncodedJSValue key, EncodedJSValue replacement)
{
    auto& vm = getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSObject* object = objectOf(objectValue);
    if (!isModuleNamespace(object))
        return false;
    Identifier propertyKey = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, true);
    ThroughLockOfBuiltins throughLock(vm, false);
    if (auto* moduleNamespaceObject = dynamicDowncast<JSModuleNamespaceObject>(object)) {
        scope.release();
        moduleNamespaceObject->overrideExportValue(globalObject, propertyKey, JSValue::decode(replacement));
        return true;
    }
#if ENABLE(AOT)
    bool isReplaced = JSC::AOT::tryReplaceExport(object, propertyKey.impl(), JSValue::decode(replacement));
    RETURN_IF_EXCEPTION(scope, true);
    if (!isReplaced)
        throwTypeError(globalObject, scope, JSC::AOT::spyOnExportErrorMessage(object, propertyKey.impl(), Bun::uncompiledCallerFile(vm, vm.topCallFrame)));
#endif
    return true;
}

extern "C" void JSMock__restoreExport(JSGlobalObject* globalObject, EncodedJSValue targetValue, EncodedJSValue key, EncodedJSValue originalValue)
{
    auto& vm = getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    Identifier identifier = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, );
    JSObject* target = objectOf(targetValue);
    JSValue original = JSValue::decode(originalValue);
    ThroughLockOfBuiltins throughLock(vm, false);
#if ENABLE(AOT)
    if (JSC::AOT::isModuleNamespace(target)) {
        bool isBack = JSC::AOT::tryReplaceExport(target, identifier.impl(), original);
        RETURN_IF_EXCEPTION(scope, );
        // The spy was laid there, so the export takes a value. A spy that stays answers undefined to every later test of the process, and nobody hears of it.
        if (!isBack)
            throwTypeError(globalObject, scope, makeString("Cannot restore the spy on '"_s, identifier.string(), "': the module no longer takes a value for it. This is a bug in bun test --aot"_s));
        return;
    }
#endif
    scope.release();
    if (auto* moduleNamespaceObject = dynamicDowncast<JSModuleNamespaceObject>(target))
        moduleNamespaceObject->overrideExportValue(globalObject, identifier, original);
}

extern "C" bool JSMock__canRedefine(JSGlobalObject* globalObject, EncodedJSValue objectValue, EncodedJSValue key)
{
    auto& vm = getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    Identifier propertyKey = propertyKeyOf(globalObject, key);
    RETURN_IF_EXCEPTION(scope, false);
    JSObject* object = objectOf(objectValue);
    // The object itself answers for an array's `length` or a typed array's elements, so an accessor in its storage would be ignored.
    bool answersForItsElements = object->structure()->typeInfo().interceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero();
#if ENABLE(AOT)
    if (object->type() == CompiledObjectType)
        answersForItsElements = false;
#endif
    return !(parseIndex(propertyKey) ? answersForItsElements : !object->getDirect(vm, propertyKey));
}

extern "C" uint8_t JSMock__automockKind(JSGlobalObject* globalObject, EncodedJSValue value)
{
    return static_cast<uint8_t>(automockKindOf(globalObject, JSValue::decode(value)));
}

extern "C" EncodedJSValue JSMock__resolvedPromise(JSGlobalObject* globalObject, EncodedJSValue value)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    auto* promise = JSPromise::resolvedPromise(globalObject, JSValue::decode(value));
    RETURN_IF_EXCEPTION(scope, {});
    return JSValue::encode(promise);
}

extern "C" EncodedJSValue JSMock__promiseResult(JSGlobalObject*, EncodedJSValue promise)
{
    return JSValue::encode(uncheckedDowncast<JSPromise>(JSValue::decode(promise))->result());
}

extern "C" EncodedJSValue JSMock__processEnv(JSGlobalObject* globalObject)
{
    auto scope = DECLARE_THROW_SCOPE(getVM(globalObject));
    JSObject* env = processEnv(defaultGlobalObject(globalObject));
    RETURN_IF_EXCEPTION(scope, {});
    return JSValue::encode(env);
}

extern "C" void JSMock__setOverridenDateNow(JSC::JSGlobalObject* globalObject, double time_ms)
{
    globalObject->overridenDateNow = time_ms;
}

extern "C" double JSMock__getCurrentUnixTimeMs()
{
    return WTF::WallTime::now().secondsSinceEpoch().milliseconds();
}

extern "C" bool JSMock__isModuleMockWaitingForFactory(JSGlobalObject* globalObject, EncodedJSValue key)
{
    return isModuleMockWaitingForFactory(defaultGlobalObject(globalObject), asString(JSValue::decode(key))->tryGetValue());
}

extern "C" bool JSMock__reactAheadOfProgram([[maybe_unused]] JSGlobalObject* globalObject, [[maybe_unused]] EncodedJSValue import, [[maybe_unused]] EncodedJSValue promise, [[maybe_unused]] EncodedJSValue didSettle)
{
#if ENABLE(AOT)
    if (hasCompiledModules()) [[unlikely]] {
        reactAheadOfProgram(getVM(globalObject), globalObject, uncheckedDowncast<JSPromise>(JSValue::decode(import)), uncheckedDowncast<JSPromise>(JSValue::decode(promise)), uncheckedDowncast<JSFunction>(JSValue::decode(didSettle)));
        return true;
    }
#endif
    return false;
}
