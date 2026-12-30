#include "../compiled.h"
#include "../uses.h"
#include "uses_generators.h"

#define USES_DEEPEST_PATH 4

typedef enum UsesKind {
    USES_NOTHING,
    USES_TEXT,
    USES_PLAIN,
    USES_LIST,
    USES_METHOD,
    USES_FUNCTION,
    USES_OBJECT,
    USES_LIST_ITEM,
    USES_OBJECT_KEY,
    USES_FOR_EACH,
    USES_OTHER,
    USES_PATH,
    USES_MIXED,
    USES_MAKER,
    USES_CATCH,
} UsesKind;

/// What is known about a value: its kind, and the number of its text, list, method, function, object or path. `USES_PLAIN` is a
/// symbol, a number or `undefined`, which as a key names nothing that can be cut, and as a language asks for none. The
/// number 1 is `Symbol.iterator`.
/// `USES_LIST` is an array of constant texts, `USES_METHOD` a method that takes a language, of an object without a path.
/// `USES_LIST_ITEM` is one of the texts of a list and `USES_OBJECT_KEY` one of the keys of an object, in a loop over it, with the
/// number of the list or the object. `USES_FOR_EACH` is the method `forEach` of a list.
/// The number 1 of `USES_OTHER` is a member under a name that is not known, and a higher one a text that names no
/// built-in module (`uses_sum`). `USES_MAKER` is the global `Function` among
/// other values, an array that has it (the number 1), or a class that may be one of `uses_generators` (from 2 on, see
/// `UsesCandidate`). To call it, or to hand it to somebody who may, is to use `Function`. The kinds are in the order in which knowledge
/// gets lost, so a variable changes a few times at most.
typedef struct UsesValue {
    uint8_t kind;
    uint32_t index;
} UsesValue;

typedef struct UsesPlace {
    JSFunctionBytecode *code;
    uint32_t position;
} UsesPlace;

typedef struct UsesPath {
    uint32_t parent;
    JSAtom name;
    uint8_t depth;
    bool is_read;
    bool is_whole;
    bool is_written;
    bool is_called_as_member;
    bool is_called;
    UsesPlace read_at;
    UsesPlace whole_at;
    UsesPlace called_at;
} UsesPath;

/// An object that the program writes out where it makes it. `is_open`: it can have members whose names stand nowhere.
/// `has_accessor`: it has a member `get` or `set`, so a property that is defined with it can run a function. `names_events`:
/// the program listens to `process` under each of its keys.
typedef struct UsesObject {
    UsesPlace made_at;
    bool is_open;
    bool has_accessor;
    bool names_events;
} UsesObject;

/// The options of a call of `path`, which may be left to one place several times.
typedef struct UsesOptions {
    UsesPlace at;
    uint32_t path;
    UsesValue value;
} UsesOptions;

typedef struct UsesText {
    const char *how;
    UsesPlace at;
} UsesText;

typedef struct UsesList {
    UsesPlace made_at;
    uint32_t *texts;
    uint32_t count;
    bool is_gone;
    /// The program listens to `process` under each of its texts.
    bool names_events;
} UsesList;

typedef struct UsesLocale {
    UsesValue value;
    UsesPlace at;
} UsesLocale;

/// The methods that take a language, then the other names that the reader asks for. `localeCompare` takes it second.
enum {
    USES_TO_LOCALE_STRING,
    USES_TO_LOCALE_DATE_STRING,
    USES_TO_LOCALE_TIME_STRING,
    USES_LOCALE_COMPARE,
    USES_METHOD_COUNT,
    USES_INTL = USES_METHOD_COUNT,
    USES_CALL,
    USES_APPLY,
    USES_BIND,
    USES_PROTOTYPE,
    USES_NAME,
    USES_LENGTH,
    USES_SUPPORTED_LOCALES_OF,
    USES_SUPPORTED_VALUES_OF,
    USES_GET_CANONICAL_LOCALES,
    USES_ATOM_COUNT,
};

static const char *const uses_atom_texts[USES_ATOM_COUNT] = {
    "toLocaleString", "toLocaleDateString", "toLocaleTimeString", "localeCompare", "Intl", "call", "apply", "bind",
    "prototype", "name", "length", "supportedLocalesOf", "supportedValuesOf", "getCanonicalLocales",
};

enum {
    USES_ROOT,
    USES_META,
    USES_REQUIRE,
    USES_MODULE,
    USES_FIRST_NAMED,
};

typedef struct UsesFrame UsesFrame;

struct UsesFrame {
    UsesFrame *parent;
    UsesFrame *next;
    JSFunctionBytecode *code;
    UsesValue *locals;
    UsesValue *own;
    UsesValue **captured;
    uint32_t index;
    bool is_open;
    UsesFrame *next_to_open;
    bool reads_all_arguments;
    UsesValue returned;
};

/// Finds an entry of a list by two numbers that say which it is. A slot holds the place in the list and one more, or 0.
typedef struct UsesIndex {
    uint32_t *slots;
    uint32_t size;
    uint32_t count;
} UsesIndex;

/// A class whose method makes code from text, which may be one of `uses_generators`.
typedef struct UsesCandidate {
    /// The instruction that makes the class, and where its last method is behind it.
    UsesPlace made_at;
    uint32_t end;
    /// The method that calls `Function`.
    JSFunctionBytecode *method;
    bool gets_away;
    bool is_known;
} UsesCandidate;

typedef struct UsesReader {
    JSContext *ctx;
    UsesIndex path_index;
    UsesIndex text_index;
    UsesIndex object_index;
    UsesIndex frame_index;
    UsesIndex key_index;
    JSAtom *keys;
    uint32_t key_count;
    uint32_t key_size;
    bool listens_to_any_event;
    /// The program may put something in the place of what goes through a list: `forEach`, or the iterator of a list. So may
    /// one that asks a list or an object for its prototype, where it can add keys to all objects as well.
    bool replaces_iteration;
    /// The program puts a key that is not known on an object that is not known either. That can be the prototype of all
    /// objects, and then a loop over any of them gives the key as well.
    bool adds_keys_anywhere;
    /// The file has a default export that it does not write out. Known once `has_decided_default` is set.
    bool has_unread_default;
    bool has_decided_default;
    UsesPath *paths;
    uint32_t path_count;
    uint32_t path_size;
    JSAtom *texts;
    uint32_t text_count;
    uint32_t text_size;
    JSAtom *modules;
    uint32_t module_count;
    uint32_t module_size;
    UsesFrame *first;
    UsesFrame *last;
    UsesFrame **frames;
    uint32_t frame_count;
    uint32_t frame_size;
    bool is_changed;
    bool opens_frames;
    bool is_incomplete;
    UsesFrame *frames_to_open;
    bool uses_any_module;
    bool imports_any_module;
    const char *lost;
    UsesPlace here;
    UsesPlace any_module_at;
    /// By `require`, and by `import()`.
    bool loads_computed_file[2];
    UsesPlace computed_file_at[2];
    UsesPlace any_import_at;
    UsesPlace lost_at;
    UsesPlace *module_places;
    uint32_t module_place_size;
    UsesObject *objects;
    uint32_t object_count;
    uint32_t object_size;
    UsesOptions *options;
    uint32_t option_count;
    uint32_t option_size;
    UsesText *texts_run;
    uint32_t text_run_count;
    uint32_t text_run_size;
    JSAtom atoms[USES_ATOM_COUNT];
    UsesList *lists;
    uint32_t list_count;
    uint32_t list_size;
    UsesLocale *locales;
    uint32_t locale_count;
    uint32_t locale_size;
    bool lets_method_name_go;
    bool calls_unknown_member;
    UsesPlace unknown_member_at;
    bool calls_computed_name;
    UsesPlace computed_call_at;
    /// `Function` went to a function of `Reflect`, or of `Object`, that does not call it.
    bool trusts_reflect;
    bool trusts_object;
    /// `Function.prototype` is the prototype of something else than a function of the program, first at `inherits_at`.
    bool inherits_from_function;
    UsesPlace inherits_at;
    /// Something is asked for its `constructor`.
    bool asks_for_constructor;
    UsesPlace trusted_at;
    /// The global object went to `defineProperty`, which defines a variable on it and hands it to nobody.
    bool trusts_define_property;
    UsesPlace defined_at;
    UsesCandidate *candidates;
    uint32_t candidate_count;
    /// The first reading looks whether the candidates are known, the second goes by what it found.
    bool looks_for_known;
} UsesReader;

typedef struct UsesState {
    UsesValue *stack;
    int depth;
} UsesState;

typedef struct UsesWalk {
    UsesReader *reader;
    UsesFrame *frame;
    UsesState now;
    UsesState *at;
    int *waiting;
    int waiting_count;
    int capacity;
    UsesValue missing;
} UsesWalk;

static void *uses_allocate(size_t count, size_t size)
{
    void *memory = calloc(count ? count : 1, size);
    if (!memory)
        abort();
    return memory;
}

static uint32_t uses_slot(uint64_t one, uint64_t other)
{
    uint64_t mixed = (one ^ other * 0x9E3779B97F4A7C15) * 0xD6E8FEB86659FD93;
    return (uint32_t)(mixed >> 32);
}

/// Notes the entry at `place`. Its two numbers come from `numbers_of`, as those of all others when the index grows.
static void uses_note_in_index(UsesReader *reader, UsesIndex *index, uint32_t place, void (*numbers_of)(const UsesReader *, uint32_t, uint64_t[2]))
{
    uint64_t numbers[2];
    if (index->count * 2 >= index->size) {
        UsesIndex larger = { uses_allocate(index->size ? index->size * 2 : 256, sizeof(uint32_t)), index->size ? index->size * 2 : 256, 0 };
        for (uint32_t i = 0; i < index->size; i++)
            if (index->slots[i])
                uses_note_in_index(reader, &larger, index->slots[i] - 1, numbers_of);
        free(index->slots);
        *index = larger;
    }
    numbers_of(reader, place, numbers);
    uint32_t slot = uses_slot(numbers[0], numbers[1]) & (index->size - 1);
    while (index->slots[slot])
        slot = (slot + 1) & (index->size - 1);
    index->slots[slot] = place + 1;
    index->count++;
}

/// The place of the entry with these two numbers, or -1.
static int64_t uses_find_in_index(const UsesReader *reader, const UsesIndex *index, uint64_t one, uint64_t other, void (*numbers_of)(const UsesReader *, uint32_t, uint64_t[2]))
{
    if (!index->size)
        return -1;
    for (uint32_t slot = uses_slot(one, other) & (index->size - 1); index->slots[slot]; slot = (slot + 1) & (index->size - 1)) {
        uint64_t numbers[2];
        numbers_of(reader, index->slots[slot] - 1, numbers);
        if (numbers[0] == one && numbers[1] == other)
            return index->slots[slot] - 1;
    }
    return -1;
}

static void uses_numbers_of_path(const UsesReader *reader, uint32_t place, uint64_t numbers[2])
{
    numbers[0] = place < USES_FIRST_NAMED ? UINT64_MAX : reader->paths[place].parent;
    numbers[1] = reader->paths[place].name;
}

static void uses_numbers_of_text(const UsesReader *reader, uint32_t place, uint64_t numbers[2])
{
    numbers[0] = reader->texts[place];
    numbers[1] = 0;
}

static void uses_numbers_of_key(const UsesReader *reader, uint32_t place, uint64_t numbers[2])
{
    numbers[0] = reader->keys[place];
    numbers[1] = 0;
}

static void uses_numbers_of_object(const UsesReader *reader, uint32_t place, uint64_t numbers[2])
{
    numbers[0] = (uintptr_t)reader->objects[place].made_at.code;
    numbers[1] = reader->objects[place].made_at.position;
}

static void uses_numbers_of_frame(const UsesReader *reader, uint32_t place, uint64_t numbers[2])
{
    numbers[0] = (uintptr_t)reader->frames[place]->code;
    numbers[1] = (uintptr_t)reader->frames[place]->parent;
}

static uint32_t uses_add_atom(JSContext *ctx, JSAtom **list, uint32_t *count, uint32_t *size, JSAtom atom)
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

static void uses_note_key(UsesReader *reader, JSAtom key)
{
    if (uses_find_in_index(reader, &reader->key_index, key, 0, uses_numbers_of_key) >= 0)
        return;
    if (reader->key_count == reader->key_size) {
        reader->key_size = reader->key_size ? reader->key_size * 2 : 64;
        reader->keys = realloc(reader->keys, reader->key_size * sizeof(*reader->keys));
        if (!reader->keys)
            abort();
    }
    reader->keys[reader->key_count] = JS_DupAtom(reader->ctx, key);
    uses_note_in_index(reader, &reader->key_index, reader->key_count++, uses_numbers_of_key);
}

static void uses_note_first(UsesPlace *place, UsesPlace here)
{
    if (!place->code)
        *place = here;
}

static void uses_add_module(UsesReader *reader, JSAtom atom, UsesPlace at)
{
    uint32_t index = uses_add_atom(reader->ctx, &reader->modules, &reader->module_count, &reader->module_size, atom);
    if (reader->module_size > reader->module_place_size) {
        reader->module_places = realloc(reader->module_places, reader->module_size * sizeof(*reader->module_places));
        if (!reader->module_places)
            abort();
        memset(reader->module_places + reader->module_place_size, 0, (reader->module_size - reader->module_place_size) * sizeof(*reader->module_places));
        reader->module_place_size = reader->module_size;
    }
    uses_note_first(&reader->module_places[index], at);
}

static void uses_runs_text(UsesReader *reader, const char *how)
{
    for (uint32_t i = 0; i < reader->text_run_count; i++) {
        const UsesText *found = &reader->texts_run[i];
        if (found->at.code == reader->here.code && found->at.position == reader->here.position)
            return;
    }
    if (reader->text_run_count == reader->text_run_size) {
        reader->text_run_size = reader->text_run_size ? reader->text_run_size * 2 : 8;
        reader->texts_run = realloc(reader->texts_run, reader->text_run_size * sizeof(*reader->texts_run));
        if (!reader->texts_run)
            abort();
    }
    reader->texts_run[reader->text_run_count++] = (UsesText){ how, reader->here };
}

static uint32_t uses_add_path(UsesReader *reader, uint32_t parent, JSAtom name, uint8_t depth)
{
    if (reader->path_count == reader->path_size) {
        reader->path_size = reader->path_size ? reader->path_size * 2 : 64;
        reader->paths = realloc(reader->paths, reader->path_size * sizeof(*reader->paths));
        if (!reader->paths)
            abort();
    }
    reader->paths[reader->path_count] = (UsesPath){ .parent = parent, .name = JS_DupAtom(reader->ctx, name), .depth = depth, .read_at = reader->here };
    uses_note_in_index(reader, &reader->path_index, reader->path_count, uses_numbers_of_path);
    return reader->path_count++;
}

static bool uses_atom_is(JSContext *ctx, JSAtom atom, const char *text)
{
    const char *name = JS_AtomToCString(ctx, atom);
    bool is_same = name && strcmp(name, text) == 0;
    JS_FreeCString(ctx, name);
    return is_same;
}

static bool uses_names_global_object(JSContext *ctx, JSAtom atom)
{
    return uses_atom_is(ctx, atom, "globalThis") || uses_atom_is(ctx, atom, "global") || uses_atom_is(ctx, atom, "self") || uses_atom_is(ctx, atom, "window");
}

static UsesValue uses_other(void)
{
    return (UsesValue){ USES_OTHER, 0 };
}

static UsesValue uses_path(uint32_t index)
{
    return (UsesValue){ USES_PATH, index };
}

static UsesValue uses_plain(void)
{
    return (UsesValue){ USES_PLAIN, 0 };
}

static UsesValue uses_unknown_member(void)
{
    return (UsesValue){ USES_OTHER, 1 };
}

/// The numbers of `USES_OTHER` for a text that names no built-in module, by what is known of it. What begins as the name of a
/// file does so only as long as nothing stands in front of it.
enum { USES_HAS_POINT = 2, USES_BEGINS_AS_FILE };

static bool uses_is_no_builtin(UsesValue value)
{
    return value.kind == USES_OTHER && value.index >= USES_HAS_POINT;
}

static bool uses_is_unknown_member(UsesValue value)
{
    return value.kind == USES_OTHER && value.index == 1;
}

/// -1 if `name` is none of the methods that take a language.
static int uses_method_named(const UsesReader *reader, JSAtom name)
{
    for (int i = 0; i < USES_METHOD_COUNT; i++)
        if (reader->atoms[i] == name)
            return i;
    return -1;
}

static int uses_method_of(const UsesReader *reader, UsesValue value)
{
    if (value.kind == USES_METHOD)
        return value.index;
    if (value.kind == USES_PATH && value.index >= USES_FIRST_NAMED)
        return uses_method_named(reader, reader->paths[value.index].name);
    return -1;
}

/// The global `Intl`.
static bool uses_is_intl(const UsesReader *reader, uint32_t path)
{
    return path >= USES_FIRST_NAMED && reader->paths[path].parent == USES_ROOT && reader->paths[path].name == reader->atoms[USES_INTL];
}

