#include "../lokma.h"

LkValue Bun__diagnosticsHook(JSContext *ctx, uint8_t which);

#define DIAGNOSTICS_PRINTED_LIMIT 255

/// The order of `Inspector::MessageType`, as in vm.c.
enum {
    DIAGNOSTICS_MESSAGE_LOG,
    DIAGNOSTICS_MESSAGE_DIR,
    DIAGNOSTICS_MESSAGE_DIR_XML,
    DIAGNOSTICS_MESSAGE_TABLE,
    DIAGNOSTICS_MESSAGE_TRACE,
    DIAGNOSTICS_MESSAGE_START_GROUP,
    DIAGNOSTICS_MESSAGE_START_GROUP_COLLAPSED,
    DIAGNOSTICS_MESSAGE_ASSERT = 9,
};

/// The order of `Inspector::MessageLevel`, as in vm.c.
enum { DIAGNOSTICS_LEVEL_LOG, DIAGNOSTICS_LEVEL_WARNING, DIAGNOSTICS_LEVEL_ERROR, DIAGNOSTICS_LEVEL_DEBUG, DIAGNOSTICS_LEVEL_INFO };

/// The first members of `DiagnosticsHook` in src/jsc/diagnostics_channel.rs, by the level.
static const uint8_t diagnostics_hook_of_level[] = {
    [DIAGNOSTICS_LEVEL_LOG] = 0,
    [DIAGNOSTICS_LEVEL_INFO] = 1,
    [DIAGNOSTICS_LEVEL_DEBUG] = 2,
    [DIAGNOSTICS_LEVEL_WARNING] = 3,
    [DIAGNOSTICS_LEVEL_ERROR] = 4,
};

static JSValue diagnostics_array(JSContext *ctx, const LkValue *values, size_t count)
{
    JSValue array = JS_NewArray(ctx);
    for (size_t i = 0; i < count && !JS_IsException(array); i++) {
        if (JS_DefinePropertyValueUint32(ctx, array, i, lk_dup(values[i]), JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, array);
            return JS_EXCEPTION;
        }
    }
    return array;
}

/// Tells the subscribers of `node:diagnostics_channel` about a call of the console. Five methods publish, the others that
/// are heard call one of the five. True if a subscriber changed the arguments: `printed` has what to print then, and
/// `type` how.
bool publishConsoleCall(JSContext *ctx, uint32_t *type, uint32_t level, const LkValue *values, size_t count, LkValue *printed, size_t *printed_count)
{
    uint32_t published_type = DIAGNOSTICS_MESSAGE_LOG;
    uint32_t published_level = level;
    const char *method = NULL;
    switch (*type) {
    case DIAGNOSTICS_MESSAGE_START_GROUP:
    case DIAGNOSTICS_MESSAGE_START_GROUP_COLLAPSED:
        if (!count)
            return false;
        published_type = *type;
        break;
    case DIAGNOSTICS_MESSAGE_LOG:
    case DIAGNOSTICS_MESSAGE_DIR_XML:
        published_type = *type;
        break;
    case DIAGNOSTICS_MESSAGE_TABLE:
        if (!count || JS_IsObject(lk_decode(values[0])))
            return false;
        count = 1;
        method = "table";
        break;
    case DIAGNOSTICS_MESSAGE_ASSERT:
        published_level = DIAGNOSTICS_LEVEL_WARNING;
        method = "assert";
        break;
    case DIAGNOSTICS_MESSAGE_TRACE:
        published_level = DIAGNOSTICS_LEVEL_ERROR;
        method = "trace";
        break;
    default:
        return false;
    }

    LkValue hook = Bun__diagnosticsHook(ctx, diagnostics_hook_of_level[published_level]);
    if (hook == LK_EMPTY)
        return false;

    JSValue array = diagnostics_array(ctx, values, count);
    if (JS_IsException(array))
        return false;
    JSValue name = method ? JS_NewString(ctx, method) : JS_UNDEFINED;
    if (JS_IsException(name)) {
        JS_FreeValue(ctx, array);
        return false;
    }
    JSStackFrame *frame = ctx->rt->current_stack_frame;
    JSValueConst arguments[] = { array, name, frame ? frame->cur_func : JS_UNDEFINED };
    JSValue changed = JS_Call(ctx, lk_decode(hook), JS_UNDEFINED, *type == DIAGNOSTICS_MESSAGE_TRACE ? 3 : 2, arguments);
    JS_FreeValue(ctx, name);
    JS_FreeValue(ctx, array);
    if (JS_IsException(changed) || JS_IsUndefined(changed))
        return false;

    size_t taken = 0;
    for (; taken < DIAGNOSTICS_PRINTED_LIMIT; taken++) {
        int64_t length;
        JSValue value = JS_EXCEPTION;
        if (JS_GetLength(ctx, changed, &length) == 0) {
            if ((int64_t)taken >= length)
                break;
            value = JS_GetPropertyUint32(ctx, changed, taken);
        }
        if (JS_IsException(value)) {
            JS_FreeValue(ctx, changed);
            return false;
        }
        printed[taken] = lk_own(ctx, value);
    }
    JS_FreeValue(ctx, changed);
    if (!taken && (count || method))
        printed[taken++] = lk_own(ctx, JS_NewString(ctx, ""));
    *printed_count = taken;
    *type = published_type;
    return true;
}
