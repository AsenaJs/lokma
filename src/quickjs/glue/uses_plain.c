/// The reader of `glue/uses.c` as it was before `--sealed` got a runtime of its own (3a14ffc0f73), with other names and nothing else
/// changed. A build without `--sealed` still decides by it what it leaves out, so that no such build gets larger or smaller by
/// what the other reader has learned. It is there until the plain build changes over.

#include "../compiled.h"
#include "../uses.h"
#ifdef LOKMA_CORE
#include "uses_registers.h"

bool lk_compiled_uses_plain(JSContext *ctx, const uint8_t *bytes, size_t length, LkUseFunction *use, void *opaque)
{
    return register_uses_read(ctx, bytes, length, use, opaque, false);
}
#else


#define USES_PLAIN_DEEPEST_PATH 4

typedef enum UsesPlainKind {
    USES_PLAIN_NOTHING,
    USES_PLAIN_TEXT,
    USES_PLAIN_PLAIN,
    USES_PLAIN_LIST,
    USES_PLAIN_METHOD,
    USES_PLAIN_FUNCTION,
    USES_PLAIN_OBJECT,
    USES_PLAIN_OTHER,
    USES_PLAIN_PATH,
    USES_PLAIN_MIXED,
    USES_PLAIN_CATCH,
} UsesPlainKind;

/// What is known about a value: its kind, and the number of its text, list, method, function, object or path. `USES_PLAIN_PLAIN` is a
/// symbol, a number or `undefined`, which as a key names nothing that can be cut, and as a language asks for none.
/// `USES_PLAIN_LIST` is an array of constant texts, `USES_PLAIN_METHOD` a method that takes a language, of an object without a path.
/// The number 1 of `USES_PLAIN_OTHER` is a member under a name that is not known. The kinds are in the order in which knowledge
/// gets lost, so a variable changes a few times at most.
typedef struct UsesPlainValue {
    uint8_t kind;
    uint32_t index;
} UsesPlainValue;

typedef struct UsesPlainPlace {
    JSFunctionBytecode *code;
    uint32_t position;
} UsesPlainPlace;

typedef struct UsesPlainPath {
    uint32_t parent;
    JSAtom name;
    uint8_t depth;
    bool is_read;
    bool is_whole;
    bool is_written;
    bool is_called_as_member;
    bool is_called;
    UsesPlainPlace read_at;
    UsesPlainPlace whole_at;
    UsesPlainPlace called_at;
} UsesPlainPath;

/// An object that the program writes out where it makes it. `is_open`: it can have members whose names stand nowhere.
typedef struct UsesPlainObject {
    UsesPlainPlace made_at;
    bool is_open;
} UsesPlainObject;

/// The options of a call of `path`, which may be left to one place several times.
typedef struct UsesPlainOptions {
    UsesPlainPlace at;
    uint32_t path;
    UsesPlainValue value;
} UsesPlainOptions;

typedef struct UsesPlainText {
    const char *how;
    UsesPlainPlace at;
} UsesPlainText;

typedef struct UsesPlainList {
    UsesPlainPlace made_at;
    uint32_t *texts;
    uint32_t count;
    bool is_gone;
} UsesPlainList;

typedef struct UsesPlainLocale {
    UsesPlainValue value;
    UsesPlainPlace at;
} UsesPlainLocale;

/// The methods that take a language, then the other names that the reader asks for. `localeCompare` takes it second.
enum {
    USES_PLAIN_TO_LOCALE_STRING,
    USES_PLAIN_TO_LOCALE_DATE_STRING,
    USES_PLAIN_TO_LOCALE_TIME_STRING,
    USES_PLAIN_LOCALE_COMPARE,
    USES_PLAIN_METHOD_COUNT,
    USES_PLAIN_INTL = USES_PLAIN_METHOD_COUNT,
    USES_PLAIN_CALL,
    USES_PLAIN_APPLY,
    USES_PLAIN_BIND,
    USES_PLAIN_PROTOTYPE,
    USES_PLAIN_NAME,
    USES_PLAIN_LENGTH,
    USES_PLAIN_SUPPORTED_LOCALES_OF,
    USES_PLAIN_SUPPORTED_VALUES_OF,
    USES_PLAIN_GET_CANONICAL_LOCALES,
    USES_PLAIN_ATOM_COUNT,
};

static const char *const uses_plain_atom_texts[USES_PLAIN_ATOM_COUNT] = {
    "toLocaleString", "toLocaleDateString", "toLocaleTimeString", "localeCompare", "Intl", "call", "apply", "bind",
    "prototype", "name", "length", "supportedLocalesOf", "supportedValuesOf", "getCanonicalLocales",
};

enum {
    USES_PLAIN_ROOT,
    USES_PLAIN_META,
    USES_PLAIN_REQUIRE,
    USES_PLAIN_MODULE,
    USES_PLAIN_FIRST_NAMED,
};

typedef struct UsesPlainFrame UsesPlainFrame;

struct UsesPlainFrame {
    UsesPlainFrame *parent;
    UsesPlainFrame *next;
    JSFunctionBytecode *code;
    UsesPlainValue *locals;
    UsesPlainValue *own;
    UsesPlainValue **captured;
    uint32_t index;
    bool is_open;
    UsesPlainFrame *next_to_open;
    bool reads_all_arguments;
};

typedef struct UsesPlainReader {
    JSContext *ctx;
    UsesPlainPath *paths;
    uint32_t path_count;
    uint32_t path_size;
    JSAtom *texts;
    uint32_t text_count;
    uint32_t text_size;
    JSAtom *modules;
    uint32_t module_count;
    uint32_t module_size;
    UsesPlainFrame *first;
    UsesPlainFrame *last;
    UsesPlainFrame **frames;
    uint32_t frame_count;
    uint32_t frame_size;
    bool is_changed;
    bool opens_frames;
    bool is_incomplete;
    UsesPlainFrame *frames_to_open;
    bool uses_plain_any_module;
    bool imports_any_module;
    const char *lost;
    UsesPlainPlace here;
    UsesPlainPlace any_module_at;
    UsesPlainPlace any_import_at;
    UsesPlainPlace lost_at;
    UsesPlainPlace *module_places;
    uint32_t module_place_size;
    UsesPlainObject *objects;
    uint32_t object_count;
    uint32_t object_size;
    UsesPlainOptions *options;
    uint32_t option_count;
    uint32_t option_size;
    UsesPlainText *texts_run;
    uint32_t text_run_count;
    uint32_t text_run_size;
    JSAtom atoms[USES_PLAIN_ATOM_COUNT];
    UsesPlainList *lists;
    uint32_t list_count;
    uint32_t list_size;
    UsesPlainLocale *locales;
    uint32_t locale_count;
    uint32_t locale_size;
    bool lets_method_name_go;
    bool calls_unknown_member;
    UsesPlainPlace unknown_member_at;
    bool calls_computed_name;
    UsesPlainPlace computed_call_at;
} UsesPlainReader;

typedef struct UsesPlainState {
    UsesPlainValue *stack;
    int depth;
} UsesPlainState;

typedef struct UsesPlainWalk {
    UsesPlainReader *reader;
    UsesPlainFrame *frame;
    UsesPlainState now;
    UsesPlainState *at;
    int *waiting;
    int waiting_count;
    int capacity;
    UsesPlainValue missing;
} UsesPlainWalk;

static void *uses_plain_allocate(size_t count, size_t size)
{
    void *memory = calloc(count ? count : 1, size);
    if (!memory)
        abort();
    return memory;
}

static uint32_t uses_plain_add_atom(JSContext *ctx, JSAtom **list, uint32_t *count, uint32_t *size, JSAtom atom)
{
    for (uint32_t i = 0; i < *count; i++)
        if ((*list)[i] == atom)
            return i;
    if (*count == *size) {
        *size = *size ? *size * 2 : 64;
        *list = realloc(*list, *size * sizeof(**list));
        if (!*list)
            abort();
    }
    (*list)[*count] = JS_DupAtom(ctx, atom);
    return (*count)++;
}

static void uses_plain_note_first(UsesPlainPlace *place, UsesPlainPlace here)
{
    if (!place->code)
        *place = here;
}

static void uses_plain_add_module(UsesPlainReader *reader, JSAtom atom, UsesPlainPlace at)
{
    uint32_t index = uses_plain_add_atom(reader->ctx, &reader->modules, &reader->module_count, &reader->module_size, atom);
    if (reader->module_size > reader->module_place_size) {
        reader->module_places = realloc(reader->module_places, reader->module_size * sizeof(*reader->module_places));
        if (!reader->module_places)
            abort();
        memset(reader->module_places + reader->module_place_size, 0, (reader->module_size - reader->module_place_size) * sizeof(*reader->module_places));
        reader->module_place_size = reader->module_size;
    }
    uses_plain_note_first(&reader->module_places[index], at);
}

static void uses_plain_runs_text(UsesPlainReader *reader, const char *how)
{
    for (uint32_t i = 0; i < reader->text_run_count; i++) {
        const UsesPlainText *found = &reader->texts_run[i];
        if (found->at.code == reader->here.code && found->at.position == reader->here.position)
            return;
    }
    if (reader->text_run_count == reader->text_run_size) {
        reader->text_run_size = reader->text_run_size ? reader->text_run_size * 2 : 8;
        reader->texts_run = realloc(reader->texts_run, reader->text_run_size * sizeof(*reader->texts_run));
        if (!reader->texts_run)
            abort();
    }
    reader->texts_run[reader->text_run_count++] = (UsesPlainText){ how, reader->here };
}

static uint32_t uses_plain_add_path(UsesPlainReader *reader, uint32_t parent, JSAtom name, uint8_t depth)
{
    if (reader->path_count == reader->path_size) {
        reader->path_size = reader->path_size ? reader->path_size * 2 : 64;
        reader->paths = realloc(reader->paths, reader->path_size * sizeof(*reader->paths));
        if (!reader->paths)
            abort();
    }
    reader->paths[reader->path_count] = (UsesPlainPath){ .parent = parent, .name = JS_DupAtom(reader->ctx, name), .depth = depth, .read_at = reader->here };
    return reader->path_count++;
}

static bool uses_plain_atom_is(JSContext *ctx, JSAtom atom, const char *text)
{
    const char *name = JS_AtomToCString(ctx, atom);
    bool is_same = name && strcmp(name, text) == 0;
    JS_FreeCString(ctx, name);
    return is_same;
}

static bool uses_plain_names_global_object(JSContext *ctx, JSAtom atom)
{
    return uses_plain_atom_is(ctx, atom, "globalThis") || uses_plain_atom_is(ctx, atom, "global") || uses_plain_atom_is(ctx, atom, "self") || uses_plain_atom_is(ctx, atom, "window");
}

static UsesPlainValue uses_plain_other(void)
{
    return (UsesPlainValue){ USES_PLAIN_OTHER, 0 };
}

static UsesPlainValue uses_plain_path(uint32_t index)
{
    return (UsesPlainValue){ USES_PLAIN_PATH, index };
}

static UsesPlainValue uses_plain_plain(void)
{
    return (UsesPlainValue){ USES_PLAIN_PLAIN, 0 };
}

static UsesPlainValue uses_plain_unknown_member(void)
{
    return (UsesPlainValue){ USES_PLAIN_OTHER, 1 };
}

