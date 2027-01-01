/// Doors of the realm that the stubs of a Proxy need.
#ifndef LOKMA_INLINE_CACHE_COMPILER_WANTED_H
#define LOKMA_INLINE_CACHE_COMPILER_WANTED_H
#include "layout.h"
/// JSGlobalObject::performProxyObject{Has,Get,SetStrict,SetSloppy}Function and those with ByVal in the name: functions in JavaScript that call the trap. The realm keeps them alive.
typedef enum PerformProxyObject { PerformProxyObject_Has, PerformProxyObject_Get, PerformProxyObject_SetStrict, PerformProxyObject_SetSloppy } PerformProxyObject;
JSObject *JSGlobalObject_performProxyObjectFunction(JSGlobalObject *ctx, PerformProxyObject what, bool isByVal);
#endif
