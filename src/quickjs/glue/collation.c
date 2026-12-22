
/// `String.prototype.localeCompare` with the arguments of ECMA-402, on the collator of `src/icu/bun_collation.rs`. It has
/// CLDR's root collation only, which is the order of `en-US` and of every language without a table of its own.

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
};

int32_t Bun__collatorCompareUTF8(uint32_t settings, const uint8_t *a, size_t a_length, const uint8_t *b, size_t b_length);
int32_t Bun__collatorCompareUTF16(uint32_t settings, const uint16_t *a, size_t a_length, const uint16_t *b, size_t b_length);

/// What the first of the requested locales that there is a collator for says about it.
typedef struct CollationLocale {
    bool is_found;
    bool is_french_canadian;
    char language[4];
    /// `kn`: -1 if it is not said.
    int numeric;
    /// `kf`: `COLLATION_UPPER_FIRST`, `COLLATION_LOWER_FIRST`, 0 for "false", -1 if it is not said.
    int case_first;
    /// `co`: empty if it is not said.
    char collation[9];
    /// Whether the keyword was there. Only the first of a key counts, also when its type is not known.
    bool has_numeric;
    bool has_case_first;
    bool has_collation;
} CollationLocale;

/// The languages that the stock Bun has a collator for.
static const char collation_languages[] =
    " af am ar as az be bg bn bo br bs ca ceb chr cs cy da de dsb dz ee el en eo es et fa ff fi fil fo fr fy ga gl gu ha haw"
    " he hi hr hsb hu hy id ig is it ja ka kk kl km kn ko kok ku ky lb lij lkt ln lo lt lv mk ml mn mr ms mt my nb ne nl nn"
    " no nso om or pa pl ps pt ro ru sa se si sk sl smn sq sr st sv sw ta te th tk tn to tr ug uk ur uz vi wae wo xh yi yo"
    " zh zu blo ";

/// Other codes of these languages, as the stock Bun reads them.
static const char collation_language_aliases[] =
    " iw>he in>id ji>yi mo>ro adp>dz afr>af amh>am ara>ar asm>as aze>az bel>be ben>bn bod>bo bos>bs bre>br bul>bg"
    " cat>ca ces>cs cym>cy dan>da deu>de dzo>dz ell>el eng>en epo>eo est>et ewe>ee fao>fo fas>fa fin>fi fra>fr fry>fy"
    " ful>ff gle>ga glg>gl guj>gu hau>ha heb>he hin>hi hrv>hr hun>hu hye>hy ibo>ig ind>id isl>is ita>it jpn>ja kal>kl"
    " kan>kn kat>ka kaz>kk khm>km kir>ky kor>ko kur>ku lao>lo lav>lv lin>ln lit>lt ltz>lb mal>ml mar>mr mkd>mk mlt>mt"
    " mol>ro mon>mn msa>ms mya>my nep>ne nld>nl nno>nn nob>nb nor>no ori>or orm>om pan>pa pol>pl por>pt pus>ps ron>ro"
    " rus>ru san>sa sin>si slk>sk slv>sl sme>se sot>st spa>es sqi>sq srp>sr swa>sw swe>sv tam>ta tel>te tha>th ton>to"
    " tsn>tn tuk>tk tur>tr uig>ug ukr>uk urd>ur uzb>uz vie>vi wol>wo xho>xh yid>yi yor>yo zho>zh zul>zu ";

/// The collations that are not the standard one of their language, so that each needs a table of its own.
static const char *const collation_tailored[][2] = {
    { "ar", "compat" }, { "bn", "trad" }, { "de", "phonebk" }, { "es", "trad" }, { "fi", "trad" }, { "ja", "unihan" },
    { "kn", "trad" }, { "ko", "searchjl" }, { "ko", "unihan" }, { "ln", "phonetic" }, { "si", "dict" }, { "sv", "trad" },
    { "vi", "trad" }, { "zh", "pinyin" }, { "zh", "stroke" }, { "zh", "unihan" }, { "zh", "zhuyin" },
};

typedef struct CollationSubtags {
    const char *next;
    const char *end;
    const char *start;
    size_t length;
} CollationSubtags;

/// Moves to the next subtag. `length` is 0 after the last.
static void collation_advance(CollationSubtags *subtags)
{
    subtags->start = subtags->next;
    subtags->length = 0;
    if (!subtags->next)
        return;
    while (subtags->next < subtags->end && *subtags->next != '-')
        subtags->next++;
    subtags->length = subtags->next - subtags->start;
    subtags->next = subtags->next < subtags->end ? subtags->next + 1 : NULL;
}

