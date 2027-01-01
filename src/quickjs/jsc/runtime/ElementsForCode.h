/// WebKit 84806acd06f6, Source/JavaScriptCore
///
/// runtime/CommonSlowPaths.h
/// Copyright (C) 2011-2021 Apple Inc. All rights reserved.
/// runtime/CommonSlowPaths.cpp
/// Copyright (C) 2011-2021 Apple Inc. All rights reserved.
/// llint/LLIntSlowPaths.cpp
/// Copyright (C) 2011-2025 Apple Inc. All rights reserved.
/// runtime/DefinePropertyAttributes.h
/// Copyright (C) 2016-2019 Apple Inc. All rights reserved.
///
/// Redistribution and use in source and binary forms, with or without
/// modification, are permitted provided that the following conditions
/// are met:
/// 1. Redistributions of source code must retain the above copyright
///    notice, this list of conditions and the following disclaimer.
/// 2. Redistributions in binary form must reproduce the above copyright
///    notice, this list of conditions and the following disclaimer in the
///    documentation and/or other materials provided with the distribution.
///
/// THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
/// EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
/// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
/// PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
/// CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
/// EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
/// PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
/// PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
/// OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
/// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
/// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
///
/// runtime/CommonSlowPathsInlines.h
/// Copyright (C) 2020 Apple Inc. All rights reserved.
///
/// Redistribution and use in source and binary forms, with or without
/// modification, are permitted provided that the following conditions
/// are met:
/// 1. Redistributions of source code must retain the above copyright
///    notice, this list of conditions and the following disclaimer.
/// 2. Redistributions in binary form must reproduce the above copyright
///    notice, this list of conditions and the following disclaimer in the
///    documentation and/or other materials provided with the distribution.
///
/// THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
/// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
/// THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
/// PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
/// BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
/// CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
/// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
/// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
/// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
/// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
/// THE POSSIBILITY OF SUCH DAMAGE.
///
/// Elements by a value, and the names of `for (name in object)`, for the interpreter, Baseline and the operations. After runtime/CommonSlowPaths.h, CommonSlowPathsInlines.h, CommonSlowPaths.cpp,
/// llint/LLIntSlowPaths.cpp and runtime/DefinePropertyAttributes.h (two-clause BSD). JSObject.*, JSArray.* and JSCJSValue.h (LGPL) were not read: the quick ways into an object are written from
/// what the fast ways of the interpreter do.
///
/// ValueException, false or -1: ask VM.exception.
#ifndef LOKMA_ELEMENTS_FOR_CODE_H
#define LOKMA_ELEMENTS_FOR_CODE_H
#include "SlowPathsOfElements.h"
#include "PropertiesForCode.h"
#include "JSPropertyNameEnumerator.h"
#include "JSArrayBufferView.h"

/// A number that is an index: 0 to 2^32 - 2, also as a double. A text is none, whatever its letters are.
static inline bool JSValue_tryGetAsUint32Index(JSValue v, uint32_t *index)
{
    if (JSValue_isInt32(v)) {
        *index = (uint32_t)JSValue_asInt32(v);
        return JSValue_asInt32(v) >= 0;
    }
    if (!JSValue_isDouble(v))
        return false;
    double d = JSValue_asDouble(v);
    if (!(d >= 0 && d <= MAX_ARRAY_INDEX))
        return false;
    *index = (uint32_t)d;
    return *index == d;
}
/// The name of a value, with a count for the caller; it may run a script. 0: it threw.
JSAtom JSValue_toPropertyKey(JSGlobalObject *ctx, JSValue v);

/// The element if the object has it in its vector and nobody has to be asked, else ValueEmpty; ValueException: no memory for a big number. A typed array beyond 2^31 - 1 elements is told to `profile`.
JSValue JSObject_tryGetIndexQuickly(JSGlobalObject *ctx, JSObject *o, uint32_t index, ArrayProfile *profile);
/// The write that needs neither a new kind nor a new vector. A hole that it fills is told to `profile`.
bool JSObject_trySetIndexQuickly(VM *vm, JSObject *o, uint32_t index, JSValue value, ArrayProfile *profile);

/// base[subscript] in all its forms. `profile` may be NULL.
JSValue getByVal(JSGlobalObject *ctx, JSValue base, JSValue subscript, ArrayProfile *profile);
JSValue getByValWithThis(JSGlobalObject *ctx, JSValue base, JSValue subscript, JSValue thisValue);
void putByVal(JSGlobalObject *ctx, JSValue base, JSValue subscript, JSValue value, bool isStrictMode, ArrayProfile *profile);
void putByValWithThis(JSGlobalObject *ctx, JSValue base, JSValue subscript, JSValue thisValue, JSValue value, bool isStrictMode);
/// Of a literal or a field of a class: makes or replaces, and asks no prototype.
void directPutByVal(JSGlobalObject *ctx, JSObject *base, JSValue subscript, JSValue value, bool isStrictMode);
bool deleteByVal(JSGlobalObject *ctx, JSValue base, JSValue subscript, bool isStrictMode);
bool opInByVal(JSGlobalObject *ctx, JSValue base, JSValue property, ArrayProfile *profile);

/// Inside of `for (name in base)`: `index` and `mode` are those that enumerator_next has left.
JSValue opEnumeratorGetByVal(JSGlobalObject *ctx, JSValue base, JSValue propertyName, uint32_t index, uint32_t mode, const JSPropertyNameEnumerator *enumerator, ArrayProfile *profile, uint8_t *enumeratorMetadata);
void opEnumeratorPutByVal(JSGlobalObject *ctx, JSValue base, JSValue propertyName, JSValue value, bool isStrictMode, uint32_t index, uint32_t mode, const JSPropertyNameEnumerator *enumerator,
    ArrayProfile *profile, uint8_t *enumeratorMetadata);
bool opEnumeratorInByVal(JSGlobalObject *ctx, JSValue base, JSValue propertyName, uint32_t index, uint32_t mode, const JSPropertyNameEnumerator *enumerator, ArrayProfile *profile);
bool opEnumeratorHasOwnProperty(JSGlobalObject *ctx, JSValue base, JSValue propertyName, uint32_t index, uint32_t mode, const JSPropertyNameEnumerator *enumerator);

/// DefinePropertyAttributes: two bits each for configurable, enumerable, writable (0 no, 1 yes, 2 not named), then one bit each for value, get, set.
PropertyDescriptor PropertyDescriptor_fromAttributes(JSValue value, JSValue getter, JSValue setter, uint32_t definePropertyAttributes);
#endif
