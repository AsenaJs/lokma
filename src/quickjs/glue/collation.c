
/// `String.prototype.localeCompare` with the arguments of ECMA-402, on the collator of `src/icu/bun_collation.rs`. It has
/// CLDR's root collation only, which is the order of `en-US` and of every language without a table of its own. A language
/// of `intl_options_languages` with letters of its own has them rewritten by `bun_intl::collation` before they are
/// compared.

#include "intl_options.h"

/// The bits of `settings`, as `bun_collation.rs` has them.
enum {
    COLLATION_PRIMARY = 1,
    COLLATION_SECONDARY = 2,
    COLLATION_CASE_LEVEL = 4,
    COLLATION_NUMERIC = 8,
    COLLATION_UPPER_FIRST = 0x10,
    COLLATION_LOWER_FIRST = 0x20,
    COLLATION_IGNORES_PUNCTUATION = 0x40,
    COLLATION_BACKWARDS_ACCENTS = 0x80,
    COLLATION_SEARCH = 0x100,
    /// Above the bits of the collator: the position of the language in `intl_options_languages`.
    COLLATION_LANGUAGE = 9,
};

int32_t Bun__collatorCompareUTF8(uint32_t settings, const uint8_t *a, size_t a_length, const uint8_t *b, size_t b_length);
int32_t Bun__collatorCompareUTF16(uint32_t settings, const uint16_t *a, size_t a_length, const uint16_t *b, size_t b_length);
size_t Bun__intlCollationKey(uint8_t language, const uint16_t *text, size_t length, uint16_t *out, size_t capacity);

/// What the first of the requested locales that there is a collator for says about it.
typedef struct CollationLocale {
    bool is_found;
    bool is_american;
    bool is_french_canadian;
    char language[4];
    bool is_home;
    /// `kn`: -1 if it is not said.
    int numeric;
    /// `kf`: `COLLATION_UPPER_FIRST`, `COLLATION_LOWER_FIRST`, 0 for "false", -1 if it is not said.
    int case_first;
    /// `co`: empty if it is not said.
    char collation[9];
} CollationLocale;

/// The languages that the stock Bun has a collator for.
static const char collation_languages[] =
    " af am ar as az be bg bn bo br bs ca ceb chr cs cy da de dsb dz ee el en eo es et fa ff fi fil fo fr fy ga gl gu ha haw"
    " he hi hr hsb hu hy id ig is it ja ka kk kl km kn ko kok ku ky lb lij lkt ln lo lt lv mk ml mn mr ms mt my nb ne nl nn"
    " no nso om or pa pl ps pt ro ru sa se si sk sl smn sq sr st sv sw ta te th tk tn to tr ug uk ur uz vi wae wo xh yi yo"
    " zh zu blo ";

/// The collations that are not the standard one of their language, so that each needs a table of its own.
static const char *const collation_tailored[][2] = {
    { "ar", "compat" }, { "bn", "trad" }, { "de", "phonebk" }, { "es", "trad" }, { "fi", "trad" }, { "ja", "unihan" },
    { "kn", "trad" }, { "ko", "searchjl" }, { "ko", "unihan" }, { "ln", "phonetic" }, { "si", "dict" }, { "sv", "trad" },
    { "vi", "trad" }, { "zh", "pinyin" }, { "zh", "stroke" }, { "zh", "unihan" }, { "zh", "zhuyin" },
};