static bool collation_is_alpha(const CollationSubtags *s, size_t at_least, size_t at_most)
{
    if (s->length < at_least || s->length > at_most)
        return false;
    for (size_t i = 0; i < s->length; i++)
        if (s->start[i] < 'a' || s->start[i] > 'z')
            return false;
    return true;
}

static bool collation_is_alphanumeric(const CollationSubtags *s, size_t at_least, size_t at_most)
{
    if (s->length < at_least || s->length > at_most)
        return false;
    for (size_t i = 0; i < s->length; i++)
        if (!(s->start[i] >= 'a' && s->start[i] <= 'z') && !is_digit(s->start[i]))
            return false;
    return true;
}

static bool collation_is(const CollationSubtags *s, const char *text)
{
    return s->length == strlen(text) && !memcmp(s->start, text, s->length);
}

static bool collation_is_language(const CollationSubtags *s)
{
    return collation_is_alpha(s, 2, 3) || collation_is_alpha(s, 5, 8);
}

static bool collation_is_variant(const CollationSubtags *s)
{
    return collation_is_alphanumeric(s, 5, 8) || (collation_is_alphanumeric(s, 4, 4) && is_digit(s->start[0]));
}

/// Reads the script, the region and the variants after a language. `false` for a variant that is there twice.
static bool collation_parse_language_rest(CollationSubtags *s, bool *has_script, bool *is_canadian)
{
    if (collation_is_alpha(s, 4, 4)) {
        if (has_script)
            *has_script = true;
        collation_advance(s);
    }
    if (collation_is_alpha(s, 2, 2) || (s->length == 3 && is_digit(s->start[0]) && is_digit(s->start[1]) && is_digit(s->start[2]))) {
        if (is_canadian)
            *is_canadian = collation_is(s, "ca");
        collation_advance(s);
    }
    CollationSubtags first = *s;
    while (collation_is_variant(s)) {
        for (CollationSubtags seen = first; seen.start != s->start; collation_advance(&seen))
            if (seen.length == s->length && !memcmp(seen.start, s->start, s->length))
                return false;
        collation_advance(s);
    }
    return true;
}

static void collation_keyword(CollationLocale *locale, const char *key, const CollationSubtags *type, size_t count)
{
    if (!memcmp(key, "kn", 2) && !locale->has_numeric) {
        locale->has_numeric = true;
        if (!count || (count == 1 && (collation_is(type, "true") || collation_is(type, "yes"))))
            locale->numeric = 1;
        else if (count == 1 && collation_is(type, "false"))
            locale->numeric = 0;
    } else if (!memcmp(key, "kf", 2) && !locale->has_case_first) {
        locale->has_case_first = true;
        if (count != 1)
            return;
        if (collation_is(type, "upper"))
            locale->case_first = COLLATION_UPPER_FIRST;
        else if (collation_is(type, "lower"))
            locale->case_first = COLLATION_LOWER_FIRST;
        else if (collation_is(type, "false"))
            locale->case_first = 0;
    } else if (!memcmp(key, "co", 2) && !locale->has_collation) {
        locale->has_collation = true;
        if (count != 1)
            return;
        memcpy(locale->collation, type->start, type->length);
        locale->collation[type->length] = 0;
    }
}

/// The extension "u": attributes, then keywords of a key and its types.
static bool collation_parse_unicode_extension(CollationSubtags *s, CollationLocale *locale)
{
    size_t subtags = 0;
    for (; collation_is_alphanumeric(s, 3, 8); subtags++)
        collation_advance(s);
    while (s->length == 2) {
        if (!collation_is_alphanumeric(s, 2, 2) || is_digit(s->start[1]))
            return false;
        const char *key = s->start;
        collation_advance(s);
        CollationSubtags type = *s;
        size_t count = 0;
        for (; collation_is_alphanumeric(s, 3, 8); count++)
            collation_advance(s);
        if (locale)
            collation_keyword(locale, key, &type, count);
        subtags++;
    }
    return subtags > 0;
}

/// The extension "t": the language that a text came from, then fields of a key and its values.
static bool collation_parse_transformed_extension(CollationSubtags *s)
{
    bool has_language = collation_is_language(s);
    if (has_language) {
        collation_advance(s);
        if (!collation_parse_language_rest(s, NULL, NULL))
            return false;
    }
    size_t fields = 0;
    while (s->length == 2 && s->start[0] >= 'a' && s->start[0] <= 'z' && is_digit(s->start[1])) {
        collation_advance(s);
        if (!collation_is_alphanumeric(s, 3, 8))
            return false;
        while (collation_is_alphanumeric(s, 3, 8))
            collation_advance(s);
        fields++;
    }
    return has_language || fields > 0;
}