static bool uses_plain_is_unknown_member(UsesPlainValue value)
{
    return value.kind == USES_PLAIN_OTHER && value.index == 1;
}

/// -1 if `name` is none of the methods that take a language.
static int uses_plain_method_named(const UsesPlainReader *reader, JSAtom name)
{
    for (int i = 0; i < USES_PLAIN_METHOD_COUNT; i++)
        if (reader->atoms[i] == name)
            return i;
    return -1;
}

static int uses_plain_method_of(const UsesPlainReader *reader, UsesPlainValue value)
{
    if (value.kind == USES_PLAIN_METHOD)
        return value.index;
    if (value.kind == USES_PLAIN_PATH && value.index >= USES_PLAIN_FIRST_NAMED)
        return uses_plain_method_named(reader, reader->paths[value.index].name);
    return -1;
}

/// The global `Intl`.
static bool uses_plain_is_intl(const UsesPlainReader *reader, uint32_t path)
{
    return path >= USES_PLAIN_FIRST_NAMED && reader->paths[path].parent == USES_PLAIN_ROOT && reader->paths[path].name == reader->atoms[USES_PLAIN_INTL];
}

/// A member of `Intl` that takes a language as its first argument: every one but two functions of `Intl` itself.
static bool uses_plain_takes_locales(const UsesPlainReader *reader, uint32_t path)
{
    if (path < USES_PLAIN_FIRST_NAMED || !uses_plain_is_intl(reader, reader->paths[path].parent))
        return false;
    JSAtom name = reader->paths[path].name;
    return name != reader->atoms[USES_PLAIN_SUPPORTED_VALUES_OF] && name != reader->atoms[USES_PLAIN_GET_CANONICAL_LOCALES];
}

static bool uses_plain_is_supported_locales_of(const UsesPlainReader *reader, uint32_t path)
{
    return path >= USES_PLAIN_FIRST_NAMED && reader->paths[path].name == reader->atoms[USES_PLAIN_SUPPORTED_LOCALES_OF]
        && uses_plain_takes_locales(reader, reader->paths[path].parent);
}

/// What is asked for as a language. Without an argument, or with a value that is no text and no object, none is.
static void uses_plain_note_locale(UsesPlainReader *reader, UsesPlainValue value)
{
    if (value.kind == USES_PLAIN_NOTHING || value.kind == USES_PLAIN_PLAIN)
        return;
    if (value.kind == USES_PLAIN_TEXT && reader->texts[value.index] == JS_ATOM_empty_string)
        return;
    if (value.kind != USES_PLAIN_TEXT && value.kind != USES_PLAIN_LIST)
        value = uses_plain_other();
    value.index = value.kind == USES_PLAIN_OTHER ? 0 : value.index;
    for (uint32_t i = 0; i < reader->locale_count; i++)
        if (reader->locales[i].value.kind == value.kind && reader->locales[i].value.index == value.index)
            return;
    if (reader->locale_count == reader->locale_size) {
        reader->locale_size = reader->locale_size ? reader->locale_size * 2 : 8;
        reader->locales = realloc(reader->locales, reader->locale_size * sizeof(*reader->locales));
        if (!reader->locales)
            abort();
    }
    reader->locales[reader->locale_count++] = (UsesPlainLocale){ value, reader->here };
}

static UsesPlainValue uses_plain_join(UsesPlainReader *reader, UsesPlainValue a, UsesPlainValue b);
static bool uses_plain_is_require(const UsesPlainReader *reader, uint32_t path);

static void uses_plain_assign(UsesPlainReader *reader, UsesPlainValue *place, UsesPlainValue value)
{
    UsesPlainValue joined = uses_plain_join(reader, *place, value);
    if (joined.kind == place->kind && joined.index == place->index)
        return;
    *place = joined;
    reader->is_changed = true;
}

/// From here on anybody may call the function, with anything.
static void uses_plain_open(UsesPlainReader *reader, UsesPlainFrame *frame)
{
    if (frame->is_open)
        return;
    frame->is_open = true;
    reader->is_changed = true;
    frame->next_to_open = reader->frames_to_open;
    reader->frames_to_open = frame;
    if (reader->opens_frames)
        return;
    reader->opens_frames = true;
    while ((frame = reader->frames_to_open)) {
        reader->frames_to_open = frame->next_to_open;
        for (int i = 0; i < frame->code->arg_count; i++)
            uses_plain_assign(reader, &frame->locals[i], uses_plain_other());
    }
    reader->opens_frames = false;
}

/// Somebody may add members to the object that the reader does not see.
static void uses_plain_open_object(UsesPlainReader *reader, UsesPlainValue value)
{
    if (value.kind != USES_PLAIN_OBJECT || reader->objects[value.index].is_open)
        return;
    reader->objects[value.index].is_open = true;
    reader->is_changed = true;
}

/// The value goes to where the reader does not follow it.
static void uses_plain_let_go(UsesPlainReader *reader, UsesPlainValue value)
{
    uses_plain_open_object(reader, value);
    if (value.kind == USES_PLAIN_PATH) {
        reader->paths[value.index].is_whole = true;
        uses_plain_note_first(&reader->paths[value.index].whole_at, reader->here);
    }
    else if (value.kind == USES_PLAIN_FUNCTION)
        uses_plain_open(reader, reader->frames[value.index]);
    else if (value.kind == USES_PLAIN_METHOD)
        uses_plain_note_locale(reader, uses_plain_other());
    else if (value.kind == USES_PLAIN_LIST)
        reader->lists[value.index].is_gone = true;
    else if (value.kind == USES_PLAIN_TEXT && uses_plain_method_named(reader, reader->texts[value.index]) >= 0)
        reader->lets_method_name_go = true;
}

static bool uses_plain_path_is(const UsesPlainReader *reader, UsesPlainValue value, uint32_t parent, const char *name)
{
    return value.kind == USES_PLAIN_PATH && value.index >= USES_PLAIN_FIRST_NAMED && reader->paths[value.index].parent == parent
        && uses_plain_atom_is(reader->ctx, reader->paths[value.index].name, name);
}

static bool uses_plain_names_process(JSContext *ctx, JSAtom atom)
{
    return uses_plain_atom_is(ctx, atom, "process") || uses_plain_atom_is(ctx, atom, "node:process");
}

/// The value under a constant name of the object at `parent`. What `Symbol` holds names nothing as a key, except `for`,
/// which is a function that makes such keys.
static UsesPlainValue uses_plain_member(UsesPlainReader *reader, uint32_t parent, JSAtom name)
{
    if (parent == USES_PLAIN_ROOT && uses_plain_names_global_object(reader->ctx, name))
        return uses_plain_path(USES_PLAIN_ROOT);
    if (parent == USES_PLAIN_ROOT && (name == JS_ATOM_undefined || name == JS_ATOM_NaN || name == JS_ATOM_Infinity))
        return uses_plain_plain();
    if (name == JS_ATOM_default && uses_plain_path_is(reader, uses_plain_path(parent), USES_PLAIN_ROOT, "process"))
        return uses_plain_path(parent);
    uint32_t index = USES_PLAIN_FIRST_NAMED;
    while (index < reader->path_count && (reader->paths[index].parent != parent || reader->paths[index].name != name))
        index++;
    if (index == reader->path_count) {
        uint8_t depth = reader->paths[parent].depth + 1;
        if (depth > USES_PLAIN_DEEPEST_PATH) {
            reader->paths[parent].is_whole = true;
            uses_plain_note_first(&reader->paths[parent].whole_at, reader->here);
            return uses_plain_other();
        }
        uses_plain_add_path(reader, parent, name, depth);
    }
    reader->paths[index].is_read = true;
    if (name != JS_ATOM_for && name != JS_ATOM_constructor && uses_plain_path_is(reader, uses_plain_path(parent), USES_PLAIN_ROOT, "Symbol"))
        return uses_plain_plain();
    return uses_plain_path(index);
}

/// The object of the global `process`, which is also what its module gives.
static UsesPlainValue uses_plain_process(UsesPlainReader *reader)
{
    JSAtom name = JS_NewAtom(reader->ctx, "process");
    UsesPlainValue process = uses_plain_member(reader, USES_PLAIN_ROOT, name);
    JS_FreeAtom(reader->ctx, name);
    return process;
}

/// What a place holds that got `a` first and `b` later. An object that may be there counts as being there, and so does a
/// function of the program beside a value that cannot be called: a destructuring reaches its source through `undefined`.
/// A value that is one of two, by the way that the program takes. One that may be `require` counts as `require`, since
/// bundled packages choose between it and a loader of their own.
static UsesPlainValue uses_plain_join(UsesPlainReader *reader, UsesPlainValue a, UsesPlainValue b)
{
    if (a.kind == b.kind && a.index == b.index)
        return a;
    if (a.kind == USES_PLAIN_NOTHING)
        return b;
    if (b.kind == USES_PLAIN_NOTHING)
        return a;
    if (a.kind == USES_PLAIN_FUNCTION && b.kind == USES_PLAIN_PLAIN)
        return a;
    if (a.kind == USES_PLAIN_PLAIN && b.kind == USES_PLAIN_FUNCTION)
        return b;
    if (a.kind == USES_PLAIN_PATH && b.kind == USES_PLAIN_PATH && (uses_plain_is_require(reader, a.index) || uses_plain_is_require(reader, b.index))) {
        bool is_first = uses_plain_is_require(reader, a.index);
        uses_plain_let_go(reader, is_first ? b : a);
        return is_first ? a : b;
    }
    if (a.kind == USES_PLAIN_MIXED || b.kind == USES_PLAIN_MIXED || (a.kind == USES_PLAIN_PATH && b.kind == USES_PLAIN_PATH)) {
        uses_plain_let_go(reader, a);
        uses_plain_let_go(reader, b);
        return (UsesPlainValue){ USES_PLAIN_MIXED, 0 };
    }
    if (a.kind == USES_PLAIN_CATCH || b.kind == USES_PLAIN_CATCH)
        reader->lost = "a handler and a value meet";
    if (a.kind != USES_PLAIN_PATH)
        uses_plain_let_go(reader, a);
    if (b.kind != USES_PLAIN_PATH)
        uses_plain_let_go(reader, b);
    if (a.kind == USES_PLAIN_PATH)
        return a;
    return b.kind == USES_PLAIN_PATH ? b : uses_plain_other();
}

/// The object that the instruction at hand makes.
static UsesPlainValue uses_plain_object(UsesPlainReader *reader)
{
    for (uint32_t i = 0; i < reader->object_count; i++)
        if (reader->objects[i].made_at.code == reader->here.code && reader->objects[i].made_at.position == reader->here.position)
            return (UsesPlainValue){ USES_PLAIN_OBJECT, i };
    if (reader->object_count == reader->object_size) {
        reader->object_size = reader->object_size ? reader->object_size * 2 : 64;
        reader->objects = realloc(reader->objects, reader->object_size * sizeof(*reader->objects));
        if (!reader->objects)
            abort();
    }
    reader->objects[reader->object_count] = (UsesPlainObject){ reader->here, false };
    return (UsesPlainValue){ USES_PLAIN_OBJECT, reader->object_count++ };
}

