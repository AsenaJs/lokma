/// Null accessors follow WebKit 84806acd06f6, Source/JavaScriptCore/runtime. See ../borders/LICENSE-JavaScriptCore.md, Text 1 (BSD-2-Clause).
/// NullGetterFunction.h: Copyright (C) 2014-2021 Apple Inc. All rights reserved.
/// NullGetterFunction.cpp: Copyright (C) 2014 Apple Inc. All rights reserved.
/// NullSetterFunction.h: Copyright (C) 2015-2021 Apple Inc. All rights reserved.
/// NullSetterFunction.cpp: Copyright (C) 2015-2022 Apple Inc. All rights reserved.
/// Realm initialization follows the behavior of JSGlobalObject.cpp (BSD-3-Clause, Text 2). The call and construct fields follow the calling thunks.
/// The LGPL InternalFunction sources were not read.
///
/// Nothing else is a cell of InternalFunctionType here: a constructor in C is a JSFunction with a NativeExecutable. So the type of a half tells whether it is one of these. No script ever sees them, and they
/// have neither `length` nor `name`.
#ifndef LOKMA_INTERNAL_FUNCTION_H
#define LOKMA_INTERNAL_FUNCTION_H
#include "frame.h"
#include "layout.h"

typedef struct InternalFunction { JSObject object; NativeFunction *functionForCall, *functionForConstruct; } InternalFunction;
void InternalFunction_visitChildren(JSCell *cell, SlotVisitor *v);

/// Fields of the realm (RealmIntrinsics), as nullGetterFunction, nullSetterFunction and nullSetterStrictFunction in JavaScriptCore. A pair never holds the strict one: compiled strict code puts it in the
/// place of any half of NullSetterFunctionType, so that the error comes out of its own realm.
typedef struct RealmNullFunctions { InternalFunction *getter, *setter, *setterStrict; } RealmNullFunctions;
/// All three, made at the first call: the first accessor of the realm, which lies behind Function.prototype, or the end of its birth.
const RealmNullFunctions *JSGlobalObject_nullFunctions(JSGlobalObject *ctx);
/// For compiled code: where a realm has its nullSetterStrictFunction.
extern const uint32_t JSGlobalObject_offsetOfNullSetterStrictFunction;

/// "Is there a getter?" NULL is no half of a pair of the engine. It counts as none as long as tests of other parts make pairs of their own with it.
static inline bool GetterSetter_isGetterNull(const GetterSetter *pair) { return !pair->getter || pair->getter->cell.type == InternalFunctionType; }
static inline bool GetterSetter_isSetterNull(const GetterSetter *pair) { return !pair->setter || pair->setter->cell.type == NullSetterFunctionType; }
/// What a script sees of a half: the function or undefined.
static inline JSValue GetterSetter_getterOrUndefined(const GetterSetter *pair) { return GetterSetter_isGetterNull(pair) ? ValueUndefined : JSValue_fromCell(pair->getter); }
static inline JSValue GetterSetter_setterOrUndefined(const GetterSetter *pair) { return GetterSetter_isSetterNull(pair) ? ValueUndefined : JSValue_fromCell(pair->setter); }
#endif