/// `tag` is in lower case. Returns whether it is a Unicode BCP 47 locale identifier, and fills `locale` with what it says.
static bool collation_parse_tag(const char *tag, size_t length, CollationLocale *locale)
{
    CollationSubtags s = { .next = tag, .end = tag + length };
    collation_advance(&s);
    if (!collation_is_language(&s))
        return false;
    *locale = (CollationLocale){ .numeric = -1, .case_first = -1 };
    if (s.length <= 3)
        memcpy(locale->language, s.start, s.length);
    collation_advance(&s);
    bool has_script = false;
    bool is_canadian = false;
    if (!collation_parse_language_rest(&s, &has_script, &is_canadian))
        return false;
    uint64_t singletons = 0;
    while (s.length == 1 && collation_is_alphanumeric(&s, 1, 1)) {
        char singleton = s.start[0];
        collation_advance(&s);
        if (singleton == 'x') {
            size_t subtags = 0;
            for (; collation_is_alphanumeric(&s, 1, 8); subtags++)
                collation_advance(&s);
            if (!subtags)
                return false;
            break;
        }
        uint64_t bit = 1ull << (is_digit(singleton) ? singleton - '0' : singleton - 'a' + 10);
        if (singletons & bit)
            return false;
        singletons |= bit;
        if (singleton == 'u') {
            if (!collation_parse_unicode_extension(&s, locale))
                return false;
        } else if (singleton == 't') {
            if (!collation_parse_transformed_extension(&s))
                return false;
        } else {
            if (!collation_is_alphanumeric(&s, 2, 8))
                return false;
            while (collation_is_alphanumeric(&s, 2, 8))
                collation_advance(&s);
        }
    }
    if (s.start)
        return false;
    char spaced[6];
    snprintf(spaced, sizeof(spaced), " %s>", locale->language);
    const char *alias = locale->language[0] ? strstr(collation_language_aliases, spaced) : NULL;
    if (alias) {
        memcpy(locale->language, alias + strlen(spaced), 2);
        locale->language[2] = 0;
    }
    snprintf(spaced, sizeof(spaced), " %s ", locale->language);
    locale->is_found = locale->language[0] && strstr(collation_languages, spaced);
    locale->is_french_canadian = !strcmp(locale->language, "fr") && !has_script && is_canadian;
    return true;
}

/// `ToString`, then the UTF-8 of it. `JS_ToCStringLen` alone would read the `message` of an error whose `toString` throws.
static const char *collation_to_utf8(JSContext *ctx, JSValueConst value, size_t *length)
{
    JSValue text = JS_ToString(ctx, value);
    if (JS_IsException(text))
        return NULL;
    const char *utf8 = JS_ToCStringLen(ctx, length, text);
    JS_FreeValue(ctx, text);
    return utf8;
}

/// Checks a tag of the list, and keeps what it says if it is the first one that there is a collator for.
static bool collation_add_tag(JSContext *ctx, JSValueConst value, CollationLocale *chosen)
{
    size_t length;
    const char *tag = collation_to_utf8(ctx, value, &length);
    if (!tag)
        return false;
    char *lower = js_malloc(ctx, length + 1);
    bool is_valid = false;
    if (lower) {
        for (size_t i = 0; i <= length; i++)
            lower[i] = tag[i] >= 'A' && tag[i] <= 'Z' ? tag[i] - 'A' + 'a' : tag[i];
        CollationLocale locale;
        is_valid = collation_parse_tag(lower, length, &locale);
        if (!is_valid)
            JS_ThrowRangeError(ctx, "invalid language tag: %s", tag);
        else if (!chosen->is_found && locale.is_found)
            *chosen = locale;
        js_free(ctx, lower);
    }
    JS_FreeCString(ctx, tag);
    return is_valid;
}

/// `CanonicalizeLocaleList`, then the lookup of the first locale that there is. Without one it is `en`.
static bool collation_read_locales(JSContext *ctx, JSValueConst locales, CollationLocale *chosen)
{
    *chosen = (CollationLocale){ .language = "en", .numeric = -1, .case_first = -1 };
    if (JS_IsUndefined(locales))
        return true;
    if (JS_IsString(locales))
        return collation_add_tag(ctx, locales, chosen);
    JSValue list = JS_ToObject(ctx, locales);
    if (JS_IsException(list))
        return false;
    int64_t length;
    bool is_done = !JS_GetLength(ctx, list, &length);
    for (int64_t i = 0; is_done && i < length; i++) {
        JSAtom index = JS_NewAtomInt64(ctx, i);
        int has = index == JS_ATOM_NULL ? -1 : JS_HasProperty(ctx, list, index);
        if (has > 0) {
            JSValue value = JS_GetProperty(ctx, list, index);
            if (JS_IsException(value))
                is_done = false;
            else if (!JS_IsString(value) && !JS_IsObject(value)) {
                JS_ThrowTypeError(ctx, "locale value must be a string or object");
                is_done = false;
            } else
                is_done = collation_add_tag(ctx, value, chosen);
            JS_FreeValue(ctx, value);
        } else if (has < 0 || js_poll_interrupts(ctx))
            is_done = false;
        JS_FreeAtom(ctx, index);
    }
    JS_FreeValue(ctx, list);
    return is_done;
}

