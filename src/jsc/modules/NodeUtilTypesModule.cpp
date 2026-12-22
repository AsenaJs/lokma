#include "root.h"

#include "ZigGlobalObject.h"
#include "napi_external.h"
#include "JSKeyObject.h"
#include "node/crypto/KeyObject.h"
#include "webcrypto/JSCryptoKey.h"

#include <JavaScriptCore/AOTHost.h>
#include <JavaScriptCore/AsyncFunctionPrototype.h>
#include <JavaScriptCore/BigIntObject.h>
#include <JavaScriptCore/BooleanObject.h>
#include <JavaScriptCore/ErrorPrototype.h>
#include <JavaScriptCore/JSWrapperObject.h>
#include <JavaScriptCore/NumberObject.h>
#include <JavaScriptCore/ObjectConstructor.h>
#include <JavaScriptCore/ObjectPrototypeInlines.h>
#include <JavaScriptCore/StringObject.h>
#include <JavaScriptCore/SymbolObject.h>

using namespace JSC;

extern "C" bool Bun__JSValue__isNapiExternal(EncodedJSValue encodedValue)
{
    return JSValue::decode(encodedValue).inherits<Bun::NapiExternal>();
}

extern "C" bool Bun__JSValue__isBigIntObject(EncodedJSValue encodedValue)
{
    return JSValue::decode(encodedValue).inherits<BigIntObject>();
}

extern "C" bool Bun__JSValue__isSymbolObject(EncodedJSValue encodedValue)
{
    return JSValue::decode(encodedValue).inherits<SymbolObject>();
}

extern "C" bool Bun__JSValue__isAsyncFunction(EncodedJSValue encodedValue)
{
    JSValue value = JSValue::decode(encodedValue);
    auto* function = dynamicDowncast<JSFunction>(value);
#if ENABLE(AOT)
    if (value.isCell() && value.asCell()->vm().hasCompiledCode()) {
        auto declaredAs = JSC::AOT::declaredAs(value.asCell());
        if (declaredAs != JSC::AOT::DeclaredAs::NotCompiled)
            return declaredAs == JSC::AOT::DeclaredAs::AsyncFunction || declaredAs == JSC::AOT::DeclaredAs::AsyncGeneratorFunction;
    }
#endif
    if (!function || function->isHostFunction())
        return false;

    auto* executable = function->jsExecutable();
    if (!executable)
        return false;

    if (executable->isAsyncGenerator())
        return true;

    auto prototype = function->getPrototype(function->globalObject());
    return prototype.isCell() && prototype.asCell()->inherits<AsyncFunctionPrototype>();
}

extern "C" bool Bun__JSValue__isGeneratorFunction(EncodedJSValue encodedValue)
{
    JSValue value = JSValue::decode(encodedValue);
    auto* function = dynamicDowncast<JSFunction>(value);
#if ENABLE(AOT)
    if (value.isCell() && value.asCell()->vm().hasCompiledCode()) {
        auto declaredAs = JSC::AOT::declaredAs(value.asCell());
        if (declaredAs != JSC::AOT::DeclaredAs::NotCompiled)
            return declaredAs == JSC::AOT::DeclaredAs::GeneratorFunction || declaredAs == JSC::AOT::DeclaredAs::AsyncGeneratorFunction;
    }
#endif
    if (!function || function->isHostFunction())
        return false;

    auto* executable = function->jsExecutable();
    return executable && (executable->isGenerator() || executable->isAsyncGenerator());
}

extern "C" bool Bun__JSValue__isGeneratorObject(EncodedJSValue encodedValue)
{
    JSValue value = JSValue::decode(encodedValue);
    if (!value.isCell())
        return false;
    JSCell* cell = value.asCell();
#if ENABLE(AOT)
    if (cell->vm().hasCompiledCode() && JSC::AOT::isGeneratorObject(cell))
        return true;
#endif
    return cell->type() == JSGeneratorType || cell->type() == JSAsyncGeneratorType;
}

