#pragma once

#include "root.h"

#include "ZigGlobalObject.h"
#include "ErrorCode.h"
#include "BufferEncodingType.h"
#include "JavaScriptCore/JSCJSValue.h"
#include "JavaScriptCore/JSString.h"
#include <cmath>
#include <span>

extern "C" {
JSC::EncodedJSValue Bun__V__validateInteger(JSC::JSGlobalObject*, JSC::EncodedJSValue value, const char* literal, JSC::EncodedJSValue name, JSC::EncodedJSValue min, JSC::EncodedJSValue max);
JSC::EncodedJSValue Bun__V__validateNumber(JSC::JSGlobalObject*, JSC::EncodedJSValue value, const char* literal, JSC::EncodedJSValue name, JSC::EncodedJSValue min, JSC::EncodedJSValue max);
JSC::EncodedJSValue Bun__V__validateInt32(JSC::JSGlobalObject*, JSC::EncodedJSValue value, const char* literal, JSC::EncodedJSValue name, JSC::EncodedJSValue min, JSC::EncodedJSValue max);
JSC::EncodedJSValue Bun__V__validateUint32(JSC::JSGlobalObject*, JSC::EncodedJSValue value, const char* literal, JSC::EncodedJSValue name, JSC::EncodedJSValue positive);
JSC::EncodedJSValue Bun__V__validateString(JSC::JSGlobalObject*, JSC::EncodedJSValue value, const char* literal, JSC::EncodedJSValue name);
JSC::EncodedJSValue Bun__V__validateFunction(JSC::JSGlobalObject*, JSC::EncodedJSValue value, const char* literal, JSC::EncodedJSValue name);
JSC::EncodedJSValue Bun__V__validateBoolean(JSC::JSGlobalObject*, JSC::EncodedJSValue value, const char* literal, JSC::EncodedJSValue name);
JSC::EncodedJSValue Bun__V__validateObject(JSC::JSGlobalObject*, JSC::EncodedJSValue value, const char* literal, JSC::EncodedJSValue name);
JSC::EncodedJSValue Bun__V__validateArray(JSC::JSGlobalObject*, JSC::EncodedJSValue value, const char* literal, JSC::EncodedJSValue name);
JSC::EncodedJSValue Bun__V__validateOneOf(JSC::JSGlobalObject*, JSC::EncodedJSValue value, const char* literal, const int32_t* oneOf, size_t count);
}

namespace Bun {

/// The checks that C++ shares with `src/js`. Their bodies are Rust: src/jsc/node_validators.rs.
namespace V {

/// What a message calls the argument.
struct Name {
    Name(ASCIILiteral ascii)
        : literal(ascii.characters())
        , value(JSC::JSValue::encode(JSC::JSValue()))
    {
    }
    Name(JSC::JSValue name)
        : literal(nullptr)
        , value(JSC::JSValue::encode(name))
    {
    }
    Name(JSC::JSString* name)
        : Name(JSC::JSValue(name))
    {
    }

    const char* literal;
    JSC::EncodedJSValue value;
};

template<typename T> JSC::EncodedJSValue validateInteger(JSC::ThrowScope& scope, JSC::JSGlobalObject* globalObject, JSC::JSValue value, Name name, JSC::JSValue min, JSC::JSValue max, T* out)
{
    auto result = Bun__V__validateInteger(globalObject, JSC::JSValue::encode(value), name.literal, name.value, JSC::JSValue::encode(min), JSC::JSValue::encode(max));
    RETURN_IF_EXCEPTION(scope, {});
    *out = value.asNumber();
    return result;
}

inline JSC::EncodedJSValue validateNumber(JSC::ThrowScope& scope, JSC::JSGlobalObject* globalObject, JSC::JSValue value, Name name, JSC::JSValue min, JSC::JSValue max)
{
    auto result = Bun__V__validateNumber(globalObject, JSC::JSValue::encode(value), name.literal, name.value, JSC::JSValue::encode(min), JSC::JSValue::encode(max));
    RETURN_IF_EXCEPTION(scope, {});
    return result;
}

inline JSC::EncodedJSValue validateInt32(JSC::ThrowScope& scope, JSC::JSGlobalObject* globalObject, JSC::JSValue value, Name name, JSC::JSValue min, JSC::JSValue max, int32_t* out = nullptr)
{
    auto result = Bun__V__validateInt32(globalObject, JSC::JSValue::encode(value), name.literal, name.value, JSC::JSValue::encode(min), JSC::JSValue::encode(max));
    RETURN_IF_EXCEPTION(scope, {});
    if (out)
        *out = static_cast<int32_t>(std::round(value.asNumber()));
    return result;
}

inline JSC::EncodedJSValue validateUint32(JSC::ThrowScope& scope, JSC::JSGlobalObject* globalObject, JSC::JSValue value, Name name, JSC::JSValue positive, uint32_t* out = nullptr)
{
    auto result = Bun__V__validateUint32(globalObject, JSC::JSValue::encode(value), name.literal, name.value, JSC::JSValue::encode(positive));
    RETURN_IF_EXCEPTION(scope, {});
    if (out)
        *out = static_cast<uint32_t>(std::round(value.asNumber()));
    return result;
}

inline JSC::EncodedJSValue validateString(JSC::ThrowScope& scope, JSC::JSGlobalObject* globalObject, JSC::JSValue value, Name name)
{
    auto result = Bun__V__validateString(globalObject, JSC::JSValue::encode(value), name.literal, name.value);
    RETURN_IF_EXCEPTION(scope, {});
    return result;
}

inline JSC::EncodedJSValue validateFunction(JSC::ThrowScope& scope, JSC::JSGlobalObject* globalObject, JSC::JSValue value, Name name)
{
    auto result = Bun__V__validateFunction(globalObject, JSC::JSValue::encode(value), name.literal, name.value);
    RETURN_IF_EXCEPTION(scope, {});
    return result;
}

inline JSC::EncodedJSValue validateBoolean(JSC::ThrowScope& scope, JSC::JSGlobalObject* globalObject, JSC::JSValue value, Name name)
{
    auto result = Bun__V__validateBoolean(globalObject, JSC::JSValue::encode(value), name.literal, name.value);
    RETURN_IF_EXCEPTION(scope, {});
    return result;
}

inline JSC::EncodedJSValue validateObject(JSC::ThrowScope& scope, JSC::JSGlobalObject* globalObject, JSC::JSValue value, Name name)
{
    auto result = Bun__V__validateObject(globalObject, JSC::JSValue::encode(value), name.literal, name.value);
    RETURN_IF_EXCEPTION(scope, {});
    return result;
}

/// An array. There is no minimum length here.
inline JSC::EncodedJSValue validateArray(JSC::ThrowScope& scope, JSC::JSGlobalObject* globalObject, JSC::JSValue value, Name name)
{
    auto result = Bun__V__validateArray(globalObject, JSC::JSValue::encode(value), name.literal, name.value);
    RETURN_IF_EXCEPTION(scope, {});
    return result;
}

inline JSC::EncodedJSValue validateOneOf(JSC::ThrowScope& scope, JSC::JSGlobalObject* globalObject, ASCIILiteral name, JSC::JSValue value, std::span<const int32_t> oneOf, int32_t* out = nullptr)
{
    auto result = Bun__V__validateOneOf(globalObject, JSC::JSValue::encode(value), name.characters(), oneOf.data(), oneOf.size());
    RETURN_IF_EXCEPTION(scope, {});
    if (out)
        *out = static_cast<int32_t>(value.asNumber());
    return result;
}

}

}