/// Which argument has the options, for a function whose options say which parts of the runtime it needs. -1 for any other.
static int uses_plain_place_of_options(const UsesPlainReader *reader, UsesPlainValue function)
{
    static const char *const names[] = { "serve", "listen", "connect" };
    if (function.kind != USES_PLAIN_PATH || function.index < USES_PLAIN_FIRST_NAMED)
        return -1;
    uint32_t parent = reader->paths[function.index].parent;
    JSAtom name = reader->paths[function.index].name;
    bool is_of_bun = uses_plain_path_is(reader, uses_plain_path(parent), USES_PLAIN_ROOT, "Bun");
    if ((is_of_bun || parent == USES_PLAIN_ROOT) && uses_plain_atom_is(reader->ctx, name, "fetch"))
        return 1;
    for (size_t i = 0; is_of_bun && i < countof(names); i++)
        if (uses_plain_atom_is(reader->ctx, name, names[i]))
            return 0;
    return -1;
}

static bool uses_plain_takes_options(const UsesPlainReader *reader, UsesPlainValue function)
{
    return uses_plain_place_of_options(reader, function) >= 0;
}

static void uses_plain_note_options(UsesPlainReader *reader, UsesPlainValue function, UsesPlainValue value)
{
    for (uint32_t i = 0; i < reader->option_count; i++) {
        UsesPlainOptions *known = &reader->options[i];
        if (known->at.code == reader->here.code && known->at.position == reader->here.position && known->path == function.index) {
            if (known->value.kind == USES_PLAIN_NOTHING)
                known->value = value;
            else if (known->value.kind != value.kind || known->value.index != value.index)
                known->value = uses_plain_other();
            return;
        }
    }
    if (reader->option_count == reader->option_size) {
        reader->option_size = reader->option_size ? reader->option_size * 2 : 8;
        reader->options = realloc(reader->options, reader->option_size * sizeof(*reader->options));
        if (!reader->options)
            abort();
    }
    reader->options[reader->option_count++] = (UsesPlainOptions){ reader->here, function.index, value };
}

/// `Bun.serve.apply(…)` and its kin hand over options that are not followed.
static void uses_plain_note_borrowed_options(UsesPlainReader *reader, UsesPlainValue function)
{
    static const char *const names[] = { "apply", "call", "bind" };
    if (function.kind != USES_PLAIN_PATH || function.index < USES_PLAIN_FIRST_NAMED)
        return;
    const UsesPlainPath *path = &reader->paths[function.index];
    UsesPlainValue holder = uses_plain_path(path->parent);
    for (size_t i = 0; uses_plain_takes_options(reader, holder) && i < countof(names); i++)
        if (uses_plain_atom_is(reader->ctx, path->name, names[i]))
            uses_plain_note_options(reader, holder, uses_plain_other());
}

static UsesPlainValue uses_plain_text(UsesPlainReader *reader, JSAtom atom)
{
    if (atom == JS_ATOM_NULL || __JS_AtomIsTaggedInt(atom))
        return uses_plain_other();
    return (UsesPlainValue){ USES_PLAIN_TEXT, uses_plain_add_atom(reader->ctx, &reader->texts, &reader->text_count, &reader->text_size, atom) };
}

static UsesPlainValue uses_plain_constant(UsesPlainReader *reader, JSValueConst value)
{
    if (!JS_IsString(value))
        return uses_plain_other();
    JSAtom atom = JS_ValueToAtom(reader->ctx, value);
    UsesPlainValue text = uses_plain_text(reader, atom);
    JS_FreeAtom(reader->ctx, atom);
    return text;
}

static void uses_plain_note_module(UsesPlainReader *reader, UsesPlainValue name, bool *unread, UsesPlainPlace *at)
{
    if (name.kind == USES_PLAIN_TEXT) {
        uses_plain_add_module(reader, reader->texts[name.index], reader->here);
    } else if (name.kind != USES_PLAIN_NOTHING) {
        *unread = true;
        uses_plain_note_first(at, reader->here);
    }
}

/// `require` itself, and whatever is named like a function that loads modules, wherever it was found.
static bool uses_plain_is_require(const UsesPlainReader *reader, uint32_t path)
{
    if (path < USES_PLAIN_FIRST_NAMED)
        return path == USES_PLAIN_REQUIRE;
    JSAtom name = reader->paths[path].name;
    return uses_plain_atom_is(reader->ctx, name, "require") || uses_plain_atom_is(reader->ctx, name, "getBuiltinModule") || uses_plain_atom_is(reader->ctx, name, "_load");
}

static bool uses_plain_is_main_module(const UsesPlainReader *reader, uint32_t path)
{
    return path >= USES_PLAIN_FIRST_NAMED && uses_plain_atom_is(reader->ctx, reader->paths[path].name, "mainModule")
        && uses_plain_path_is(reader, uses_plain_path(reader->paths[path].parent), USES_PLAIN_ROOT, "process");
}

/// Whoever has the value at `path` can get a module object from it, and with that load any module. An entry of
/// `require.cache` or `module.children` is one.
static bool uses_plain_hands_out_modules(const UsesPlainReader *reader, uint32_t path)
{
    for (;;) {
        if (path < USES_PLAIN_FIRST_NAMED)
            return false;
        if (uses_plain_is_main_module(reader, path))
            return true;
        JSAtom name = reader->paths[path].name;
        if (uses_plain_atom_is(reader->ctx, name, "constructor") || uses_plain_atom_is(reader->ctx, name, "parent") || uses_plain_atom_is(reader->ctx, name, "main")
            || uses_plain_atom_is(reader->ctx, name, "children") || uses_plain_atom_is(reader->ctx, name, "cache"))
            for (uint32_t above = reader->paths[path].parent; above != USES_PLAIN_ROOT; above = reader->paths[above].parent)
                if (above == USES_PLAIN_MODULE || uses_plain_is_require(reader, above) || uses_plain_is_main_module(reader, above))
                    return true;
        path = reader->paths[path].parent;
        if (path < USES_PLAIN_FIRST_NAMED || (!uses_plain_atom_is(reader->ctx, reader->paths[path].name, "cache") && !uses_plain_atom_is(reader->ctx, reader->paths[path].name, "children")))
            return false;
    }
}

/// A function that loads modules is called with `argument`, or handed on.
static void uses_plain_call(UsesPlainReader *reader, UsesPlainValue function, UsesPlainValue argument)
{
    if (function.kind != USES_PLAIN_PATH)
        return;
    reader->paths[function.index].is_called = true;
    uses_plain_note_first(&reader->paths[function.index].called_at, reader->here);
    if (uses_plain_is_require(reader, function.index))
        uses_plain_note_module(reader, argument, &reader->uses_plain_any_module, &reader->any_module_at);
    else if (function.index >= USES_PLAIN_FIRST_NAMED && uses_plain_is_require(reader, reader->paths[function.index].parent)) {
        reader->uses_plain_any_module = true;
        uses_plain_note_first(&reader->any_module_at, reader->here);
    }
}

static void uses_plain_push(UsesPlainWalk *walk, UsesPlainValue value)
{
    if (walk->now.depth == walk->capacity) {
        walk->reader->lost = "the stack is deeper than the function says";
        return;
    }
    walk->now.stack[walk->now.depth++] = value;
}

static UsesPlainValue uses_plain_pop(UsesPlainWalk *walk)
{
    if (walk->now.depth == 0) {
        walk->reader->lost = "the stack is empty";
        return uses_plain_other();
    }
    return walk->now.stack[--walk->now.depth];
}

static UsesPlainValue *uses_plain_top(UsesPlainWalk *walk, int below)
{
    if (walk->now.depth <= below) {
        walk->reader->lost = "the stack is empty";
        walk->missing = uses_plain_other();
        return &walk->missing;
    }
    return &walk->now.stack[walk->now.depth - 1 - below];
}

/// Replaces the `count` values on top by the ones that `order` names, `0` being the deepest of them.
static void uses_plain_rearrange(UsesPlainWalk *walk, int count, const char *order)
{
    UsesPlainValue values[8];
    for (int i = count - 1; i >= 0; i--)
        values[i] = uses_plain_pop(walk);
    for (; *order; order++)
        uses_plain_push(walk, values[*order - '0']);
}

static void uses_plain_arrive(UsesPlainWalk *walk, int position, int extra)
{
    if (position < 0 || position >= walk->frame->code->byte_code_len) {
        walk->reader->lost = "a jump leaves the function";
        return;
    }
    int depth = walk->now.depth;
    for (int i = 0; i < extra; i++)
        uses_plain_push(walk, uses_plain_other());
    UsesPlainState *at = &walk->at[position];
    if (!at->stack) {
        at->stack = uses_plain_allocate(walk->now.depth, sizeof(*at->stack));
        memcpy(at->stack, walk->now.stack, walk->now.depth * sizeof(*at->stack));
        at->depth = walk->now.depth;
        walk->waiting[walk->waiting_count++] = position;
    } else if (at->depth != walk->now.depth) {
        walk->reader->lost = "two ways to a place have stacks of different depth";
    } else {
        bool is_changed = false;
        for (int i = 0; i < at->depth; i++) {
            UsesPlainValue joined = uses_plain_join(walk->reader, at->stack[i], walk->now.stack[i]);
            is_changed |= joined.kind != at->stack[i].kind || joined.index != at->stack[i].index;
            at->stack[i] = joined;
        }
        bool is_waiting = false;
        for (int i = 0; is_changed && i < walk->waiting_count; i++)
            is_waiting |= walk->waiting[i] == position;
        if (is_changed && !is_waiting)
            walk->waiting[walk->waiting_count++] = position;
    }
    walk->now.depth = depth;
}

static bool uses_plain_is_get_prototype_of(const UsesPlainReader *reader, UsesPlainValue function)
{
    if (function.kind != USES_PLAIN_PATH || function.index < USES_PLAIN_FIRST_NAMED)
        return false;
    UsesPlainValue holder = uses_plain_path(reader->paths[function.index].parent);
    return uses_plain_atom_is(reader->ctx, reader->paths[function.index].name, "getPrototypeOf")
        && (uses_plain_path_is(reader, holder, USES_PLAIN_ROOT, "Object") || uses_plain_path_is(reader, holder, USES_PLAIN_ROOT, "Reflect"));
}

/// The value under a constant name. The prototype of a function stands for the function: both lead to the same
/// `constructor`. A method that takes a language and is called by `call`, `apply` or `bind` can get any, and so can
/// whatever is read as `Intl` from an object that the reader does not know.
static UsesPlainValue uses_plain_field(UsesPlainReader *reader, UsesPlainValue object, JSAtom name)
{
    if (name == reader->atoms[USES_PLAIN_CALL] || name == reader->atoms[USES_PLAIN_APPLY] || name == reader->atoms[USES_PLAIN_BIND]) {
        if (uses_plain_method_of(reader, object) >= 0)
            uses_plain_note_locale(reader, uses_plain_other());
        if (uses_plain_is_unknown_member(object)) {
            reader->calls_unknown_member = true;
            uses_plain_note_first(&reader->unknown_member_at, reader->here);
            reader->calls_computed_name = true;
            uses_plain_note_first(&reader->computed_call_at, reader->here);
        }
    }
    if (object.kind == USES_PLAIN_PATH)
        return uses_plain_member(reader, object.index, name);
    if (name == reader->atoms[USES_PLAIN_INTL] && object.kind != USES_PLAIN_NOTHING)
        uses_plain_note_locale(reader, uses_plain_other());
    int method = uses_plain_method_named(reader, name);
    if (method >= 0)
        return object.kind == USES_PLAIN_NOTHING ? object : (UsesPlainValue){ USES_PLAIN_METHOD, method };
    if (object.kind == USES_PLAIN_FUNCTION && name == JS_ATOM___proto__)
        return object;
    return uses_plain_other();
}