extern "C" bool Bun__JSValue__isModuleNamespaceObject(EncodedJSValue encodedValue)
{
    JSValue value = JSValue::decode(encodedValue);
    if (!value.isCell())
        return false;
    JSCell* cell = value.asCell();
#if ENABLE(AOT)
    if (cell->vm().hasCompiledCode() && JSC::AOT::isModuleNamespace(cell))
        return true;
#endif
    return cell->type() == ModuleNamespaceObjectType;
}

extern "C" bool Bun__JSValue__isErrorPrototype(EncodedJSValue encodedValue)
{
    return JSValue::decode(encodedValue).inherits<ErrorPrototype>();
}

extern "C" bool Bun__JSValue__hasErrorToStringTag(JSGlobalObject* globalObject, EncodedJSValue encodedValue)
{
    VM& vm = globalObject->vm();
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSObject* object = JSValue::decode(encodedValue).toObject(globalObject);
    RETURN_IF_EXCEPTION(scope, false);

    PropertySlot slot(object, PropertySlot::InternalMethodType::VMInquiry, &vm);
    bool has = object->getPropertySlot(globalObject, vm.propertyNames->toStringTagSymbol, slot);
    scope.assertNoException();
    slot.disallowVMEntry.reset();
    if (!has || !slot.isValue())
        return false;

    JSValue tag = slot.getValue(globalObject, vm.propertyNames->toStringTagSymbol);
    if (!tag.isString())
        return false;
    String text = asString(tag)->value(globalObject);
    RETURN_IF_EXCEPTION(scope, false);
    return text == "Error"_s;
}

extern "C" EncodedJSValue Bun__JSValue__boxedPrimitiveValue(EncodedJSValue encodedValue)
{
    JSValue value = JSValue::decode(encodedValue);
    if (!value.inherits<NumberObject>() && !value.inherits<BooleanObject>() && !value.inherits<BigIntObject>()
        && !value.inherits<SymbolObject>() && !value.inherits<StringObject>())
        return JSValue::encode({});
    return JSValue::encode(uncheckedDowncast<JSWrapperObject>(value.asCell())->internalValue());
}

extern "C" bool Bun__JSValue__isArray(JSGlobalObject* globalObject, EncodedJSValue encodedValue)
{
    auto scope = DECLARE_THROW_SCOPE(globalObject->vm());
    bool result = JSC::isArray(globalObject, JSValue::decode(encodedValue));
    RETURN_IF_EXCEPTION(scope, false);
    return result;
}

extern "C" EncodedJSValue Bun__JSValue__objectPrototypeToString(JSGlobalObject* globalObject, EncodedJSValue encodedValue)
{
    auto scope = DECLARE_THROW_SCOPE(globalObject->vm());
    JSString* tag = JSC::objectPrototypeToString(globalObject, JSValue::decode(encodedValue));
    RETURN_IF_EXCEPTION(scope, {});
    return JSValue::encode(tag);
}

extern "C" bool Bun__CryptoKey__equals(WebCore::JSCryptoKey* a, WebCore::JSCryptoKey* b)
{
    return Bun::KeyObject::cryptoKeysEqual(a->wrapped(), b->wrapped());
}

extern "C" void Bun__JSValue__freeze(JSGlobalObject* globalObject, EncodedJSValue encodedValue)
{
    auto scope = DECLARE_THROW_SCOPE(globalObject->vm());
    JSC::objectConstructorFreeze(globalObject, asObject(JSValue::decode(encodedValue)));
    RETURN_IF_EXCEPTION(scope, void());
}

extern "C" void Bun__JSObject__defineNonConfigurable(JSGlobalObject* globalObject, EncodedJSValue encodedObject, const EncodedSlice* name, EncodedJSValue encodedValue)
{
    asObject(JSValue::decode(encodedObject))->putDirect(globalObject->vm(), Zig::toIdentifier(*name, globalObject), JSValue::decode(encodedValue), static_cast<unsigned>(PropertyAttribute::DontDelete));
}