/// A member of `Intl` that takes a language as its first argument: every one but two functions of `Intl` itself.
static bool uses_takes_locales(const UsesReader *reader, uint32_t path)
{
    if (path < USES_FIRST_NAMED || !uses_is_intl(reader, reader->paths[path].parent))
        return false;
    JSAtom name = reader->paths[path].name;
    return name != reader->atoms[USES_SUPPORTED_VALUES_OF] && name != reader->atoms[USES_GET_CANONICAL_LOCALES];
}

static bool uses_is_supported_locales_of(const UsesReader *reader, uint32_t path)
{
    return path >= USES_FIRST_NAMED && reader->paths[path].name == reader->atoms[USES_SUPPORTED_LOCALES_OF]
        && uses_takes_locales(reader, reader->paths[path].parent);
}

/// What is asked for as a language. Without an argument, or with a value that is no text and no object, none is.
static void uses_note_locale(UsesReader *reader, UsesValue value)
{
    if (value.kind == USES_NOTHING || value.kind == USES_PLAIN)
        return;
    if (value.kind == USES_TEXT && reader->texts[value.index] == JS_ATOM_empty_string)
        return;
    if (value.kind != USES_TEXT && value.kind != USES_LIST)
        value = uses_other();
    value.index = value.kind == USES_OTHER ? 0 : value.index;
    for (uint32_t i = 0; i < reader->locale_count; i++)
        if (reader->locales[i].value.kind == value.kind && reader->locales[i].value.index == value.index)
            return;
    if (reader->locale_count == reader->locale_size) {
        reader->locale_size = reader->locale_size ? reader->locale_size * 2 : 8;
        reader->locales = realloc(reader->locales, reader->locale_size * sizeof(*reader->locales));
        if (!reader->locales)
            abort();
    }
    reader->locales[reader->locale_count++] = (UsesLocale){ value, reader->here };
}

static UsesValue uses_join(UsesReader *reader, UsesValue a, UsesValue b);
static bool uses_is_require(const UsesReader *reader, uint32_t path);

static void uses_assign(UsesReader *reader, UsesValue *place, UsesValue value)
{
    UsesValue joined = uses_join(reader, *place, value);
    if (joined.kind == place->kind && joined.index == place->index)
        return;
    *place = joined;
    reader->is_changed = true;
}

static void uses_let_go(UsesReader *reader, UsesValue value);

/// From here on anybody may call the function, with anything, and gets what it returns.
static void uses_open(UsesReader *reader, UsesFrame *frame)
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
        uses_let_go(reader, frame->returned);
        for (int i = 0; i < frame->code->arg_count; i++)
            uses_assign(reader, &frame->locals[i], uses_other());
    }
    reader->opens_frames = false;
}

/// Somebody may add members to the object that the reader does not see.
static void uses_open_object(UsesReader *reader, UsesValue value)
{
    if (value.kind != USES_OBJECT || reader->objects[value.index].is_open)
        return;
    reader->objects[value.index].is_open = true;
    reader->is_changed = true;
}

/// A getter or a setter gets the object as its `this` from whoever reads or writes the member, and can add others to it.
static void uses_note_accessor(UsesReader *reader, UsesValue object, uint8_t flags)
{
    if (flags & (OP_DEFINE_METHOD_GETTER | OP_DEFINE_METHOD_SETTER))
        uses_open_object(reader, object);
}

/// The object gets a member of this name.
static void uses_note_field(UsesReader *reader, UsesValue object, JSAtom name)
{
    if (object.kind != USES_OBJECT || reader->objects[object.index].has_accessor || (name != JS_ATOM_get && name != JS_ATOM_set))
        return;
    reader->objects[object.index].has_accessor = true;
    reader->is_changed = true;
}

static UsesValue uses_member(UsesReader *reader, uint32_t parent, JSAtom name);
static bool uses_path_is(const UsesReader *reader, UsesValue value, uint32_t parent, const char *name);

static UsesCandidate *uses_candidate_of(const UsesReader *reader, UsesValue value)
{
    return value.kind == USES_MAKER && value.index >= 2 ? &reader->candidates[value.index - 2] : NULL;
}

/// Whether the instruction at hand is in the method of a candidate that may be, or is, known.
static bool uses_is_in_known_generator(const UsesReader *reader)
{
    for (uint32_t i = 0; i < reader->candidate_count; i++)
        if (reader->candidates[i].method == reader->here.code)
            return reader->looks_for_known || reader->candidates[i].is_known;
    return false;
}

static UsesValue uses_path_of_maker(UsesReader *reader)
{
    JSAtom name = JS_NewAtom(reader->ctx, "Function");
    UsesValue maker = uses_member(reader, USES_ROOT, name);
    JS_FreeAtom(reader->ctx, name);
    return maker;
}

static bool uses_may_make_code(const UsesReader *reader, UsesValue value)
{
    return value.kind == USES_MAKER || uses_path_is(reader, value, USES_ROOT, "Function");
}

/// The value goes to where the reader does not follow it.
static void uses_let_go(UsesReader *reader, UsesValue value)
{
    uses_open_object(reader, value);
    UsesCandidate *candidate = uses_candidate_of(reader, value);
    if (candidate) {
        candidate->gets_away = true;
        return;
    }
    if (uses_may_make_code(reader, value) && uses_is_in_known_generator(reader))
        return;
    if (value.kind == USES_MAKER)
        value = uses_path_of_maker(reader);
    if (value.kind == USES_PATH) {
        reader->paths[value.index].is_whole = true;
        uses_note_first(&reader->paths[value.index].whole_at, reader->here);
    }
    else if (value.kind == USES_FUNCTION)
        uses_open(reader, reader->frames[value.index]);
    else if (value.kind == USES_METHOD)
        uses_note_locale(reader, uses_other());
    else if (value.kind == USES_LIST || value.kind == USES_FOR_EACH)
        reader->lists[value.index].is_gone = true;
    else if (value.kind == USES_PLAIN || (value.kind == USES_TEXT && uses_atom_is(reader->ctx, reader->texts[value.index], "forEach")))
        reader->replaces_iteration |= value.kind == USES_TEXT || value.index == 1;
    else if (value.kind == USES_TEXT && uses_method_named(reader, reader->texts[value.index]) >= 0)
        reader->lets_method_name_go = true;
}

static bool uses_path_is(const UsesReader *reader, UsesValue value, uint32_t parent, const char *name)
{
    return value.kind == USES_PATH && value.index >= USES_FIRST_NAMED && reader->paths[value.index].parent == parent
        && uses_atom_is(reader->ctx, reader->paths[value.index].name, name);
}

static bool uses_names_process(JSContext *ctx, JSAtom atom)
{
    return uses_atom_is(ctx, atom, "process") || uses_atom_is(ctx, atom, "node:process");
}

/// The value under a constant name of the object at `parent`. What `Symbol` holds names nothing as a key, except `for`,
/// which is a function that makes such keys.
static UsesValue uses_member(UsesReader *reader, uint32_t parent, JSAtom name)
{
    if (parent == USES_ROOT && uses_names_global_object(reader->ctx, name))
        return uses_path(USES_ROOT);
    if (parent == USES_ROOT && (name == JS_ATOM_undefined || name == JS_ATOM_NaN || name == JS_ATOM_Infinity))
        return uses_plain();
    if (name == JS_ATOM_default && uses_path_is(reader, uses_path(parent), USES_ROOT, "process"))
        return uses_path(parent);
    int64_t found = uses_find_in_index(reader, &reader->path_index, parent, name, uses_numbers_of_path);
    uint32_t index = found < 0 ? reader->path_count : (uint32_t)found;
    if (found < 0) {
        uint8_t depth = reader->paths[parent].depth + 1;
        if (depth > USES_DEEPEST_PATH) {
            reader->paths[parent].is_whole = true;
            uses_note_first(&reader->paths[parent].whole_at, reader->here);
            return uses_other();
        }
        uses_add_path(reader, parent, name, depth);
    }
    reader->paths[index].is_read = true;
    if (name != JS_ATOM_for && name != JS_ATOM_constructor && uses_path_is(reader, uses_path(parent), USES_ROOT, "Symbol"))
        return (UsesValue){ USES_PLAIN, uses_atom_is(reader->ctx, name, "iterator") };
    return uses_path(index);
}

/// The object of the global `process`, which is also what its module gives.
static UsesValue uses_global(UsesReader *reader, const char *text)
{
    JSAtom name = JS_NewAtom(reader->ctx, text);
    UsesValue global = uses_member(reader, USES_ROOT, name);
    JS_FreeAtom(reader->ctx, name);
    return global;
}

static UsesValue uses_process(UsesReader *reader)
{
    return uses_global(reader, "process");
}

/// `import source` and `import.source()` give a `WebAssembly.Module` to a program that may never say `WebAssembly`.
static void uses_note_phase(UsesReader *reader, uint8_t phase)
{
    if (phase == JS_IMPORT_PHASE_SOURCE)
        uses_let_go(reader, uses_global(reader, "WebAssembly"));
}

/// The global that a load of a module by the name `value` gives: `process`, and `Bun` for "bun". Anything else for any other name.
static UsesValue uses_global_of_module(UsesReader *reader, UsesValue value)
{
    if (value.kind == USES_TEXT && uses_names_process(reader->ctx, reader->texts[value.index]))
        return uses_process(reader);
    if (value.kind == USES_TEXT && uses_atom_is(reader->ctx, reader->texts[value.index], "bun"))
        return uses_global(reader, "Bun");
    return uses_other();
}

/// What a place holds that got `a` first and `b` later. An object that may be there counts as being there, and so does a
/// function of the program beside a value that cannot be called: a destructuring reaches its source through `undefined`.
/// A value that is one of two, by the way that the program takes. One that may be `require` counts as `require`, since
/// bundled packages choose between it and a loader of their own.
static UsesValue uses_join(UsesReader *reader, UsesValue a, UsesValue b)
{
    if (a.kind == b.kind && a.index == b.index)
        return a;
    if (a.kind == USES_PLAIN && b.kind == USES_PLAIN)
        return a.index ? a : b;
    if (a.kind == USES_NOTHING)
        return b;
    if (b.kind == USES_NOTHING)
        return a;
    bool is_name_a = a.kind == USES_LIST_ITEM || a.kind == USES_OBJECT_KEY, is_name_b = b.kind == USES_LIST_ITEM || b.kind == USES_OBJECT_KEY;
    if ((is_name_a && b.kind == USES_PLAIN) || (is_name_b && a.kind == USES_PLAIN))
        return is_name_a ? a : b;
    if (a.kind == USES_FUNCTION && b.kind == USES_PLAIN)
        return a;
    if (a.kind == USES_PLAIN && b.kind == USES_FUNCTION)
        return b;
    if (a.kind == USES_PATH && b.kind == USES_PATH && (uses_is_require(reader, a.index) || uses_is_require(reader, b.index))) {
        bool is_first = uses_is_require(reader, a.index);
        uses_let_go(reader, is_first ? b : a);
        return is_first ? a : b;
    }
    if (a.kind == USES_CATCH || b.kind == USES_CATCH)
        reader->lost = "a handler and a value meet";
    bool is_among_others = a.kind == USES_MAKER || b.kind == USES_MAKER || a.kind == USES_MIXED || b.kind == USES_MIXED || a.kind == b.kind;
    if (is_among_others && (uses_may_make_code(reader, a) || uses_may_make_code(reader, b))) {
        if (!uses_may_make_code(reader, a) || uses_candidate_of(reader, a))
            uses_let_go(reader, a);
        if (!uses_may_make_code(reader, b) || uses_candidate_of(reader, b))
            uses_let_go(reader, b);
        return (UsesValue){ USES_MAKER, 0 };
    }
    if (a.kind == USES_MIXED || b.kind == USES_MIXED || (a.kind == USES_PATH && b.kind == USES_PATH)) {
        uses_let_go(reader, a);
        uses_let_go(reader, b);
        return (UsesValue){ USES_MIXED, 0 };
    }
    if (a.kind != USES_PATH)
        uses_let_go(reader, a);
    if (b.kind != USES_PATH)
        uses_let_go(reader, b);
    if (a.kind == USES_PATH)
        return a;
    return b.kind == USES_PATH ? b : uses_other();
}

/// The object that the instruction at hand makes.
static UsesValue uses_object(UsesReader *reader)
{
    int64_t found = uses_find_in_index(reader, &reader->object_index, (uintptr_t)reader->here.code, reader->here.position, uses_numbers_of_object);
    if (found >= 0)
        return (UsesValue){ USES_OBJECT, (uint32_t)found };
    if (reader->object_count == reader->object_size) {
        reader->object_size = reader->object_size ? reader->object_size * 2 : 64;
        reader->objects = realloc(reader->objects, reader->object_size * sizeof(*reader->objects));
        if (!reader->objects)
            abort();
    }
    reader->objects[reader->object_count] = (UsesObject){ reader->here, false, false, false };
    uses_note_in_index(reader, &reader->object_index, reader->object_count, uses_numbers_of_object);
    return (UsesValue){ USES_OBJECT, reader->object_count++ };
}

/// Which argument has the options, for a function whose options say which parts of the runtime it needs. -1 for any other.
static int uses_place_of_options(const UsesReader *reader, UsesValue function)
{
    static const char *const names[] = { "serve", "listen", "connect" };
    if (function.kind != USES_PATH || function.index < USES_FIRST_NAMED)
        return -1;
    uint32_t parent = reader->paths[function.index].parent;
    JSAtom name = reader->paths[function.index].name;
    bool is_of_bun = uses_path_is(reader, uses_path(parent), USES_ROOT, "Bun");
    if ((is_of_bun || parent == USES_ROOT) && uses_atom_is(reader->ctx, name, "fetch"))
        return 1;
    for (size_t i = 0; is_of_bun && i < countof(names); i++)
        if (uses_atom_is(reader->ctx, name, names[i]))
            return 0;
    return -1;
}

static bool uses_takes_options(const UsesReader *reader, UsesValue function)
{
    return uses_place_of_options(reader, function) >= 0;
}

static void uses_note_options(UsesReader *reader, UsesValue function, UsesValue value)
{
    for (uint32_t i = 0; i < reader->option_count; i++) {
        UsesOptions *known = &reader->options[i];
        if (known->at.code == reader->here.code && known->at.position == reader->here.position && known->path == function.index) {
            if (known->value.kind == USES_NOTHING)
                known->value = value;
            else if (known->value.kind != value.kind || known->value.index != value.index)
                known->value = uses_other();
            return;
        }
    }
    if (reader->option_count == reader->option_size) {
        reader->option_size = reader->option_size ? reader->option_size * 2 : 8;
        reader->options = realloc(reader->options, reader->option_size * sizeof(*reader->options));
        if (!reader->options)
            abort();
    }
    reader->options[reader->option_count++] = (UsesOptions){ reader->here, function.index, value };
}

/// `Bun.serve.apply(…)` and its kin hand over options that are not followed.
static void uses_note_borrowed_options(UsesReader *reader, UsesValue function)
{
    static const char *const names[] = { "apply", "call", "bind" };
    if (function.kind != USES_PATH || function.index < USES_FIRST_NAMED)
        return;
    const UsesPath *path = &reader->paths[function.index];
    UsesValue holder = uses_path(path->parent);
    for (size_t i = 0; uses_takes_options(reader, holder) && i < countof(names); i++)
        if (uses_atom_is(reader->ctx, path->name, names[i]))
            uses_note_options(reader, holder, uses_other());
}

static UsesValue uses_text(UsesReader *reader, JSAtom atom)
{
    if (atom == JS_ATOM_NULL || __JS_AtomIsTaggedInt(atom))
        return uses_other();
    int64_t found = uses_find_in_index(reader, &reader->text_index, atom, 0, uses_numbers_of_text);
    if (found >= 0)
        return (UsesValue){ USES_TEXT, (uint32_t)found };
    if (reader->text_count == reader->text_size) {
        reader->text_size = reader->text_size ? reader->text_size * 2 : 64;
        reader->texts = realloc(reader->texts, reader->text_size * sizeof(*reader->texts));
        if (!reader->texts)
            abort();
    }
    reader->texts[reader->text_count] = JS_DupAtom(reader->ctx, atom);
    uses_note_in_index(reader, &reader->text_index, reader->text_count, uses_numbers_of_text);
    return (UsesValue){ USES_TEXT, reader->text_count++ };
}

static UsesValue uses_constant(UsesReader *reader, JSValueConst value)
{
    if (!JS_IsString(value))
        return uses_other();
    JSAtom atom = JS_ValueToAtom(reader->ctx, value);
    UsesValue text = uses_text(reader, atom);
    JS_FreeAtom(reader->ctx, atom);
    return text;
}

static void uses_note_module(UsesReader *reader, UsesValue name, bool *unread, UsesPlace *at)
{
    if (name.kind == USES_TEXT) {
        uses_add_module(reader, reader->texts[name.index], reader->here);
    } else if (uses_is_no_builtin(name)) {
        bool is_import = unread == &reader->imports_any_module;
        reader->loads_computed_file[is_import] = true;
        uses_note_first(&reader->computed_file_at[is_import], reader->here);
    } else if (name.kind != USES_NOTHING) {
        *unread = true;
        uses_note_first(at, reader->here);
    }
}

