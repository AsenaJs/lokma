
/// `String.prototype.localeCompare` with the arguments of ECMA-402, on the collators of `src/icu/bun_collation.rs`. English has
/// CLDR's root collation, which is built in. Every other language is opened by `src/icu/lokma/collation.rs`.

#include "intl_options.h"
#include <stdatomic.h>

LkValue Lokma__throwForPart(JSContext *ctx, const char *part, const char *keep);

/// The bits of `settings`, as `bun_collation.rs` has them.
enum {
    COLLATION_PRIMARY = 1,
    COLLATION_SECONDARY = 2,
    COLLATION_CASE_LEVEL = 4,
    COLLATION_NUMERIC = 8,
    COLLATION_UPPER_FIRST = 0x10,
    COLLATION_LOWER_FIRST = 0x20,
    COLLATION_IGNORES_PUNCTUATION = 0x40,
    COLLATION_SEARCH = 0x100,
    /// From this bit on it is the number of the locale, or 0 for the root collation.
    COLLATION_LOCALE = 9,
};

int32_t Bun__collatorCompareUTF8(uint32_t settings, const uint8_t *a, size_t a_length, const uint8_t *b, size_t b_length);
int32_t Bun__collatorCompareUTF16(uint32_t settings, const uint16_t *a, size_t a_length, const uint16_t *b, size_t b_length);

/// What `CollatorRequest` in `src/jsc/intl_format.rs` is, field by field. -1 is "not said".
typedef struct CollationRequest {
    const uint8_t *tags;
    size_t length;
    const char *collation;
    bool is_search;
    int8_t is_numeric;
    /// 0 for "false", 1 for "lower", 2 for "upper".
    int8_t case_first;
} CollationRequest;

/// What `lokma::collation::Resolved` is, field by field.
typedef struct CollationResolved {
    uint32_t locale;
    bool is_numeric;
    int8_t case_first;
    bool ignores_punctuation;
} CollationResolved;

bool Bun__intlResolveCollator(const CollationRequest *request, CollationResolved *out);

/// Set in the number of a locale that has the root collation.
#define COLLATION_IS_ROOT (1u << 31)

/// A collator: the bits of its settings, and the number of its locale for `resolvedOptions`.
typedef struct Collation {
    uint32_t settings;
    uint32_t locale;
} Collation;

/// `new Intl.Collator(locales, options)`: the options are read in the order of the standard.
static bool collation_read(JSContext *ctx, JSValueConst locales, JSValueConst options_value, Collation *out)
{
    static const char *const usages[] = { "sort", "search" };
    static const char *const matchers[] = { "lookup", "best fit" };
    static const char *const case_firsts[] = { "upper", "lower", "false" };
    static const char *const sensitivities[] = { "base", "accent", "case", "variant" };
    static const int8_t case_first_numbers[] = { 2, 1, 0 };
    static const uint32_t sensitivity_settings[] = { COLLATION_PRIMARY, COLLATION_SECONDARY, COLLATION_PRIMARY | COLLATION_CASE_LEVEL, 0 };

    *out = (Collation){ 0 };
    bool is_english = intl_options_has_english_default();
    if (JS_IsUndefined(locales) && JS_IsUndefined(options_value) && is_english)
        return true;
    int usage = -1, numeric = -1, case_first = -1, sensitivity = -1, ignores_punctuation = -1;
    char requested[24] = "";
    IntlOptionsTags list = { 0 };
    js_dbuf_init(ctx, &list.tags);
    bool is_read = intl_options_read_locales(ctx, locales, intl_options_keep_tag, &list);
    if (is_read && !JS_IsUndefined(options_value)) {
        JSValue options = JS_ToObject(ctx, options_value);
        is_read = false;
        const char *collation = NULL;
        do {
            if (JS_IsException(options))
                break;
            usage = intl_options_choice(ctx, options, "usage", usages, countof(usages), "usage must be either \"sort\" or \"search\"");
            if (usage == -2)
                break;
            if (intl_options_choice(ctx, options, "localeMatcher", matchers, countof(matchers), "localeMatcher must be either \"lookup\" or \"best fit\"") == -2)
                break;
            size_t length;
            int found = intl_options_text(ctx, options, "collation", &collation, &length);
            if (found < 0)
                break;
            if (found) {
                if (!intl_options_is_type(collation, length)) {
                    JS_ThrowRangeError(ctx, "collation is not a well-formed collation value");
                    break;
                }
                if (length < sizeof(requested))
                    strcpy(requested, collation);
            }
            numeric = intl_options_boolean(ctx, options, "numeric");
            if (numeric == -2)
                break;
            case_first = intl_options_choice(ctx, options, "caseFirst", case_firsts, countof(case_firsts), "caseFirst must be either \"upper\", \"lower\", or \"false\"");
            if (case_first == -2)
                break;
            sensitivity = intl_options_choice(ctx, options, "sensitivity", sensitivities, countof(sensitivities), "sensitivity must be either \"base\", \"accent\", \"case\", or \"variant\"");
            if (sensitivity == -2)
                break;
            ignores_punctuation = intl_options_boolean(ctx, options, "ignorePunctuation");
            is_read = ignores_punctuation != -2;
        } while (0);
        JS_FreeCString(ctx, collation);
        JS_FreeValue(ctx, options);
    }
    if (is_read && dbuf_error(&list.tags)) {
        JS_ThrowOutOfMemory(ctx);
        is_read = false;
    }
    CollationResolved resolved = {
        .locale = COLLATION_IS_ROOT,
        .is_numeric = numeric > 0,
        .case_first = case_first < 0 ? 0 : case_first_numbers[case_first],
    };
    if (is_read && (list.tags.size || *requested || !is_english)) {
        CollationRequest request = {
            .tags = list.tags.buf,
            .length = list.tags.size,
            .collation = requested,
            .is_search = usage == 1,
            .is_numeric = numeric,
            .case_first = case_first < 0 ? -1 : case_first_numbers[case_first],
        };
        is_read = Bun__intlResolveCollator(&request, &resolved);
        if (!is_read && !intl_options_throw_left_out(ctx))
            JS_ThrowTypeError(ctx, "failed to open the collator of this locale");
    }
    dbuf_free(&list.tags);
    if (!is_read)
        return false;
    out->locale = resolved.locale;
    out->settings = (usage == 1 ? COLLATION_SEARCH : 0) | (sensitivity >= 0 ? sensitivity_settings[sensitivity] : 0)
        | (resolved.is_numeric ? COLLATION_NUMERIC : 0)
        | (resolved.case_first == 2 ? COLLATION_UPPER_FIRST : resolved.case_first == 1 ? COLLATION_LOWER_FIRST : 0)
        | ((ignores_punctuation >= 0 ? ignores_punctuation : resolved.ignores_punctuation) ? COLLATION_IGNORES_PUNCTUATION : 0);
    if (!(resolved.locale & COLLATION_IS_ROOT))
        out->settings |= resolved.locale << COLLATION_LOCALE;
    return true;
}

