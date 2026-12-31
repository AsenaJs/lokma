/// Four functions of core/errors.c that the parser calls, on the new core. The unit of the engine includes this file behind the shared half.
#include "VMTraps.h"

static bool js_ran_out_of_memory(JSContext *ctx) { return JS_HasException(ctx) && js_is_out_of_memory_error(js_exception_get(ctx->rt)); }