/// What `left + right` gives. The names of the built-in modules have letters, digits, `_`, `-`, `:` and `/`, and none begins
/// with `/` or `file:`. So a text is none of them if a piece of it that the program writes out has a point, or begins it so.
static UsesValue uses_sum(UsesReader *reader, UsesValue left, UsesValue right)
{
    if (uses_is_no_builtin(left))
        return left;
    if (uses_is_no_builtin(right) && right.index == USES_HAS_POINT)
        return right;
    UsesValue sum = uses_other();
    const char *text = left.kind == USES_TEXT ? JS_AtomToCString(reader->ctx, reader->texts[left.index]) : NULL;
    if (text && strchr(text, '.'))
        sum.index = USES_HAS_POINT;
    else if (text && (*text == '/' || !strncmp(text, "file:", 5)))
        sum.index = USES_BEGINS_AS_FILE;
    else if (text && !*text && uses_is_no_builtin(right))
        sum = right;
    JS_FreeCString(reader->ctx, text);
    text = right.kind == USES_TEXT ? JS_AtomToCString(reader->ctx, reader->texts[right.index]) : NULL;
    if (text && strchr(text, '.'))
        sum.index = USES_HAS_POINT;
    JS_FreeCString(reader->ctx, text);
    return sum;
}

/// `require` itself, and whatever is named like a function that loads modules, wherever it was found.
static bool uses_is_require(const UsesReader *reader, uint32_t path)
{
    if (path < USES_FIRST_NAMED)
        return path == USES_REQUIRE;
    JSAtom name = reader->paths[path].name;
    return uses_atom_is(reader->ctx, name, "require") || uses_atom_is(reader->ctx, name, "getBuiltinModule") || uses_atom_is(reader->ctx, name, "_load");
}

/// `createRequire` of `node:module`, whose result is a `require`. Whatever has that name counts, wherever it was found.
static bool uses_makes_require(const UsesReader *reader, uint32_t path)
{
    return path >= USES_FIRST_NAMED && uses_atom_is(reader->ctx, reader->paths[path].name, "createRequire");
}

static bool uses_is_main_module(const UsesReader *reader, uint32_t path)
{
    return path >= USES_FIRST_NAMED && uses_atom_is(reader->ctx, reader->paths[path].name, "mainModule")
        && uses_path_is(reader, uses_path(reader->paths[path].parent), USES_ROOT, "process");
}

/// Whoever has the value at `path` can get a module object from it, and with that load any module. An entry of
/// `require.cache` or `module.children` is one.
static bool uses_hands_out_modules(const UsesReader *reader, uint32_t path)
{
    for (;;) {
        if (path < USES_FIRST_NAMED)
            return false;
        if (uses_is_main_module(reader, path))
            return true;
        JSAtom name = reader->paths[path].name;
        if (uses_atom_is(reader->ctx, name, "constructor") || uses_atom_is(reader->ctx, name, "parent") || uses_atom_is(reader->ctx, name, "main")
            || uses_atom_is(reader->ctx, name, "children") || uses_atom_is(reader->ctx, name, "cache"))
            for (uint32_t above = reader->paths[path].parent; above != USES_ROOT; above = reader->paths[above].parent)
                if (above == USES_MODULE || uses_is_require(reader, above) || uses_is_main_module(reader, above))
                    return true;
        path = reader->paths[path].parent;
        if (path < USES_FIRST_NAMED || (!uses_atom_is(reader->ctx, reader->paths[path].name, "cache") && !uses_atom_is(reader->ctx, reader->paths[path].name, "children")))
            return false;
    }
}

/// A function that loads modules is called with `argument`, or handed on. `require.resolve` loads none: it answers with a path, or
/// with the name of a built-in module, and whoever loads that calls `require`.
static void uses_call(UsesReader *reader, UsesValue function, UsesValue argument)
{
    if (uses_candidate_of(reader, function) || (uses_may_make_code(reader, function) && uses_is_in_known_generator(reader)))
        return;
    if (function.kind == USES_MAKER)
        function = uses_path_of_maker(reader);
    if (function.kind != USES_PATH)
        return;
    reader->paths[function.index].is_called = true;
    uses_note_first(&reader->paths[function.index].called_at, reader->here);
    if (uses_is_require(reader, function.index))
        uses_note_module(reader, argument, &reader->uses_any_module, &reader->any_module_at);
    else if (function.index >= USES_FIRST_NAMED && uses_is_require(reader, reader->paths[function.index].parent)) {
        if (uses_atom_is(reader->ctx, reader->paths[function.index].name, "resolve")) {
            reader->loads_computed_file[false] = true;
            uses_note_first(&reader->computed_file_at[false], reader->here);
            return;
        }
        reader->uses_any_module = true;
        uses_note_first(&reader->any_module_at, reader->here);
    }
}

static void uses_push(UsesWalk *walk, UsesValue value)
{
    if (walk->now.depth == walk->capacity) {
        walk->reader->lost = "the stack is deeper than the function says";
        return;
    }
    walk->now.stack[walk->now.depth++] = value;
}

static UsesValue uses_pop(UsesWalk *walk)
{
    if (walk->now.depth == 0) {
        walk->reader->lost = "the stack is empty";
        return uses_other();
    }
    return walk->now.stack[--walk->now.depth];
}

static UsesValue *uses_top(UsesWalk *walk, int below)
{
    if (walk->now.depth <= below) {
        walk->reader->lost = "the stack is empty";
        walk->missing = uses_other();
        return &walk->missing;
    }
    return &walk->now.stack[walk->now.depth - 1 - below];
}

/// Replaces the `count` values on top by the ones that `order` names, `0` being the deepest of them.
static void uses_rearrange(UsesWalk *walk, int count, const char *order)
{
    UsesValue values[8];
    for (int i = count - 1; i >= 0; i--)
        values[i] = uses_pop(walk);
    for (; *order; order++)
        uses_push(walk, values[*order - '0']);
}

