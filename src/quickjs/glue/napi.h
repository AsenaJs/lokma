#ifndef LOKMA_NAPI_H
#define LOKMA_NAPI_H

#ifndef NAPI_VERSION
#define NAPI_VERSION 10
#endif

#include "../lokma.h"
#include "../../runtime/napi/node_api.h"

/// What tells when an object is gone: a record that the engine takes out of `record` when the target dies, and a
/// notice whose native part is run once the collection is over. It calls `collected`, which may free the watch.
typedef struct NapiWatch {
    JSMapState map;
    JSMapRecord *record;
    LkInstance *notice;
    void (*collected)(struct NapiWatch *watch);
} NapiWatch;

/// An exception that was set aside. `napi_unstash` puts it back.
typedef struct NapiStash {
    JSContext *ctx;
    JSValue exception;
    bool is_held;
} NapiStash;

/// In `nm_flags` of a queued module: `nm_priv` is a `node::node_module`, which `lk_v8_run_module` runs.
#define NAPI_MODULE_OF_V8 0x40000000u

static void napi_watch_start(JSContext *ctx, NapiWatch *watch, JSValueConst target, void (*collected)(NapiWatch *watch));
static void napi_watch_stop(LkRuntime *runtime, NapiWatch *watch);
static bool napi_watch_is_alive(const JSRuntime *rt, const NapiWatch *watch);
static NapiStash napi_stash(JSContext *ctx);
static void napi_unstash(NapiStash *stash);
static JSValue napi_external_new(JSContext *ctx, napi_env env, void *data, napi_finalize callback, void *hint);
static JSValue napi_array_buffer(JSContext *ctx, size_t length, JSClassID class_id, uint8_t **data);
static JSArrayBuffer *napi_array_buffer_of(JSValueConst value);
static JSValue napi_new_error(JSContext *ctx, JSErrorEnum type, JSValue message);
static void napi_put(JSContext *ctx, JSValueConst object, JSAtom key, JSValueConst value);

bool lk_napi_external_value(LkValue value, void **pointer);
/// The environment that the V8 interface uses for its hooks. Without `ctx` it is in the realm of the addon that was
/// loaded first, null if there is none.
napi_env lk_napi_env_for_v8(JSContext *ctx);

/// Where the handles of V8 stand, for a scope or a callback of Node-API that opens, and back to it when it closes.
size_t lk_v8_open(LkRuntime *runtime);
void lk_v8_close(LkRuntime *runtime, size_t mark);
/// Runs the entry of a module that registered itself with `node_module_register`. False with an exception pending.
bool lk_v8_run_module(JSContext *ctx, const void *module, JSValueConst object);

#endif
