/// WebKit 84806acd06f6, Source/JavaScriptCore
///
/// runtime/CommonSlowPaths.cpp
/// Copyright (C) 2011-2021 Apple Inc. All rights reserved.
/// llint/LLIntSlowPaths.cpp
/// Copyright (C) 2011-2025 Apple Inc. All rights reserved.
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
/// What births, scopes and generators ask of the runtime, and their slow functions, after runtime/CommonSlowPaths.cpp and llint/LLIntSlowPaths.cpp (two-clause BSD). The lines under "Wanted" have
/// no header yet; each goes when its part has one.
#ifndef LOKMA_BIRTHS_FOR_CODE_H
#define LOKMA_BIRTHS_FOR_CODE_H
#include "Births.h"
#include "CommonSlowPaths.h"
#include "executable.h"
#include "watch.h"
#include "ScopeStructures.h"

/// What an instruction of a scope reads of the realm without a call. A member of JSContext; the driver defines `LLInt_realmScopeFieldsOffset` as its offset. `globalLexicalBindingEpoch` begins at 1:
/// 0 in the metadata means "a new `let` may have this name, look again".
typedef struct RealmScopeFields {
    uint32_t globalLexicalBindingEpoch;
    WatchpointSet *varInjectionWatchpointSet, *varReadOnlyWatchpointSet;
    JSObject *globalObject;
    JSSymbolTableObject *globalLexicalEnvironment;
} RealmScopeFields;
extern const uint32_t LLInt_realmScopeFieldsOffset;
LLINT_INLINE RealmScopeFields *JSGlobalObject_scopeFields(JSGlobalObject *ctx) { return (RealmScopeFields *)(void *)((char *)ctx + LLInt_realmScopeFieldsOffset); }

/// JSGenerator, JSAsyncGenerator, JSAsyncFunctionGenerator: behind the fields one word with the number of frame slots, then the slots. `slots` points at the first one.
LLINT_INLINE uint32_t JSGenerator_numberOfFrameSlots(const JSValue *slots) { return *(const uint32_t *)(const void *)(slots - 1); }

/// For the counters, in CodeBlock_finalizeUnconditionally, for each marked CodeBlock. The second one is a part of updateAllPredictions() and comes before the sweep: a profile holds its last list weakly and reads it here
/// for the last time. Without it the first collection leaves an address of a dead list behind.
void CodeBlock_reconcileLLIntBirthsAndScopesAtGCEnd(VM *vm, CodeBlock *codeBlock), CodeBlock_updateAllArrayAllocationProfilePredictions(CodeBlock *codeBlock);

/// Wanted.
/// The promises has the birth of a promise. The realm, the driver: its structures and the constructor.
#include "JSPromise.h"
Structure *JSGlobalObject_promiseStructure(JSGlobalObject *ctx), *JSGlobalObject_regExpStructure(JSGlobalObject *ctx);
JSObject *JSGlobalObject_promiseConstructor(JSGlobalObject *ctx);
/// The library.
JSObject *JSRegExpObject_create(VM *vm, Structure *structure, JSCell *regExp, bool areLegacyFeaturesEnabled);

#define FOR_EACH_SLOW_PATH_OF_BIRTHS(OP) \
    OP(llint_slow_path_new_object) OP(llint_slow_path_new_array) OP(llint_slow_path_new_array_with_size) OP(slow_path_new_array_buffer) OP(slow_path_new_array_with_spread) \
    OP(slow_path_new_array_with_species) OP(llint_slow_path_new_reg_exp) OP(slow_path_spread) OP(slow_path_create_rest) OP(slow_path_create_this) OP(slow_path_create_promise) \
    OP(slow_path_new_promise) OP(slow_path_create_generator) OP(slow_path_create_async_generator) OP(slow_path_new_async_function_generator) OP(llint_slow_path_create_direct_arguments) \
    OP(llint_slow_path_create_scoped_arguments) OP(llint_slow_path_create_cloned_arguments) OP(llint_slow_path_new_func) OP(llint_slow_path_new_generator_func) OP(llint_slow_path_new_async_func) \
    OP(llint_slow_path_new_async_generator_func) OP(llint_slow_path_new_func_exp) OP(llint_slow_path_new_generator_func_exp) OP(llint_slow_path_new_async_func_exp) \
    OP(llint_slow_path_new_async_generator_func_exp) OP(llint_slow_path_set_function_name)
#define FOR_EACH_SLOW_PATH_OF_SCOPES(OP) \
    OP(llint_slow_path_create_lexical_environment) OP(slow_path_push_with_scope) OP(slow_path_resolve_scope) OP(slow_path_resolve_scope_for_hoisting_func_decl_in_eval) \
    OP(llint_slow_path_get_from_scope) OP(llint_slow_path_put_to_scope) OP(slow_path_throw_strict_mode_readonly_property_write_error) OP(llint_slow_path_save_generator_locals) \
    OP(llint_slow_path_restore_generator_locals) OP(llint_slow_path_write_barrier)
#define LOKMA_SLOW_PATH(name) SlowPathFunction name;
FOR_EACH_SLOW_PATH_OF_BIRTHS(LOKMA_SLOW_PATH)
FOR_EACH_SLOW_PATH_OF_SCOPES(LOKMA_SLOW_PATH)
#undef LOKMA_SLOW_PATH
#endif
