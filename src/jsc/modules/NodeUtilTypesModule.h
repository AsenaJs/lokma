#pragma once

#include "_NativeModule.h"
#include "GeneratedNodeUtilTypes.h"

extern "C" JSC::EncodedJSValue Bun__NativeModule__utilTypes(JSC::JSGlobalObject*);

namespace Zig {

DEFINE_NATIVE_MODULE(NodeUtilTypes)
{
    auto* globalObject = static_cast<Zig::GlobalObject*>(lexicalGlobalObject);
    appendNativeModuleObject(globalObject, Bun__NativeModule__utilTypes, &globalObject->nativeModuleDefaultObject(NativeModuleDefaultSlot::NodeUtilTypes), exportNames, exportValues);
}

} // namespace Zig