static UsesPlainValue uses_plain_result(UsesPlainReader *reader, UsesPlainValue function, UsesPlainValue argument)
{
    if (function.kind == USES_PLAIN_PATH && uses_plain_is_require(reader, function.index) && argument.kind == USES_PLAIN_TEXT
        && uses_plain_names_process(reader->ctx, reader->texts[argument.index]))
        return uses_plain_process(reader);
    if (argument.kind == USES_PLAIN_FUNCTION && uses_plain_is_get_prototype_of(reader, function))
        return argument;
    if (uses_plain_path_is(reader, function, USES_PLAIN_ROOT, "Symbol"))
        return uses_plain_plain();
    bool is_member = function.kind == USES_PLAIN_PATH && function.index >= USES_PLAIN_FIRST_NAMED;
    if (is_member && uses_plain_atom_is(reader->ctx, reader->paths[function.index].name, "for") && uses_plain_path_is(reader, uses_plain_path(reader->paths[function.index].parent), USES_PLAIN_ROOT, "Symbol"))
        return uses_plain_plain();
    return uses_plain_other();
}

static void uses_plain_read_computed(UsesPlainWalk *walk, UsesPlainValue object, UsesPlainValue key, UsesPlainValue *value)
{
    *value = uses_plain_other();
    if (object.kind == USES_PLAIN_FUNCTION) {
        bool is_text = key.kind == USES_PLAIN_TEXT;
        if (is_text ? walk->reader->texts[key.index] == JS_ATOM_constructor : key.kind != USES_PLAIN_PLAIN && key.kind != USES_PLAIN_NOTHING)
            uses_plain_runs_text(walk->reader, "the constructor of a function");
        uses_plain_let_go(walk->reader, object);
        if (is_text)
            *value = uses_plain_field(walk->reader, object, walk->reader->texts[key.index]);
    }
    if (object.kind == USES_PLAIN_PATH && key.kind == USES_PLAIN_PLAIN && uses_plain_hands_out_modules(walk->reader, object.index))
        uses_plain_let_go(walk->reader, object);
    if (key.kind == USES_PLAIN_NOTHING || key.kind == USES_PLAIN_PLAIN)
        return;
    if (key.kind == USES_PLAIN_TEXT) {
        if (object.kind != USES_PLAIN_FUNCTION)
            *value = uses_plain_field(walk->reader, object, walk->reader->texts[key.index]);
        return;
    }
    *value = uses_plain_unknown_member();
    if (object.kind == USES_PLAIN_PATH)
        uses_plain_let_go(walk->reader, object);
}

static void uses_plain_write(UsesPlainWalk *walk, UsesPlainValue object, JSAtom name, UsesPlainValue value)
{
    uses_plain_let_go(walk->reader, value);
    if (object.kind == USES_PLAIN_OBJECT)
        return;
    if (object.kind != USES_PLAIN_PATH) {
        uses_plain_let_go(walk->reader, object);
        return;
    }
    UsesPlainValue member = uses_plain_member(walk->reader, object.index, name);
    if (member.kind == USES_PLAIN_PATH)
        walk->reader->paths[member.index].is_written = true;
}

typedef struct UsesPlainArguments {
    int count;
    UsesPlainValue first;
    UsesPlainValue second;
} UsesPlainArguments;

/// What stands on the stack below `count` arguments, and the first two of them. The arguments stay.
static UsesPlainArguments uses_plain_arguments(UsesPlainWalk *walk, int count)
{
    UsesPlainArguments arguments = { count, uses_plain_plain(), uses_plain_plain() };
    if (count > 0)
        arguments.first = *uses_plain_top(walk, count - 1);
    if (count > 1)
        arguments.second = *uses_plain_top(walk, count - 2);
    return arguments;
}

/// Takes `count` arguments off the stack. A function that is known by itself gets them, any other may do anything with
/// them. A list that is asked for as a language is read and not kept. A function about which nothing is known yet may
/// become one that takes a language, and a list that has got away cannot come back.
static void uses_plain_take_arguments(UsesPlainWalk *walk, int count, UsesPlainValue function)
{
    UsesPlainReader *reader = walk->reader;
    UsesPlainFrame *called = function.kind == USES_PLAIN_FUNCTION ? reader->frames[function.index] : NULL;
    bool takes_options = uses_plain_takes_options(reader, function);
    uses_plain_note_borrowed_options(reader, function);
    UsesPlainValue value = uses_plain_plain();
    int language = -1;
    int method = uses_plain_method_of(reader, function);
    if (method >= 0)
        language = method == USES_PLAIN_LOCALE_COMPARE;
    else if (function.kind == USES_PLAIN_PATH && (uses_plain_takes_locales(reader, function.index) || uses_plain_is_supported_locales_of(reader, function.index)))
        language = 0;
    int place_of_options = uses_plain_place_of_options(reader, function);
    for (int i = count - 1; i >= 0; i--) {
        value = uses_plain_pop(walk);
        if (called && i < called->code->arg_count)
            uses_plain_assign(reader, &called->locals[i], value);
        if (takes_options && i == place_of_options)
            uses_plain_note_options(reader, function, value);
        if (takes_options && i == place_of_options && value.kind == USES_PLAIN_OBJECT)
            continue;
        bool is_read_only = value.kind == USES_PLAIN_LIST && (i == language || (function.kind == USES_PLAIN_NOTHING && i < 2));
        if ((!called || called->reads_all_arguments) && !is_read_only)
            uses_plain_let_go(reader, value);
    }
    for (int i = count; called && i < called->code->arg_count; i++)
        uses_plain_assign(reader, &called->locals[i], uses_plain_plain());
}

/// `function` is called, with a spread argument list if `is_spread`.
static void uses_plain_ask_for_locales(UsesPlainReader *reader, UsesPlainValue function, UsesPlainArguments arguments, bool is_spread)
{
    if (uses_plain_is_unknown_member(function)) {
        reader->calls_computed_name = true;
        uses_plain_note_first(&reader->computed_call_at, reader->here);
    }
    if (uses_plain_is_unknown_member(function) && (arguments.count || is_spread)) {
        reader->calls_unknown_member = true;
        uses_plain_note_first(&reader->unknown_member_at, reader->here);
    }
    int method = uses_plain_method_of(reader, function);
    if (method < 0 && !(function.kind == USES_PLAIN_PATH && (uses_plain_takes_locales(reader, function.index) || uses_plain_is_supported_locales_of(reader, function.index))))
        return;
    uses_plain_note_locale(reader, is_spread ? uses_plain_other() : method == USES_PLAIN_LOCALE_COMPARE ? arguments.second : arguments.first);
}

/// The array of `count` values. One of constant texts can be asked for as a language.
static UsesPlainValue uses_plain_array(UsesPlainWalk *walk, int count)
{
    UsesPlainReader *reader = walk->reader;
    uint32_t *texts = uses_plain_allocate(count, sizeof(*texts));
    bool is_list = true;
    for (int i = 0; i < count; i++) {
        UsesPlainValue value = *uses_plain_top(walk, count - 1 - i);
        is_list &= value.kind == USES_PLAIN_TEXT;
        texts[i] = value.index;
    }
    uses_plain_take_arguments(walk, count, uses_plain_other());
    if (!is_list) {
        free(texts);
        return uses_plain_other();
    }
    uint32_t index = 0;
    while (index < reader->list_count && (reader->lists[index].made_at.code != reader->here.code || reader->lists[index].made_at.position != reader->here.position))
        index++;
    if (index == reader->list_count) {
        if (reader->list_count == reader->list_size) {
            reader->list_size = reader->list_size ? reader->list_size * 2 : 8;
            reader->lists = realloc(reader->lists, reader->list_size * sizeof(*reader->lists));
            if (!reader->lists)
                abort();
        }
        reader->lists[reader->list_count++] = (UsesPlainList){ .made_at = reader->here };
    }
    free(reader->lists[index].texts);
    reader->lists[index].texts = texts;
    reader->lists[index].count = count;
    return (UsesPlainValue){ USES_PLAIN_LIST, index };
}

/// The object that a method is called on goes to the method. The runtime's own methods do not hand it on, except `valueOf`,
/// which returns it. A function of the program that was stored there does what it likes with it, see `uses_plain_report`.
static void uses_plain_call_method(UsesPlainWalk *walk, UsesPlainValue receiver, UsesPlainValue function)
{
    UsesPlainReader *reader = walk->reader;
    if (receiver.kind != USES_PLAIN_PATH) {
        uses_plain_let_go(reader, receiver);
        return;
    }
    if (function.kind == USES_PLAIN_PATH && uses_plain_atom_is(reader->ctx, reader->paths[function.index].name, "valueOf"))
        uses_plain_let_go(reader, receiver);
    else if (function.kind == USES_PLAIN_PATH && reader->paths[function.index].parent == receiver.index && function.index >= USES_PLAIN_FIRST_NAMED)
        reader->paths[function.index].is_called_as_member = true;
    else if (function.kind != USES_PLAIN_NOTHING)
        uses_plain_let_go(reader, receiver);
}

/// The callee of a call that hands over its arguments in a way that is not followed.
static void uses_plain_let_go_of_function(UsesPlainReader *reader, UsesPlainValue function)
{
    if (function.kind == USES_PLAIN_FUNCTION)
        uses_plain_let_go(reader, function);
}

static UsesPlainValue uses_plain_function(UsesPlainWalk *walk, JSValueConst code)
{
    for (UsesPlainFrame *frame = walk->frame->next; frame; frame = frame->next)
        if (frame->parent == walk->frame && frame->code == JS_VALUE_GET_PTR(code))
            return (UsesPlainValue){ USES_PLAIN_FUNCTION, frame->index };
    return uses_plain_other();
}

static UsesPlainValue *uses_plain_local(UsesPlainWalk *walk, int index, bool is_argument)
{
    return &walk->frame->locals[is_argument ? index : walk->frame->code->arg_count + index];
}

static UsesPlainValue *uses_plain_captured(UsesPlainWalk *walk, int index)
{
    return walk->frame->captured[index];
}

static void uses_plain_put(UsesPlainWalk *walk, UsesPlainValue *place)
{
    uses_plain_assign(walk->reader, place, uses_plain_pop(walk));
}

/// Moves on by the counts of the instruction table. What an unknown instruction takes, it may use entirely.
static void uses_plain_step_by_table(UsesPlainWalk *walk, const JSOpCode *shape, bool is_harmless)
{
    for (int i = 0; i < shape->n_pop; i++) {
        UsesPlainValue value = uses_plain_pop(walk);
        if (!is_harmless)
            uses_plain_let_go(walk->reader, value);
    }
    for (int i = 0; i < shape->n_push; i++)
        uses_plain_push(walk, uses_plain_other());
}