static bool collation_is_ascii(JSString *text)
{
    if (js_text_is_wide(text))
        return false;
    uint8_t bits = 0;
    for (uint32_t i = 0; i < js_text_length(text); i++)
        bits |= str8(text)[i];
    return bits < 0x80;
}

/// The UTF-16 of `text`. `*copy` is what the caller frees. NULL with an exception.
static const uint16_t *collation_utf16(JSContext *ctx, JSString *text, uint16_t **copy)
{
    *copy = NULL;
    if (js_text_is_wide(text))
        return str16(text);
    *copy = js_malloc(ctx, max_int(1, js_text_length(text)) * sizeof(**copy));
    if (*copy)
        for (uint32_t i = 0; i < js_text_length(text); i++)
            (*copy)[i] = str8(text)[i];
    return *copy;
}

static JSValue collation_compare(JSContext *ctx, uint32_t settings, JSString *a, JSString *b)
{
    if (collation_is_ascii(a) && collation_is_ascii(b))
        return js_int32(Bun__collatorCompareUTF8(settings, str8(a), js_text_length(a), str8(b), js_text_length(b)));
    uint16_t *a_copy;
    uint16_t *b_copy = NULL;
    const uint16_t *a_units = collation_utf16(ctx, a, &a_copy);
    const uint16_t *b_units = a_units ? collation_utf16(ctx, b, &b_copy) : NULL;
    JSValue result = b_units ? js_int32(Bun__collatorCompareUTF16(settings, a_units, js_text_length(a), b_units, js_text_length(b))) : JS_EXCEPTION;
    js_free(ctx, a_copy);
    js_free(ctx, b_copy);
    return result;
}

__attribute__((noinline)) static JSValue collation_locale_compare(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    if (JS_IsNull(this_val) || JS_IsUndefined(this_val))
        return JS_ThrowTypeError(ctx, "String.prototype.localeCompare requires that |this| not be null or undefined");
    JSValue a = JS_ToString(ctx, this_val);
    if (JS_IsException(a))
        return JS_EXCEPTION;
    JSValue result = JS_EXCEPTION;
    JSValue b = JS_ToString(ctx, argv[0]);
    if (!JS_IsException(b)) {
        JSValueConst locales = argc > 1 ? argv[1] : JS_UNDEFINED;
        JSValueConst options = argc > 2 ? argv[2] : JS_UNDEFINED;
        Collation collation;
        if (collation_read(ctx, locales, options, &collation))
            result = collation_compare(ctx, collation.settings, JS_VALUE_GET_STRING(a), JS_VALUE_GET_STRING(b));
        JS_FreeValue(ctx, b);
    }
    JS_FreeValue(ctx, a);
    return result;
}

static _Atomic bool collation_is_there;

/// Says that the collation is there. A cut leaves this function out together with it, and what stands in its place does
/// nothing (`scripts/build/lokma/cut-rules.ts`). It writes to a variable of its own, so that no other function has its code.
__attribute__((noinline)) void lk_collation_use(void)
{
    atomic_store_explicit(&collation_is_there, true, memory_order_relaxed);
}

/// `localeCompare` of every program. One that calls it by a name that the build did not see gets an error that it can catch.
static JSValue locale_compare(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    lk_collation_use();
    if (!atomic_load_explicit(&collation_is_there, memory_order_relaxed)) {
        (void)Lokma__throwForPart(ctx, "localeCompare", "w:localeCompare");
        return JS_EXCEPTION;
    }
    return collation_locale_compare(ctx, this_val, argc, argv);
}

static const JSCFunctionListEntry collation_function = JS_CFUNC_DEF("localeCompare", 1, locale_compare);

/// Puts this `localeCompare` in the place of the engine's, which compares code points, in a realm that has not read it yet.
bool collation_install(JSContext *ctx)
{
    JSProperty *slot;
    JSShapeProperty *property = find_own_property(&slot, JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_STRING]), JS_ATOM_localeCompare);
    if (!property || (property->flags & JS_PROP_TMASK) != JS_PROP_AUTOINIT || js_autoinit_get_id(slot) != JS_AUTOINIT_ID_PROP)
        return false;
    const JSCFunctionListEntry *entry = slot->u.init.opaque;
    if (entry->def_type != JS_DEF_CFUNC || entry->u.func.cfunc.generic != js_string_localeCompare)
        return false;
    slot->u.init.opaque = (void *)&collation_function;
    return true;
}