static void uses_arrive(UsesWalk *walk, int position, int extra)
{
    if (position < 0 || position >= walk->frame->code->byte_code_len) {
        walk->reader->lost = "a jump leaves the function";
        return;
    }
    int depth = walk->now.depth;
    for (int i = 0; i < extra; i++)
        uses_push(walk, uses_other());
    UsesState *at = &walk->at[position];
    if (!at->stack) {
        at->stack = uses_allocate(walk->now.depth, sizeof(*at->stack));
        memcpy(at->stack, walk->now.stack, walk->now.depth * sizeof(*at->stack));
        at->depth = walk->now.depth;
        walk->waiting[walk->waiting_count++] = position;
    } else if (at->depth != walk->now.depth) {
        walk->reader->lost = "two ways to a place have stacks of different depth";
    } else {
        bool is_changed = false;
        for (int i = 0; i < at->depth; i++) {
            UsesValue joined = uses_join(walk->reader, at->stack[i], walk->now.stack[i]);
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

/// Whether `function` is `Object.name` or `Reflect.name`.
static bool uses_is_of_object_or_reflect(const UsesReader *reader, UsesValue function, const char *name)
{
    if (function.kind != USES_PATH || function.index < USES_FIRST_NAMED)
        return false;
    UsesValue holder = uses_path(reader->paths[function.index].parent);
    return uses_atom_is(reader->ctx, reader->paths[function.index].name, name)
        && (uses_path_is(reader, holder, USES_ROOT, "Object") || uses_path_is(reader, holder, USES_ROOT, "Reflect"));
}

static bool uses_is_get_prototype_of(const UsesReader *reader, UsesValue function)
{
    return uses_is_of_object_or_reflect(reader, function, "getPrototypeOf");
}

/// Whether `value` is `Function.prototype` and `function` only makes it the prototype of something, as every function has it.
/// In a program that asks something for its `constructor` it counts as handed on all the same.
static bool uses_inherits_from_function(const UsesReader *reader, UsesValue function, UsesValue value)
{
    return value.kind == USES_PATH && value.index >= USES_FIRST_NAMED
        && uses_atom_is(reader->ctx, reader->paths[value.index].name, "prototype")
        && uses_path_is(reader, uses_path(reader->paths[value.index].parent), USES_ROOT, "Function")
        && uses_is_of_object_or_reflect(reader, function, "setPrototypeOf");
}

/// `process.on` and its kin.
static bool uses_listens_to_process(const UsesReader *reader, UsesValue function)
{
    static const char *const names[] = { "on", "once", "addListener", "prependListener", "prependOnceListener" };
    if (function.kind != USES_PATH || function.index < USES_FIRST_NAMED || !uses_path_is(reader, uses_path(reader->paths[function.index].parent), USES_ROOT, "process"))
        return false;
    for (size_t i = 0; i < countof(names); i++)
        if (uses_atom_is(reader->ctx, reader->paths[function.index].name, names[i]))
            return true;
    return false;
}

/// The value under a constant name. The prototype of a function stands for the function: both lead to the same
/// `constructor`. A method that takes a language and is called by `call`, `apply` or `bind` can get any, and so can
/// whatever is read as `Intl` from an object that the reader does not know. An array of types that is asked whether it has one
/// hands none out.
static UsesValue uses_field(UsesReader *reader, UsesValue object, JSAtom name)
{
    if (object.kind == USES_LIST && uses_atom_is(reader->ctx, name, "forEach"))
        return (UsesValue){ USES_FOR_EACH, object.index };
    if (name == reader->atoms[USES_CALL] || name == reader->atoms[USES_APPLY] || name == reader->atoms[USES_BIND]) {
        if (uses_method_of(reader, object) >= 0 || (object.kind == USES_PATH && uses_is_supported_locales_of(reader, object.index)))
            uses_note_locale(reader, uses_other());
        reader->listens_to_any_event |= uses_listens_to_process(reader, object);
        if (uses_is_unknown_member(object)) {
            reader->calls_unknown_member = true;
            uses_note_first(&reader->unknown_member_at, reader->here);
            reader->calls_computed_name = true;
            uses_note_first(&reader->computed_call_at, reader->here);
        }
    }
    bool only_compares = object.kind == USES_MAKER && object.index == 1 && (uses_atom_is(reader->ctx, name, "includes") || uses_atom_is(reader->ctx, name, "indexOf"));
    if (only_compares)
        return uses_plain();
    if (object.kind == USES_MAKER)
        uses_let_go(reader, object);
    if (object.kind == USES_PATH)
        return uses_member(reader, object.index, name);
    if (object.kind != USES_NOTHING && uses_atom_is(reader->ctx, name, "createRequire"))
        return uses_member(reader, USES_MODULE, name);
    if (name == reader->atoms[USES_INTL] && object.kind != USES_NOTHING)
        uses_note_locale(reader, uses_other());
    int method = uses_method_named(reader, name);
    if (method >= 0)
        return object.kind == USES_NOTHING ? object : (UsesValue){ USES_METHOD, method };
    if (object.kind == USES_FUNCTION && name == JS_ATOM___proto__)
        return object;
    reader->replaces_iteration |= name == JS_ATOM___proto__ && (object.kind == USES_LIST || object.kind == USES_OBJECT);
    return uses_other();
}

static UsesValue uses_result(UsesReader *reader, UsesValue function, UsesValue argument)
{
    if (function.kind == USES_PATH && uses_makes_require(reader, function.index))
        return uses_path(USES_REQUIRE);
    if (function.kind == USES_PATH && uses_is_require(reader, function.index)) {
        UsesValue global = uses_global_of_module(reader, argument);
        if (global.kind == USES_PATH)
            return global;
    }
    if (argument.kind == USES_FUNCTION && uses_is_get_prototype_of(reader, function))
        return argument;
    if ((argument.kind == USES_LIST || argument.kind == USES_OBJECT) && uses_is_get_prototype_of(reader, function))
        reader->replaces_iteration = true;
    if (uses_path_is(reader, function, USES_ROOT, "Symbol"))
        return uses_plain();
    bool is_member = function.kind == USES_PATH && function.index >= USES_FIRST_NAMED;
    if (is_member && uses_atom_is(reader->ctx, reader->paths[function.index].name, "for") && uses_path_is(reader, uses_path(reader->paths[function.index].parent), USES_ROOT, "Symbol"))
        return uses_plain();
    return uses_other();
}

/// `object["constructor"]` with the text in a variable, and `super.constructor`.
static void uses_note_constructor(UsesReader *reader, UsesValue key)
{
    reader->asks_for_constructor |= key.kind == USES_TEXT && reader->texts[key.index] == JS_ATOM_constructor;
}

static void uses_read_computed(UsesWalk *walk, UsesValue object, UsesValue key, UsesValue *value)
{
    *value = uses_other();
    uses_note_constructor(walk->reader, key);
    if (object.kind == USES_FUNCTION) {
        bool is_text = key.kind == USES_TEXT;
        if (is_text ? walk->reader->texts[key.index] == JS_ATOM_constructor : key.kind != USES_PLAIN && key.kind != USES_NOTHING)
            uses_runs_text(walk->reader, "the constructor of a function");
        uses_let_go(walk->reader, object);
        if (is_text)
            *value = uses_field(walk->reader, object, walk->reader->texts[key.index]);
    }
    if (object.kind == USES_MAKER)
        uses_let_go(walk->reader, object);
    if (object.kind == USES_PATH && key.kind == USES_PLAIN && uses_hands_out_modules(walk->reader, object.index))
        uses_let_go(walk->reader, object);
    if (key.kind == USES_NOTHING || key.kind == USES_PLAIN)
        return;
    if (key.kind == USES_TEXT) {
        if (object.kind != USES_FUNCTION)
            *value = uses_field(walk->reader, object, walk->reader->texts[key.index]);
        return;
    }
    *value = uses_unknown_member();
    if (object.kind == USES_PATH)
        uses_let_go(walk->reader, object);
}

static void uses_write(UsesWalk *walk, UsesValue object, JSAtom name, UsesValue value)
{
    uses_let_go(walk->reader, value);
    if (object.kind == USES_OBJECT) {
        uses_note_field(walk->reader, object, name);
        if (name == JS_ATOM___proto__)
            uses_open_object(walk->reader, object);
        return;
    }
    walk->reader->replaces_iteration |= uses_atom_is(walk->reader->ctx, name, "forEach");
    if (object.kind != USES_PATH) {
        uses_let_go(walk->reader, object);
        return;
    }
    UsesValue member = uses_member(walk->reader, object.index, name);
    if (member.kind != USES_PATH)
        return;
    UsesPath *path = &walk->reader->paths[member.index];
    walk->reader->is_changed |= !path->is_written && uses_path_is(walk->reader, member, USES_ROOT, "Reflect");
    path->is_written = true;
}

typedef struct UsesArguments {
    int count;
    UsesValue first;
    UsesValue second;
    UsesValue third;
} UsesArguments;

/// What stands on the stack below `count` arguments, and the first three of them. The arguments stay.
static UsesArguments uses_arguments(UsesWalk *walk, int count)
{
    UsesArguments arguments = { count, uses_plain(), uses_plain(), uses_plain() };
    if (count > 0)
        arguments.first = *uses_top(walk, count - 1);
    if (count > 1)
        arguments.second = *uses_top(walk, count - 2);
    if (count > 2)
        arguments.third = *uses_top(walk, count - 3);
    return arguments;
}

/// The functions of `Object` and `Reflect` that put keys on the object they get first, and what calls them by `call`, `apply`
/// or `bind`.
static bool uses_adds_keys(const UsesReader *reader, UsesValue function)
{
    static const char *const names[] = { "assign", "defineProperty", "defineProperties", "set", "setPrototypeOf" };
    if (function.kind != USES_PATH || function.index < USES_FIRST_NAMED)
        return false;
    const UsesPath *path = &reader->paths[function.index];
    UsesValue holder = uses_path(path->parent);
    bool is_named = false;
    for (size_t i = 0; i < countof(names); i++)
        is_named |= uses_atom_is(reader->ctx, path->name, names[i]);
    if (is_named && (uses_path_is(reader, holder, USES_ROOT, "Object") || uses_path_is(reader, holder, USES_ROOT, "Reflect")))
        return true;
    bool is_borrowed = path->name == reader->atoms[USES_CALL] || path->name == reader->atoms[USES_APPLY] || path->name == reader->atoms[USES_BIND];
    return is_borrowed && uses_adds_keys(reader, holder);
}

/// `object[key] = value`, or the same by a function.
static void uses_note_added_key(UsesReader *reader, UsesValue object, UsesValue key)
{
    bool is_known = object.kind == USES_OBJECT || object.kind == USES_LIST || object.kind == USES_FUNCTION || object.kind == USES_NOTHING;
    reader->adds_keys_anywhere |= !is_known && key.kind != USES_TEXT && key.kind != USES_PLAIN && key.kind != USES_NOTHING;
}

/// `Object.defineProperty`, or the one of `Reflect`.
static bool uses_is_define_property(const UsesReader *reader, UsesValue function)
{
    if (function.kind != USES_PATH || function.index < USES_FIRST_NAMED)
        return false;
    UsesValue holder = uses_path(reader->paths[function.index].parent);
    return uses_atom_is(reader->ctx, reader->paths[function.index].name, "defineProperty")
        && (uses_path_is(reader, holder, USES_ROOT, "Object") || uses_path_is(reader, holder, USES_ROOT, "Reflect"));
}

/// `Object.defineProperty.bind(Object)`, which libraries keep under a name of their own. The function that is bound is as good.
static bool uses_binds_define_property(const UsesReader *reader, UsesValue function, UsesArguments arguments)
{
    return arguments.count <= 1 && function.kind == USES_PATH && function.index >= USES_FIRST_NAMED
        && reader->paths[function.index].name == reader->atoms[USES_BIND]
        && uses_is_define_property(reader, uses_path(reader->paths[function.index].parent));
}

/// `Object.defineProperty(globalThis, "x", { value })` does what `globalThis.x = value` does. The name has to be known, or be
/// a symbol, and the program has to write out the object that describes the property, without an accessor: a getter would
/// get the global object as its `this` from whoever reads the variable. What is not known yet can still be all of that.
static bool uses_defines_variable(const UsesReader *reader, UsesValue function, UsesArguments arguments)
{
    if (arguments.count < 3 || !uses_is_define_property(reader, function) || arguments.first.kind != USES_PATH || arguments.first.index != USES_ROOT)
        return false;
    bool has_name = arguments.second.kind == USES_TEXT || arguments.second.kind == USES_PLAIN || arguments.second.kind == USES_NOTHING;
    const UsesObject *described = arguments.third.kind == USES_OBJECT ? &reader->objects[arguments.third.index] : NULL;
    return has_name && (described ? !described->is_open && !described->has_accessor : arguments.third.kind == USES_NOTHING);
}

/// What is known about code that is made from a constant text, or run from one.
typedef enum UsesCode {
    USES_CODE_FROM_ANYWHERE,
    USES_CODE_WITHOUT_EFFECT,
    USES_CODE_FOR_GLOBAL_OBJECT,
} UsesCode;

/// Libraries ask for the global object in this way where they do not know its name.
static bool uses_returns_global_object(const UsesReader *reader, JSAtom body)
{
    static const char *const bodies[] = { "return this", "return this;", "return globalThis", "return globalThis;" };
    for (size_t i = 0; i < countof(bodies); i++)
        if (uses_atom_is(reader->ctx, body, bodies[i]))
            return true;
    return false;
}

/// `Function("return this")` is a path below `Function`, and this says whether `path` is one.
static bool uses_gives_global_object(const UsesReader *reader, uint32_t path)
{
    return path >= USES_FIRST_NAMED && uses_path_is(reader, uses_path(reader->paths[path].parent), USES_ROOT, "Function")
        && uses_returns_global_object(reader, reader->paths[path].name);
}

static UsesCode uses_code_of(const UsesReader *reader, UsesValue function, UsesArguments arguments)
{
    static const char *const values[] = { "this", "globalThis", "(function() { return this; })()", "(function () { return this; })()",
        "(function(){return this})()", "(function(){return this;})()", "(function() { return this })()", "(function () { return this })()" };
    bool is_text = arguments.count == 1 && arguments.first.kind == USES_TEXT;
    JSAtom text = is_text ? reader->texts[arguments.first.index] : JS_ATOM_NULL;
    if (uses_path_is(reader, function, USES_ROOT, "Function")) {
        if (arguments.count == 0 || (is_text && text == JS_ATOM_empty_string))
            return USES_CODE_WITHOUT_EFFECT;
        return is_text && uses_returns_global_object(reader, text) ? USES_CODE_FOR_GLOBAL_OBJECT : USES_CODE_FROM_ANYWHERE;
    }
    if (is_text && uses_path_is(reader, function, USES_ROOT, "eval"))
        for (size_t i = 0; i < countof(values); i++)
            if (uses_atom_is(reader->ctx, text, values[i]))
                return USES_CODE_FOR_GLOBAL_OBJECT;
    return USES_CODE_FROM_ANYWHERE;
}

/// Notes a call, except for one that runs a text which the reader knows.
static void uses_call_with(UsesReader *reader, UsesValue function, UsesArguments arguments)
{
    if (uses_code_of(reader, function, arguments) == USES_CODE_FROM_ANYWHERE)
        uses_call(reader, function, arguments.first);
}

/// The prototype of `Function`. A function without any code of its own is as good: both have the same `constructor`.
static UsesValue uses_prototype_of_function(UsesReader *reader)
{
    return uses_member(reader, uses_path_of_maker(reader).index, reader->atoms[USES_PROTOTYPE]);
}

/// What a call without `new` gives.
static UsesValue uses_answer(UsesReader *reader, UsesValue function, UsesArguments arguments)
{
    if (uses_code_of(reader, function, arguments) == USES_CODE_WITHOUT_EFFECT)
        return uses_prototype_of_function(reader);
    if (uses_code_of(reader, function, arguments) == USES_CODE_FOR_GLOBAL_OBJECT) {
        bool makes_function = uses_path_is(reader, function, USES_ROOT, "Function");
        return makes_function ? uses_member(reader, function.index, reader->texts[arguments.first.index]) : uses_path(USES_ROOT);
    }
    if (function.kind == USES_PATH && uses_gives_global_object(reader, function.index))
        return uses_path(USES_ROOT);
    if (arguments.count > 0 && uses_is_get_prototype_of(reader, function) && uses_path_is(reader, arguments.first, USES_ROOT, "Function"))
        return uses_prototype_of_function(reader);
    if (function.kind == USES_FUNCTION && reader->frames[function.index]->code->func_kind == JS_FUNC_NORMAL)
        return reader->frames[function.index]->returned;
    if (uses_binds_define_property(reader, function, arguments))
        return uses_path(reader->paths[function.index].parent);
    if (uses_defines_variable(reader, function, arguments))
        return arguments.first;
    return uses_result(reader, function, arguments.first);
}

/// A function that is known by itself gives its value to whoever calls it.
static void uses_return(UsesWalk *walk, UsesValue value)
{
    UsesFrame *frame = walk->frame;
    if (frame->is_open || frame->code->func_kind != JS_FUNC_NORMAL)
        uses_let_go(walk->reader, value);
    else
        uses_assign(walk->reader, &frame->returned, value);
}

/// Whether `function` is one that stores the type of a decorated member under `key`: `Reflect.metadata`,
/// `Reflect.defineMetadata`, or a helper of a compiler, which gets the name of the type first. A key that is not known counts
/// as one for the two of `Reflect`, since the helper hands on what it gets. The helpers of TypeScript look
/// for one of the program before their own, so nobody knows them by name.
static bool uses_stores_types(const UsesReader *reader, UsesValue function, int count, UsesValue key)
{
    static const char *const names[] = { "design:type", "design:paramtypes", "design:returntype" };
    if (function.kind == USES_FUNCTION)
        return false;
    bool is_type = false;
    for (size_t i = 0; key.kind == USES_TEXT && i < countof(names); i++)
        is_type |= uses_atom_is(reader->ctx, reader->texts[key.index], names[i]);
    if (function.kind == USES_PATH && function.index >= USES_FIRST_NAMED) {
        const UsesPath *path = &reader->paths[function.index];
        if (uses_path_is(reader, uses_path(path->parent), USES_ROOT, "Reflect"))
            return (is_type || key.kind != USES_TEXT) && (uses_atom_is(reader->ctx, path->name, "metadata") || uses_atom_is(reader->ctx, path->name, "defineMetadata"));
    }
    return count == 2 && is_type;
}

/// Takes `count` arguments off the stack. A function that is known by itself gets them, any other may do anything with
/// them. A list that is asked for as a language is read and not kept. A function about which nothing is known yet may
/// become one that takes a language, and a list that has got away cannot come back.
/// `process.on(name, …)` can listen for any event. `process.on("message", (message, handle) => …)`: the parent may send a
/// socket or a server with the message. A listener that takes no second argument does not ask for it. Counts as a read of
/// `process.channel.handle`, which no object has.
static void uses_note_event(UsesReader *reader, UsesValue function, UsesValue event, UsesValue listener)
{
    if (!uses_listens_to_process(reader, function) || event.kind == USES_NOTHING)
        return;
    if (event.kind == USES_LIST_ITEM || event.kind == USES_OBJECT_KEY) {
        *(event.kind == USES_LIST_ITEM ? &reader->lists[event.index].names_events : &reader->objects[event.index].names_events) = true;
        return;
    }
    if (event.kind != USES_TEXT) {
        reader->listens_to_any_event = true;
        return;
    }
    if (!uses_atom_is(reader->ctx, reader->texts[event.index], "message"))
        return;
    const UsesFrame *called = listener.kind == USES_FUNCTION ? reader->frames[listener.index] : NULL;
    if (called && called->code->arg_count < 2 && !called->reads_all_arguments)
        return;
    JSAtom channel = JS_NewAtom(reader->ctx, "channel"), handle = JS_NewAtom(reader->ctx, "handle");
    UsesValue of_process = uses_member(reader, reader->paths[function.index].parent, channel);
    if (of_process.kind == USES_PATH)
        uses_member(reader, of_process.index, handle);
    JS_FreeAtom(reader->ctx, channel);
    JS_FreeAtom(reader->ctx, handle);
}

/// `list.forEach(name => ...)` with a function that is known and does not take the list itself, the third argument.
static bool uses_goes_through_list(const UsesReader *reader, UsesValue function, UsesValue callback)
{
    const UsesFrame *called = callback.kind == USES_FUNCTION ? reader->frames[callback.index] : NULL;
    return function.kind == USES_FOR_EACH && called && called->code->arg_count < 3 && !called->reads_all_arguments;
}

static void uses_take_arguments(UsesWalk *walk, int count, UsesValue function)
{
    UsesReader *reader = walk->reader;
    UsesFrame *called = function.kind == USES_FUNCTION ? reader->frames[function.index] : NULL;
    bool takes_options = uses_takes_options(reader, function);
    uses_note_borrowed_options(reader, function);
    UsesValue value = uses_plain(), second = uses_plain();
    int language = -1;
    int method = uses_method_of(reader, function);
    if (method >= 0)
        language = method == USES_LOCALE_COMPARE;
    else if (function.kind == USES_PATH && (uses_takes_locales(reader, function.index) || uses_is_supported_locales_of(reader, function.index)))
        language = 0;
    int place_of_options = uses_place_of_options(reader, function);
    UsesArguments arguments = uses_arguments(walk, count);
    bool defines_variable = uses_defines_variable(reader, function, arguments);
    if (uses_adds_keys(reader, function))
        uses_note_added_key(reader, arguments.first, count == 3 ? arguments.second : uses_other());
    bool stores_types = count > 1 && uses_stores_types(reader, function, count, *uses_top(walk, count - 1));
    for (int i = count - 1; i >= 0; i--) {
        value = uses_pop(walk);
        if (i == 1)
            second = value;
        else if (i == 0 && count > 1)
            uses_note_event(reader, function, value, second);
        bool asks_for_prototype = i == 0 && uses_path_is(reader, value, USES_ROOT, "Function") && uses_is_get_prototype_of(reader, function);
        bool inherits = i == 1 && uses_inherits_from_function(reader, function, value);
        if (inherits) {
            reader->inherits_from_function = true;
            uses_note_first(&reader->inherits_at, reader->here);
        }
        if (asks_for_prototype || inherits) {
            bool is_of_object = uses_path_is(reader, uses_path(reader->paths[function.index].parent), USES_ROOT, "Object");
            reader->trusts_object |= is_of_object;
            reader->trusts_reflect |= !is_of_object;
            uses_note_first(&reader->trusted_at, reader->here);
            continue;
        }
        if (stores_types && i == 1 && uses_may_make_code(reader, value)) {
            reader->trusts_reflect = true;
            uses_note_first(&reader->trusted_at, reader->here);
            continue;
        }
        bool is_global_object = value.kind == USES_PATH && value.index == USES_ROOT;
        if ((defines_variable && (i == 0 || i == 2)) || (function.kind == USES_NOTHING && (is_global_object || value.kind == USES_OBJECT)))
            continue;
        if (i == 0 && uses_goes_through_list(reader, function, value)) {
            UsesFrame *each = reader->frames[value.index];
            if (each->code->arg_count > 0)
                uses_assign(reader, &each->locals[0], (UsesValue){ USES_LIST_ITEM, function.index });
            if (each->code->arg_count > 1)
                uses_assign(reader, &each->locals[1], uses_plain());
            continue;
        }
        if (i == 0)
            uses_let_go(reader, function.kind == USES_FOR_EACH ? function : uses_plain());
        if (called && i < called->code->arg_count)
            uses_assign(reader, &called->locals[i], value);
        if (takes_options && i == place_of_options)
            uses_note_options(reader, function, value);
        if (takes_options && i == place_of_options && value.kind == USES_OBJECT)
            continue;
        bool is_read_only = value.kind == USES_LIST && (i == language || (function.kind == USES_NOTHING && i < 2));
        if ((!called || called->reads_all_arguments) && !is_read_only)
            uses_let_go(reader, value);
    }
    for (int i = count; called && i < called->code->arg_count; i++)
        uses_assign(reader, &called->locals[i], uses_plain());
    if (defines_variable) {
        reader->trusts_define_property = true;
        uses_note_first(&reader->defined_at, reader->here);
        if (arguments.second.kind == USES_TEXT)
            uses_write(walk, arguments.first, reader->texts[arguments.second.index], uses_plain());
    }
}

/// `function` is called, with a spread argument list if `is_spread`.
static void uses_ask_for_locales(UsesReader *reader, UsesValue function, UsesArguments arguments, bool is_spread)
{
    if (uses_is_unknown_member(function)) {
        reader->calls_computed_name = true;
        uses_note_first(&reader->computed_call_at, reader->here);
    }
    if (uses_is_unknown_member(function) && (arguments.count || is_spread)) {
        reader->calls_unknown_member = true;
        uses_note_first(&reader->unknown_member_at, reader->here);
    }
    int method = uses_method_of(reader, function);
    if (method < 0 && !(function.kind == USES_PATH && (uses_takes_locales(reader, function.index) || uses_is_supported_locales_of(reader, function.index))))
        return;
    uses_note_locale(reader, is_spread ? uses_other() : method == USES_LOCALE_COMPARE ? arguments.second : arguments.first);
}

/// The array of `count` values. One of constant texts can be asked for as a language.
static UsesValue uses_array(UsesWalk *walk, int count)
{
    UsesReader *reader = walk->reader;
    uint32_t *texts = uses_allocate(count, sizeof(*texts));
    bool is_list = true;
    bool has_maker = false;
    for (int i = 0; i < count; i++) {
        UsesValue *value = uses_top(walk, count - 1 - i);
        is_list &= value->kind == USES_TEXT;
        texts[i] = value->index;
        if (uses_may_make_code(reader, *value)) {
            has_maker = true;
            *value = uses_plain();
        }
    }
    uses_take_arguments(walk, count, uses_other());
    if (!is_list) {
        free(texts);
        return has_maker ? (UsesValue){ USES_MAKER, 1 } : uses_other();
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
        reader->lists[reader->list_count++] = (UsesList){ .made_at = reader->here };
    }
    free(reader->lists[index].texts);
    reader->lists[index].texts = texts;
    reader->lists[index].count = count;
    return (UsesValue){ USES_LIST, index };
}

/// The object that a method is called on goes to the method. The runtime's own methods do not hand it on, except `valueOf`,
/// which returns it. A function of the program that was stored there does what it likes with it, see `uses_report`.
static void uses_call_method(UsesWalk *walk, UsesValue receiver, UsesValue function)
{
    UsesReader *reader = walk->reader;
    if (function.kind == USES_FOR_EACH || (receiver.kind == USES_MAKER && function.kind == USES_PLAIN))
        return;
    if (receiver.kind != USES_PATH) {
        uses_let_go(reader, receiver);
        return;
    }
    if (function.kind == USES_PATH && uses_atom_is(reader->ctx, reader->paths[function.index].name, "valueOf"))
        uses_let_go(reader, receiver);
    else if (function.kind == USES_PATH && reader->paths[function.index].parent == receiver.index && function.index >= USES_FIRST_NAMED)
        reader->paths[function.index].is_called_as_member = true;
    else if (function.kind != USES_NOTHING)
        uses_let_go(reader, receiver);
}

/// The callee of a call that hands over its arguments in a way that is not followed.
static void uses_let_go_of_function(UsesReader *reader, UsesValue function)
{
    if (function.kind == USES_FUNCTION)
        uses_let_go(reader, function);
}

/// The function that the code makes. The constructor of a class comes as a constant, and everybody can call it.
static UsesValue uses_function(UsesWalk *walk, JSValueConst code)
{
    if (JS_VALUE_GET_TAG(code) != JS_TAG_FUNCTION_BYTECODE)
        return uses_other();
    int64_t found = uses_find_in_index(walk->reader, &walk->reader->frame_index, (uintptr_t)JS_VALUE_GET_PTR(code), (uintptr_t)walk->frame, uses_numbers_of_frame);
    return found < 0 ? uses_other() : (UsesValue){ USES_FUNCTION, (uint32_t)found };
}

static UsesValue *uses_local(UsesWalk *walk, int index, bool is_argument)
{
    return &walk->frame->locals[is_argument ? index : walk->frame->code->arg_count + index];
}

static UsesValue *uses_captured(UsesWalk *walk, int index)
{
    return walk->frame->captured[index];
}

static void uses_put(UsesWalk *walk, UsesValue *place)
{
    uses_assign(walk->reader, place, uses_pop(walk));
}

/// Moves on by the counts of the instruction table. What an unknown instruction takes, it may use entirely.
static void uses_step_by_table(UsesWalk *walk, const JSOpCode *shape, bool is_harmless)
{
    for (int i = 0; i < shape->n_pop; i++) {
        UsesValue value = uses_pop(walk);
        if (!is_harmless)
            uses_let_go(walk->reader, value);
    }
    for (int i = 0; i < shape->n_push; i++)
        uses_push(walk, uses_other());
}

/// Takes what a member of an object that the program writes out gets, and gives false for any other object. `depth` is how
/// deep the object lies below the value, with the name between them if that is computed.
static bool uses_define(UsesWalk *walk, int depth)
{
    UsesValue object = *uses_top(walk, depth);
    if (object.kind != USES_OBJECT)
        return false;
    uses_let_go(walk->reader, uses_pop(walk));
    if (depth < 2)
        return true;
    UsesValue key = *uses_top(walk, 0);
    if (key.kind == USES_TEXT)
        uses_note_field(walk->reader, object, walk->reader->texts[key.index]);
    if (key.kind != USES_TEXT && key.kind != USES_PLAIN && key.kind != USES_NOTHING)
        uses_open_object(walk->reader, object);
    return true;
}

static int32_t uses_offset(const uint8_t *at, int format)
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
static void uses_check_constructor(UsesWalk *walk, int position, UsesValue object)
{
    const JSFunctionBytecode *code = walk->frame->code;
    const uint8_t *at = code->byte_code_buf + position;
    if (get_u32(at + 1) != JS_ATOM_constructor)
        return;
    walk->reader->asks_for_constructor = true;
    int next = position + short_opcode_info(at[0]).size;
    bool is_twice = next < code->byte_code_len && (code->byte_code_buf[next] == OP_get_field || code->byte_code_buf[next] == OP_get_field2)
        && get_u32(code->byte_code_buf + next + 1) == JS_ATOM_constructor;
    if (object.kind == USES_FUNCTION || is_twice)
        uses_runs_text(walk->reader, "the constructor of a function");
}

/// `if (typeof Reflect === "undefined")`, also as `typeof Reflect > "u"`, asks for something that is always there. A polyfill
/// writes its own `Reflect` behind it. Where the program writes it elsewhere too, the answer is open. Gives the place of the jump, whose way is the only one, or -1 for anything else.
static int uses_jump_over_missing_reflect(const UsesReader *reader, const JSFunctionBytecode *code, int position, UsesValue asked)
{
    const uint8_t *at = code->byte_code_buf + position;
    int next = position + short_opcode_info(at[0]).size;
    if (!uses_path_is(reader, asked, USES_ROOT, "Reflect") || reader->paths[asked.index].is_written)
        return -1;
    if (at[0] == OP_typeof) {
        const uint8_t *text = code->byte_code_buf + next;
        if (next + 6 >= code->byte_code_len || text[0] != OP_push_atom_value || !uses_atom_is(reader->ctx, get_u32(text + 1), "u") || text[5] != OP_gt)
            return -1;
        next += 6;
    }
    bool is_jump = next < code->byte_code_len && (code->byte_code_buf[next] == OP_if_false || code->byte_code_buf[next] == OP_if_false8);
    return is_jump ? next : -1;
}

/// Runs the instruction at `position` on the model. False if the next one in the text is not reached from it.
/// Whoever writes to the `arguments` of a sloppy function writes to its parameters.
static bool uses_step(UsesWalk *walk, int position)
{
    UsesReader *reader = walk->reader;
    JSFunctionBytecode *code = walk->frame->code;
    const uint8_t *at = code->byte_code_buf + position;
    int operation = at[0];
    reader->here = (UsesPlace){ code, position };
    const JSOpCode *shape = &short_opcode_info(operation);
    UsesValue value, object, key;
    UsesArguments arguments;

    switch (operation) {
    case OP_drop: uses_pop(walk); return true;
    case OP_nip: uses_rearrange(walk, 2, "1"); return true;
    case OP_nip1: uses_rearrange(walk, 3, "12"); return true;
    case OP_dup: uses_rearrange(walk, 1, "00"); return true;
    case OP_dup1: uses_rearrange(walk, 2, "001"); return true;
    case OP_dup2: uses_rearrange(walk, 2, "0101"); return true;
    case OP_dup3: uses_rearrange(walk, 3, "012012"); return true;
    case OP_insert2: uses_rearrange(walk, 2, "101"); return true;
    case OP_insert3: uses_rearrange(walk, 3, "2012"); return true;
    case OP_insert4: uses_rearrange(walk, 4, "30123"); return true;
    case OP_perm3: uses_rearrange(walk, 3, "102"); return true;
    case OP_perm4: uses_rearrange(walk, 4, "2013"); return true;
    case OP_perm5: uses_rearrange(walk, 5, "30124"); return true;
    case OP_swap: uses_rearrange(walk, 2, "10"); return true;
    case OP_swap2: uses_rearrange(walk, 4, "2301"); return true;
    case OP_rot3l: uses_rearrange(walk, 3, "120"); return true;
    case OP_rot3r: uses_rearrange(walk, 3, "201"); return true;
    case OP_rot4l: uses_rearrange(walk, 4, "1230"); return true;
    case OP_rot5l: uses_rearrange(walk, 5, "12340"); return true;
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
        uses_push(walk, uses_plain());
        return true;
    case OP_fclosure:
        uses_push(walk, uses_function(walk, code->cpool[get_u32(at + 1)]));
        return true;
    case OP_fclosure8:
        uses_push(walk, uses_function(walk, code->cpool[at[1]]));
        return true;

    case OP_push_atom_value:
        uses_push(walk, uses_text(reader, get_u32(at + 1)));
        return true;
    case OP_push_empty_string:
        uses_push(walk, uses_text(reader, JS_ATOM_empty_string));
        return true;
    case OP_push_const:
    case OP_push_const8:
        object = uses_function(walk, code->cpool[operation == OP_push_const ? get_u32(at + 1) : at[1]]);
        uses_let_go(reader, object);
        uses_push(walk, uses_constant(reader, code->cpool[operation == OP_push_const ? get_u32(at + 1) : at[1]]));
        return true;
    case OP_push_this:
        uses_push(walk, code->is_strict_mode ? uses_other() : uses_path(USES_ROOT));
        return true;
    case OP_special_object:
        if (at[1] == OP_SPECIAL_OBJECT_THIS_FUNC)
            uses_open(reader, walk->frame);
        for (int i = 0; at[1] == OP_SPECIAL_OBJECT_MAPPED_ARGUMENTS && i < code->arg_count; i++)
            uses_assign(reader, uses_local(walk, i, true), uses_other());
        uses_push(walk, at[1] == OP_SPECIAL_OBJECT_IMPORT_META ? uses_path(USES_META) : uses_other());
        return true;

    case OP_get_var:
    case OP_get_var_undef:
        uses_push(walk, uses_member(reader, USES_ROOT, get_u32(at + 1)));
        return true;
    case OP_put_var:
    case OP_put_var_init:
        uses_write(walk, uses_path(USES_ROOT), get_u32(at + 1), uses_pop(walk));
        return true;
    case OP_regexp:
        uses_member(reader, USES_ROOT, JS_ATOM_RegExp);
        uses_pop(walk);
        uses_pop(walk);
        uses_push(walk, uses_other());
        return true;
    case OP_make_var_ref:
        uses_member(reader, USES_ROOT, get_u32(at + 1));
        uses_push(walk, uses_other());
        uses_push(walk, uses_other());
        return true;

    case OP_make_loc_ref:
    case OP_make_arg_ref:
    case OP_make_var_ref_ref: {
        int index = get_u16(at + 5);
        UsesValue *place = operation == OP_make_var_ref_ref ? uses_captured(walk, index) : uses_local(walk, index, operation == OP_make_arg_ref);
        uses_let_go(reader, *place);
        uses_assign(reader, place, uses_other());
        uses_push(walk, uses_other());
        uses_push(walk, uses_other());
        return true;
    }

    case OP_get_field:
        uses_check_constructor(walk, position, *uses_top(walk, 0));
        object = uses_pop(walk);
        if (object.kind == USES_FUNCTION)
            uses_let_go(reader, object);
        uses_push(walk, uses_field(reader, object, get_u32(at + 1)));
        return true;
    case OP_get_field2:
        uses_check_constructor(walk, position, *uses_top(walk, 0));
        object = *uses_top(walk, 0);
        uses_push(walk, uses_field(reader, object, get_u32(at + 1)));
        return true;
    case OP_put_field:
        uses_note_key(reader, get_u32(at + 1));
        value = uses_pop(walk);
        uses_write(walk, uses_pop(walk), get_u32(at + 1), value);
        return true;
    case OP_get_array_el:
        key = uses_pop(walk);
        uses_read_computed(walk, uses_pop(walk), key, &value);
        uses_push(walk, value);
        return true;
    case OP_get_array_el2:
        key = uses_pop(walk);
        uses_read_computed(walk, *uses_top(walk, 0), key, &value);
        uses_push(walk, value);
        return true;
    case OP_put_array_el:
        value = uses_pop(walk);
        key = uses_pop(walk);
        object = uses_pop(walk);
        uses_let_go(reader, value);
        uses_note_added_key(reader, object, key);
        if (key.kind == USES_PLAIN)
            uses_let_go(reader, key);
        if (key.kind == USES_TEXT)
            uses_write(walk, object, reader->texts[key.index], value);
        else if (key.kind != USES_NOTHING && (key.kind != USES_PLAIN || object.kind == USES_LIST))
            uses_let_go(reader, object);
        return true;
    case OP_get_super_value:
        key = uses_pop(walk);
        uses_let_go(reader, uses_pop(walk));
        uses_let_go(reader, uses_pop(walk));
        uses_note_constructor(reader, key);
        if (key.kind == USES_TEXT && uses_method_named(reader, reader->texts[key.index]) >= 0) {
            uses_push(walk, (UsesValue){ USES_METHOD, uses_method_named(reader, reader->texts[key.index]) });
            return true;
        }
        uses_let_go(reader, key);
        uses_push(walk, uses_other());
        return true;
    case OP_in:
        object = uses_pop(walk);
        key = uses_pop(walk);
        if (object.kind == USES_PATH && key.kind == USES_TEXT)
            uses_member(reader, object.index, reader->texts[key.index]);
        uses_let_go(reader, key);
        uses_push(walk, uses_other());
        return true;

    case OP_typeof:
    case OP_typeof_is_undefined: {
        int jump = uses_jump_over_missing_reflect(reader, code, position, *uses_top(walk, 0));
        if (jump >= 0) {
            const uint8_t *jump_at = code->byte_code_buf + jump;
            uses_pop(walk);
            uses_arrive(walk, jump + uses_offset(jump_at, short_opcode_info(jump_at[0]).fmt), 0);
            return false;
        }
        uses_step_by_table(walk, shape, true);
        return true;
    }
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
        uses_step_by_table(walk, shape, true);
        return true;

    case OP_get_loc: uses_push(walk, *uses_local(walk, get_u16(at + 1), false)); return true;
    case OP_get_loc_check: uses_push(walk, *uses_local(walk, get_u16(at + 1), false)); return true;
    case OP_get_loc8: uses_push(walk, *uses_local(walk, at[1], false)); return true;
    case OP_get_loc0 ... OP_get_loc3: uses_push(walk, *uses_local(walk, operation - OP_get_loc0, false)); return true;
    case OP_get_loc0_loc1:
        uses_push(walk, *uses_local(walk, 0, false));
        uses_push(walk, *uses_local(walk, 1, false));
        return true;
    case OP_put_loc:
    case OP_put_loc_check:
    case OP_put_loc_check_init:
        uses_put(walk, uses_local(walk, get_u16(at + 1), false));
        return true;
    case OP_put_loc8: uses_put(walk, uses_local(walk, at[1], false)); return true;
    case OP_put_loc0 ... OP_put_loc3: uses_put(walk, uses_local(walk, operation - OP_put_loc0, false)); return true;
    case OP_set_loc: uses_assign(reader, uses_local(walk, get_u16(at + 1), false), *uses_top(walk, 0)); return true;
    case OP_set_loc8: uses_assign(reader, uses_local(walk, at[1], false), *uses_top(walk, 0)); return true;
    case OP_set_loc0 ... OP_set_loc3: uses_assign(reader, uses_local(walk, operation - OP_set_loc0, false), *uses_top(walk, 0)); return true;
    case OP_inc_loc:
    case OP_dec_loc:
        uses_assign(reader, uses_local(walk, at[1], false), uses_other());
        return true;
    case OP_add:
        key = uses_pop(walk);
        object = uses_pop(walk);
        value = uses_sum(reader, object, key);
        uses_let_go(reader, key);
        uses_let_go(reader, object);
        uses_push(walk, value);
        return true;
    case OP_add_loc:
        value = uses_pop(walk);
        uses_let_go(reader, value);
        uses_assign(reader, uses_local(walk, at[1], false), uses_sum(reader, *uses_local(walk, at[1], false), value));
        return true;
    case OP_get_arg: uses_push(walk, *uses_local(walk, get_u16(at + 1), true)); return true;
    case OP_get_arg0 ... OP_get_arg3: uses_push(walk, *uses_local(walk, operation - OP_get_arg0, true)); return true;
    case OP_put_arg: uses_put(walk, uses_local(walk, get_u16(at + 1), true)); return true;
    case OP_put_arg0 ... OP_put_arg3: uses_put(walk, uses_local(walk, operation - OP_put_arg0, true)); return true;
    case OP_set_arg: uses_assign(reader, uses_local(walk, get_u16(at + 1), true), *uses_top(walk, 0)); return true;
    case OP_set_arg0 ... OP_set_arg3: uses_assign(reader, uses_local(walk, operation - OP_set_arg0, true), *uses_top(walk, 0)); return true;
    case OP_get_var_ref:
    case OP_get_var_ref_check:
        uses_push(walk, *uses_captured(walk, get_u16(at + 1)));
        return true;
    case OP_get_var_ref0 ... OP_get_var_ref3: uses_push(walk, *uses_captured(walk, operation - OP_get_var_ref0)); return true;
    case OP_put_var_ref:
    case OP_put_var_ref_check:
    case OP_put_var_ref_check_init:
        uses_put(walk, uses_captured(walk, get_u16(at + 1)));
        return true;
    case OP_put_var_ref0 ... OP_put_var_ref3: uses_put(walk, uses_captured(walk, operation - OP_put_var_ref0)); return true;
    case OP_set_var_ref: uses_assign(reader, uses_captured(walk, get_u16(at + 1)), *uses_top(walk, 0)); return true;
    case OP_set_var_ref0 ... OP_set_var_ref3: uses_assign(reader, uses_captured(walk, operation - OP_set_var_ref0), *uses_top(walk, 0)); return true;

    case OP_call0 ... OP_call3:
    case OP_call:
    case OP_tail_call:
    case OP_call_method:
    case OP_tail_call_method: {
        bool is_method = operation == OP_call_method || operation == OP_tail_call_method;
        int count = operation >= OP_call0 && operation <= OP_call3 ? operation - OP_call0 : get_u16(at + 1);
        arguments = uses_arguments(walk, count);
        key = *uses_top(walk, count);
        uses_take_arguments(walk, count, key);
        uses_pop(walk);
        if (is_method)
            uses_call_method(walk, uses_pop(walk), key);
        uses_call_with(reader, key, arguments);
        uses_ask_for_locales(reader, key, arguments, false);
        value = uses_answer(reader, key, arguments);
        if (operation == OP_tail_call || operation == OP_tail_call_method) {
            uses_return(walk, value);
            return false;
        }
        uses_push(walk, value);
        return true;
    }
    case OP_call_constructor: {
        int count = get_u16(at + 1);
        arguments = uses_arguments(walk, count);
        key = *uses_top(walk, count + 1);
        uses_take_arguments(walk, count, key.kind == USES_PATH || key.kind == USES_NOTHING ? key : uses_other());
        uses_let_go_of_function(reader, uses_pop(walk));
        key = uses_pop(walk);
        uses_let_go_of_function(reader, key);
        uses_call_with(reader, key, arguments);
        uses_ask_for_locales(reader, key, arguments, false);
        uses_push(walk, key.kind == USES_FUNCTION ? uses_other() : uses_answer(reader, key, arguments));
        return true;
    }
    case OP_define_class:
        uses_step_by_table(walk, shape, false);
        for (uint32_t i = 0; reader->looks_for_known && i < reader->candidate_count; i++)
            if (reader->candidates[i].made_at.code == code && reader->candidates[i].made_at.position == (uint32_t)position)
                *uses_top(walk, 1) = (UsesValue){ USES_MAKER, i + 2 };
        return true;
    case OP_array_from:
        uses_push(walk, uses_array(walk, get_u16(at + 1)));
        return true;
    case OP_object_from:
        uses_take_arguments(walk, get_u16(at + 1), uses_other());
        uses_push(walk, uses_object(reader));
        for (int i = 0; i < get_u16(at + 1); i++)
            uses_note_field(reader, *uses_top(walk, 0), get_u32(at + 5 * i + 4));
        return true;
    case OP_field_name:
        uses_note_key(reader, get_u32(at + 1));
        return true;
    case OP_apply_eval:
        uses_runs_text(reader, "eval");
        uses_step_by_table(walk, shape, false);
        return true;
    case OP_eval:
        uses_runs_text(reader, "eval");
        for (UsesFrame *frame = reader->first; frame; frame = frame->next) {
            uses_open(reader, frame);
            for (int i = 0; i < frame->code->arg_count + frame->code->var_count; i++)
                uses_assign(reader, &frame->locals[i], uses_other());
            for (int i = 0; i < frame->code->closure_var_count; i++)
                uses_assign(reader, frame->captured[i], uses_other());
        }
        uses_take_arguments(walk, get_u16(at + 1), uses_other());
        uses_pop(walk);
        uses_push(walk, uses_other());
        return true;
    case OP_apply:
        uses_let_go(reader, uses_pop(walk));
        object = uses_pop(walk);
        value = uses_pop(walk);
        uses_let_go_of_function(reader, value);
        if (uses_takes_options(reader, value))
            uses_note_options(reader, value, uses_other());
        uses_note_borrowed_options(reader, value);
        uses_note_event(reader, value, uses_other(), uses_other());
        reader->adds_keys_anywhere |= uses_adds_keys(reader, value);
        uses_call_method(walk, object, value);
        uses_call(reader, value, uses_other());
        uses_ask_for_locales(reader, value, (UsesArguments){ 0 }, true);
        uses_push(walk, uses_other());
        return true;
    case OP_import:
        uses_pop(walk);
        value = uses_pop(walk);
        uses_let_go(reader, uses_global_of_module(reader, value));
        uses_note_module(reader, value, &reader->imports_any_module, &reader->any_import_at);
        uses_note_phase(reader, at[1]);
        uses_push(walk, uses_other());
        return true;

    case OP_object:
        uses_push(walk, uses_object(reader));
        return true;
    case OP_define_field:
    case OP_define_method:
        uses_note_key(reader, get_u32(at + 1));
        uses_note_field(reader, *uses_top(walk, 1), get_u32(at + 1));
        if (operation == OP_define_method)
            uses_note_accessor(reader, *uses_top(walk, 1), at[5]);
        if (!uses_define(walk, 1))
            uses_step_by_table(walk, shape, false);
        return true;
    case OP_define_array_el:
        if (!uses_define(walk, 2))
            uses_step_by_table(walk, shape, false);
        return true;
    case OP_define_method_computed:
        if (uses_top(walk, 1)->kind == USES_PLAIN)
            *uses_top(walk, 1) = uses_plain();
        uses_note_accessor(reader, *uses_top(walk, 2), at[1]);
        if (!uses_define(walk, 2))
            uses_step_by_table(walk, shape, false);
        else
            uses_pop(walk);
        return true;
    case OP_copy_data_properties:
        value = *uses_top(walk, (at[1] >> 2) & 7);
        if (value.kind != USES_OBJECT || reader->objects[value.index].is_open)
            uses_open_object(reader, *uses_top(walk, at[1] & 3));
        else if (reader->objects[value.index].has_accessor)
            uses_note_field(reader, *uses_top(walk, at[1] & 3), JS_ATOM_get);
        if (value.kind != USES_OBJECT)
            uses_let_go(reader, value);
        return true;
    case OP_for_in_start:
        value = uses_pop(walk);
        if (value.kind != USES_OBJECT)
            uses_let_go(reader, value);
        uses_push(walk, value.kind == USES_OBJECT ? (UsesValue){ USES_OBJECT_KEY, value.index } : value.kind == USES_NOTHING ? value : uses_other());
        return true;
    case OP_for_in_next:
    case OP_for_of_next:
        value = *uses_top(walk, operation == OP_for_in_next ? 0 : at[1] + 2);
        uses_push(walk, value.kind == USES_LIST_ITEM || value.kind == USES_OBJECT_KEY || value.kind == USES_NOTHING ? value : uses_other());
        uses_push(walk, uses_other());
        return true;
    case OP_for_of_start:
    case OP_for_await_of_start:
        value = uses_pop(walk);
        if (value.kind != USES_LIST)
            uses_let_go(reader, value);
        uses_push(walk, value.kind == USES_LIST ? (UsesValue){ USES_LIST_ITEM, value.index } : value.kind == USES_NOTHING ? value : uses_other());
        uses_push(walk, uses_other());
        uses_push(walk, (UsesValue){ USES_CATCH, 0 });
        return true;
    case OP_iterator_next:
    case OP_iterator_call:
        uses_let_go(reader, uses_pop(walk));
        uses_push(walk, uses_other());
        if (operation == OP_iterator_call)
            uses_push(walk, uses_other());
        return true;

    case OP_goto:
    case OP_goto8:
    case OP_goto16:
        uses_arrive(walk, position + uses_offset(at, shape->fmt), 0);
        return false;
    case OP_if_true:
    case OP_if_false:
    case OP_if_true8:
    case OP_if_false8:
        uses_pop(walk);
        uses_arrive(walk, position + uses_offset(at, shape->fmt), 0);
        return true;
    case OP_catch:
        uses_arrive(walk, position + uses_offset(at, shape->fmt), 1);
        uses_push(walk, (UsesValue){ USES_CATCH, 0 });
        return true;
    case OP_gosub:
        uses_arrive(walk, position + uses_offset(at, shape->fmt), 1);
        return true;
    case OP_nip_catch:
        value = uses_pop(walk);
        while (!reader->lost && uses_pop(walk).kind != USES_CATCH)
            ;
        uses_push(walk, value);
        return true;
    case OP_with_get_var:
    case OP_with_delete_var:
        uses_let_go(reader, uses_pop(walk));
        uses_arrive(walk, position + uses_offset(at, shape->fmt), 1);
        return true;
    case OP_with_make_ref:
    case OP_with_get_ref:
    case OP_with_get_ref_undef:
        uses_let_go(reader, uses_pop(walk));
        uses_arrive(walk, position + uses_offset(at, shape->fmt), 2);
        return true;
    case OP_with_put_var:
        uses_let_go(reader, uses_pop(walk));
        value = uses_pop(walk);
        uses_let_go(reader, value);
        uses_arrive(walk, position + uses_offset(at, shape->fmt), 0);
        uses_push(walk, value);
        return true;

    case OP_return:
        uses_return(walk, uses_pop(walk));
        return false;
    case OP_return_async:
    case OP_throw:
        uses_let_go(reader, uses_pop(walk));
        return false;
    case OP_return_undef:
        uses_return(walk, uses_plain());
        return false;
    case OP_throw_error:
    case OP_ret:
        return false;
    default:
        if (shape->fmt == OP_FMT_npop || shape->fmt == OP_FMT_npopx || shape->fmt == OP_FMT_npop_u16
            || shape->fmt == OP_FMT_label || shape->fmt == OP_FMT_label8 || shape->fmt == OP_FMT_label16 || shape->fmt == OP_FMT_label_u16) {
            reader->lost = "an instruction that the reader does not know";
            return false;
        }
        uses_step_by_table(walk, shape, false);
        return true;
    }
}

static void uses_walk_function(UsesReader *reader, UsesFrame *frame)
{
    int length = frame->code->byte_code_len;
    int capacity = frame->code->stack_size + 8;
    UsesWalk walk = {
        .reader = reader,
        .frame = frame,
        .now = { uses_allocate(capacity, sizeof(UsesValue)), 0 },
        .at = uses_allocate(length, sizeof(UsesState)),
        .waiting = uses_allocate(length, sizeof(int)),
        .capacity = capacity,
    };
    bool *is_target = uses_allocate(length, sizeof(bool));
    for (int position = 0; position < length;) {
        const uint8_t *at = frame->code->byte_code_buf + position;
        const JSOpCode *shape = &short_opcode_info(at[0]);
        if (shape->fmt == OP_FMT_label || shape->fmt == OP_FMT_label8 || shape->fmt == OP_FMT_label16 || shape->fmt == OP_FMT_atom_label_u8) {
            int target = position + uses_offset(at, shape->fmt);
            if (target >= 0 && target < length)
                is_target[target] = true;
        }
        position += shape->size;
    }
    uses_arrive(&walk, 0, 0);
    while (walk.waiting_count && !reader->lost) {
        int position = walk.waiting[--walk.waiting_count];
        walk.now.depth = walk.at[position].depth;
        memcpy(walk.now.stack, walk.at[position].stack, walk.now.depth * sizeof(UsesValue));
        while (uses_step(&walk, position) && !reader->lost) {
            position += short_opcode_info(frame->code->byte_code_buf[position]).size;
            if (position >= length) {
                reader->lost = "a function has no end";
            } else if (is_target[position]) {
                uses_arrive(&walk, position, 0);
                break;
            }
        }
    }
    if (reader->lost)
        uses_note_first(&reader->lost_at, reader->here);
    for (int i = 0; i < length; i++)
        free(walk.at[i].stack);
    free(is_target);
    free(walk.waiting);
    free(walk.at);
    free(walk.now.stack);
}

static UsesFrame *uses_add_frame(UsesReader *reader, UsesFrame *parent, JSFunctionBytecode *code)
{
    UsesFrame *frame = uses_allocate(1, sizeof(*frame));
    frame->parent = parent;
    frame->code = code;
    frame->locals = uses_allocate(code->arg_count + code->var_count, sizeof(UsesValue));
    frame->own = uses_allocate(code->closure_var_count, sizeof(UsesValue));
    frame->captured = uses_allocate(code->closure_var_count, sizeof(UsesValue *));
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
    uses_note_in_index(reader, &reader->frame_index, frame->index, uses_numbers_of_frame);
    for (int i = 0; i < code->closure_var_count; i++) {
        const JSClosureVar *variable = &code->closure_var[i];
        frame->captured[i] = &frame->own[i];
        if (variable->closure_type != JS_CLOSURE_MODULE_DECL)
            frame->own[i] = uses_other();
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
            uses_add_frame(reader, frame, JS_VALUE_GET_PTR(code->cpool[i]));
    return frame;
}

static void uses_report_at(UsesReader *reader, UsesPlace at, LkUseKind kind, const char *name, size_t length, LkUseFunction *use, void *opaque)
{
    int column = 0;
    int line = at.code ? find_line_num(reader->ctx, at.code, at.position, &column) : 0;
    use(opaque, kind, name, length, line > 0 ? line : 0, line > 0 ? column : 0);
}

static void uses_report_atom(UsesReader *reader, JSAtom atom, LkUseKind kind, UsesPlace at, LkUseFunction *use, void *opaque)
{
    size_t length;
    JSValue text = JS_AtomToString(reader->ctx, atom);
    const char *name = JS_ToCStringLen(reader->ctx, &length, text);
    JS_FreeValue(reader->ctx, text);
    if (name)
        uses_report_at(reader, at, kind, name, length, use, opaque);
    JS_FreeCString(reader->ctx, name);
}

static bool uses_write_path(UsesReader *reader, uint32_t path, DynBuf *text)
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
        if (path == USES_ROOT || reader->paths[path].parent == USES_ROOT)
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
static void uses_report_texts(UsesReader *reader, JSValueConst value, int depth, LkUseFunction *use, void *opaque)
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
            uses_report_texts(reader, part, depth + 1, use, opaque);
            JS_FreeValue(ctx, part);
        }
    }
}

/// `Intl` or one of its parts is handed on, or a method that takes a language is: whoever gets it can ask for any. So can
/// a call of a member whose name is not known, where the program has such a name as a text that got away.
static void uses_note_escapes(UsesReader *reader)
{
    for (uint32_t i = USES_FIRST_NAMED; i < reader->path_count; i++) {
        const UsesPath *path = &reader->paths[i];
        if (!path->is_whole)
            continue;
        if (uses_is_intl(reader, i) || uses_takes_locales(reader, i) || uses_is_supported_locales_of(reader, i)
            || uses_method_named(reader, path->name) >= 0) {
            reader->here = path->whole_at;
            uses_note_locale(reader, uses_other());
        }
    }
    for (uint32_t i = USES_FIRST_NAMED; i < reader->path_count; i++) {
        uint32_t parent = reader->paths[i].parent;
        JSAtom name = reader->paths[i].name;
        if (parent >= USES_FIRST_NAMED && uses_takes_locales(reader, parent) && name != reader->atoms[USES_PROTOTYPE]
            && name != reader->atoms[USES_NAME] && name != reader->atoms[USES_LENGTH] && name != reader->atoms[USES_SUPPORTED_LOCALES_OF]) {
            reader->here = reader->paths[i].read_at;
            uses_note_locale(reader, uses_other());
        }
    }
    if (reader->calls_unknown_member && reader->lets_method_name_go) {
        reader->here = reader->unknown_member_at;
        uses_note_locale(reader, uses_other());
    }
}

/// The program listens under each name of a list or an object. Its texts are reported with all others, so a list that nobody
/// else can change says nothing new. One that something else can reach, or that code made from text can change, stands for
/// any event, and so does an object in a program that has the name of a message as a key. Nothing is known about any of them
/// in a program that hands on the prototype of all lists or all objects, or replaces what goes through a list. An object is not
/// known either in one that puts a key on whatever it has.
static bool uses_listens_under_unknown_names(const UsesReader *reader)
{
    static const char *const names[] = { "message", "disconnect", "internalMessage" };
    bool has_name = false;
    for (uint32_t i = 0; i < reader->key_count; i++)
        for (size_t j = 0; j < countof(names); j++)
            has_name |= uses_atom_is(reader->ctx, reader->keys[i], names[j]);
    bool is_changed = reader->replaces_iteration || reader->text_run_count;
    for (uint32_t i = USES_FIRST_NAMED; i < reader->path_count; i++) {
        UsesValue holder = uses_path(reader->paths[i].parent);
        is_changed |= reader->paths[i].is_whole && reader->paths[i].name == reader->atoms[USES_PROTOTYPE]
            && (uses_path_is(reader, holder, USES_ROOT, "Array") || uses_path_is(reader, holder, USES_ROOT, "Object"));
    }
    bool is_unknown = false, adds_keys = reader->adds_keys_anywhere;
    for (uint32_t i = USES_FIRST_NAMED; i < reader->path_count; i++)
        adds_keys |= reader->paths[i].is_whole && uses_adds_keys(reader, uses_path(i));
    for (uint32_t i = 0; i < reader->list_count; i++)
        is_unknown |= reader->lists[i].names_events && (reader->lists[i].is_gone || is_changed);
    for (uint32_t i = 0; i < reader->object_count; i++)
        is_unknown |= reader->objects[i].names_events && (reader->objects[i].is_open || is_changed || adds_keys || has_name);
    return is_unknown;
}

/// A list that something else can reach, or that code made from text can change, stands for any language.
static void uses_report_locales(UsesReader *reader, LkUseFunction *use, void *opaque)
{
    bool is_unknown = false;
    UsesPlace unknown_at = { 0 };
    for (uint32_t i = 0; i < reader->locale_count; i++) {
        UsesValue value = reader->locales[i].value;
        UsesPlace at = reader->locales[i].at;
        if (value.kind == USES_TEXT) {
            uses_report_atom(reader, reader->texts[value.index], LK_USE_LOCALE, at, use, opaque);
            continue;
        }
        const UsesList *list = value.kind == USES_LIST ? &reader->lists[value.index] : NULL;
        if (!list || list->is_gone || reader->text_run_count) {
            if (!is_unknown)
                unknown_at = at;
            is_unknown = true;
            continue;
        }
        for (uint32_t j = 0; j < list->count; j++)
            if (reader->texts[list->texts[j]] != JS_ATOM_empty_string)
                uses_report_atom(reader, reader->texts[list->texts[j]], LK_USE_LOCALE, at, use, opaque);
    }
    if (is_unknown)
        uses_report_at(reader, unknown_at, LK_USE_LOCALE, "", 0, use, opaque);
}

/// A program that puts something of its own in the place of `Reflect.metadata` or `Object.getPrototypeOf`, or of their
/// holder, may call what it gets.
static void uses_note_replaced_function(UsesReader *reader)
{
    for (uint32_t i = USES_FIRST_NAMED; (reader->trusts_reflect || reader->trusts_object) && i < reader->path_count; i++) {
        if (!reader->paths[i].is_written)
            continue;
        UsesValue holder = reader->paths[i].parent == USES_ROOT ? uses_path(i) : uses_path(reader->paths[i].parent);
        bool is_of_reflect = reader->trusts_reflect && uses_path_is(reader, holder, USES_ROOT, "Reflect");
        bool is_of_object = reader->trusts_object && uses_path_is(reader, holder, USES_ROOT, "Object");
        if (is_of_reflect || is_of_object) {
            reader->here = reader->trusted_at;
            uses_let_go(reader, uses_path_of_maker(reader));
            return;
        }
    }
}

/// The same for a program that replaces `defineProperty`: its own function gets the global object then.
static void uses_note_replaced_define_property(UsesReader *reader)
{
    for (uint32_t i = USES_FIRST_NAMED; reader->trusts_define_property && i < reader->path_count; i++) {
        UsesValue path = uses_path(i);
        bool is_holder = uses_path_is(reader, path, USES_ROOT, "Object") || uses_path_is(reader, path, USES_ROOT, "Reflect");
        if (!reader->paths[i].is_written || !(is_holder || uses_is_define_property(reader, path)))
            continue;
        reader->here = reader->defined_at;
        uses_let_go(reader, uses_path(USES_ROOT));
        return;
    }
}

/// `Function("return this")` that is handed on, or called by `call`: the global object comes to where nobody sees it.
static void uses_note_hidden_global_object(UsesReader *reader)
{
    for (uint32_t i = USES_FIRST_NAMED; i < reader->path_count; i++) {
        const UsesPath *path = &reader->paths[i];
        bool is_handed_on = path->is_whole && uses_gives_global_object(reader, i);
        if (!is_handed_on && !uses_gives_global_object(reader, path->parent))
            continue;
        reader->here = is_handed_on ? path->whole_at : path->read_at;
        uses_let_go(reader, uses_path(USES_ROOT));
    }
}

static void uses_report(UsesReader *reader, LkUseFunction *use, void *opaque)
{
    if (reader->lost)
        uses_report_at(reader, reader->lost_at, LK_USE_EVERYTHING, reader->lost, strlen(reader->lost), use, opaque);
    for (uint32_t i = USES_FIRST_NAMED; i < reader->path_count; i++)
        if (reader->paths[i].is_written && reader->paths[i].is_called_as_member) {
            UsesPath *holder = &reader->paths[reader->paths[i].parent];
            holder->is_whole = true;
            uses_note_first(&holder->whole_at, reader->paths[i].called_at);
        }
    uses_note_replaced_function(reader);
    uses_note_replaced_define_property(reader);
    uses_note_hidden_global_object(reader);
    if (reader->inherits_from_function && reader->asks_for_constructor) {
        reader->here = reader->inherits_at;
        uses_let_go(reader, uses_prototype_of_function(reader));
    }
    uses_note_escapes(reader);
    for (uint32_t i = USES_META; i < USES_FIRST_NAMED; i++)
        if (reader->paths[i].is_whole) {
            reader->uses_any_module = true;
            uses_note_first(&reader->any_module_at, reader->paths[i].whole_at);
        }
    for (uint32_t i = 0; i < reader->path_count; i++) {
        if (i >= USES_FIRST_NAMED && reader->paths[i].is_whole && (uses_is_require(reader, i) || uses_hands_out_modules(reader, i))) {
            reader->uses_any_module = true;
            uses_note_first(&reader->any_module_at, reader->paths[i].whole_at);
        }
        reader->listens_to_any_event |= reader->paths[i].is_whole && uses_listens_to_process(reader, uses_path(i));
        if (reader->paths[i].is_whole && uses_takes_options(reader, uses_path(i))) {
            reader->here = reader->paths[i].whole_at;
            uses_note_options(reader, uses_path(i), uses_other());
        }
        if (!reader->paths[i].is_read && !reader->paths[i].is_whole && !reader->paths[i].is_called)
            continue;
        DynBuf text;
        js_dbuf_init(reader->ctx, &text);
        if (!uses_write_path(reader, i, &text))
            continue;
        const char *path = text.size ? (const char *)text.buf : "";
        if (reader->paths[i].is_read)
            uses_report_at(reader, reader->paths[i].read_at, LK_USE_PATH, path, text.size, use, opaque);
        if (reader->paths[i].is_whole)
            uses_report_at(reader, reader->paths[i].whole_at, LK_USE_ALL_OF, path, text.size, use, opaque);
        if (reader->paths[i].is_called && i >= USES_FIRST_NAMED)
            uses_report_at(reader, reader->paths[i].called_at, LK_USE_CALL, path, text.size, use, opaque);
        dbuf_free(&text);
    }
    for (uint32_t i = 0; i < reader->module_count; i++)
        uses_report_atom(reader, reader->modules[i], LK_USE_MODULE, reader->module_places[i], use, opaque);
    if (reader->uses_any_module)
        uses_report_at(reader, reader->any_module_at, LK_USE_ANY_MODULE, "", 0, use, opaque);
    if (reader->imports_any_module)
        uses_report_at(reader, reader->any_import_at, LK_USE_ANY_IMPORT, "", 0, use, opaque);
    if (reader->loads_computed_file[false])
        uses_report_at(reader, reader->computed_file_at[false], LK_USE_COMPUTED_FILE, "require", 7, use, opaque);
    if (reader->loads_computed_file[true])
        uses_report_at(reader, reader->computed_file_at[true], LK_USE_COMPUTED_FILE, "import", 6, use, opaque);
    for (uint32_t i = 0; i < reader->text_run_count; i++)
        uses_report_at(reader, reader->texts_run[i].at, LK_USE_RUNS_TEXT, reader->texts_run[i].how, strlen(reader->texts_run[i].how), use, opaque);
    for (uint32_t i = 0; i < reader->option_count; i++) {
        UsesOptions *options = &reader->options[i];
        bool can_be_missing = uses_place_of_options(reader, uses_path(options->path)) > 0;
        if (can_be_missing && (options->value.kind == USES_PLAIN || options->value.kind == USES_NOTHING))
            continue;
        if (options->value.kind == USES_OBJECT && !reader->objects[options->value.index].is_open)
            continue;
        DynBuf text;
        js_dbuf_init(reader->ctx, &text);
        if (!uses_write_path(reader, options->path, &text))
            continue;
        uses_report_at(reader, options->at, LK_USE_UNREAD_OPTIONS, (const char *)text.buf, text.size, use, opaque);
        dbuf_free(&text);
    }
    if (reader->calls_computed_name)
        uses_report_at(reader, reader->computed_call_at, LK_USE_COMPUTED_CALL, "", 0, use, opaque);
    uses_report_locales(reader, use, opaque);
    for (uint32_t i = 0; i < reader->text_count; i++)
        uses_report_atom(reader, reader->texts[i], LK_USE_TEXT, (UsesPlace){ 0 }, use, opaque);
    static const char any_event[] = "process.anyEvent";
    if (reader->listens_to_any_event || uses_listens_under_unknown_names(reader))
        use(opaque, LK_USE_PATH, any_event, sizeof(any_event) - 1, 0, 0);
    for (uint32_t i = 0; i < reader->key_count; i++)
        uses_report_atom(reader, reader->keys[i], LK_USE_KEY, (UsesPlace){ 0 }, use, opaque);
    for (UsesFrame *frame = reader->first; frame; frame = frame->next)
        for (int i = 0; i < frame->code->cpool_count; i++)
            if (JS_IsArray(frame->code->cpool[i]))
                uses_report_texts(reader, frame->code->cpool[i], 0, use, opaque);
}

/// A hash of the instructions of a function, for `uses_generators`. A variable is a number in the order in which they come
/// up, the short forms of an instruction are the long one, and a jump goes over a number of instructions. The names of functions, classes and
/// variables do not count.
typedef struct UsesTrace {
    const UsesReader *reader;
    uint64_t hash;
    const UsesValue *variables[256];
    int variable_count;
    int depth;
    /// In a function that the traced one calls and that stands outside of it. What that calls in turn does not count.
    bool is_outside;
    /// It has more variables or deeper functions than there is room for.
    bool is_cut_off;
} UsesTrace;

static void uses_trace_bytes(UsesTrace *trace, const void *bytes, size_t length)
{
    for (size_t i = 0; i < length; i++)
        trace->hash = (trace->hash ^ ((const uint8_t *)bytes)[i]) * 0x100000001b3;
}

static void uses_trace_number(UsesTrace *trace, int64_t number)
{
    uses_trace_bytes(trace, &number, sizeof(number));
}

static void uses_trace_text(UsesTrace *trace, JSAtom atom)
{
    size_t length = 0;
    JSValue text = JS_AtomToString(trace->reader->ctx, atom);
    const char *name = JS_ToCStringLen(trace->reader->ctx, &length, text);
    JS_FreeValue(trace->reader->ctx, text);
    uses_trace_number(trace, length);
    if (name)
        uses_trace_bytes(trace, name, length);
    JS_FreeCString(trace->reader->ctx, name);
}

static void uses_trace_code(UsesTrace *trace, const UsesFrame *frame, int position, int end);

static void uses_trace_function(UsesTrace *trace, const UsesFrame *frame)
{
    trace->is_cut_off |= !frame || trace->depth == 8;
    if (!trace->is_cut_off) {
        trace->depth++;
        uses_trace_number(trace, frame->code->arg_count);
        uses_trace_number(trace, frame->code->func_kind);
        uses_trace_code(trace, frame, 0, frame->code->byte_code_len);
        trace->depth--;
    }
    uses_trace_number(trace, -1);
}

/// A captured variable that holds a function is that function as well, wherever it comes up first, since its number does not
/// say what it does.
static void uses_trace_variable(UsesTrace *trace, const UsesValue *place, bool is_captured)
{
    int number = 0;
    while (number < trace->variable_count && trace->variables[number] != place)
        number++;
    uses_trace_number(trace, number);
    if (number < trace->variable_count)
        return;
    trace->is_cut_off |= number == countof(trace->variables);
    if (trace->is_cut_off)
        return;
    trace->variables[trace->variable_count++] = place;
    if (!is_captured || trace->is_outside || place->kind != USES_FUNCTION)
        return;
    trace->is_outside = true;
    uses_trace_function(trace, trace->reader->frames[place->index]);
    trace->is_outside = false;
}

static const UsesFrame *uses_child(const UsesReader *reader, const UsesFrame *parent, JSValueConst code)
{
    for (uint32_t i = parent->index + 1; i < reader->frame_count; i++)
        if (reader->frames[i]->parent == parent && reader->frames[i]->code == JS_VALUE_GET_PTR(code))
            return reader->frames[i];
    return NULL;
}

static void uses_trace_constant(UsesTrace *trace, const UsesFrame *frame, uint32_t index)
{
    JSContext *ctx = trace->reader->ctx;
    JSValueConst value = frame->code->cpool[index];
    if (JS_VALUE_GET_TAG(value) == JS_TAG_FUNCTION_BYTECODE) {
        uses_trace_number(trace, OP_fclosure);
        uses_trace_function(trace, uses_child(trace->reader, frame, value));
        return;
    }
    uses_trace_number(trace, OP_push_const);
    JSAtom atom = JS_ValueToAtom(ctx, value);
    uses_trace_text(trace, atom);
    JS_FreeAtom(ctx, atom);
}

/// How many instructions lie between a jump and where it goes, negative for one that goes back.
static int uses_count_jump(const JSFunctionBytecode *code, int position, int target)
{
    int from = position < target ? position : target;
    int to = position < target ? target : position;
    int count = 0;
    for (; from < to; from += short_opcode_info(code->byte_code_buf[from]).size)
        count++;
    return position < target ? count : -count;
}

static void uses_trace_code(UsesTrace *trace, const UsesFrame *frame, int position, int end)
{
    const JSFunctionBytecode *code = frame->code;
    const UsesValue *arguments = frame->locals;
    const UsesValue *locals = frame->locals + code->arg_count;
    for (const uint8_t *at; position < end; position += short_opcode_info(at[0]).size) {
        at = code->byte_code_buf + position;
        int operation = at[0];
        const JSOpCode *shape = &short_opcode_info(operation);
        const UsesValue *place = NULL;
        switch (operation) {
        case OP_get_loc:
        case OP_get_loc_check: operation = OP_get_loc; place = &locals[get_u16(at + 1)]; break;
        case OP_get_loc8: operation = OP_get_loc; place = &locals[at[1]]; break;
        case OP_get_loc0 ... OP_get_loc3: place = &locals[operation - OP_get_loc0]; operation = OP_get_loc; break;
        case OP_get_loc0_loc1:
            uses_trace_number(trace, OP_get_loc);
            uses_trace_variable(trace, &locals[0], false);
            operation = OP_get_loc;
            place = &locals[1];
            break;
        case OP_put_loc:
        case OP_put_loc_check:
        case OP_put_loc_check_init: operation = OP_put_loc; place = &locals[get_u16(at + 1)]; break;
        case OP_put_loc8: operation = OP_put_loc; place = &locals[at[1]]; break;
        case OP_put_loc0 ... OP_put_loc3: place = &locals[operation - OP_put_loc0]; operation = OP_put_loc; break;
        case OP_set_loc: place = &locals[get_u16(at + 1)]; break;
        case OP_set_loc8: operation = OP_set_loc; place = &locals[at[1]]; break;
        case OP_set_loc0 ... OP_set_loc3: place = &locals[operation - OP_set_loc0]; operation = OP_set_loc; break;
        case OP_inc_loc:
        case OP_dec_loc:
        case OP_add_loc: place = &locals[at[1]]; break;
        case OP_get_arg: place = &arguments[get_u16(at + 1)]; break;
        case OP_get_arg0 ... OP_get_arg3: place = &arguments[operation - OP_get_arg0]; operation = OP_get_arg; break;
        case OP_put_arg: place = &arguments[get_u16(at + 1)]; break;
        case OP_put_arg0 ... OP_put_arg3: place = &arguments[operation - OP_put_arg0]; operation = OP_put_arg; break;
        case OP_set_arg: place = &arguments[get_u16(at + 1)]; break;
        case OP_set_arg0 ... OP_set_arg3: place = &arguments[operation - OP_set_arg0]; operation = OP_set_arg; break;
        case OP_get_var_ref:
        case OP_get_var_ref_check: operation = OP_get_var_ref; place = frame->captured[get_u16(at + 1)]; break;
        case OP_get_var_ref0 ... OP_get_var_ref3: place = frame->captured[operation - OP_get_var_ref0]; operation = OP_get_var_ref; break;
        case OP_put_var_ref:
        case OP_put_var_ref_check:
        case OP_put_var_ref_check_init: operation = OP_put_var_ref; place = frame->captured[get_u16(at + 1)]; break;
        case OP_put_var_ref0 ... OP_put_var_ref3: place = frame->captured[operation - OP_put_var_ref0]; operation = OP_put_var_ref; break;
        case OP_set_var_ref: place = frame->captured[get_u16(at + 1)]; break;
        case OP_set_var_ref0 ... OP_set_var_ref3: place = frame->captured[operation - OP_set_var_ref0]; operation = OP_set_var_ref; break;
        case OP_fclosure:
        case OP_push_const: uses_trace_constant(trace, frame, get_u32(at + 1)); continue;
        case OP_fclosure8:
        case OP_push_const8: uses_trace_constant(trace, frame, at[1]); continue;
        case OP_push_atom_value:
            uses_trace_number(trace, OP_push_const);
            uses_trace_text(trace, get_u32(at + 1));
            continue;
        case OP_push_empty_string:
            uses_trace_number(trace, OP_push_const);
            uses_trace_text(trace, JS_ATOM_empty_string);
            continue;
        case OP_push_minus1 ... OP_push_7:
            uses_trace_number(trace, OP_push_i32);
            uses_trace_number(trace, operation - OP_push_0);
            continue;
        case OP_push_i8:
        case OP_push_i16:
        case OP_push_i32:
            uses_trace_number(trace, OP_push_i32);
            uses_trace_number(trace, operation == OP_push_i8 ? (int8_t)at[1] : operation == OP_push_i16 ? (int16_t)get_u16(at + 1) : (int32_t)get_u32(at + 1));
            continue;
        case OP_call0 ... OP_call3:
            uses_trace_number(trace, OP_call);
            uses_trace_number(trace, operation - OP_call0);
            continue;
        case OP_goto8:
        case OP_goto16: operation = OP_goto; break;
        case OP_if_true8: operation = OP_if_true; break;
        case OP_if_false8: operation = OP_if_false; break;
        case OP_set_name: continue;
        case OP_define_class:
            uses_trace_number(trace, operation);
            uses_trace_number(trace, at[5]);
            continue;
        default: break;
        }
        uses_trace_number(trace, operation);
        if (place) {
            uses_trace_variable(trace, place, operation == OP_get_var_ref);
            continue;
        }
        bool is_jump = shape->fmt == OP_FMT_label || shape->fmt == OP_FMT_label8 || shape->fmt == OP_FMT_label16 || shape->fmt == OP_FMT_atom_label_u8;
        if (is_jump)
            uses_trace_number(trace, uses_count_jump(code, position, position + uses_offset(at, shape->fmt)));
        switch (shape->fmt) {
        case OP_FMT_atom:
        case OP_FMT_atom_u8:
        case OP_FMT_atom_u16:
        case OP_FMT_atom_label_u8:
        case OP_FMT_atom_label_u16:
            uses_trace_text(trace, get_u32(at + 1));
            break;
        case OP_FMT_u8:
            uses_trace_number(trace, at[1]);
            break;
        case OP_FMT_u16:
        case OP_FMT_npop:
        case OP_FMT_npop_u16:
            uses_trace_number(trace, get_u16(at + 1));
            break;
        default:
            break;
        }
    }
}

/// 0 if there is no telling.
static uint64_t uses_shape_of(const UsesReader *reader, const UsesFrame *frame, int start, int end)
{
    UsesTrace trace = { .reader = reader, .hash = 0xcbf29ce484222325, .depth = 1 };
    uses_trace_code(&trace, frame, start, end);
    return trace.is_cut_off ? 0 : trace.hash;
}

static const UsesFrame *uses_frame_of(const UsesReader *reader, const JSFunctionBytecode *code)
{
    for (uint32_t i = 0; i < reader->frame_count; i++)
        if (reader->frames[i]->code == code)
            return reader->frames[i];
    return NULL;
}

/// The variable that the instruction reads, or that it writes to if `writes`.
static const UsesValue *uses_place_at(const UsesFrame *frame, const uint8_t *at, bool *writes)
{
    const JSOpCode *shape = &short_opcode_info(at[0]);
    *writes = shape->n_pop > 0 || at[0] == OP_set_loc_uninitialized;
    switch (at[0]) {
    case OP_get_loc0 ... OP_get_loc3: return &frame->locals[frame->code->arg_count + at[0] - OP_get_loc0];
    case OP_put_loc0 ... OP_put_loc3: return &frame->locals[frame->code->arg_count + at[0] - OP_put_loc0];
    case OP_set_loc0 ... OP_set_loc3: return &frame->locals[frame->code->arg_count + at[0] - OP_set_loc0];
    case OP_get_var_ref0 ... OP_get_var_ref3: return frame->captured[at[0] - OP_get_var_ref0];
    case OP_put_var_ref0 ... OP_put_var_ref3: return frame->captured[at[0] - OP_put_var_ref0];
    case OP_set_var_ref0 ... OP_set_var_ref3: return frame->captured[at[0] - OP_set_var_ref0];
    case OP_get_loc0_loc1: {
        const UsesValue *first = &frame->locals[frame->code->arg_count];
        return first[0].kind == USES_MAKER ? first : first + 1;
    }
    default: break;
    }
    switch (shape->fmt) {
    case OP_FMT_loc: return &frame->locals[frame->code->arg_count + get_u16(at + 1)];
    case OP_FMT_loc8: return &frame->locals[frame->code->arg_count + at[1]];
    case OP_FMT_var_ref: return frame->captured[get_u16(at + 1)];
    default: return NULL;
    }
}

static bool uses_has_shape(const uint64_t *shapes, size_t count, uint64_t shape)
{
    for (size_t i = 0; i < count; i++)
        if (shapes[i] && shapes[i] == shape)
            return true;
    return false;
}

/// Whether every function that reads a variable with the class is a writer of that row. The code that makes the class may
/// move it from one variable to another.
static bool uses_has_known_writers(const UsesReader *reader, uint32_t index, const UsesGenerator *row)
{
    for (uint32_t i = 0; i < reader->frame_count; i++) {
        const UsesFrame *frame = reader->frames[i];
        const JSFunctionBytecode *code = frame->code;
        bool reads = false;
        for (int position = 0, next; position < code->byte_code_len; position = next) {
            next = position + short_opcode_info(code->byte_code_buf[position]).size;
            bool writes = false;
            const UsesValue *place = uses_place_at(frame, code->byte_code_buf + position, &writes);
            if (!place || writes || place->kind != USES_MAKER || place->index != index + 2)
                continue;
            bool is_moved = code->byte_code_buf[position] != OP_get_loc0_loc1 && code == reader->candidates[index].made_at.code && next < code->byte_code_len
                && uses_place_at(frame, code->byte_code_buf + next, &writes) && writes;
            reads |= !is_moved;
        }
        if (reads && !uses_has_shape(row->writers, countof(row->writers), uses_shape_of(reader, frame, 0, code->byte_code_len)))
            return false;
    }
    return true;
}

/// Whether the program writes `JSON` or a member of it, or hands it to somebody who may. It quotes what a generator puts into
/// its text.
static bool uses_replaces_json(const UsesReader *reader)
{
    for (uint32_t i = USES_FIRST_NAMED; i < reader->path_count; i++) {
        const UsesPath *path = &reader->paths[i];
        bool is_json = uses_path_is(reader, uses_path(i), USES_ROOT, "JSON");
        if ((is_json && (path->is_written || path->is_whole)) || (path->is_written && uses_path_is(reader, uses_path(path->parent), USES_ROOT, "JSON")))
            return true;
    }
    return false;
}

static void uses_decide_candidates(UsesReader *reader)
{
    if (uses_replaces_json(reader))
        return;
    for (uint32_t i = 0; i < reader->candidate_count; i++) {
        UsesCandidate *candidate = &reader->candidates[i];
        const UsesFrame *maker = uses_frame_of(reader, candidate->made_at.code);
        uint64_t class_shape = uses_shape_of(reader, maker, candidate->made_at.position, candidate->end);
        for (size_t j = 0; j < countof(uses_generators) && !candidate->gets_away && !reader->lost; j++) {
            const UsesGenerator *row = &uses_generators[j];
            candidate->is_known |= uses_has_shape(row->classes, countof(row->classes), class_shape) && uses_has_known_writers(reader, i, row);
        }
    }
}

static bool uses_names_function(const UsesReader *reader, const JSFunctionBytecode *code)
{
    for (int position = 0; position < code->byte_code_len; position += short_opcode_info(code->byte_code_buf[position]).size) {
        const uint8_t *at = code->byte_code_buf + position;
        if (at[0] == OP_get_var && uses_atom_is(reader->ctx, get_u32(at + 1), "Function"))
            return true;
    }
    return false;
}

/// Finds each class with a method that reads `Function`. The methods of a class stand one behind the other.
static void uses_find_candidates(UsesReader *reader)
{
    for (uint32_t i = 0; i < reader->frame_count; i++) {
        const UsesFrame *method = reader->frames[i];
        if (!method->parent || !uses_names_function(reader, method->code))
            continue;
        JSFunctionBytecode *code = method->parent->code;
        UsesCandidate found = { .method = method->code };
        bool is_found = false;
        for (int position = 0; position < code->byte_code_len; position += short_opcode_info(code->byte_code_buf[position]).size) {
            const uint8_t *at = code->byte_code_buf + position;
            const uint8_t *next = at + short_opcode_info(at[0]).size;
            bool is_method = (at[0] == OP_fclosure || at[0] == OP_fclosure8) && next < code->byte_code_buf + code->byte_code_len && next[0] == OP_define_method;
            if (at[0] == OP_define_class) {
                if (is_found)
                    break;
                found.made_at = (UsesPlace){ code, position };
                found.end = 0;
            } else if (is_method && found.made_at.code && (!found.end || found.end == (uint32_t)position)) {
                is_found |= JS_VALUE_GET_PTR(code->cpool[at[0] == OP_fclosure8 ? at[1] : get_u32(at + 1)]) == method->code;
                found.end = next + short_opcode_info(next[0]).size - code->byte_code_buf;
            }
        }
        if (!is_found)
            continue;
        UsesCandidate *candidates = realloc(reader->candidates, (reader->candidate_count + 1) * sizeof(*candidates));
        if (!candidates)
            abort();
        reader->candidates = candidates;
        reader->candidates[reader->candidate_count++] = found;
    }
}

static void uses_free(UsesReader *reader)
{
    for (UsesFrame *frame = reader->first; frame;) {
        UsesFrame *next = frame->next;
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
    for (uint32_t i = 0; i < reader->key_count; i++)
        JS_FreeAtom(reader->ctx, reader->keys[i]);
    for (uint32_t i = 0; i < reader->module_count; i++)
        JS_FreeAtom(reader->ctx, reader->modules[i]);
    for (int i = 0; i < USES_ATOM_COUNT; i++)
        JS_FreeAtom(reader->ctx, reader->atoms[i]);
    for (uint32_t i = 0; i < reader->list_count; i++)
        free(reader->lists[i].texts);
    free(reader->lists);
    free(reader->locales);
    free(reader->frames);
    free(reader->paths);
    free(reader->keys);
    free(reader->key_index.slots);
    free(reader->path_index.slots);
    free(reader->text_index.slots);
    free(reader->object_index.slots);
    free(reader->frame_index.slots);
    free(reader->texts);
    free(reader->modules);
    free(reader->module_places);
    free(reader->texts_run);
    free(reader->objects);
    free(reader->options);
    free(reader->candidates);
}

static void uses_add_named_root(UsesReader *reader, const char *name)
{
    JSAtom atom = JS_NewAtom(reader->ctx, name);
    uses_add_path(reader, USES_ROOT, atom, 0);
    JS_FreeAtom(reader->ctx, atom);
}

/// The wrapper of a CommonJS file gets `require` and `module` as its second and third argument. A wrapper that reads its
/// arguments in another way has them both.
static void uses_mark_wrapper(UsesReader *reader)
{
    UsesFrame *wrapper = reader->first->next;
    if (!wrapper || wrapper->parent != reader->first || wrapper->code->arg_count < 3)
        return;
    wrapper->locals[1] = uses_path(USES_REQUIRE);
    wrapper->locals[2] = uses_path(USES_MODULE);
    if (wrapper->reads_all_arguments) {
        uses_let_go(reader, wrapper->locals[1]);
        uses_let_go(reader, wrapper->locals[2]);
    }
}

static void uses_let_go_of_reexport(UsesReader *reader, const JSModuleDef *definition, int module)
{
    if (uses_names_process(reader->ctx, definition->req_module_entries[module].module_name))
        uses_let_go(reader, uses_process(reader));
}

/// What a module exports goes to other files.
static void uses_let_go_of_exports(UsesReader *reader, const JSModuleDef *definition)
{
    for (int i = 0; i < definition->export_entries_count; i++) {
        const JSExportEntry *entry = &definition->export_entries[i];
        bool waits = entry->export_name == JS_ATOM_default && !reader->has_decided_default;
        if (entry->export_type == JS_EXPORT_TYPE_LOCAL && !waits)
            uses_let_go(reader, *reader->first->captured[entry->u.local.var_idx]);
        else if (entry->export_type != JS_EXPORT_TYPE_LOCAL)
            uses_let_go_of_reexport(reader, definition, entry->u.req_module_idx);
    }
    for (int i = 0; i < definition->star_export_entries_count; i++)
        uses_let_go_of_reexport(reader, definition, definition->star_export_entries[i].req_module_idx);
}

/// `bun:main` hands the default export of the entry point to `Bun.serve`, if it can serve, or that of what a `then` gives.
/// An object that the program writes out has no member that nobody knows. A function, a text and a number do not serve. To be
/// asked once all values have arrived and before the export lets the object go, and gives true for that one time.
static bool uses_decide_default_export(UsesReader *reader, const JSModuleDef *definition)
{
    if (!definition || reader->has_decided_default)
        return false;
    reader->has_decided_default = true;
    for (int i = 0; i < definition->export_entries_count; i++) {
        const JSExportEntry *entry = &definition->export_entries[i];
        bool is_default = entry->export_name == JS_ATOM_default;
        if (!is_default && !uses_atom_is(reader->ctx, entry->export_name, "then"))
            continue;
        UsesValue value = entry->export_type == JS_EXPORT_TYPE_LOCAL && is_default ? *reader->first->captured[entry->u.local.var_idx] : uses_other();
        bool is_written_out = value.kind == USES_OBJECT && !reader->objects[value.index].is_open;
        reader->has_unread_default |= !is_written_out && value.kind != USES_FUNCTION && value.kind != USES_TEXT && value.kind != USES_PLAIN;
    }
    return true;
}

/// What a module imports from "process" is the object that the global of that name holds, or one of its properties. `createRequire`
/// of "module" is known too, as a member of the `module` of CommonJS.
static void uses_mark_imports_of_process(UsesReader *reader, const JSModuleDef *definition)
{
    for (int i = 0; i < definition->req_module_entries_count; i++)
        uses_note_phase(reader, definition->req_module_entries[i].phase);
    for (int i = 0; i < definition->import_entries_count; i++) {
        const JSImportEntry *entry = &definition->import_entries[i];
        JSAtom module = definition->req_module_entries[entry->req_module_idx].module_name;
        bool is_of_module = uses_atom_is(reader->ctx, module, "node:module") || uses_atom_is(reader->ctx, module, "module");
        if (is_of_module && uses_atom_is(reader->ctx, entry->import_name, "createRequire"))
            *reader->first->captured[entry->var_idx] = uses_member(reader, USES_MODULE, entry->import_name);
        if (!uses_names_process(reader->ctx, module))
            continue;
        UsesValue value = uses_process(reader);
        if (entry->import_name != JS_ATOM_default && entry->import_name != JS_ATOM__star_)
            value = uses_member(reader, value.index, entry->import_name);
        *reader->first->captured[entry->var_idx] = value;
    }
}

/// A module is an object too: `await import("./config.js")` has the names of its exports as keys. The names of imports are here
/// for `import { env } from "node:process"`, where the code has only the name that the minifier gave it. An import with
/// `with { type: "sqlite" }` counts as an object that is written like this, as it is in the options of `import()`.
static void uses_note_names_of_module(UsesReader *reader, const JSModuleDef *definition)
{
    for (int i = 0; i < definition->req_module_entries_count; i++) {
        JSValueConst attributes = definition->req_module_entries[i].attributes;
        JSValue type = JS_IsObject(attributes) ? JS_GetPropertyStr(reader->ctx, attributes, "type") : JS_UNDEFINED;
        if (JS_IsString(type)) {
            const char *const keys[] = { "with", "type" };
            for (size_t k = 0; k < countof(keys); k++) {
                JSAtom key = JS_NewAtom(reader->ctx, keys[k]);
                uses_note_key(reader, key);
                JS_FreeAtom(reader->ctx, key);
            }
            JSAtom text = JS_ValueToAtom(reader->ctx, type);
            uses_text(reader, text);
            JS_FreeAtom(reader->ctx, text);
        }
        JS_FreeValue(reader->ctx, type);
    }
    for (int i = 0; i < definition->export_entries_count; i++)
        uses_note_key(reader, definition->export_entries[i].export_name);
    for (int i = 0; i < definition->import_entries_count; i++)
        uses_note_key(reader, definition->import_entries[i].import_name);
}

static bool uses_give_up(UsesValue *values, int count)
{
    bool is_any = false;
    for (int i = 0; i < count; i++) {
        if (values[i].kind != USES_NOTHING)
            continue;
        values[i] = uses_other();
        is_any = true;
    }
    return is_any;
}

/// Nothing new arrives any more. A place that has got no value until now has one that the reader did not see on its way, or
/// none at all, and only a value that is known may say nothing. So each of them is unknown from here on, and gives true if
/// there was one: what follows from it has to be read again.
static bool uses_give_up_on_unseen(UsesReader *reader)
{
    bool is_any = false;
    for (UsesFrame *frame = reader->first; frame; frame = frame->next) {
        is_any |= uses_give_up(frame->locals, frame->code->arg_count + frame->code->var_count);
        is_any |= uses_give_up(frame->own, frame->code->closure_var_count);
        is_any |= uses_give_up(&frame->returned, 1);
    }
    return is_any;
}

/// Without a `definition` the code is a script. Reads until nothing new is found: a variable may get its value after the
/// function that reads it.
static void uses_read(UsesReader *reader, JSFunctionBytecode *code, const JSModuleDef *definition)
{
    for (int i = 0; i < USES_ATOM_COUNT; i++)
        reader->atoms[i] = JS_NewAtom(reader->ctx, uses_atom_texts[i]);
    uses_add_path(reader, USES_ROOT, JS_ATOM_empty_string, 0);
    uses_add_named_root(reader, "import.meta");
    uses_add_named_root(reader, "require");
    uses_add_named_root(reader, "module");
    uses_add_frame(reader, NULL, code);
    if (reader->looks_for_known)
        uses_find_candidates(reader);
    if (!definition)
        uses_mark_wrapper(reader);
    else
        uses_mark_imports_of_process(reader, definition);
    do {
        reader->is_changed = false;
        for (UsesFrame *frame = reader->first; frame && !reader->lost; frame = frame->next)
            uses_walk_function(reader, frame);
        reader->here = (UsesPlace){ 0 };
        if (definition)
            uses_let_go_of_exports(reader, definition);
    } while ((reader->is_changed || uses_give_up_on_unseen(reader) || uses_decide_default_export(reader, definition)) && !reader->lost);
}

bool lk_compiled_uses(JSContext *ctx, const uint8_t *bytes, size_t length, LkUseFunction *use, void *opaque)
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
    if (is_module && !compiled_restore_attributes(ctx, definition, bytes + sizeof(header), header.attributes_length)) {
        js_free_module_def(ctx, definition);
        JS_FreeValue(ctx, read);
        return false;
    }
    JSFunctionBytecode *program = JS_VALUE_GET_PTR(is_module ? definition->func_obj : read);
    UsesReader reader = { .ctx = ctx, .looks_for_known = true };
    uses_read(&reader, program, definition);
    if (reader.candidate_count) {
        uses_decide_candidates(&reader);
        UsesReader found = { .ctx = ctx, .candidates = reader.candidates, .candidate_count = reader.candidate_count };
        reader.candidates = NULL;
        uses_free(&reader);
        reader = found;
        uses_read(&reader, program, definition);
    }
    for (int i = 0; is_module && i < definition->req_module_entries_count; i++)
        uses_add_module(&reader, definition->req_module_entries[i].module_name, (UsesPlace){ 0 });
    if (is_module)
        uses_note_names_of_module(&reader, definition);
    uses_report(&reader, use, opaque);
    static const char default_export[] = "export default";
    if (reader.has_unread_default)
        use(opaque, LK_USE_UNREAD_OPTIONS, default_export, sizeof(default_export) - 1, 0, 0);
    uses_free(&reader);
    if (is_module)
        js_free_module_def(ctx, definition);
    JS_FreeValue(ctx, read);
    return !reader.is_incomplete;
}

bool lk_uses_of_compiled(const uint8_t *bytes, size_t length, LkUseFunction *use, void *opaque)
{
    JSRuntime *rt = JS_NewRuntime();
    if (!rt)
        return false;
    JS_SetModuleLoaderFunc(rt, compiled_normalize, compiled_load, NULL);
    JSContext *ctx = JS_NewContext(rt);
    bool is_read = ctx && lk_compiled_uses(ctx, bytes, length, use, opaque);
    if (ctx) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        JS_FreeContext(ctx);
    }
    JS_FreeRuntime(rt);
    return is_read;
}