/// Takes what a member of an object that the program writes out gets, and gives false for any other object. `depth` is how
/// deep the object lies below the value, with the name between them if that is computed.
static bool uses_plain_define(UsesPlainWalk *walk, int depth)
{
    UsesPlainValue object = *uses_plain_top(walk, depth);
    if (object.kind != USES_PLAIN_OBJECT)
        return false;
    uses_plain_let_go(walk->reader, uses_plain_pop(walk));
    if (depth < 2)
        return true;
    UsesPlainValue key = *uses_plain_top(walk, 0);
    if (key.kind != USES_PLAIN_TEXT && key.kind != USES_PLAIN_PLAIN && key.kind != USES_PLAIN_NOTHING)
        uses_plain_open_object(walk->reader, object);
    return true;
}

static int32_t uses_plain_offset(const uint8_t *at, int format)
{
    switch (format) {
    case OP_FMT_label8:
        return (int8_t)at[1] + 1;
    case OP_FMT_label16:
        return (int16_t)get_u16(at + 1) + 1;
    case OP_FMT_atom_label_u8:
        return (int32_t)get_u32(at + 5) + 5;
    default:
        return (int32_t)get_u32(at + 1) + 1;
    }
}

/// The constructor of a function makes a function from text. The constructor of a value is followed only where it is
/// asked for twice in a row, since a value that is not a function of the program is not known.
static void uses_plain_check_constructor(UsesPlainWalk *walk, int position, UsesPlainValue object)
{
    const JSFunctionBytecode *code = walk->frame->code;
    const uint8_t *at = code->byte_code_buf + position;
    if (get_u32(at + 1) != JS_ATOM_constructor)
        return;
    int next = position + short_opcode_info(at[0]).size;
    bool is_twice = next < code->byte_code_len && (code->byte_code_buf[next] == OP_get_field || code->byte_code_buf[next] == OP_get_field2)
        && get_u32(code->byte_code_buf + next + 1) == JS_ATOM_constructor;
    if (object.kind == USES_PLAIN_FUNCTION || is_twice)
        uses_plain_runs_text(walk->reader, "the constructor of a function");
}