/// `GetOption` for a text. Returns 1 and the text, which the caller frees, 0 if there is none, -1 with an exception.
static int collation_text_option(JSContext *ctx, JSValueConst options, const char *name, const char **text, size_t *length)
{
    *text = NULL;
    JSValue value = JS_GetPropertyStr(ctx, options, name);
    if (JS_IsUndefined(value))
        return 0;
    if (JS_IsException(value))
        return -1;
    *text = collation_to_utf8(ctx, value, length);
    JS_FreeValue(ctx, value);
    return *text ? 1 : -1;
}

/// The position of the value of the option in `values`, -1 if there is none, -2 with an exception.
static int collation_choice_option(JSContext *ctx, JSValueConst options, const char *name, const char *const *values, int count, const char *message)
{
    const char *text;
    size_t length;
    int found = collation_text_option(ctx, options, name, &text, &length);
    if (found <= 0)
        return found ? -2 : -1;
    int choice = -2;
    for (int i = 0; i < count; i++)
        if (length == strlen(values[i]) && !memcmp(text, values[i], length))
            choice = i;
    if (choice == -2)
        JS_ThrowRangeError(ctx, "%s", message);
    JS_FreeCString(ctx, text);
    return choice;
}

/// 0 or 1, -1 if there is none, -2 with an exception.
static int collation_boolean_option(JSContext *ctx, JSValueConst options, const char *name)
{
    JSValue value = JS_GetPropertyStr(ctx, options, name);
    if (JS_IsUndefined(value))
        return -1;
    if (JS_IsException(value))
        return -2;
    return JS_ToBoolFree(ctx, value);
}

static bool collation_is_type(const char *text, size_t length)
{
    CollationSubtags s = { .next = text, .end = text + length };
    do {
        collation_advance(&s);
        for (size_t i = 0; i < s.length; i++)
            if (!((s.start[i] | 0x20) >= 'a' && (s.start[i] | 0x20) <= 'z') && !is_digit(s.start[i]))
                return false;
        if (s.length < 3 || s.length > 8)
            return false;
    } while (s.next);
    return true;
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
            usage = collation_choice_option(ctx, options, "usage", usages, countof(usages), "usage must be either \"sort\" or \"search\"");
            if (usage == -2)
                break;
            if (collation_choice_option(ctx, options, "localeMatcher", matchers, countof(matchers), "localeMatcher must be either \"lookup\" or \"best fit\"") == -2)
                break;
            size_t length;
            int found = collation_text_option(ctx, options, "collation", &collation, &length);
            if (found < 0)
                break;
            if (found) {
                if (!collation_is_type(collation, length)) {
                    JS_ThrowRangeError(ctx, "collation is not a well-formed collation value");
                    break;
                }
                if (length < sizeof(requested))
                    strcpy(requested, collation);
            }
            numeric = collation_boolean_option(ctx, options, "numeric");
            if (numeric == -2)
                break;
            case_first = collation_choice_option(ctx, options, "caseFirst", case_firsts, countof(case_firsts), "caseFirst must be either \"upper\", \"lower\", or \"false\"");
            if (case_first == -2)
                break;
            sensitivity = collation_choice_option(ctx, options, "sensitivity", sensitivities, countof(sensitivities), "sensitivity must be either \"base\", \"accent\", \"case\", or \"variant\"");
            if (sensitivity == -2)
                break;
            ignores_punctuation = collation_boolean_option(ctx, options, "ignorePunctuation");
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

static JSValue collation_compare(JSContext *ctx, uint32_t settings, JSString *a, JSString *b)
{
    if (collation_is_ascii(a) && collation_is_ascii(b))
        return js_int32(Bun__collatorCompareUTF8(settings, str8(a), a->len, str8(b), b->len));
    uint16_t *a_copy;
    uint16_t *b_copy = NULL;
    const uint16_t *a_units = collation_utf16(ctx, a, &a_copy);
    const uint16_t *b_units = a_units ? collation_utf16(ctx, b, &b_copy) : NULL;
    JSValue result = b_units ? js_int32(Bun__collatorCompareUTF16(settings, a_units, a->len, b_units, b->len)) : JS_EXCEPTION;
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