/// Keeps what a tag says if it is the first one that there is a collator for.
static void collation_add_tag(void *opaque, const IntlOptionsTag *tag)
{
    CollationLocale *chosen = opaque;
    char spaced[6];
    snprintf(spaced, sizeof(spaced), " %s ", tag->language);
    if (chosen->is_found || !tag->language[0] || !strstr(collation_languages, spaced))
        return;
    *chosen = (CollationLocale){ .is_found = true, .is_american = tag->is_american, .numeric = -1, .case_first = -1 };
    memcpy(chosen->language, tag->language, sizeof(chosen->language));
    int known = intl_options_language(tag->language);
    chosen->is_home = known >= 0 && intl_options_is_home(known, tag);
    const char *numeric = tag->kn.type;
    if (tag->kn.is_there && (!*numeric || !strcmp(numeric, "true") || !strcmp(numeric, "yes")))
        chosen->numeric = 1;
    else if (tag->kn.is_there && !strcmp(numeric, "false"))
        chosen->numeric = 0;
    if (!strcmp(tag->kf.type, "upper"))
        chosen->case_first = COLLATION_UPPER_FIRST;
    else if (!strcmp(tag->kf.type, "lower"))
        chosen->case_first = COLLATION_LOWER_FIRST;
    else if (!strcmp(tag->kf.type, "false"))
        chosen->case_first = 0;
    if (strlen(tag->co.type) < sizeof(chosen->collation) && !strchr(tag->co.type, '-'))
        strcpy(chosen->collation, tag->co.type);
    chosen->is_french_canadian = !strcmp(tag->language, "fr") && !tag->has_script && tag->is_canadian;
}

/// The first locale of the list that there is. Without one it is `en`.
static bool collation_read_locales(JSContext *ctx, JSValueConst locales, CollationLocale *chosen)
{
    *chosen = (CollationLocale){ .language = "en", .numeric = -1, .case_first = -1 };
    return intl_options_read_locales(ctx, locales, collation_add_tag, chosen);
}

/// Whether the stock Bun has the collation `name` for `language`, one that is not the standard one.
static bool collation_exists(const char *language, const char *name)
{
    if (!strcmp(name, "emoji") || !strcmp(name, "eor"))
        return true;
    for (size_t i = 0; i < countof(collation_tailored); i++)
        if (!strcmp(language, collation_tailored[i][0]) && !strcmp(name, collation_tailored[i][1]))
            return true;
    return false;
}