/// Runs the instruction at `position` on the model. False if the next one in the text is not reached from it.
/// Whoever writes to the `arguments` of a sloppy function writes to its parameters.
static bool uses_plain_step(UsesPlainWalk *walk, int position)
{
    UsesPlainReader *reader = walk->reader;
    JSFunctionBytecode *code = walk->frame->code;
    const uint8_t *at = code->byte_code_buf + position;
    int operation = at[0];
    reader->here = (UsesPlainPlace){ code, position };
    const JSOpCode *shape = &short_opcode_info(operation);
    UsesPlainValue value, object, key;
    UsesPlainArguments arguments;

    switch (operation) {
    case OP_drop: uses_plain_pop(walk); return true;
    case OP_nip: uses_plain_rearrange(walk, 2, "1"); return true;
    case OP_nip1: uses_plain_rearrange(walk, 3, "12"); return true;
    case OP_dup: uses_plain_rearrange(walk, 1, "00"); return true;
    case OP_dup1: uses_plain_rearrange(walk, 2, "001"); return true;
    case OP_dup2: uses_plain_rearrange(walk, 2, "0101"); return true;
    case OP_dup3: uses_plain_rearrange(walk, 3, "012012"); return true;
    case OP_insert2: uses_plain_rearrange(walk, 2, "101"); return true;
    case OP_insert3: uses_plain_rearrange(walk, 3, "2012"); return true;
    case OP_insert4: uses_plain_rearrange(walk, 4, "30123"); return true;
    case OP_perm3: uses_plain_rearrange(walk, 3, "102"); return true;
    case OP_perm4: uses_plain_rearrange(walk, 4, "2013"); return true;
    case OP_perm5: uses_plain_rearrange(walk, 5, "30124"); return true;
    case OP_swap: uses_plain_rearrange(walk, 2, "10"); return true;
    case OP_swap2: uses_plain_rearrange(walk, 4, "2301"); return true;
    case OP_rot3l: uses_plain_rearrange(walk, 3, "120"); return true;
    case OP_rot3r: uses_plain_rearrange(walk, 3, "201"); return true;
    case OP_rot4l: uses_plain_rearrange(walk, 4, "1230"); return true;
    case OP_rot5l: uses_plain_rearrange(walk, 5, "12340"); return true;
    case OP_check_object:
    case OP_to_object:
    case OP_to_propkey:
    case OP_to_propkey2:
    case OP_set_name:
        return true;
    case OP_undefined:
    case OP_null:
    case OP_push_false:
    case OP_push_true:
    case OP_push_i32:
    case OP_push_i8:
    case OP_push_i16:
    case OP_push_minus1 ... OP_push_7:
        uses_plain_push(walk, uses_plain_plain());
        return true;
    case OP_fclosure:
        uses_plain_push(walk, uses_plain_function(walk, code->cpool[get_u32(at + 1)]));
        return true;
    case OP_fclosure8:
        uses_plain_push(walk, uses_plain_function(walk, code->cpool[at[1]]));
        return true;

    case OP_push_atom_value:
        uses_plain_push(walk, uses_plain_text(reader, get_u32(at + 1)));
        return true;
    case OP_push_const:
        uses_plain_push(walk, uses_plain_constant(reader, code->cpool[get_u32(at + 1)]));
        return true;
    case OP_push_const8:
        uses_plain_push(walk, uses_plain_constant(reader, code->cpool[at[1]]));
        return true;
    case OP_push_this:
        uses_plain_push(walk, code->is_strict_mode ? uses_plain_other() : uses_plain_path(USES_PLAIN_ROOT));
        return true;
    case OP_special_object:
        if (at[1] == OP_SPECIAL_OBJECT_THIS_FUNC)
            uses_plain_open(reader, walk->frame);
        for (int i = 0; at[1] == OP_SPECIAL_OBJECT_MAPPED_ARGUMENTS && i < code->arg_count; i++)
            uses_plain_assign(reader, uses_plain_local(walk, i, true), uses_plain_other());
        uses_plain_push(walk, at[1] == OP_SPECIAL_OBJECT_IMPORT_META ? uses_plain_path(USES_PLAIN_META) : uses_plain_other());
        return true;

    case OP_get_var:
    case OP_get_var_undef:
        uses_plain_push(walk, uses_plain_member(reader, USES_PLAIN_ROOT, get_u32(at + 1)));
        return true;
    case OP_put_var:
    case OP_put_var_init:
        uses_plain_write(walk, uses_plain_path(USES_PLAIN_ROOT), get_u32(at + 1), uses_plain_pop(walk));
        return true;
    case OP_regexp:
        uses_plain_member(reader, USES_PLAIN_ROOT, JS_ATOM_RegExp);
        uses_plain_pop(walk);
        uses_plain_pop(walk);
        uses_plain_push(walk, uses_plain_other());
        return true;
    case OP_make_var_ref:
        uses_plain_member(reader, USES_PLAIN_ROOT, get_u32(at + 1));
        uses_plain_push(walk, uses_plain_other());
        uses_plain_push(walk, uses_plain_other());
        return true;

    case OP_make_loc_ref:
    case OP_make_arg_ref:
    case OP_make_var_ref_ref: {
        int index = get_u16(at + 5);
        UsesPlainValue *place = operation == OP_make_var_ref_ref ? uses_plain_captured(walk, index) : uses_plain_local(walk, index, operation == OP_make_arg_ref);
        uses_plain_let_go(reader, *place);
        uses_plain_assign(reader, place, uses_plain_other());
        uses_plain_push(walk, uses_plain_other());
        uses_plain_push(walk, uses_plain_other());
        return true;
    }

    case OP_get_field:
        uses_plain_check_constructor(walk, position, *uses_plain_top(walk, 0));
        object = uses_plain_pop(walk);
        if (object.kind == USES_PLAIN_FUNCTION)
            uses_plain_let_go(reader, object);
        uses_plain_push(walk, uses_plain_field(reader, object, get_u32(at + 1)));
        return true;
    case OP_get_field2:
        uses_plain_check_constructor(walk, position, *uses_plain_top(walk, 0));
        object = *uses_plain_top(walk, 0);
        uses_plain_push(walk, uses_plain_field(reader, object, get_u32(at + 1)));
        return true;
    case OP_put_field:
        value = uses_plain_pop(walk);
        uses_plain_write(walk, uses_plain_pop(walk), get_u32(at + 1), value);
        return true;
    case OP_get_array_el:
        key = uses_plain_pop(walk);
        uses_plain_read_computed(walk, uses_plain_pop(walk), key, &value);
        uses_plain_push(walk, value);
        return true;
    case OP_get_array_el2:
        key = uses_plain_pop(walk);
        uses_plain_read_computed(walk, *uses_plain_top(walk, 0), key, &value);
        uses_plain_push(walk, value);
        return true;
    case OP_put_array_el:
        value = uses_plain_pop(walk);
        key = uses_plain_pop(walk);
        object = uses_plain_pop(walk);
        uses_plain_let_go(reader, value);
        if (key.kind == USES_PLAIN_TEXT)
            uses_plain_write(walk, object, reader->texts[key.index], value);
        else if (key.kind != USES_PLAIN_NOTHING && (key.kind != USES_PLAIN_PLAIN || object.kind == USES_PLAIN_LIST))
            uses_plain_let_go(reader, object);
        return true;
    case OP_get_super_value:
        key = uses_plain_pop(walk);
        uses_plain_let_go(reader, uses_plain_pop(walk));
        uses_plain_let_go(reader, uses_plain_pop(walk));
        if (key.kind == USES_PLAIN_TEXT && uses_plain_method_named(reader, reader->texts[key.index]) >= 0) {
            uses_plain_push(walk, (UsesPlainValue){ USES_PLAIN_METHOD, uses_plain_method_named(reader, reader->texts[key.index]) });
            return true;
        }
        uses_plain_let_go(reader, key);
        uses_plain_push(walk, uses_plain_other());
        return true;
    case OP_in:
        object = uses_plain_pop(walk);
        key = uses_plain_pop(walk);
        if (object.kind == USES_PLAIN_PATH && key.kind == USES_PLAIN_TEXT)
            uses_plain_member(reader, object.index, reader->texts[key.index]);
        uses_plain_let_go(reader, key);
        uses_plain_push(walk, uses_plain_other());
        return true;

    case OP_typeof:
    case OP_typeof_is_undefined:
    case OP_typeof_is_function:
    case OP_is_undefined:
    case OP_is_null:
    case OP_is_undefined_or_null:
    case OP_lnot:
    case OP_strict_eq:
    case OP_strict_neq:
    case OP_eq:
    case OP_neq:
    case OP_instanceof:
    case OP_get_length:
        uses_plain_step_by_table(walk, shape, true);
        return true;

    case OP_get_loc: uses_plain_push(walk, *uses_plain_local(walk, get_u16(at + 1), false)); return true;
    case OP_get_loc_check: uses_plain_push(walk, *uses_plain_local(walk, get_u16(at + 1), false)); return true;
    case OP_get_loc8: uses_plain_push(walk, *uses_plain_local(walk, at[1], false)); return true;
    case OP_get_loc0 ... OP_get_loc3: uses_plain_push(walk, *uses_plain_local(walk, operation - OP_get_loc0, false)); return true;
    case OP_get_loc0_loc1:
        uses_plain_push(walk, *uses_plain_local(walk, 0, false));
        uses_plain_push(walk, *uses_plain_local(walk, 1, false));
        return true;
    case OP_put_loc:
    case OP_put_loc_check:
    case OP_put_loc_check_init:
        uses_plain_put(walk, uses_plain_local(walk, get_u16(at + 1), false));
        return true;
    case OP_put_loc8: uses_plain_put(walk, uses_plain_local(walk, at[1], false)); return true;
    case OP_put_loc0 ... OP_put_loc3: uses_plain_put(walk, uses_plain_local(walk, operation - OP_put_loc0, false)); return true;
    case OP_set_loc: uses_plain_assign(reader, uses_plain_local(walk, get_u16(at + 1), false), *uses_plain_top(walk, 0)); return true;
    case OP_set_loc8: uses_plain_assign(reader, uses_plain_local(walk, at[1], false), *uses_plain_top(walk, 0)); return true;
    case OP_set_loc0 ... OP_set_loc3: uses_plain_assign(reader, uses_plain_local(walk, operation - OP_set_loc0, false), *uses_plain_top(walk, 0)); return true;
    case OP_inc_loc:
    case OP_dec_loc:
        uses_plain_assign(reader, uses_plain_local(walk, at[1], false), uses_plain_other());
        return true;
    case OP_add_loc:
        uses_plain_let_go(reader, uses_plain_pop(walk));
        uses_plain_assign(reader, uses_plain_local(walk, at[1], false), uses_plain_other());
        return true;
    case OP_get_arg: uses_plain_push(walk, *uses_plain_local(walk, get_u16(at + 1), true)); return true;
    case OP_get_arg0 ... OP_get_arg3: uses_plain_push(walk, *uses_plain_local(walk, operation - OP_get_arg0, true)); return true;
    case OP_put_arg: uses_plain_put(walk, uses_plain_local(walk, get_u16(at + 1), true)); return true;
    case OP_put_arg0 ... OP_put_arg3: uses_plain_put(walk, uses_plain_local(walk, operation - OP_put_arg0, true)); return true;
    case OP_set_arg: uses_plain_assign(reader, uses_plain_local(walk, get_u16(at + 1), true), *uses_plain_top(walk, 0)); return true;
    case OP_set_arg0 ... OP_set_arg3: uses_plain_assign(reader, uses_plain_local(walk, operation - OP_set_arg0, true), *uses_plain_top(walk, 0)); return true;
    case OP_get_var_ref:
    case OP_get_var_ref_check:
        uses_plain_push(walk, *uses_plain_captured(walk, get_u16(at + 1)));
        return true;
    case OP_get_var_ref0 ... OP_get_var_ref3: uses_plain_push(walk, *uses_plain_captured(walk, operation - OP_get_var_ref0)); return true;
    case OP_put_var_ref:
    case OP_put_var_ref_check:
    case OP_put_var_ref_check_init:
        uses_plain_put(walk, uses_plain_captured(walk, get_u16(at + 1)));
        return true;
    case OP_put_var_ref0 ... OP_put_var_ref3: uses_plain_put(walk, uses_plain_captured(walk, operation - OP_put_var_ref0)); return true;
    case OP_set_var_ref: uses_plain_assign(reader, uses_plain_captured(walk, get_u16(at + 1)), *uses_plain_top(walk, 0)); return true;
    case OP_set_var_ref0 ... OP_set_var_ref3: uses_plain_assign(reader, uses_plain_captured(walk, operation - OP_set_var_ref0), *uses_plain_top(walk, 0)); return true;

    case OP_call0 ... OP_call3:
    case OP_call:
    case OP_tail_call:
    case OP_call_method:
    case OP_tail_call_method: {
        bool is_method = operation == OP_call_method || operation == OP_tail_call_method;
        int count = operation >= OP_call0 && operation <= OP_call3 ? operation - OP_call0 : get_u16(at + 1);
        arguments = uses_plain_arguments(walk, count);
        key = *uses_plain_top(walk, count);
        uses_plain_take_arguments(walk, count, key);
        uses_plain_pop(walk);
        if (is_method)
            uses_plain_call_method(walk, uses_plain_pop(walk), key);
        uses_plain_call(reader, key, arguments.first);
        uses_plain_ask_for_locales(reader, key, arguments, false);
        if (operation == OP_tail_call || operation == OP_tail_call_method) {
            uses_plain_let_go(reader, uses_plain_result(reader, key, arguments.first));
            return false;
        }
        uses_plain_push(walk, uses_plain_result(reader, key, arguments.first));
        return true;
    }
    case OP_call_constructor: {
        int count = get_u16(at + 1);
        arguments = uses_plain_arguments(walk, count);
        key = *uses_plain_top(walk, count + 1);
        uses_plain_take_arguments(walk, count, key.kind == USES_PLAIN_PATH || key.kind == USES_PLAIN_NOTHING ? key : uses_plain_other());
        uses_plain_let_go_of_function(reader, uses_plain_pop(walk));
        key = uses_plain_pop(walk);
        uses_plain_let_go_of_function(reader, key);
        uses_plain_call(reader, key, arguments.first);
        uses_plain_ask_for_locales(reader, key, arguments, false);
        uses_plain_push(walk, uses_plain_result(reader, key, arguments.first));
        return true;
    }
    case OP_array_from:
        uses_plain_push(walk, uses_plain_array(walk, get_u16(at + 1)));
        return true;
    case OP_object_from:
        uses_plain_take_arguments(walk, get_u16(at + 1), uses_plain_other());
        uses_plain_push(walk, uses_plain_object(reader));
        return true;
    case OP_apply_eval:
        uses_plain_runs_text(reader, "eval");
        uses_plain_step_by_table(walk, shape, false);
        return true;
    case OP_eval:
        uses_plain_runs_text(reader, "eval");
        for (UsesPlainFrame *frame = reader->first; frame; frame = frame->next)
            uses_plain_open(reader, frame);
        uses_plain_take_arguments(walk, get_u16(at + 1), uses_plain_other());
        uses_plain_pop(walk);
        uses_plain_push(walk, uses_plain_other());
        return true;
    case OP_apply:
        uses_plain_let_go(reader, uses_plain_pop(walk));
        object = uses_plain_pop(walk);
        value = uses_plain_pop(walk);
        uses_plain_let_go_of_function(reader, value);
        if (uses_plain_takes_options(reader, value))
            uses_plain_note_options(reader, value, uses_plain_other());
        uses_plain_note_borrowed_options(reader, value);
        uses_plain_call_method(walk, object, value);
        uses_plain_call(reader, value, uses_plain_other());
        uses_plain_ask_for_locales(reader, value, (UsesPlainArguments){ 0 }, true);
        uses_plain_push(walk, uses_plain_other());
        return true;
    case OP_import:
        uses_plain_pop(walk);
        value = uses_plain_pop(walk);
        if (value.kind == USES_PLAIN_TEXT && uses_plain_names_process(reader->ctx, reader->texts[value.index]))
            uses_plain_let_go(reader, uses_plain_process(reader));
        uses_plain_note_module(reader, value, &reader->imports_any_module, &reader->any_import_at);
        uses_plain_push(walk, uses_plain_other());
        return true;

    case OP_object:
        uses_plain_push(walk, uses_plain_object(reader));
        return true;
    case OP_define_field:
    case OP_define_method:
        if (!uses_plain_define(walk, 1))
            uses_plain_step_by_table(walk, shape, false);
        return true;
    case OP_define_array_el:
        if (!uses_plain_define(walk, 2))
            uses_plain_step_by_table(walk, shape, false);
        return true;
    case OP_define_method_computed:
        if (!uses_plain_define(walk, 2))
            uses_plain_step_by_table(walk, shape, false);
        else
            uses_plain_pop(walk);
        return true;
    case OP_copy_data_properties:
        value = *uses_plain_top(walk, (at[1] >> 2) & 7);
        if (value.kind != USES_PLAIN_OBJECT || reader->objects[value.index].is_open)
            uses_plain_open_object(reader, *uses_plain_top(walk, at[1] & 3));
        if (value.kind != USES_PLAIN_OBJECT)
            uses_plain_let_go(reader, value);
        return true;
    case OP_for_in_next:
    case OP_for_of_next:
        uses_plain_push(walk, uses_plain_other());
        uses_plain_push(walk, uses_plain_other());
        return true;
    case OP_for_of_start:
    case OP_for_await_of_start:
        uses_plain_let_go(reader, uses_plain_pop(walk));
        uses_plain_push(walk, uses_plain_other());
        uses_plain_push(walk, uses_plain_other());
        uses_plain_push(walk, (UsesPlainValue){ USES_PLAIN_CATCH, 0 });
        return true;
    case OP_iterator_next:
    case OP_iterator_call:
        uses_plain_let_go(reader, uses_plain_pop(walk));
        uses_plain_push(walk, uses_plain_other());
        if (operation == OP_iterator_call)
            uses_plain_push(walk, uses_plain_other());
        return true;

    case OP_goto:
    case OP_goto8:
    case OP_goto16:
        uses_plain_arrive(walk, position + uses_plain_offset(at, shape->fmt), 0);
        return false;
    case OP_if_true:
    case OP_if_false:
    case OP_if_true8:
    case OP_if_false8:
        uses_plain_pop(walk);
        uses_plain_arrive(walk, position + uses_plain_offset(at, shape->fmt), 0);
        return true;
    case OP_catch:
        uses_plain_arrive(walk, position + uses_plain_offset(at, shape->fmt), 1);
        uses_plain_push(walk, (UsesPlainValue){ USES_PLAIN_CATCH, 0 });
        return true;
    case OP_gosub:
        uses_plain_arrive(walk, position + uses_plain_offset(at, shape->fmt), 1);
        return true;
    case OP_nip_catch:
        value = uses_plain_pop(walk);
        while (!reader->lost && uses_plain_pop(walk).kind != USES_PLAIN_CATCH)
            ;
        uses_plain_push(walk, value);
        return true;
    case OP_with_get_var:
    case OP_with_delete_var:
        uses_plain_let_go(reader, uses_plain_pop(walk));
        uses_plain_arrive(walk, position + uses_plain_offset(at, shape->fmt), 1);
        return true;
    case OP_with_make_ref:
    case OP_with_get_ref:
    case OP_with_get_ref_undef:
        uses_plain_let_go(reader, uses_plain_pop(walk));
        uses_plain_arrive(walk, position + uses_plain_offset(at, shape->fmt), 2);
        return true;
    case OP_with_put_var:
        uses_plain_let_go(reader, uses_plain_pop(walk));
        value = uses_plain_pop(walk);
        uses_plain_let_go(reader, value);
        uses_plain_arrive(walk, position + uses_plain_offset(at, shape->fmt), 0);
        uses_plain_push(walk, value);
        return true;

    case OP_return:
    case OP_return_async:
    case OP_throw:
        uses_plain_let_go(reader, uses_plain_pop(walk));
        return false;
    case OP_return_undef:
    case OP_throw_error:
    case OP_ret:
        return false;
    default:
        if (shape->fmt == OP_FMT_npop || shape->fmt == OP_FMT_npopx || shape->fmt == OP_FMT_npop_u16
            || shape->fmt == OP_FMT_label || shape->fmt == OP_FMT_label8 || shape->fmt == OP_FMT_label16 || shape->fmt == OP_FMT_label_u16) {
            reader->lost = "an instruction that the reader does not know";
            return false;
        }
        uses_plain_step_by_table(walk, shape, false);
        return true;
    }
}

