#pragma once

#include "_NativeModule.h"

extern "C" JSC::EncodedJSValue Bun__NativeModule__constants(JSC::JSGlobalObject*);

namespace Zig {

DEFINE_NATIVE_MODULE(NodeConstants)
{
    auto* globalObject = static_cast<Zig::GlobalObject*>(lexicalGlobalObject);
    appendNativeModuleObject(globalObject, Bun__NativeModule__constants, &globalObject->nativeModuleDefaultObject(NativeModuleDefaultSlot::NodeConstants), exportNames, exportValues);
}

} // namespace Zig