/// The options of `Intl.Collator`, read in the order of the standard, on top of what the locale says. Throws for a
/// collation that needs a table which is not there.
static bool collation_read_options(JSContext *ctx, JSValueConst options_value, const CollationLocale *locale, uint32_t *settings)
{
    static const char *const usages[] = { "sort", "search" };
    static const char *const matchers[] = { "lookup", "best fit" };
    static const char *const case_firsts[] = { "upper", "lower", "false" };
    static const char *const sensitivities[] = { "base", "accent", "case", "variant" };
    static const uint32_t case_first_settings[] = { COLLATION_UPPER_FIRST, COLLATION_LOWER_FIRST, 0 };
    static const uint32_t sensitivity_settings[] = { COLLATION_PRIMARY, COLLATION_SECONDARY, COLLATION_PRIMARY | COLLATION_CASE_LEVEL, 0 };

    int usage = -1, numeric = -1, case_first = -1, sensitivity = -1, ignores_punctuation = -1;
    char requested[9] = "";
    if (!JS_IsUndefined(options_value)) {
        JSValue options = JS_ToObject(ctx, options_value);
        if (JS_IsException(options))
            return false;
        bool is_read = false;
        const char *collation = NULL;
        do {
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
        if (!is_read)
            return false;
    }

    *settings = 0;
    if (usage == 1)
        *settings |= COLLATION_SEARCH;
    else {
        const char *name = collation_exists(locale->language, requested) ? requested : locale->collation;
        if (collation_exists(locale->language, name)) {
            JS_ThrowRangeError(ctx, "Lokma has no table for the collation \"%s\"", name);
            return false;
        }
    }
    if (sensitivity >= 0)
        *settings |= sensitivity_settings[sensitivity];
    if (numeric >= 0 ? numeric : locale->numeric > 0)
        *settings |= COLLATION_NUMERIC;
    if (case_first >= 0)
        *settings |= case_first_settings[case_first];
    else if (locale->case_first > 0)
        *settings |= locale->case_first;
    if (ignores_punctuation >= 0 ? ignores_punctuation : !strcmp(locale->language, "th"))
        *settings |= COLLATION_IGNORES_PUNCTUATION;
    if (locale->is_french_canadian)
        *settings |= COLLATION_BACKWARDS_ACCENTS;
    int language = intl_options_language(locale->language);
    if (language > 0)
        *settings |= (uint32_t)language << COLLATION_LANGUAGE;
    return true;
}

static bool collation_is_ascii(JSString *text)
{
    if (text->is_wide_char)
        return false;
    uint8_t bits = 0;
    for (uint32_t i = 0; i < text->len; i++)
        bits |= str8(text)[i];
    return bits < 0x80;
}

/// The UTF-16 of `text`. `*copy` is what the caller frees. NULL with an exception.
static const uint16_t *collation_utf16(JSContext *ctx, JSString *text, uint16_t **copy)
{
    *copy = NULL;
    if (text->is_wide_char)
        return str16(text);
    *copy = js_malloc(ctx, max_int(1, text->len) * sizeof(**copy));
    if (*copy)
        for (uint32_t i = 0; i < text->len; i++)
            (*copy)[i] = str8(text)[i];
    return *copy;
}

/// What `bun_intl::collation::key` writes for `text`, which the caller frees. NULL if the language has the root order,
/// and with an exception, which `*is_failed` says.
static uint16_t *collation_key(JSContext *ctx, uint8_t language, const uint16_t *text, size_t length, size_t *key_length, bool *is_failed)
{
    size_t capacity = length + 16;
    uint16_t *key = js_malloc(ctx, capacity * sizeof(*key));
    size_t needed = key ? Bun__intlCollationKey(language, text, length, key, capacity) : 0;
    if (key && needed != SIZE_MAX && needed > capacity) {
        js_free(ctx, key);
        capacity = needed;
        key = js_malloc(ctx, capacity * sizeof(*key));
        if (key)
            needed = Bun__intlCollationKey(language, text, length, key, capacity);
    }
    *is_failed = !key;
    if (key && needed == SIZE_MAX) {
        js_free(ctx, key);
        return NULL;
    }
    *key_length = needed;
    return key;
}

static JSValue collation_compare(JSContext *ctx, uint32_t settings, JSString *a, JSString *b)
{
    uint8_t language = settings >> COLLATION_LANGUAGE;
    settings &= (1u << COLLATION_LANGUAGE) - 1;
    if (!language && collation_is_ascii(a) && collation_is_ascii(b))
        return js_int32(Bun__collatorCompareUTF8(settings, str8(a), a->len, str8(b), b->len));
    uint16_t *a_copy;
    uint16_t *b_copy = NULL;
    const uint16_t *a_units = collation_utf16(ctx, a, &a_copy);
    const uint16_t *b_units = a_units ? collation_utf16(ctx, b, &b_copy) : NULL;
    size_t a_length = a->len, b_length = b->len;
    uint16_t *a_key = NULL;
    uint16_t *b_key = NULL;
    bool is_failed = !b_units;
    if (language && !is_failed) {
        a_key = collation_key(ctx, language, a_units, a_length, &a_length, &is_failed);
        if (a_key) {
            a_units = a_key;
            b_key = collation_key(ctx, language, b_units, b_length, &b_length, &is_failed);
            b_units = b_key;
        }
    }
    JSValue result = is_failed ? JS_EXCEPTION : js_int32(Bun__collatorCompareUTF16(settings, a_units, a_length, b_units, b_length));
    js_free(ctx, a_key);
    js_free(ctx, b_key);
    js_free(ctx, a_copy);
    js_free(ctx, b_copy);
    return result;
}

static JSValue collation_locale_compare(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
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
        uint32_t settings = 0;
        CollationLocale locale;
        if ((JS_IsUndefined(locales) && JS_IsUndefined(options))
            || (collation_read_locales(ctx, locales, &locale) && collation_read_options(ctx, options, &locale, &settings)))
            result = collation_compare(ctx, settings, JS_VALUE_GET_STRING(a), JS_VALUE_GET_STRING(b));
        JS_FreeValue(ctx, b);
    }
    JS_FreeValue(ctx, a);
    return result;
}

static const JSCFunctionListEntry collation_function = JS_CFUNC_DEF("localeCompare", 1, collation_locale_compare);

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