static void uses_plain_walk_function(UsesPlainReader *reader, UsesPlainFrame *frame)
{
    int length = frame->code->byte_code_len;
    int capacity = frame->code->stack_size + 8;
    UsesPlainWalk walk = {
        .reader = reader,
        .frame = frame,
        .now = { uses_plain_allocate(capacity, sizeof(UsesPlainValue)), 0 },
        .at = uses_plain_allocate(length, sizeof(UsesPlainState)),
        .waiting = uses_plain_allocate(length, sizeof(int)),
        .capacity = capacity,
    };
    bool *is_target = uses_plain_allocate(length, sizeof(bool));
    for (int position = 0; position < length;) {
        const uint8_t *at = frame->code->byte_code_buf + position;
        const JSOpCode *shape = &short_opcode_info(at[0]);
        if (shape->fmt == OP_FMT_label || shape->fmt == OP_FMT_label8 || shape->fmt == OP_FMT_label16 || shape->fmt == OP_FMT_atom_label_u8) {
            int target = position + uses_plain_offset(at, shape->fmt);
            if (target >= 0 && target < length)
                is_target[target] = true;
        }
        position += shape->size;
    }
    uses_plain_arrive(&walk, 0, 0);
    while (walk.waiting_count && !reader->lost) {
        int position = walk.waiting[--walk.waiting_count];
        walk.now.depth = walk.at[position].depth;
        memcpy(walk.now.stack, walk.at[position].stack, walk.now.depth * sizeof(UsesPlainValue));
        while (uses_plain_step(&walk, position) && !reader->lost) {
            position += short_opcode_info(frame->code->byte_code_buf[position]).size;
            if (position >= length) {
                reader->lost = "a function has no end";
            } else if (is_target[position]) {
                uses_plain_arrive(&walk, position, 0);
                break;
            }
        }
    }
    if (reader->lost)
        uses_plain_note_first(&reader->lost_at, reader->here);
    for (int i = 0; i < length; i++)
        free(walk.at[i].stack);
    free(is_target);
    free(walk.waiting);
    free(walk.at);
    free(walk.now.stack);
}

static UsesPlainFrame *uses_plain_add_frame(UsesPlainReader *reader, UsesPlainFrame *parent, JSFunctionBytecode *code)
{
    UsesPlainFrame *frame = uses_plain_allocate(1, sizeof(*frame));
    frame->parent = parent;
    frame->code = code;
    frame->locals = uses_plain_allocate(code->arg_count + code->var_count, sizeof(UsesPlainValue));
    frame->own = uses_plain_allocate(code->closure_var_count, sizeof(UsesPlainValue));
    frame->captured = uses_plain_allocate(code->closure_var_count, sizeof(UsesPlainValue *));
    for (int position = 0; position < code->byte_code_len; position += short_opcode_info(code->byte_code_buf[position]).size) {
        const uint8_t *at = code->byte_code_buf + position;
        bool makes_arguments = at[0] == OP_special_object && (at[1] == OP_SPECIAL_OBJECT_ARGUMENTS || at[1] == OP_SPECIAL_OBJECT_MAPPED_ARGUMENTS);
        frame->reads_all_arguments |= at[0] == OP_rest || makes_arguments;
    }
    if (reader->frame_count == reader->frame_size) {
        reader->frame_size = reader->frame_size ? reader->frame_size * 2 : 64;
        reader->frames = realloc(reader->frames, reader->frame_size * sizeof(*reader->frames));
        if (!reader->frames)
            abort();
    }
    frame->index = reader->frame_count;
    reader->frames[reader->frame_count++] = frame;
    for (int i = 0; i < code->closure_var_count; i++) {
        const JSClosureVar *variable = &code->closure_var[i];
        frame->captured[i] = &frame->own[i];
        if (variable->closure_type != JS_CLOSURE_MODULE_DECL)
            frame->own[i] = uses_plain_other();
        if (parent && variable->closure_type == JS_CLOSURE_LOCAL)
            frame->captured[i] = &parent->locals[parent->code->arg_count + variable->var_idx];
        else if (parent && variable->closure_type == JS_CLOSURE_ARG)
            frame->captured[i] = &parent->locals[variable->var_idx];
        else if (parent)
            frame->captured[i] = parent->captured[variable->var_idx];
    }
    if (reader->last)
        reader->last->next = frame;
    else
        reader->first = frame;
    reader->last = frame;
    for (int i = 0; i < code->cpool_count; i++)
        if (JS_VALUE_GET_TAG(code->cpool[i]) == JS_TAG_FUNCTION_BYTECODE)
            uses_plain_add_frame(reader, frame, JS_VALUE_GET_PTR(code->cpool[i]));
    return frame;
}

static void uses_plain_report_at(UsesPlainReader *reader, UsesPlainPlace at, LkUseKind kind, const char *name, size_t length, LkUseFunction *use, void *opaque)
{
    int column = 0;
    int line = at.code ? find_line_num(reader->ctx, at.code, at.position, &column) : 0;
    use(opaque, kind, name, length, line > 0 ? line : 0, line > 0 ? column : 0);
}

static void uses_plain_report_atom(UsesPlainReader *reader, JSAtom atom, LkUseKind kind, UsesPlainPlace at, LkUseFunction *use, void *opaque)
{
    size_t length;
    JSValue text = JS_AtomToString(reader->ctx, atom);
    const char *name = JS_ToCStringLen(reader->ctx, &length, text);
    JS_FreeValue(reader->ctx, text);
    if (name)
        uses_plain_report_at(reader, at, kind, name, length, use, opaque);
    JS_FreeCString(reader->ctx, name);
}

static bool uses_plain_write_path(UsesPlainReader *reader, uint32_t path, DynBuf *text)
{
    uint32_t *chain = NULL;
    int count = 0, size = 0;
    for (;;) {
        if (js_resize_array(reader->ctx, (void **)&chain, sizeof(*chain), &size, count + 1)) {
            js_free(reader->ctx, chain);
            reader->is_incomplete = true;
            return false;
        }
        chain[count++] = path;
        if (path == USES_PLAIN_ROOT || reader->paths[path].parent == USES_PLAIN_ROOT)
            break;
        path = reader->paths[path].parent;
    }
    while (count--) {
        const char *name = JS_AtomToCString(reader->ctx, reader->paths[chain[count]].name);
        if (name)
            dbuf_putstr(text, name);
        JS_FreeCString(reader->ctx, name);
        if (count)
            dbuf_putc(text, '.');
    }
    js_free(reader->ctx, chain);
    return true;
}

/// A template string has its parts in an array, and the raw ones in another beside it.
static void uses_plain_report_texts(UsesPlainReader *reader, JSValueConst value, int depth, LkUseFunction *use, void *opaque)
{
    JSContext *ctx = reader->ctx;
    if (JS_IsString(value)) {
        size_t length;
        const char *text = JS_ToCStringLen(ctx, &length, value);
        if (text)
            use(opaque, LK_USE_TEXT, text, length, 0, 0);
        JS_FreeCString(ctx, text);
    } else if (depth < 2 && JS_IsArray(value)) {
        int64_t count = 0;
        JS_GetLength(ctx, value, &count);
        for (int64_t i = 0; i < count; i++) {
            JSValue part = JS_GetPropertyInt64(ctx, value, i);
            uses_plain_report_texts(reader, part, depth + 1, use, opaque);
            JS_FreeValue(ctx, part);
        }
    }
}

/// `Intl` or one of its parts is handed on, or a method that takes a language is: whoever gets it can ask for any. So can
/// a call of a member whose name is not known, where the program has such a name as a text that got away.
static void uses_plain_note_escapes(UsesPlainReader *reader)
{
    for (uint32_t i = USES_PLAIN_FIRST_NAMED; i < reader->path_count; i++) {
        const UsesPlainPath *path = &reader->paths[i];
        if (!path->is_whole)
            continue;
        if (uses_plain_is_intl(reader, i) || uses_plain_takes_locales(reader, i) || uses_plain_is_supported_locales_of(reader, i)
            || uses_plain_method_named(reader, path->name) >= 0) {
            reader->here = path->whole_at;
            uses_plain_note_locale(reader, uses_plain_other());
        }
    }
    for (uint32_t i = USES_PLAIN_FIRST_NAMED; i < reader->path_count; i++) {
        uint32_t parent = reader->paths[i].parent;
        JSAtom name = reader->paths[i].name;
        if (parent >= USES_PLAIN_FIRST_NAMED && uses_plain_takes_locales(reader, parent) && name != reader->atoms[USES_PLAIN_PROTOTYPE]
            && name != reader->atoms[USES_PLAIN_NAME] && name != reader->atoms[USES_PLAIN_LENGTH] && name != reader->atoms[USES_PLAIN_SUPPORTED_LOCALES_OF]) {
            reader->here = reader->paths[i].read_at;
            uses_plain_note_locale(reader, uses_plain_other());
        }
    }
    if (reader->calls_unknown_member && reader->lets_method_name_go) {
        reader->here = reader->unknown_member_at;
        uses_plain_note_locale(reader, uses_plain_other());
    }
}

/// A list that something else can reach, or that code made from text can change, stands for any language.
static void uses_plain_report_locales(UsesPlainReader *reader, LkUseFunction *use, void *opaque)
{
    bool is_unknown = false;
    UsesPlainPlace unknown_at = { 0 };
    for (uint32_t i = 0; i < reader->locale_count; i++) {
        UsesPlainValue value = reader->locales[i].value;
        UsesPlainPlace at = reader->locales[i].at;
        if (value.kind == USES_PLAIN_TEXT) {
            uses_plain_report_atom(reader, reader->texts[value.index], LK_USE_LOCALE, at, use, opaque);
            continue;
        }
        const UsesPlainList *list = value.kind == USES_PLAIN_LIST ? &reader->lists[value.index] : NULL;
        if (!list || list->is_gone || reader->text_run_count) {
            if (!is_unknown)
                unknown_at = at;
            is_unknown = true;
            continue;
        }
        for (uint32_t j = 0; j < list->count; j++)
            if (reader->texts[list->texts[j]] != JS_ATOM_empty_string)
                uses_plain_report_atom(reader, reader->texts[list->texts[j]], LK_USE_LOCALE, at, use, opaque);
    }
    if (is_unknown)
        uses_plain_report_at(reader, unknown_at, LK_USE_LOCALE, "", 0, use, opaque);
}

