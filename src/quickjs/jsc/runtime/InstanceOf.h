/// `value instanceof constructor` in its steps, for the interpreter, Baseline and the operations. After InstanceofOperator and OrdinaryHasInstance of the standard and the sentences of
/// runtime/ExceptionHelpers.h (three-clause BSD); JSObject.* (LGPL) was not read.
#ifndef LOKMA_INSTANCE_OF_H
#define LOKMA_INSTANCE_OF_H
#include "layout.h"

/// JSObject::defaultHasInstance: is `prototype` one of the prototypes of `value`? A `value` that is no object is asked first and never throws. 1, 0, or -1 after an exception.
int defaultHasInstance(JSGlobalObject *ctx, JSValue value, JSValue prototype);
/// JSObject::hasInstance: `hasInstance` is what constructor[Symbol.hasInstance] gave. 1, 0, or -1 after an exception.
int JSObject_hasInstance(JSGlobalObject *ctx, JSObject *constructor, JSValue value, JSValue hasInstance);
#endif
