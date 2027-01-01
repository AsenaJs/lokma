/// WebAssembly inside of the engine. `quickjs.c` includes this file at its end when LOKMA_WASM is set, and nothing here knows
/// anything but the engine.
///
/// One pass over the bytes of a function validates it and writes our own form of it (`wasm_code.h`): words of 64 bits, each one
/// operation with the places of its operands (`wasm_ops.h`). `wasm_run.h` runs them, `wasm_js.h` is what JavaScript sees.
///
/// A word is the number of the operation and three fields of 16 bits, `a`, `b` and `d`; or `a` and a number of 32 bits in place of
/// `b` and `d`. Fields name slots of the frame. A slot has 64 bits and no tag. An `i32` or `f32` lies in it with zeros above.
///
/// A frame is: parameters, variables, the record of the call (where to go on, and the frame of the caller), and the operand stack.
/// The parameters of a call are the operands of the caller, so frames overlap and nothing is copied. The results lie where the
/// parameters began. A vector of 128 bits lies in two slots side by side.
#ifndef WASM_H
#define WASM_H

#if !__has_attribute(musttail)
#error "wasm/ needs a compiler with the attribute musttail"
#endif

#if __has_attribute(preserve_none) && (defined(__x86_64__) || defined(__aarch64__))
#define WASM_CC __attribute__((preserve_none))
#else
#define WASM_CC
#endif

#define WASM_PAGE 65536u
/// An `ArrayBuffer` of the engine ends below 2 GiB.
#define WASM_MOST_PAGES 32767u
#define WASM_MOST_DECLARED_PAGES 65536u
#define WASM_MOST_ENTRIES 10000000u
#define WASM_MOST_PARAMS 1000
#define WASM_MOST_LOCALS 50000
#define WASM_MOST_ITEMS 1000000u
#define WASM_MOST_BODY 7654321u
/// The words that the code of a function with a body of so many bytes has at most. No instruction needs as many, so this catches a mistake of ours
/// before it costs a stranger's host its memory.
#define WASM_MOST_WORDS(size) ((uint64_t)(size) * 4 + 64)
/// Slots that a piece of the stack has beyond its first frame, for the calls inside of the instance.
#ifndef WASM_ROOM
#define WASM_ROOM 512
#endif
/// Slots between the variables and the operand stack.
#define WASM_RECORD 2
#define WASM_NONE UINT32_MAX

typedef enum WasmType {
    WASM_I32 = 0x7f,
    WASM_I64 = 0x7e,
    WASM_F32 = 0x7d,
    WASM_F64 = 0x7c,
    WASM_V128 = 0x7b,
    WASM_FUNCREF = 0x70,
    WASM_EXTERNREF = 0x6f,
    /// An operand in code that is never reached.
    WASM_ANY = 0,
} WasmType;

enum { WASM_FUNC, WASM_TABLE, WASM_MEMORY, WASM_GLOBAL };

/// `at` is the place of the types of the parameters, then of the results, in the bytes of WasmModule.types.
typedef struct WasmFuncType {
    uint32_t at;
    uint16_t params;
    uint16_t results;
    /// Whether a result is a `funcref`, and whether there is a vector, with which no script can call.
    bool gives_func;
    bool has_vector;
} WasmFuncType;

/// `params`, `results` and `locals` count slots. `ref` is the place of the function in WasmInstance.funcs, or WASM_NONE if nobody can take a
/// reference to it. `stays` says that a table or code can, and not only an export.
typedef struct WasmFuncDef {
    uint32_t start;
    uint32_t type;
    uint32_t ref;
    uint32_t frame;
    uint16_t params;
    uint16_t results;
    uint16_t locals;
    bool stays;
} WasmFuncDef;

/// A range of WasmModule.bytes.
typedef struct WasmText {
    uint32_t at;
    uint32_t size;
} WasmText;

typedef struct WasmLimits {
    uint32_t initial;
    uint32_t maximum;
    bool has_maximum;
} WasmLimits;