static void uses_plain_report(UsesPlainReader *reader, LkUseFunction *use, void *opaque)
{
    if (reader->lost)
        uses_plain_report_at(reader, reader->lost_at, LK_USE_EVERYTHING, reader->lost, strlen(reader->lost), use, opaque);
    for (uint32_t i = USES_PLAIN_FIRST_NAMED; i < reader->path_count; i++)
        if (reader->paths[i].is_written && reader->paths[i].is_called_as_member) {
            UsesPlainPath *holder = &reader->paths[reader->paths[i].parent];
            holder->is_whole = true;
            uses_plain_note_first(&holder->whole_at, reader->paths[i].called_at);
        }
    uses_plain_note_escapes(reader);
    for (uint32_t i = USES_PLAIN_META; i < USES_PLAIN_FIRST_NAMED; i++)
        if (reader->paths[i].is_whole) {
            reader->uses_plain_any_module = true;
            uses_plain_note_first(&reader->any_module_at, reader->paths[i].whole_at);
        }
    for (uint32_t i = 0; i < reader->path_count; i++) {
        if (i >= USES_PLAIN_FIRST_NAMED && reader->paths[i].is_whole && (uses_plain_is_require(reader, i) || uses_plain_hands_out_modules(reader, i))) {
            reader->uses_plain_any_module = true;
            uses_plain_note_first(&reader->any_module_at, reader->paths[i].whole_at);
        }
        if (reader->paths[i].is_whole && uses_plain_takes_options(reader, uses_plain_path(i))) {
            reader->here = reader->paths[i].whole_at;
            uses_plain_note_options(reader, uses_plain_path(i), uses_plain_other());
        }
        if (!reader->paths[i].is_read && !reader->paths[i].is_whole && !reader->paths[i].is_called)
            continue;
        DynBuf text;
        js_dbuf_init(reader->ctx, &text);
        if (!uses_plain_write_path(reader, i, &text))
            continue;
        const char *path = text.size ? (const char *)text.buf : "";
        if (reader->paths[i].is_read)
            uses_plain_report_at(reader, reader->paths[i].read_at, LK_USE_PATH, path, text.size, use, opaque);
        if (reader->paths[i].is_whole)
            uses_plain_report_at(reader, reader->paths[i].whole_at, LK_USE_ALL_OF, path, text.size, use, opaque);
        if (reader->paths[i].is_called && i >= USES_PLAIN_FIRST_NAMED)
            uses_plain_report_at(reader, reader->paths[i].called_at, LK_USE_CALL, path, text.size, use, opaque);
        dbuf_free(&text);
    }
    for (uint32_t i = 0; i < reader->module_count; i++)
        uses_plain_report_atom(reader, reader->modules[i], LK_USE_MODULE, reader->module_places[i], use, opaque);
    if (reader->uses_plain_any_module)
        uses_plain_report_at(reader, reader->any_module_at, LK_USE_ANY_MODULE, "", 0, use, opaque);
    if (reader->imports_any_module)
        uses_plain_report_at(reader, reader->any_import_at, LK_USE_ANY_IMPORT, "", 0, use, opaque);
    for (uint32_t i = 0; i < reader->text_run_count; i++)
        uses_plain_report_at(reader, reader->texts_run[i].at, LK_USE_RUNS_TEXT, reader->texts_run[i].how, strlen(reader->texts_run[i].how), use, opaque);
    for (uint32_t i = 0; i < reader->option_count; i++) {
        UsesPlainOptions *options = &reader->options[i];
        bool can_be_missing = uses_plain_place_of_options(reader, uses_plain_path(options->path)) > 0;
        if (can_be_missing && (options->value.kind == USES_PLAIN_PLAIN || options->value.kind == USES_PLAIN_NOTHING))
            continue;
        if (options->value.kind == USES_PLAIN_OBJECT && !reader->objects[options->value.index].is_open)
            continue;
        DynBuf text;
        js_dbuf_init(reader->ctx, &text);
        if (!uses_plain_write_path(reader, options->path, &text))
            continue;
        uses_plain_report_at(reader, options->at, LK_USE_UNREAD_OPTIONS, (const char *)text.buf, text.size, use, opaque);
        dbuf_free(&text);
    }
    if (reader->calls_computed_name)
        uses_plain_report_at(reader, reader->computed_call_at, LK_USE_COMPUTED_CALL, "", 0, use, opaque);
    uses_plain_report_locales(reader, use, opaque);
    for (uint32_t i = 0; i < reader->text_count; i++)
        uses_plain_report_atom(reader, reader->texts[i], LK_USE_TEXT, (UsesPlainPlace){ 0 }, use, opaque);
    for (UsesPlainFrame *frame = reader->first; frame; frame = frame->next)
        for (int i = 0; i < frame->code->cpool_count; i++)
            if (JS_IsArray(frame->code->cpool[i]))
                uses_plain_report_texts(reader, frame->code->cpool[i], 0, use, opaque);
}

static void uses_plain_free(UsesPlainReader *reader)
{
    for (UsesPlainFrame *frame = reader->first; frame;) {
        UsesPlainFrame *next = frame->next;
        free(frame->locals);
        free(frame->own);
        free(frame->captured);
        free(frame);
        frame = next;
    }
    for (uint32_t i = 0; i < reader->path_count; i++)
        JS_FreeAtom(reader->ctx, reader->paths[i].name);
    for (uint32_t i = 0; i < reader->text_count; i++)
        JS_FreeAtom(reader->ctx, reader->texts[i]);
    for (uint32_t i = 0; i < reader->module_count; i++)
        JS_FreeAtom(reader->ctx, reader->modules[i]);
    for (int i = 0; i < USES_PLAIN_ATOM_COUNT; i++)
        JS_FreeAtom(reader->ctx, reader->atoms[i]);
    for (uint32_t i = 0; i < reader->list_count; i++)
        free(reader->lists[i].texts);
    free(reader->lists);
    free(reader->locales);
    free(reader->frames);
    free(reader->paths);
    free(reader->texts);
    free(reader->modules);
    free(reader->module_places);
    free(reader->texts_run);
    free(reader->objects);
    free(reader->options);
}

static void uses_plain_add_named_root(UsesPlainReader *reader, const char *name)
{
    JSAtom atom = JS_NewAtom(reader->ctx, name);
    uses_plain_add_path(reader, USES_PLAIN_ROOT, atom, 0);
    JS_FreeAtom(reader->ctx, atom);
}

/// The wrapper of a CommonJS file gets `require` and `module` as its second and third argument. A wrapper that reads its
/// arguments in another way has them both.
static void uses_plain_mark_wrapper(UsesPlainReader *reader)
{
    UsesPlainFrame *wrapper = reader->first->next;
    if (!wrapper || wrapper->parent != reader->first || wrapper->code->arg_count < 3)
        return;
    wrapper->locals[1] = uses_plain_path(USES_PLAIN_REQUIRE);
    wrapper->locals[2] = uses_plain_path(USES_PLAIN_MODULE);
    if (wrapper->reads_all_arguments) {
        uses_plain_let_go(reader, wrapper->locals[1]);
        uses_plain_let_go(reader, wrapper->locals[2]);
    }
}

static void uses_plain_let_go_of_reexport(UsesPlainReader *reader, const JSModuleDef *definition, int module)
{
    if (uses_plain_names_process(reader->ctx, definition->req_module_entries[module].module_name))
        uses_plain_let_go(reader, uses_plain_process(reader));
}

/// What a module exports goes to other files.
static void uses_plain_let_go_of_exports(UsesPlainReader *reader, const JSModuleDef *definition)
{
    for (int i = 0; i < definition->export_entries_count; i++) {
        const JSExportEntry *entry = &definition->export_entries[i];
        if (entry->export_type == JS_EXPORT_TYPE_LOCAL)
            uses_plain_let_go(reader, *reader->first->captured[entry->u.local.var_idx]);
        else
            uses_plain_let_go_of_reexport(reader, definition, entry->u.req_module_idx);
    }
    for (int i = 0; i < definition->star_export_entries_count; i++)
        uses_plain_let_go_of_reexport(reader, definition, definition->star_export_entries[i].req_module_idx);
}

/// What a module imports from "process" is the object that the global of that name holds, or one of its properties.
static void uses_plain_mark_imports_of_process(UsesPlainReader *reader, const JSModuleDef *definition)
{
    for (int i = 0; i < definition->import_entries_count; i++) {
        const JSImportEntry *entry = &definition->import_entries[i];
        JSAtom module = definition->req_module_entries[entry->req_module_idx].module_name;
        if (!uses_plain_names_process(reader->ctx, module))
            continue;
        UsesPlainValue value = uses_plain_process(reader);
        if (entry->import_name != JS_ATOM_default && entry->import_name != JS_ATOM__star_)
            value = uses_plain_member(reader, value.index, entry->import_name);
        *reader->first->captured[entry->var_idx] = value;
    }
}

/// Without a `definition` the code is a script. Reads until nothing new is found: a variable may get its value after the
/// function that reads it.
static void uses_plain_read(UsesPlainReader *reader, JSFunctionBytecode *code, const JSModuleDef *definition)
{
    for (int i = 0; i < USES_PLAIN_ATOM_COUNT; i++)
        reader->atoms[i] = JS_NewAtom(reader->ctx, uses_plain_atom_texts[i]);
    uses_plain_add_path(reader, USES_PLAIN_ROOT, JS_ATOM_empty_string, 0);
    uses_plain_add_named_root(reader, "import.meta");
    uses_plain_add_named_root(reader, "require");
    uses_plain_add_named_root(reader, "module");
    uses_plain_add_frame(reader, NULL, code);
    if (!definition)
        uses_plain_mark_wrapper(reader);
    else
        uses_plain_mark_imports_of_process(reader, definition);
    do {
        reader->is_changed = false;
        for (UsesPlainFrame *frame = reader->first; frame && !reader->lost; frame = frame->next)
            uses_plain_walk_function(reader, frame);
        reader->here = (UsesPlainPlace){ 0 };
        if (definition)
            uses_plain_let_go_of_exports(reader, definition);
    } while (reader->is_changed && !reader->lost);
}

bool lk_compiled_uses_plain(JSContext *ctx, const uint8_t *bytes, size_t length, LkUseFunction *use, void *opaque)
{
    CompiledHeader header = { 0 };
    if (length >= sizeof(header))
        memcpy(&header, bytes, sizeof(header));
    if (!compiled_open(ctx, bytes, length, header.kind == COMPILED_SCRIPT ? COMPILED_SCRIPT : COMPILED_MODULE, &header))
        return false;
    const uint8_t *code = bytes + sizeof(header) + header.attributes_length;
    JSValue read = JS_ReadObject(ctx, code, bytes + length - code, JS_READ_OBJ_BYTECODE);
    if (JS_IsException(read))
        return false;
    bool is_module = JS_VALUE_GET_TAG(read) == JS_TAG_MODULE;
    JSModuleDef *definition = is_module ? JS_VALUE_GET_PTR(read) : NULL;
    UsesPlainReader reader = { .ctx = ctx };
    for (int i = 0; is_module && i < definition->req_module_entries_count; i++)
        uses_plain_add_module(&reader, definition->req_module_entries[i].module_name, (UsesPlainPlace){ 0 });
    uses_plain_read(&reader, JS_VALUE_GET_PTR(is_module ? definition->func_obj : read), definition);
    uses_plain_report(&reader, use, opaque);
    uses_plain_free(&reader);
    if (is_module)
        js_free_module_def(ctx, definition);
    JS_FreeValue(ctx, read);
    return !reader.is_incomplete;
}

#endif

bool lk_uses_of_compiled_plain(const uint8_t *bytes, size_t length, LkUseFunction *use, void *opaque)
{
    JSRuntime *rt = JS_NewRuntime();
    if (!rt)
        return false;
    JS_SetModuleLoaderFunc(rt, compiled_normalize, compiled_load, NULL);
    JSContext *ctx = JS_NewContext(rt);
    bool is_read = ctx && lk_compiled_uses_plain(ctx, bytes, length, use, opaque);
    if (ctx) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        JS_FreeContext(ctx);
    }
    JS_FreeRuntime(rt);
    return is_read;
}
