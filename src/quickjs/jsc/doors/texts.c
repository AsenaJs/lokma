/// Of the library, in the unit of the engine behind the shared half: what core/errors.c does with the runtime of today.
#include "JSGlobalObject.h"

/// Steps of a pass over long letters, counted where no error can be given: the next place that asks the host does it sooner, in every realm.
static no_inline void js_count_steps_done(JSRuntime *rt, size_t steps)
{
    struct list_head *each;
    steps += rt->steps_done;
    if (steps < JS_INTERRUPT_COUNTER_INIT) {
        rt->steps_done = steps;
        return;
    }
    rt->steps_done = 0;
    list_for_each(each, &rt->context_list) {
        JSContext *ctx = list_entry(each, JSContext, link);
        ctx->interrupt_counter = min_int(ctx->interrupt_counter, JS_INTERRUPT_STEPS);
    }
}

/// What JS_ThrowOutOfMemory() makes, or null. A lack of memory that a script has made itself, with the same message, counts too, as on today's core.
static bool js_is_out_of_memory_error(JSValueConst val)
{
    static const char text[] = "Out of memory";
    JSPlace place;
    if (JS_IsNull(val))
        return true;
    if (!JS_IsError(val))
        return false;
    JSObject *error = JS_VALUE_GET_OBJ(val);
    if (!js_find_own(JSCell_structure(&error->cell)->realm, error, JS_ATOM_message, &place) || (place.attributes & JS_PROP_TMASK))
        return false;
    JSValue message = js_place_get(error, place);
    if (!js_is_flat_text(message))
        return false;
    JSLetters l = js_plain_letters(JS_VALUE_GET_STRING(message));
    return !l.is_wide && l.length == sizeof text - 1 && !memcmp(l.data, text, sizeof text - 1);
}