typedef struct WasmTableDef {
    WasmLimits limits;
    uint8_t type;
} WasmTableDef;

/// `init` is the place of the expression in WasmModule.bytes. `cell` says that the value lies in a WasmGlobal, because others see it too, or because it is no single slot.
typedef struct WasmGlobalDef {
    uint32_t init;
    uint8_t type;
    bool is_mutable;
    bool cell;
} WasmGlobalDef;

/// `is_constant` says that the value is the name itself, as a string: nobody has to give it (`importedStringConstants`).
typedef struct WasmImport {
    WasmText module;
    WasmText name;
    uint32_t index;
    uint8_t kind;
    bool is_constant;
} WasmImport;

typedef struct WasmExport {
    WasmText name;
    uint32_t index;
    uint8_t kind;
} WasmExport;

enum { WASM_ACTIVE, WASM_PASSIVE, WASM_DECLARED };

typedef struct WasmData {
    WasmText bytes;
    uint32_t offset;
    uint8_t mode;
} WasmData;

/// `first` is the place of the first entry in WasmModule.entries.
typedef struct WasmElements {
    uint32_t first;
    uint32_t count;
    uint32_t table;
    uint32_t offset;
    uint8_t type;
    uint8_t mode;
} WasmElements;

/// An entry is the number of a function, WASM_NONE for null, or a global with this bit.
#define WASM_ENTRY_IS_GLOBAL 0x80000000u

typedef struct WasmCustom {
    WasmText name;
    WasmText content;
} WasmCustom;

/// The lists of a module: name, type of an entry.
#define WASM_LISTS(X) \
    X(types, WasmFuncType) \
    X(type_bytes, uint8_t) \
    X(funcs, WasmFuncDef) \
    X(tables, WasmTableDef) \
    X(globals, WasmGlobalDef) \
    X(imports, WasmImport) \
    X(exports, WasmExport) \
    X(datas, WasmData) \
    X(elements, WasmElements) \
    X(entries, uint32_t) \
    X(customs, WasmCustom) \
    X(code, uint64_t) \
    X(bytes, uint8_t)

typedef struct WasmList {
    uint32_t at;
    uint32_t count;
} WasmList;

/// A compiled module: one block with everything in it, no pointer, never changed. It can be copied as it is. `bytes` are those of the
/// file without the bodies of the functions. A module that is shared (`is_shared`) belongs to no runtime, and its count is atomic.
struct JSWasmModule {
    int32_t uses;
    bool is_shared;
    bool has_memory;
    /// Whether an `externref` occurs in it.
    bool has_values;
    /// How many numbers a constant expression keeps at a time at most.
    uint32_t constant_depth;
    size_t size;
    WasmLimits memory;
    uint32_t start;
    uint32_t imported_funcs;
    uint32_t imported_tables;
    uint32_t imported_globals;
    uint32_t refs;
#define X(name, type) WasmList name;
    WASM_LISTS(X)
#undef X
};
typedef struct JSWasmModule WasmModule;

#define WASM_LIST(module, name, type) ((const type *)((const char *)(module) + (size_t)(module)->name.at * 8))

typedef struct WasmInstance WasmInstance;

/// A function that a reference can name. `object` is its function object as long as there is one; the object holds the instance. If the function can be
/// found again without its object (`stays`), the instance holds the object too, so that a script finds what it has put on it.
typedef struct WasmFunc {
    WasmInstance *in;
    uint32_t index;
    bool stays;
    JSObject *object;
} WasmFunc;

/// Where the bytes of a memory are, see `wasm_pages.h`.
enum { WASM_IN_BLOCK, WASM_IN_RESERVATION, WASM_IN_MAPPING };

/// The bytes of a memory. `object` is its object as long as there is one. `owners` counts the object and the ArrayBuffer over the bytes, if there are
/// any: they go with the last of them. `uses` counts everything that has the address of this.
typedef struct WasmMemory {
    JSObject *object;
    uint8_t *data;
    uint64_t size;
    size_t room;
    uint32_t maximum;
    uint32_t uses;
    uint32_t owners;
    bool has_maximum;
    bool has_grown;
    uint8_t kind;
    struct WasmLeft *left;
    WriteBarrier buffer;
} WasmMemory;

