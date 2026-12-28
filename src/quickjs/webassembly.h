#ifndef LOKMA_WEBASSEMBLY_H
#define LOKMA_WEBASSEMBLY_H

#include "lokma.h"

/// What the rest of Lokma asks about the engine's WebAssembly. The questions about memory are answered in
/// `webassembly_memory.h`. Everything that would keep its code in an executable is in `glue/webassembly.c`, which only a
/// realm that reads `WebAssembly` reaches, so that `--sealed` can leave it out of a program that never names it.

/// `Bun__WebAssembly__object` of src/runtime/webcore/web_assembly.rs: asks whether the executable has WebAssembly and
/// gives the object of the realm of `ctx`.
LkValue Bun__WebAssembly__object(JSContext *ctx);
/// Its second half, which makes the object. Behind the check of `--trim`.
LkValue lk_web_assembly_create(JSContext *ctx);
/// Whether `BUN_JSC_useWasm=0` was given.
bool lk_wasm_is_off(void);

#endif