/// A table holds the instance of each function in it.
typedef struct WasmTable {
    /// The object that owns this.
    JSObject *object;
    union {
        WasmFunc **funcs;
        WriteBarrier *values;
    } u;
    uint32_t count;
    uint32_t room;
    uint32_t maximum;
    bool has_maximum;
    uint8_t type;
} WasmTable;

/// A reference is a JavaScript value, a `funcref` the function object or null. `high` is the second half of a vector.
typedef struct WasmGlobal {
    /// The object that owns this.
    JSObject *object;
    union {
        struct {
            uint64_t bits;
            uint64_t high;
        } number;
        WriteBarrier value;
    } u;
    uint8_t type;
    bool is_mutable;
} WasmGlobal;

/// `func` is set if the import is a function of WebAssembly itself: then it is called without conversion.
typedef struct WasmLink {
    WasmFunc *func;
    WriteBarrier callee;
} WasmLink;

/// One block: this, then what the pointers name. `self` is the object that owns it. `uses` counts those that hold `self` and find it through a
/// WasmFunc of this block, so that a collection may finalize them in any order.
struct WasmInstance {
    JSContext *ctx;
    const uint64_t *code;
    const WasmFuncDef *defs;
    WasmMemory *memory;
    /// The value itself, or the address of a WasmGlobal for one with `cell`.
    uint64_t *globals;
    WasmTable **tables;
    WasmFunc *funcs;
    WasmLink *links;
    WasmModule *module;
    JSObject *self;
    /// The objects of the memory, the tables and the globals.
    WriteBarrier *held;
    uint32_t held_count;
    /// How many of its globals with a cell have one already.
    uint32_t cells;
    uint32_t uses;
    /// Whether it is in WasmState.kept.
    bool is_kept;
    uint8_t *dropped;
};

/// A piece of the C stack that calls of one instance share. Only one with `has_values` can hold an `externref`.
typedef struct WasmRun {
    struct WasmRun *previous;
    bool has_values;
    uint64_t *base;
    uint64_t *end;
} WasmRun;

/// What a runtime has for WebAssembly. `values` are those that an `externref` in some slot names, and `kept` the instances whose
/// functions a `funcref` in a slot of another instance may name. Both are empty when nothing runs.
struct WasmState {
    WasmRun *top;
    JSValue *values;
    uint32_t value_count;
    uint32_t value_room;
    uint32_t value_free;
    uint32_t sweep_at;
    JSObject **kept;
    uint32_t kept_count;
    uint32_t kept_room;
    uint64_t reserved, reservation_limit;
    uint32_t reservations;
};
typedef struct WasmState WasmState;

typedef enum WasmTrap {
    WASM_UNREACHABLE,
    WASM_OUT_OF_MEMORY_BOUNDS,
    WASM_OUT_OF_TABLE_BOUNDS,
    WASM_DIVISION_BY_ZERO,
    WASM_OVERFLOW,
    WASM_BAD_TRUNC,
    WASM_NO_ENTRY,
    WASM_WRONG_TYPE,
} WasmTrap;

static const WasmFuncType *wasm_type_of(const WasmInstance *in, uint32_t index);
static JSValue wasm_function_object(WasmFunc *func);
static JSValue wasm_to_js(WasmInstance *in, uint8_t type, uint64_t bits);
static int wasm_from_js(JSContext *ctx, WasmInstance *in, uint8_t type, JSValueConst value, uint64_t *bits);

static void JS_PRINTF_FORMAT_ATTR(4, 5) wasm_throw(JSContext *ctx, int class_id, bool with_place, const char *format, ...);

#include "wasm_list.h"
#include "wasm_run.h"
#include "wasm_vector.h"
#include "wasm_ops.h"
#include "wasm_code.h"
#include "wasm_js.h"

#endif
