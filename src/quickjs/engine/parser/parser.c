/* JS parser */

enum {
    TOK_NUMBER = -128,
    TOK_STRING,
    TOK_TEMPLATE,
    TOK_IDENT,
    TOK_REGEXP,
    /* warning: order matters (see js_parse_assign_expr) */
    TOK_MUL_ASSIGN,
    TOK_DIV_ASSIGN,
    TOK_MOD_ASSIGN,
    TOK_PLUS_ASSIGN,
    TOK_MINUS_ASSIGN,
    TOK_SHL_ASSIGN,
    TOK_SAR_ASSIGN,
    TOK_SHR_ASSIGN,
    TOK_AND_ASSIGN,
    TOK_XOR_ASSIGN,
    TOK_OR_ASSIGN,
    TOK_POW_ASSIGN,
    TOK_LAND_ASSIGN,
    TOK_LOR_ASSIGN,
    TOK_DOUBLE_QUESTION_MARK_ASSIGN,
    TOK_DEC,
    TOK_INC,
    TOK_SHL,
    TOK_SAR,
    TOK_SHR,
    TOK_LT,
    TOK_LTE,
    TOK_GT,
    TOK_GTE,
    TOK_EQ,
    TOK_STRICT_EQ,
    TOK_NEQ,
    TOK_STRICT_NEQ,
    TOK_LAND,
    TOK_LOR,
    TOK_POW,
    TOK_ARROW,
    TOK_ELLIPSIS,
    TOK_DOUBLE_QUESTION_MARK,
    TOK_QUESTION_MARK_DOT,
    TOK_ERROR,
    TOK_PRIVATE_NAME,
    TOK_EOF,
    /* keywords: WARNING: same order as atoms */
    TOK_NULL, /* must be first */
    TOK_FALSE,
    TOK_TRUE,
    TOK_IF,
    TOK_ELSE,
    TOK_RETURN,
    TOK_VAR,
    TOK_THIS,
    TOK_DELETE,
    TOK_VOID,
    TOK_TYPEOF,
    TOK_NEW,
    TOK_IN,
    TOK_INSTANCEOF,
    TOK_DO,
    TOK_WHILE,
    TOK_FOR,
    TOK_BREAK,
    TOK_CONTINUE,
    TOK_SWITCH,
    TOK_CASE,
    TOK_DEFAULT,
    TOK_THROW,
    TOK_TRY,
    TOK_CATCH,
    TOK_FINALLY,
    TOK_FUNCTION,
    TOK_DEBUGGER,
    TOK_WITH,
    /* FutureReservedWord */
    TOK_CLASS,
    TOK_CONST,
    TOK_ENUM,
    TOK_EXPORT,
    TOK_EXTENDS,
    TOK_IMPORT,
    TOK_SUPER,
    TOK_USING,
    /* FutureReservedWords when parsing strict mode code */
    TOK_IMPLEMENTS,
    TOK_INTERFACE,
    TOK_LET,
    TOK_PACKAGE,
    TOK_PRIVATE,
    TOK_PROTECTED,
    TOK_PUBLIC,
    TOK_STATIC,
    TOK_YIELD,
    TOK_AWAIT, /* must be last */
    TOK_OF,     /* only used for js_parse_skip_parens_token() */
};

#define TOK_FIRST_KEYWORD   TOK_NULL
#define TOK_LAST_KEYWORD    TOK_AWAIT

/* unicode code points */
#define CP_NBSP 0x00a0
#define CP_BOM  0xfeff

#define CP_LS   0x2028
#define CP_PS   0x2029

typedef struct JSSourceLoc {
    int line_num;
    int col_num;
} JSSourceLoc;

typedef struct BlockEnv {
    struct BlockEnv *prev;
    JSAtom label_name; /* JS_ATOM_NULL if none */
    int label_break; /* -1 if none */
    int label_cont; /* -1 if none */
    int drop_count; /* number of stack elements to drop */
    int label_finally; /* -1 if none */
    int scope_level;
    /// The scope to which a `continue` closes. Outside of `scope_level` for a loop whose own variables are new in each turn.
    int cont_scope_level;
    uint8_t has_iterator : 1;
    uint8_t is_async_iterator : 1;
    uint8_t is_regular_stmt : 1; // i.e. not a loop statement
    uint8_t has_using : 1; /* scope has using declarations needing disposal */
    int using_scope_level; /* scope level for OP_dispose_scope (-1 if none) */
    JSSourceLoc iterator_loc;
} BlockEnv;

typedef struct JSGlobalVar {
    int cpool_idx; /* if >= 0, index in the constant pool for hoisted
                      function defintion*/
    uint8_t force_init : 1; /* force initialization to undefined */
    uint8_t is_lexical : 1; /* global let/const definition */
    uint8_t is_const   : 1; /* const definition */
    int scope_level;    /* scope of definition */
    JSAtom var_name;  /* variable name */
} JSGlobalVar;

typedef struct SourceRangeSlot {
    uint32_t pc;
    uint32_t start;
    uint32_t end;
} SourceRangeSlot;

typedef struct RelocEntry {
    struct RelocEntry *next;
    uint32_t addr; /* address to patch */
    int size;   /* address size: 1, 2 or 4 bytes */
} RelocEntry;

typedef struct JumpSlot {
    int op;
    int size;
    int pos;
    int label;
} JumpSlot;

typedef struct LabelSlot {
    int ref_count;
    int pos;    /* phase 1 address, -1 means not resolved yet */
    int pos2;   /* phase 2 address, -1 means not resolved yet */
    int addr;   /* phase 3 address, -1 means not resolved yet */
    RelocEntry *first_reloc;
} LabelSlot;

typedef struct SourceLocSlot {
    uint32_t pc;
    int line_num;
    int col_num;
} SourceLocSlot;

typedef enum JSParseFunctionEnum {
    JS_PARSE_FUNC_STATEMENT,
    JS_PARSE_FUNC_VAR,
    JS_PARSE_FUNC_EXPR,
    JS_PARSE_FUNC_ARROW,
    JS_PARSE_FUNC_GETTER,
    JS_PARSE_FUNC_SETTER,
    JS_PARSE_FUNC_METHOD,
    JS_PARSE_FUNC_CLASS_STATIC_INIT,
    JS_PARSE_FUNC_CLASS_CONSTRUCTOR,
    JS_PARSE_FUNC_DERIVED_CLASS_CONSTRUCTOR,
} JSParseFunctionEnum;

typedef enum JSParseExportEnum {
    JS_PARSE_EXPORT_NONE,
    JS_PARSE_EXPORT_NAMED,
    JS_PARSE_EXPORT_DEFAULT,
} JSParseExportEnum;

/// What the source says and stack code forgets. The parser writes marks as `OP_mark` between two instructions, resolve_variables()
/// moves them into `marks` of the function and adds the first five. So the code that resolve_labels() reads has none: it guesses the
/// width of a jump from distances in it. Paired marks of code that is never reached still arrive so what begins also ends, one
/// inside of the other; JS_MARK_CALL is omitted when dead-code removal drops its call instruction.
///
/// Only the generator of registers reads them, so without LOKMA_REGISTERS none is written.
///
/// The operand holds the mark in its low 8 bits (js_source_mark) and a value above them (js_source_mark_value).
typedef enum JSMark {
    /// From here on a scope is open. The value of these five is its number in `scopes`.
    JS_MARK_SCOPE_ENTER,
    /// The end of the block: the scope is closed and not entered again below.
    JS_MARK_SCOPE_LEAVE,
    /// A `break` or `continue` jumps out of the scope. The text behind the jump is still inside of it.
    JS_MARK_SCOPE_LEAVE_JUMP,
    /// A new turn of `for (let …;;)`: new variables with the values of the old ones, in the same scope. Also before the first turn.
    JS_MARK_SCOPE_COPY,
    /// A new turn of `for … in` or `for … of`: new variables without a value, in the same scope. The first one ends what the
    /// expression behind `in` or `of` sees.
    JS_MARK_SCOPE_FRESH,

    /// A loop. The value is a JSLoopKind. Behind it in this order, a section reaches to the next mark of the same loop:
    ///
    ///     while      TEST, TEST_END, BODY, END
    ///     do         BODY, TEST, TEST_END, END
    ///     for        [TEST, TEST_END,] [STEP,] BODY, [STEP,] END. The step stands in front of the body if there is no test
    ///     for in/of  the expression, TARGET, BODY, STEP, CLOSE, END
    ///
    /// `for` has its first expression in front of this mark.
    JS_MARK_LOOP,
    JS_MARK_LOOP_TEST,
    /// Behind the jump that ends the test.
    JS_MARK_LOOP_TEST_END,
    JS_MARK_LOOP_BODY,
    /// The third expression of `for`, the next value of `for … in` and `for … of`.
    JS_MARK_LOOP_STEP,
    /// The value lies on the stack and goes into the variable, the target or the pattern.
    JS_MARK_LOOP_TARGET,
    /// Where `break` and the last turn meet: drops the undefined value, then closes the iterator.
    JS_MARK_LOOP_CLOSE,
    /// Behind the label of `break`, in front of the end of the scope.
    JS_MARK_LOOP_END,

    /// The value of the `switch` lies on the stack and its scope is open.
    JS_MARK_SWITCH,
    /// In front of the `dup` of a `case`, up to its jump.
    JS_MARK_SWITCH_CASE,
    /// The statements of the last `case`. Cases with nothing between them have one clause together.
    JS_MARK_SWITCH_CLAUSE,
    /// The statements of `default`.
    JS_MARK_SWITCH_DEFAULT,
    /// Behind the `drop` of the value, in front of the end of the scope.
    JS_MARK_SWITCH_END,

    /// A template with a substitution, without a tag. Its first text lies on the stack, also an empty one.
    JS_MARK_TEMPLATE,
    /// The next text or value of the template is computed: the `add` behind it, for a value with `to_propkey` in front, is the template's.
    JS_MARK_TEMPLATE_JOIN,
    JS_MARK_TEMPLATE_END,

    /// `try`. The value is a sum of JSTryParts.
    JS_MARK_TRY,
    /// In front of the label where the thrown value goes to `catch`.
    JS_MARK_TRY_CATCH,
    /// Runs `finally` for an error that nobody caught and throws it again.
    JS_MARK_TRY_RETHROW,
    /// The part that `gosub` calls, nothing but `ret` without a `finally`.
    JS_MARK_TRY_FINALLY,
    JS_MARK_TRY_END,

    /// The callee of a call lies on the stack, what is pushed from here on are the arguments; `super()` pushes its callee first,
    /// `new` and `super()` push new.target. The value is a JSMarkedCall. The call ends with its own instruction.
    JS_MARK_CALL,

    /// A pattern. The value is a JSPatternKind.
    JS_MARK_PATTERN,
    /// The initializer stands behind its pattern. The next `goto` or `if_true` jumps to it.
    JS_MARK_PATTERN_INITIALIZER_BEHIND,
    /// In front of the label of that initializer, up to the `goto` back.
    JS_MARK_PATTERN_INITIALIZER,
    JS_MARK_PATTERN_END,

    JS_MARK_COUNT,
} JSMark;

typedef enum JSLoopKind { JS_LOOP_WHILE, JS_LOOP_DO, JS_LOOP_FOR, JS_LOOP_FOR_IN, JS_LOOP_FOR_OF, JS_LOOP_FOR_AWAIT } JSLoopKind;
typedef enum JSTryParts { JS_TRY_HAS_CATCH = 1, JS_TRY_HAS_FINALLY = 2, JS_TRY_IS_USING = 4 } JSTryParts;
typedef enum JSPatternKind { JS_PATTERN_OBJECT, JS_PATTERN_ARRAY } JSPatternKind;
/// The number of arguments in front of the first `...`, and whether there is one. A template with a tag counts its object.
typedef enum JSMarkedCall { JS_CALL_ARGUMENTS = 0xffff, JS_CALL_HAS_SPREAD = 0x10000 } JSMarkedCall;

static inline JSMark js_source_mark(uint32_t operand)
{
    return operand & 0xff;
}

static inline uint32_t js_source_mark_value(uint32_t operand)
{
    return operand >> 8;
}

#ifdef LOKMA_REGISTERS
enum { JS_KEEPS_MARKS = true };
#else
enum { JS_KEEPS_MARKS = false };
#endif

enum { JS_MARK_CALL_END_INTERNAL = 0xff };

typedef struct MarkSlot {
    /// The instruction that the mark stands in front of, in the code that resolve_variables() has written, or the size of that code.
    uint32_t pos;
    uint32_t operand;
} MarkSlot;

typedef struct JSFunctionDef {
    JSContext *ctx;
    struct JSFunctionDef *parent;
    int parent_cpool_idx; /* index in the constant pool of the parent
                             or -1 if none */
    int parent_scope_level; /* scope level in parent at point of definition */
    struct list_head child_list; /* list of JSFunctionDef.link */
    struct list_head link;

    int eval_type; /* only valid if is_eval = true */
    /// How many values of object literals wait on the stack where the parser stands, see js_field_can_wait().
    int waiting_fields;

    bool is_eval : 1; /* true if eval code */
    bool is_global_var : 1; /* true if variables are not defined locally:
                           eval global, eval module or non strict eval */
    bool is_func_expr : 1; /* true if function expression */
    bool has_home_object : 1; /* true if the home object is available */
    bool has_prototype : 1; /* true if a prototype field is necessary */
    bool has_simple_parameter_list : 1;
    bool has_parameter_expressions : 1; /* if true, an argument scope is created */
    bool has_use_strict : 1; /* to reject directive in special cases */
    bool has_eval_call : 1; /* true if the function contains a call to eval() */
    bool has_arguments_binding : 1; /* true if the 'arguments' binding is
                                   available in the function */
    bool has_this_binding : 1; /* true if the 'this' and new.target binding are
                              available in the function */
    bool new_target_allowed : 1; /* true if the 'new.target' does not
                                throw a syntax error */
    bool super_call_allowed : 1; /* true if super() is allowed */
    bool super_allowed : 1; /* true if super. or super[] is allowed */
    bool arguments_allowed : 1; /* true if the 'arguments' identifier is allowed */
    bool is_derived_class_constructor : 1;
    bool in_function_body : 1;
    bool backtrace_barrier : 1;
    bool need_home_object : 1;
    bool use_short_opcodes : 1; /* true if short opcodes are used in byte_code */
    bool has_await : 1; /* true if await is used (used in module eval) */
    // set when a variable, argument or closure variable could not be
    // added (limit reached or out of memory). The exception is pending.
    // Most callers in the variable resolver cannot report a failure, so
    // js_create_function() checks this instead.
    bool has_compile_error : 1;
    /// Whether it has a `try`: only then it goes on after an error or a `return` has left a scope without closing it.
    bool has_try : 1;

    JSFunctionKindEnum func_kind : 8;
    JSParseFunctionEnum func_type : 7;
    uint8_t is_strict_mode : 1;
    JSAtom func_name; /* JS_ATOM_NULL if no name */

    JSVarDef *vars;
    uint32_t *vars_htab; // indexes into vars[]
    int var_size; /* allocated size for vars[] */
    int var_count;
    JSVarDef *args;
    int arg_size; /* allocated size for args[] */
    int arg_count; /* number of arguments */
    int defined_arg_count;
    int var_ref_count; /* number of local/arg variable references */
    int var_object_idx; /* -1 if none */
    int arg_var_object_idx; /* -1 if none (var object for the argument scope) */
    int arguments_var_idx; /* -1 if none */
    /// Variables that the parameter list has defined.
    int parameter_var_count;
    int arguments_arg_idx; /* argument variable definition in argument scope,
                              -1 if none */
    int func_var_idx; /* variable containing the current function (-1
                         if none, only used if is_func_expr is true) */
    int eval_ret_idx; /* variable containing the return value of the eval, -1 if none */
    int counter_constant;
    bool has_completion_value;
    int this_var_idx; /* variable containg the 'this' value, -1 if none */
    int new_target_var_idx; /* variable containg the 'new.target' value, -1 if none */
    int this_active_func_var_idx; /* variable containg the 'this.active_func' value, -1 if none */
    int home_object_var_idx;

    int scope_level;    /* index into fd->scopes if the current lexical scope */
    int scope_first;    /* index into vd->vars of first lexically scoped variable */
    int scope_size;     /* allocated size of fd->scopes array */
    int scope_count;    /* number of entries used in the fd->scopes array */
    JSVarScope *scopes;
    JSVarScope def_scope_array[4];
    int body_scope; /* scope of the body of the function or eval */

    int global_var_count;
    int global_var_size;
    JSGlobalVar *global_vars;

    DynBuf byte_code;
    int last_opcode_pos; /* -1 if no last opcode */
    JSSourceLoc last_source_loc;

    LabelSlot *label_slots;
    int label_size; /* allocated size for label_slots[] */
    int label_count;
    BlockEnv *top_break; /* break/continue label stack */

    /* constant pool (strings, functions, numbers) */
    JSValue *cpool;
    int cpool_count;
    int cpool_size;

    /* list of variables in the closure */
    int closure_var_count;
    int closure_var_size;
    JSClosureVar *closure_var;

    JumpSlot *jump_slots;
    int jump_size;
    int jump_count;

    /// Sorted by position, filled by resolve_variables().
    MarkSlot *marks;
    int mark_count;
    /// Counted by the parser: as many as there can be.
    int mark_size;

    SourceLocSlot *source_loc_slots;
    int source_loc_size;
    int source_loc_count;
    int line_number_last;
    int line_number_last_pc;
    int col_number_last;
    SourceRangeSlot *source_range_slots;
    int source_range_size;
    int source_range_count;

    /* pc2line table */
    JSAtom filename;
    int line_num;
    int col_num;
    DynBuf pc2line;
    int pc2line_len;

    JSSourceText *text;
    const char *source;  /* raw source, utf-8 encoded */
    int source_len;

    JSModuleDef *module; /* != NULL when parsing a module */
} JSFunctionDef;

typedef struct JSToken {
    int val;
    int line_num;   /* line number of token start */
    int col_num;    /* column number of token start */
    const uint8_t *ptr;
    const uint8_t *line_start; /* first character of the line of token start */
    union {
        struct {
            JSValue str;
            int sep;
        } str;
        struct {
            JSValue val;
        } num;
        struct {
            JSAtom atom;
            bool has_escape;
            bool is_reserved;
        } ident;
        struct {
            JSValue body;
            JSValue flags;
        } regexp;
    } u;
} JSToken;

typedef struct JSParseState {
    JSContext *ctx;
    int last_line_num;  /* line number of last token */
    int last_col_num;   /* column number of last token */
    int last_token_val;
    int line_num;       /* line number of current offset */
    int col_num;        /* column number of current offset */
    const char *filename;
    JSToken token;
    bool got_lf; /* true if got line feed before the current token */
    const uint8_t *last_ptr;
    const uint8_t *buf_start;
    const uint8_t *buf_ptr;
    const uint8_t *buf_end;
    const uint8_t *line_start; /* first character of the current line */
    const uint8_t *eol;  // most recently seen end-of-line character
    const uint8_t *mark; // first token character, invariant: eol < mark
    const uint8_t *col_line;
    const uint8_t *col_ptr;
    int col_surplus;
    const uint8_t *new_ptr;
    const uint8_t *assign_ptr;
    JSSourceLoc binary_loc;

    /* current function code */
    JSFunctionDef *cur_func;
    bool is_module; /* parsing a module */
    bool columns_at_callee_end;
    bool keeps_completion;
    bool allow_html_comments;
    /// JSON from a string of 16-bit characters: a longer value keeps that width.
    bool keeps_wide;
    JSCountedScript *counted;
    int counted_index, counted_function;
    bool counting_failed;
    bool left;
    const uint8_t *chain_start;
    /// Behind the `=` of the last comment `//# sourceURL=` that the parser has read, or NULL.
    const uint8_t *source_url;
    /// Behind this place in the source the host is asked also in the middle of a token (js_parse_goes_on).
    uintptr_t asks_at;
} JSParseState;

typedef struct JSOpCode {
#ifdef ENABLE_DUMPS // JS_DUMP_BYTECODE_*
    const char *name;
#endif
    uint8_t size; /* in bytes */
    /* the opcodes remove n_pop items from the top of the stack, then
       pushes n_push items */
    uint8_t n_pop;
    uint8_t n_push;
    uint8_t fmt;
} JSOpCode;

static const JSOpCode opcode_info[OP_COUNT + (OP_TEMP_END - OP_TEMP_START)] = {
#define FMT(f)
#ifdef ENABLE_DUMPS // JS_DUMP_BYTECODE_*
#define DEF(id, size, n_pop, n_push, f) { #id, size, n_pop, n_push, OP_FMT_ ## f },
#else
#define DEF(id, size, n_pop, n_push, f) { size, n_pop, n_push, OP_FMT_ ## f },
#endif
#include "../quickjs-opcode.h"
#undef DEF
#undef FMT
};

/* After the final compilation pass, short opcodes are used. Their
   opcodes overlap with the temporary opcodes which cannot appear in
   the final bytecode. Their description is after the temporary
   opcodes in opcode_info[]. */
#define short_opcode_info(op)           \
    opcode_info[(op) >= OP_TEMP_START ? \
                (op) + (OP_TEMP_END - OP_TEMP_START) : (op)]

static JSValue js_throw_type_error_text(JSContext *ctx, DynBuf *message)
{
    JSRuntime *rt = ctx->rt;
    JSStackFrame *sf = rt->current_stack_frame;
    bool add_backtrace;
    JSValue obj;

    if (dbuf_error(message) || js_is_stopped(ctx)) {
        dbuf_free(message);
        return js_is_stopped(ctx) ? JS_EXCEPTION : JS_ThrowOutOfMemory(ctx);
    }
    add_backtrace = !rt->in_out_of_memory &&
        (!sf || (JS_GetFunctionBytecode(sf->cur_func) == NULL));
    obj = js_make_error_len(ctx, JS_TYPE_ERROR, add_backtrace,
                            (const char *)message->buf, message->size);
    dbuf_free(message);
    if (unlikely(JS_IsException(obj)))
        return JS_HasException(ctx) ? JS_EXCEPTION : JS_Throw(ctx, JS_NULL);
    return JS_Throw(ctx, obj);
}

/// The instruction that an error comes from, and the text of its expression when the function has one.
typedef struct JSThrowSite {
    JSCode *b;
    uint32_t pc;
    int op;
    bool in_function;
    const char *text;
    int text_len;
} JSThrowSite;

static bool js_find_source_range(JSCode *b, uint32_t pc,
                                 JSThrowSite *site)
{
    const uint8_t *p, *p_end;
    uint32_t entry_pc, start, len, val, found_pc, found_start, found_len;
    int32_t diff;
    int ret;
    size_t whole_len;
    int ranges_len;
    const char *whole = js_code_whole_text(b, &whole_len);
    p = js_listing_ranges(b, &ranges_len);

    if (!whole || !ranges_len)
        return false;
    p_end = p + ranges_len;
    entry_pc = 0;
    start = js_code_text(b) ? js_code_text(b) - whole : 0;
    found_pc = found_start = found_len = 0;
    while (p < p_end) {
        ret = get_leb128(&val, p, p_end);
        if (ret < 0)
            return false;
        p += ret;
        entry_pc += val;
        ret = get_sleb128(&diff, p, p_end);
        if (ret < 0)
            return false;
        p += ret;
        start += diff;
        ret = get_leb128(&len, p, p_end);
        if (ret < 0)
            return false;
        p += ret;
        if (entry_pc > pc)
            break;
        found_pc = entry_pc;
        found_start = start;
        found_len = len;
    }
    if (!found_len || found_pc >= js_listing_length(b) ||
        pc >= found_pc + short_opcode_info(js_listing_bytes(b)[found_pc]).size ||
        found_start > whole_len || found_len > whole_len - found_start)
        return false;
    site->pc = found_pc;
    site->text = whole + found_start;
    site->text_len = found_len;
    return true;
}

static bool js_find_throw_site(JSContext *ctx, JSThrowSite *site)
{
    JSCode *b;
    uint32_t pc, pos, size;

    memset(site, 0, sizeof(*site));
    JSWalk walk = js_walk_begin(ctx->rt);
    for (; walk.frame && !walk.code; js_walk_next(&walk))
        site->in_function = true;
    b = walk.code;
    if (!b || !walk.pc)
        return false;
    pc = js_walk_position(&walk);
    if (pc >= js_listing_length(b))
        return false;
    site->b = b;
    if (!js_find_source_range(b, pc, site)) {
        for (pos = 0; pos < js_listing_length(b); pos += size) {
            size = short_opcode_info(js_listing_bytes(b)[pos]).size;
            if (pc < pos + size)
                break;
        }
        site->pc = pos;
    }
    site->op = js_listing_bytes(b)[site->pc];
    return true;
}

static bool js_op_is_call(int op)
{
    switch(op) {
    case OP_call:
    case OP_tail_call:
    case OP_call_method:
    case OP_tail_call_method:
    case OP_call0:
    case OP_call1:
    case OP_call2:
    case OP_call3:
    case OP_apply:
    case OP_eval:
    case OP_apply_eval:
        return true;
    default:
        return false;
    }
}

enum { JS_OPERAND_WINDOW = 64 };

/// The instructions before the one that threw, to name an operand of a function that has no text.
typedef struct JSOperandReader {
    JSContext *ctx;
    JSCode *b;
    DynBuf *out;
    int count;
    uint32_t pc[JS_OPERAND_WINDOW];
    bool is_target[JS_OPERAND_WINDOW];
} JSOperandReader;

/// The offset of the operand of an instruction that holds a jump, 0 when there is none.
static int js_jump_operand(const uint8_t *pc, int *diff)
{
    switch(short_opcode_info(*pc).fmt) {
    case OP_FMT_label:
    case OP_FMT_label_u16:
        *diff = get_i32(pc + 1);
        return 1;
    case OP_FMT_label8:
        *diff = get_i8(pc + 1);
        return 1;
    case OP_FMT_label16:
        *diff = get_i16(pc + 1);
        return 1;
    case OP_FMT_atom_label_u8:
    case OP_FMT_atom_label_u16:
        *diff = get_i32(pc + 5);
        return 5;
    default:
        return 0;
    }
}

static void js_start_operand_reader(JSContext *ctx, JSOperandReader *r,
                                    const JSThrowSite *site, DynBuf *out)
{
    const uint8_t *code = js_listing_bytes(site->b);
    uint32_t pos = 0, target;
    int skip = 0, i = 0, diff, operand;

    r->ctx = ctx;
    r->b = site->b;
    r->out = out;
    r->count = 0;
    while (pos <= site->pc) {
        r->pc[i++ % JS_OPERAND_WINDOW] = pos;
        pos += short_opcode_info(js_listing_bytes(site->b)[pos]).size;
    }
    r->count = min_int(i, JS_OPERAND_WINDOW);
    if (i > JS_OPERAND_WINDOW) {
        uint32_t copy[JS_OPERAND_WINDOW];
        skip = i % JS_OPERAND_WINDOW;
        memcpy(copy, r->pc, sizeof(copy));
        for (i = 0; i < JS_OPERAND_WINDOW; i++)
            r->pc[i] = copy[(i + skip) % JS_OPERAND_WINDOW];
    }
    memset(r->is_target, 0, sizeof(r->is_target));
    for (pos = 0; pos <= site->pc; pos += short_opcode_info(code[pos]).size) {
        operand = js_jump_operand(code + pos, &diff);
        if (!operand)
            continue;
        target = pos + operand + diff;
        for (i = r->count - 1; i >= 0 && r->pc[i] >= target; i--) {
            if (r->pc[i] == target)
                r->is_target[i] = true;
        }
    }
}

static int js_op_pop_count(const uint8_t *pc)
{
    const JSOpCode *oi = &short_opcode_info(*pc);

    switch(oi->fmt) {
    case OP_FMT_npop:
    case OP_FMT_npop_u16:
        return oi->n_pop + get_u16(pc + 1);
    case OP_FMT_npopx:
        return oi->n_pop + *pc - OP_call0;
    default:
        return oi->n_pop;
    }
}

/// Finds the instruction before `at` that pushed the value `depth` below the top. Gives up where paths part or meet.
static int js_find_operand(const JSOperandReader *r, int at, int depth,
                           int *slot)
{
    int diff;

    while (!r->is_target[at] && --at >= 0) {
        const uint8_t *pc = js_listing_bytes(r->b) + r->pc[at];
        const JSOpCode *oi = &short_opcode_info(*pc);
        if (js_jump_operand(pc, &diff))
            return -1;
        if (depth < oi->n_push) {
            *slot = depth;
            return at;
        }
        depth += js_op_pop_count(pc) - oi->n_push;
    }
    return -1;
}

static bool js_put_atom_name(JSOperandReader *r, JSAtom atom)
{
    char buf[ATOM_GET_STR_BUF_SIZE];

    if (atom == JS_ATOM_NULL)
        return false;
    dbuf_putstr(r->out, JS_AtomGetStr(r->ctx, buf, sizeof(buf), atom));
    return true;
}

static void js_put_property_name(JSOperandReader *r, JSAtom atom)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    const char *name;
    int i;

    name = JS_AtomGetStr(r->ctx, buf, sizeof(buf), atom);
    if (__JS_AtomIsTaggedInt(atom) || JS_AtomGetKind(r->ctx, atom) != JS_ATOM_KIND_STRING) {
        dbuf_printf(r->out, "[%s]", name);
        return;
    }
    for (i = 0; name[i]; i++) {
        uint8_t c = name[i];
        if (c < 0x80 && !(i ? lre_is_id_continue_byte(c) : lre_is_id_start_byte(c)))
            break;
    }
    dbuf_printf(r->out, i && !name[i] ? ".%s" : "['%s']", name);
}

static bool js_put_operand(JSOperandReader *r, int at, int depth);

static void js_put_any_operand(JSOperandReader *r, int at, int depth)
{
    size_t size = r->out->size;

    if (!js_put_operand(r, at, depth)) {
        r->out->size = size;
        dbuf_putstr(r->out, "(...)");
    }
}

/// Writes the expression that pushed a value, as far as the instructions tell it: names, properties and calls.
static bool js_put_operand(JSOperandReader *r, int at, int depth)
{
    JSCode *b = r->b;
    const uint8_t *pc;
    int op, slot, idx;

    at = js_find_operand(r, at, depth, &slot);
    if (at < 0)
        return false;
    pc = js_listing_bytes(b) + r->pc[at];
    op = *pc;
    switch(op) {
    case OP_get_loc:
    case OP_get_loc_check:
        idx = get_u16(pc + 1);
    local:
        return js_put_atom_name(r, js_listing_variables(b)[js_code_argument_count(b) + idx].var_name);
    case OP_get_loc8:
        idx = pc[1];
        goto local;
    case OP_get_loc0:
    case OP_get_loc1:
    case OP_get_loc2:
    case OP_get_loc3:
        idx = op - OP_get_loc0;
        goto local;
    case OP_get_loc0_loc1:
        idx = slot == 0;
        goto local;
    case OP_get_arg:
        idx = get_u16(pc + 1);
    arg:
        return js_put_atom_name(r, js_listing_variables(b)[idx].var_name);
    case OP_get_arg0:
    case OP_get_arg1:
    case OP_get_arg2:
    case OP_get_arg3:
        idx = op - OP_get_arg0;
        goto arg;
    case OP_get_var_ref:
    case OP_get_var_ref_check:
        idx = get_u16(pc + 1);
    var_ref:
        return js_put_atom_name(r, js_listing_captured(b, idx)->var_name);
    case OP_get_var_ref0:
    case OP_get_var_ref1:
    case OP_get_var_ref2:
    case OP_get_var_ref3:
        idx = op - OP_get_var_ref0;
        goto var_ref;
    case OP_get_var:
    case OP_get_var_undef:
        return js_put_atom_name(r, get_u32(pc + 1));
    case OP_push_this:
        dbuf_putstr(r->out, "this");
        return true;
    case OP_undefined:
        dbuf_putstr(r->out, "undefined");
        return true;
    case OP_null:
        dbuf_putstr(r->out, "null");
        return true;
    case OP_push_true:
        dbuf_putstr(r->out, "true");
        return true;
    case OP_push_false:
        dbuf_putstr(r->out, "false");
        return true;
    case OP_push_minus1:
    case OP_push_0:
    case OP_push_1:
    case OP_push_2:
    case OP_push_3:
    case OP_push_4:
    case OP_push_5:
    case OP_push_6:
    case OP_push_7:
        dbuf_printf(r->out, "%d", op - OP_push_0);
        return true;
    case OP_push_i8:
        dbuf_printf(r->out, "%d", get_i8(pc + 1));
        return true;
    case OP_push_i16:
        dbuf_printf(r->out, "%d", get_i16(pc + 1));
        return true;
    case OP_push_i32:
        dbuf_printf(r->out, "%d", get_i32(pc + 1));
        return true;
    case OP_push_atom_value:
        dbuf_putc(r->out, '\'');
        js_put_atom_name(r, get_u32(pc + 1));
        dbuf_putc(r->out, '\'');
        return true;
    case OP_dup:
        return js_put_operand(r, at, 0);
    case OP_swap:
        return js_put_operand(r, at, 1 - slot);
    case OP_perm3:
        return js_put_operand(r, at, slot ? 3 - slot : 0);
    case OP_get_private_field:
        js_put_any_operand(r, at, 1);
        dbuf_putc(r->out, '.');
        js_put_any_operand(r, at, 0);
        return true;
    case OP_get_field2:
        if (slot == 1)
            return js_put_operand(r, at, 0);
    case OP_get_field:
        js_put_any_operand(r, at, 0);
        js_put_property_name(r, get_u32(pc + 1));
        return true;
    case OP_get_length:
        js_put_any_operand(r, at, 0);
        dbuf_putstr(r->out, ".length");
        return true;
    case OP_get_array_el2:
        if (slot == 1)
            return js_put_operand(r, at, 1);
    case OP_get_array_el:
        js_put_any_operand(r, at, 1);
        dbuf_putc(r->out, '[');
        js_put_any_operand(r, at, 0);
        dbuf_putc(r->out, ']');
        return true;
    case OP_call:
    case OP_call0:
    case OP_call1:
    case OP_call2:
    case OP_call3:
    case OP_call_method:
        idx = js_op_pop_count(pc) - 1 - (op == OP_call_method);
        js_put_any_operand(r, at, idx);
        dbuf_putstr(r->out, idx ? "(...)" : "()");
        return true;
    case OP_call_constructor:
        idx = js_op_pop_count(pc) - 2;
        dbuf_putstr(r->out, "new ");
        js_put_any_operand(r, at, idx + 1);
        dbuf_putstr(r->out, idx ? "(...)" : "()");
        return true;
    default:
        return false;
    }
}

/// The arguments of a call whose text is not there, if each is a name or a short constant, else `(...)`.
static void js_put_call_arguments(JSOperandReader *r, int at, int count)
{
    size_t size = r->out->size;
    int i, pos, slot;

    dbuf_putc(r->out, '(');
    for (i = 0; i < count; i++) {
        int depth = count - 1 - i;
        pos = js_find_operand(r, at, depth, &slot);
        if (pos < 0)
            goto fail;
        switch (js_listing_bytes(r->b)[r->pc[pos]]) {
        case OP_get_loc: case OP_get_loc_check: case OP_get_loc8:
        case OP_get_loc0: case OP_get_loc1: case OP_get_loc2: case OP_get_loc3: case OP_get_loc0_loc1:
        case OP_get_arg: case OP_get_arg0: case OP_get_arg1: case OP_get_arg2: case OP_get_arg3:
        case OP_get_var_ref: case OP_get_var_ref_check:
        case OP_get_var_ref0: case OP_get_var_ref1: case OP_get_var_ref2: case OP_get_var_ref3:
        case OP_get_var: case OP_undefined: case OP_null: case OP_push_true: case OP_push_false:
            break;
        default:
            goto fail;
        }
        if (i)
            dbuf_putstr(r->out, ", ");
        if (!js_put_operand(r, at, depth))
            goto fail;
    }
    dbuf_putc(r->out, ')');
    return;
 fail:
    r->out->size = size;
    dbuf_putstr(r->out, "(...)");
}

/// Writes the expression of a site: its text, or what the instructions tell when the function has none.
static bool js_put_site_text(JSContext *ctx, const JSThrowSite *site,
                             DynBuf *out)
{
    JSOperandReader reader;
    const uint8_t *pc;
    size_t size = out->size;
    int at, count;

    if (!site->b)
        return false;
    if (site->text) {
        dbuf_put(out, site->text, site->text_len);
        return true;
    }
    js_start_operand_reader(ctx, &reader, site, out);
    pc = js_listing_bytes(site->b) + site->pc;
    at = reader.count - 1;
    switch(site->op) {
    case OP_call:
    case OP_tail_call:
    case OP_call0:
    case OP_call1:
    case OP_call2:
    case OP_call3:
    case OP_call_method:
    case OP_tail_call_method:
        count = js_op_pop_count(pc) - 1 -
            (site->op == OP_call_method || site->op == OP_tail_call_method);
        if (!js_put_operand(&reader, at, count))
            break;
        js_put_call_arguments(&reader, at, count);
        return true;
    case OP_call_constructor:
        count = js_op_pop_count(pc) - 2;
        dbuf_putstr(out, "new ");
        if (!js_put_operand(&reader, at, count + 1))
            break;
        dbuf_putstr(out, count ? "(...)" : "()");
        return true;
    case OP_apply:
        if (pc[1] & 1)
            dbuf_putstr(out, "new ");
        if (!js_put_operand(&reader, at, 2))
            break;
        dbuf_putstr(out, "(...)");
        return true;
    case OP_get_private_field:
    case OP_check_brand:
        js_put_any_operand(&reader, at, 1);
        dbuf_putc(out, '.');
        js_put_any_operand(&reader, at, 0);
        return true;
    case OP_put_private_field:
        js_put_any_operand(&reader, at, 2);
        dbuf_putc(out, '.');
        js_put_any_operand(&reader, at, 0);
        dbuf_putstr(out, " = ...");
        return true;
    case OP_get_field:
    case OP_get_field2:
        js_put_any_operand(&reader, at, 0);
        js_put_property_name(&reader, get_u32(pc + 1));
        return true;
    case OP_get_length:
        js_put_any_operand(&reader, at, 0);
        dbuf_putstr(out, ".length");
        return true;
    case OP_put_field:
        js_put_any_operand(&reader, at, 1);
        js_put_property_name(&reader, get_u32(pc + 1));
        dbuf_putstr(out, " = ...");
        return true;
    case OP_get_array_el:
    case OP_get_array_el2:
    case OP_to_propkey2:
        js_put_any_operand(&reader, at, 1);
        dbuf_putc(out, '[');
        js_put_any_operand(&reader, at, 0);
        dbuf_putc(out, ']');
        return true;
    case OP_put_array_el:
        js_put_any_operand(&reader, at, 2);
        dbuf_putc(out, '[');
        js_put_any_operand(&reader, at, 1);
        dbuf_putstr(out, "] = ...");
        return true;
    case OP_delete:
        dbuf_putstr(out, "delete ");
        js_put_any_operand(&reader, at, 1);
        dbuf_putc(out, '[');
        js_put_any_operand(&reader, at, 0);
        dbuf_putc(out, ']');
        return true;
    case OP_in:
    case OP_instanceof:
        js_put_any_operand(&reader, at, 1);
        dbuf_putstr(out, site->op == OP_in ? " in " : " instanceof ");
        js_put_any_operand(&reader, at, 0);
        return true;
    case OP_to_object:
    case OP_for_of_start:
    case OP_for_await_of_start:
        if (js_put_operand(&reader, at, 0))
            return true;
        break;
    default:
        break;
    }
    out->size = size;
    return false;
}

static bool js_put_constructor_name(JSContext *ctx, DynBuf *out, JSObject *p)
{
    JSProperty *pr;
    JSShapeProperty *prs;
    const char *name;

    prs = find_own_property(&pr, p, JS_ATOM_constructor);
    if (!prs || (prs->flags & JS_PROP_TMASK) != JS_PROP_NORMAL)
        return false;
    if (!JS_IsFunction(ctx, pr->u.value))
        return false;
    name = get_func_name(ctx, pr->u.value);
    if (!name || !*name || !strcmp(name, "Object")) {
        JS_FreeCString(ctx, name);
        return false;
    }
    dbuf_putstr(out, name);
    JS_FreeCString(ctx, name);
    return true;
}

/// Writes the name of the class of an object without running any code.
static void js_put_class_name(JSContext *ctx, DynBuf *out, JSObject *p)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    JSObject *p1;
    JSProperty *pr;
    JSShapeProperty *prs;
    const char *name;

    if (js_class_of(p) == JS_CLASS_PROXY) {
        dbuf_putstr(out, "ProxyObject");
        return;
    }
    for (p1 = p; p1 && js_class_of(p1) != JS_CLASS_PROXY; p1 = p1->shape->proto) {
        if (find_own_property(&pr, p1, JS_ATOM_constructor)) {
            if (js_put_constructor_name(ctx, out, p1))
                return;
            break;
        }
    }
    for (p1 = p; p1 && js_class_of(p1) != JS_CLASS_PROXY; p1 = p1->shape->proto) {
        prs = find_own_property(&pr, p1, JS_ATOM_Symbol_toStringTag);
        if (!prs)
            continue;
        if ((prs->flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT) {
            if (JS_AutoInitProperty(ctx, p1, JS_ATOM_Symbol_toStringTag, pr, prs)) {
                if (!js_is_stopped(ctx))
                    JS_FreeValue(ctx, JS_GetException(ctx));
                dbuf_set_error(out);
                break;
            }
            prs = find_own_property(&pr, p1, JS_ATOM_Symbol_toStringTag);
        }
        if (!prs || (prs->flags & JS_PROP_TMASK) != JS_PROP_NORMAL ||
            !JS_IsString(pr->u.value))
            break;
        name = JS_ToCString(ctx, pr->u.value);
        if (!name) {
            if (!js_is_stopped(ctx))
                JS_FreeValue(ctx, JS_GetException(ctx));
            dbuf_set_error(out);
            break;
        }
        dbuf_putstr(out, name);
        JS_FreeCString(ctx, name);
        return;
    }
    dbuf_putstr(out, JS_AtomGetStr(ctx, buf, sizeof(buf),
                                   js_class_name(ctx->rt, js_class_of(p))));
}

/// A stop that comes meanwhile stays pending, and js_throw_type_error_text() leaves it at that.
static void js_put_value(JSContext *ctx, DynBuf *out, JSValueConst val)
{
    const char *str;
    size_t len;

    if (JS_IsObject(val)) {
        if (JS_IsFunction(ctx, val))
            dbuf_putstr(out, "function");
        else
            js_put_class_name(ctx, out, JS_VALUE_GET_OBJ(val));
        return;
    }
    if (JS_IsSymbol(val)) {
        char buf[ATOM_GET_STR_BUF_SIZE];
        dbuf_printf(out, "Symbol(%s)",
                    JS_AtomGetStr(ctx, buf, sizeof(buf), js_symbol_to_atom(ctx, val)));
        return;
    }
    str = JS_ToCStringLen(ctx, &len, val);
    if (!str) {
        if (js_is_stopped(ctx) || js_ran_out_of_memory(ctx))
            dbuf_set_error(out);
        if (js_is_stopped(ctx))
            return;
        JS_FreeValue(ctx, JS_GetException(ctx));
        return;
    }
    dbuf_printf(out, JS_IsString(val) ? "\"" : "");
    dbuf_put(out, str, len);
    dbuf_printf(out, JS_IsString(val) ? "\"" : "");
    JS_FreeCString(ctx, str);
}

static JSValue js_throw_not_an_object_text(JSContext *ctx, JSValueConst val,
                                           const char *text)
{
    DynBuf message;

    js_dbuf_init(ctx, &message);
    js_put_value(ctx, &message, val);
    dbuf_putstr(&message, text);
    return js_throw_type_error_text(ctx, &message);
}

/// The error of a value without a method `Symbol.iterator`.
static JSValue js_throw_not_iterable(JSContext *ctx, JSValueConst val)
{
    JSThrowSite site;

    js_find_throw_site(ctx, &site);
    if (site.b && !site.in_function && site.op == OP_append)
        return JS_ThrowTypeError(ctx, "Spread syntax requires ...iterable[Symbol.iterator] to be a function");
    if (site.b && site.in_function && site.op == OP_call_constructor)
        return JS_ThrowTypeError(ctx, "Type error");
    if (site.b && !site.in_function && site.op == OP_for_of_start &&
        js_listing_bytes(site.b)[site.pc + 1] == OP_drop)
        return JS_ThrowTypeErrorNotAFunction(ctx, JS_UNDEFINED);
    if (JS_IsObject(val))
        return JS_ThrowTypeError(ctx, "{} is not iterable");
    if (JS_IsBool(val))
        return JS_ThrowTypeError(ctx, "%s is not iterable",
                                 JS_VALUE_GET_BOOL(val) ? "true" : "false");
    if (JS_IsSymbol(val) || JS_IsBigInt(val))
        return JS_ThrowTypeError(ctx, "value is not iterable");
    return JS_ThrowTypeError(ctx, "number is not iterable");
}

static JSValue js_throw_evaluating_site(JSContext *ctx, DynBuf *message,
                                        const JSThrowSite *site)
{
    size_t size = message->size;

    dbuf_putstr(message, " (evaluating '");
    if (js_put_site_text(ctx, site, message))
        dbuf_putstr(message, "')");
    else
        message->size = size;
    return js_throw_type_error_text(ctx, message);
}

/// Throws a TypeError whose message ends with the expression that is evaluated.
static JSValue js_throw_evaluating(JSContext *ctx, const char *text)
{
    JSThrowSite site;
    DynBuf message;

    js_dbuf_init(ctx, &message);
    dbuf_putstr(&message, text);
    js_find_throw_site(ctx, &site);
    return js_throw_evaluating_site(ctx, &message, &site);
}

/// For `val[key] op= x`, `val[key]++` and the like where `val` is `undefined` or `null`. A symbol is never a key that
/// the source spells out, and JavaScriptCore names neither side of one that is made at run time.
static JSValue js_throw_no_member(JSContext *ctx, JSValueConst val,
                                  JSValueConst key)
{
    if (JS_VALUE_GET_TAG(key) == JS_TAG_SYMBOL)
        return JS_ThrowTypeError(ctx, "Cannot access property of undefined or null");
    return js_throw_not_an_object(ctx, val, JS_ATOM_NULL);
}

/// `prop` is the property that was asked for, or JS_ATOM_NULL.
static JSValue js_throw_not_an_object(JSContext *ctx, JSValueConst val,
                                      JSAtom prop)
{
    JSThrowSite site;
    JSOperandReader reader;
    DynBuf message;
    size_t size;

    js_dbuf_init(ctx, &message);
    js_put_value(ctx, &message, val);
    dbuf_putstr(&message, " is not an object");
    js_find_throw_site(ctx, &site);
    size = message.size;
    dbuf_putstr(&message, " (evaluating '");
    if (!js_put_site_text(ctx, &site, &message)) {
        if (prop == JS_ATOM_NULL) {
            message.size = size;
            return js_throw_type_error_text(ctx, &message);
        }
        reader.ctx = ctx;
        reader.out = &message;
        dbuf_putstr(&message, "(...)");
        js_put_property_name(&reader, prop);
    }
    dbuf_putstr(&message, "')");
    return js_throw_type_error_text(ctx, &message);
}

/// The length of `foo.bar` in `foo.bar(baz)`, 0 when the text is not a call.
static int js_callee_length(const char *text, int len)
{
    bool in_comment = false;
    int depth = 1, i = len - 1;

    if (len < 2 || text[i] != ')')
        return 0;
    i--;
    while (depth && i) {
        if (in_comment) {
            if (text[i] == '*' && text[i - 1] == '/') {
                in_comment = false;
                i--;
            }
        } else if (text[i] == '(') {
            depth--;
        } else if (text[i] == ')') {
            depth++;
        } else if (text[i] == '/' && text[i - 1] == '*') {
            in_comment = true;
            i--;
        }
        if (i)
            i--;
    }
    if (depth)
        return 0;
    if (i > 1 && text[i] == '.' && text[i - 1] == '?')
        i -= 2;
    return i + 1;
}

static JSValue JS_ThrowTypeErrorNotAFunction(JSContext *ctx, JSValueConst func)
{
    JSThrowSite site;
    DynBuf message, text;
    int len;

    js_dbuf_init(ctx, &message);
    if (js_find_throw_site(ctx, &site) && !site.in_function) {
        js_dbuf_init(ctx, &text);
        if (js_put_site_text(ctx, &site, &text) && !dbuf_error(&text)) {
            len = js_op_is_call(site.op) ?
                js_callee_length((char *)text.buf, text.size) : 0;
            if (len) {
                dbuf_put(&message, text.buf, len);
                dbuf_putstr(&message, " is not a function. (In '");
                dbuf_put(&message, text.buf, text.size);
                dbuf_putstr(&message, "', '");
                dbuf_put(&message, text.buf, len);
                dbuf_putstr(&message, "' is ");
                if (JS_IsSymbol(func)) {
                    dbuf_putstr(&message, "a Symbol");
                } else {
                    if (JS_IsObject(func))
                        dbuf_putstr(&message, "an instance of ");
                    js_put_value(ctx, &message, func);
                }
                dbuf_putc(&message, ')');
            } else {
                js_put_value(ctx, &message, func);
                dbuf_putstr(&message, " is not a function (near '...");
                dbuf_put(&message, text.buf, text.size);
                dbuf_putstr(&message, "...')");
            }
            dbuf_free(&text);
            return js_throw_type_error_text(ctx, &message);
        }
        if (dbuf_error(&text))
            dbuf_set_error(&message);
        dbuf_free(&text);
    }
    js_put_value(ctx, &message, func);
    dbuf_putstr(&message, " is not a function");
    return js_throw_type_error_text(ctx, &message);
}

/// The error of `in` and `instanceof`, which names the right side by its text: `x is not a function. (evaluating 'a instanceof x')`.
static JSValue js_throw_invalid_right_side(JSContext *ctx, JSValueConst val,
                                           const char *word, const char *text)
{
    JSThrowSite site;
    DynBuf message;
    size_t len = strlen(word), i, start = 0;
    int count = 0;

    js_dbuf_init(ctx, &message);
    js_find_throw_site(ctx, &site);
    if (site.text) {
        for (i = 0; i + len <= site.text_len; i++) {
            if (!memcmp(site.text + i, word, len)) {
                start = i + len;
                count++;
            }
        }
    }
    if (count == 1) {
        while (start < site.text_len && lre_is_space_byte(site.text[start]))
            start++;
        dbuf_put(&message, site.text + start, site.text_len - start);
    } else {
        js_put_value(ctx, &message, val);
        if (*text != '[')
            dbuf_putc(&message, ' ');
    }
    if (count == 1 && *text != '[')
        dbuf_putc(&message, ' ');
    dbuf_putstr(&message, text);
    return js_throw_evaluating_site(ctx, &message, &site);
}

/// The first property that a pattern `{ a, b }` reads, or JS_ATOM_NULL. `depth` follows the object on the stack: a target
/// such as `o.x` in `({ a: o.x } = value)` reads properties of other objects before.
static JSAtom js_first_destructured_property(const JSThrowSite *site)
{
    const uint8_t *code = js_listing_bytes(site->b);
    uint32_t pos = site->pc;
    int i, diff, pop_count, depth = 0;

    for (i = 0; i < 32; i++) {
        pos += short_opcode_info(code[pos]).size;
        if (pos >= js_listing_length(site->b) || js_jump_operand(code + pos, &diff))
            break;
        switch(code[pos]) {
        case OP_get_field:
        case OP_get_field2:
            if (depth == 0)
                return get_u32(code + pos + 1);
            break;
        case OP_get_length:
            if (depth == 0)
                return JS_ATOM_length;
            break;
        case OP_dup:
            if (depth == 0)
                continue;
            break;
        case OP_swap:
            if (depth < 2) {
                depth = 1 - depth;
                continue;
            }
            break;
        case OP_rot3l:
            if (depth < 3) {
                depth = (depth + 1) % 3;
                continue;
            }
            break;
        case OP_rot4l:
            if (depth < 4) {
                depth = (depth + 1) % 4;
                continue;
            }
            break;
        default:
            break;
        }
        pop_count = js_op_pop_count(code + pos);
        if (pop_count > depth)
            break;
        depth += short_opcode_info(code[pos]).n_push - pop_count;
    }
    return JS_ATOM_NULL;
}

static bool js_starts_destructuring(const JSThrowSite *site)
{
    return site->b && !site->in_function && site->op == OP_to_object && !site->text;
}

static JSValue js_throw_destructuring(JSContext *ctx, const JSThrowSite *site)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    JSAtom name = js_first_destructured_property(site);

    if (name == JS_ATOM_NULL)
        return JS_ThrowTypeError(ctx, "Cannot destructure null or undefined value");
    return JS_ThrowTypeError(ctx, "Cannot destructure property '%s' from null or undefined value",
                             JS_AtomGetStr(ctx, buf, sizeof(buf), name));
}

static JSValue JS_ThrowTypeErrorNotAConstructor(JSContext *ctx,
                                                JSValueConst func_obj)
{
    JSThrowSite site;
    DynBuf message;

    js_dbuf_init(ctx, &message);
    js_put_value(ctx, &message, func_obj);
    dbuf_putstr(&message, " is not a constructor");
    js_find_throw_site(ctx, &site);
    return js_throw_evaluating_site(ctx, &message, &site);
}

static JSValue js_throw_to_object(JSContext *ctx, JSValueConst val)
{
    JSThrowSite site;

    js_find_throw_site(ctx, &site);
    if (js_starts_destructuring(&site)) {
        const uint8_t *next = js_listing_bytes(site.b) + site.pc + 1;
        if (*next != OP_put_loc && *next != OP_put_loc8 &&
            !(*next >= OP_put_loc0 && *next <= OP_put_loc3))
            return js_throw_destructuring(ctx, &site);
    }
    return js_throw_not_an_object(ctx, val, JS_ATOM_NULL);
}

static void json_free_token(JSParseState *s, JSToken *token) {
    // Only free actual allocated values
    switch(token->val) {
    case TOK_NUMBER:
        JS_FreeValue(s->ctx, token->u.num.val);
        break;
    case TOK_STRING:
        JS_FreeValue(s->ctx, token->u.str.str);
        break;
    case TOK_IDENT:
        JS_FreeAtom(s->ctx, token->u.ident.atom);
        break;
    }
}

static void free_token(JSParseState *s, JSToken *token)
{
    switch(token->val) {
    case TOK_NUMBER:
        JS_FreeValue(s->ctx, token->u.num.val);
        break;
    case TOK_STRING:
    case TOK_TEMPLATE:
        JS_FreeValue(s->ctx, token->u.str.str);
        break;
    case TOK_REGEXP:
        JS_FreeValue(s->ctx, token->u.regexp.body);
        JS_FreeValue(s->ctx, token->u.regexp.flags);
        break;
    case TOK_IDENT:
    case TOK_PRIVATE_NAME:
        JS_FreeAtom(s->ctx, token->u.ident.atom);
        break;
    default:
        if (token->val >= TOK_FIRST_KEYWORD &&
            token->val <= TOK_LAST_KEYWORD) {
            JS_FreeAtom(s->ctx, token->u.ident.atom);
        }
        break;
    }
}

static void __attribute((unused)) dump_token(JSParseState *s,
                                             const JSToken *token)
{
    printf("%d:%d ", token->line_num, token->col_num);
    switch(token->val) {
    case TOK_NUMBER:
        {
            double d;
            JS_ToFloat64(s->ctx, &d, token->u.num.val);  /* no exception possible */
            printf("number: %.14g\n", d);
        }
        break;
    case TOK_IDENT:
    dump_atom:
        {
            char buf[ATOM_GET_STR_BUF_SIZE];
            printf("ident: '%s'\n",
                   JS_AtomGetStr(s->ctx, buf, sizeof(buf), token->u.ident.atom));
        }
        break;
    case TOK_STRING:
        {
            const char *str;
            /* XXX: quote the string */
            str = JS_ToCString(s->ctx, token->u.str.str);
            printf("string: '%s'\n", str);
            JS_FreeCString(s->ctx, str);
        }
        break;
    case TOK_TEMPLATE:
        {
            const char *str;
            str = JS_ToCString(s->ctx, token->u.str.str);
            printf("template: `%s`\n", str);
            JS_FreeCString(s->ctx, str);
        }
        break;
    case TOK_REGEXP:
        {
            const char *str, *str2;
            str = JS_ToCString(s->ctx, token->u.regexp.body);
            str2 = JS_ToCString(s->ctx, token->u.regexp.flags);
            printf("regexp: '%s' '%s'\n", str, str2);
            JS_FreeCString(s->ctx, str);
            JS_FreeCString(s->ctx, str2);
        }
        break;
    case TOK_EOF:
        printf("eof\n");
        break;
    default:
        if (s->token.val >= TOK_NULL && s->token.val <= TOK_LAST_KEYWORD) {
            goto dump_atom;
        } else if (s->token.val >= 256) {
            printf("token: %d\n", token->val);
        } else {
            printf("token: '%c'\n", token->val);
        }
        break;
    }
}

static int js_utf8_surplus(const uint8_t *p, const uint8_t *end)
{
    int surplus = 0;

    for (; p < end; p++)
        surplus += ((*p & 0xc0) == 0x80) - (*p >= 0xf0);
    return surplus;
}

static no_inline bool js_parse_asks(JSParseState *s, const uint8_t *p)
{
    s->asks_at = (uintptr_t)p + 0x10000;
    return js_count_work(s->ctx, js_steps_of_letters(0x10000)) == 0;
}

/// For the loops over the letters of one token, of spaces and of a comment, which can be as long as the source: false if the host wants a stop.
static inline bool js_parse_goes_on(JSParseState *s, const uint8_t *p)
{
    return likely((uintptr_t)p < s->asks_at) || js_parse_asks(s, p);
}

/// Whether the parser has to end without a result. There was no room for the code of the function that is being read: the rest of it would lie
/// where nobody looks for it. Or the host wants a stop: it is told once, so nobody would ask again, and what was misread behind it would run. No
/// token is read then, and no syntax error thrown.
static bool js_parse_must_end(JSParseState *s)
{
    if (unlikely(js_is_stopped(s->ctx)))
        return true;
    if (likely(!s->cur_func || !dbuf_error(&s->cur_func->byte_code)))
        return false;
    if (!JS_HasException(s->ctx))
        JS_ThrowOutOfMemory(s->ctx);
    return true;
}

int JS_PRINTF_FORMAT_ATTR(2, 3) js_parse_error(JSParseState *s, JS_PRINTF_FORMAT const char *fmt, ...)
{
    JSContext *ctx = s->ctx;
    va_list ap;
    int backtrace_flags;

    if (JS_HasException(ctx) || js_parse_must_end(s))
        return -1;
    va_start(ap, fmt);
    JS_ThrowError2(ctx, JS_SYNTAX_ERROR, false, fmt, ap);
    va_end(ap);
    backtrace_flags = 0;
    if (s->cur_func && s->cur_func->backtrace_barrier)
        backtrace_flags = JS_BACKTRACE_FLAG_SINGLE_LEVEL;
    // s->col_num isn't updated while scanning tokens
    int err_col_num = s->token.col_num;
    if (s->token.ptr && s->token.ptr >= s->token.line_start)
        err_col_num = (int)(s->token.ptr - s->token.line_start) + 1 -
                      js_utf8_surplus(s->token.line_start, s->token.ptr);
    build_backtrace(ctx, ctx->rt->current_exception, JS_UNDEFINED, s->filename,
                    s->token.line_num, err_col_num, backtrace_flags);
    return -1;
}

#ifndef QJS_DISABLE_PARSER

static __exception int next_token(JSParseState *s);

static bool token_is_ident(int tok);

/// Names the token that does not belong here, as Bun does. `more` follows it, unless the text is over.
static int js_parse_error_unexpected(JSParseState *s, const char *more)
{
    int len = s->buf_ptr - s->token.ptr;
    const char *text = (const char *)s->token.ptr;
    const char *kind;

    switch (s->token.val) {
    case TOK_EOF:
        return js_parse_error(s, "Unexpected end of script");
    case TOK_ERROR:
        return js_parse_error(s, "Invalid or unexpected token");
    case TOK_TEMPLATE:
        return js_parse_error(s, "Unexpected token '`'%s", more);
    case TOK_STRING:
        return js_parse_error(s, "Unexpected string literal %.*s%s", len, text, more);
    case TOK_NUMBER:
        kind = "number";
        break;
    case TOK_IDENT:
        kind = "identifier";
        break;
    default:
        kind = s->token.val >= TOK_FIRST_KEYWORD && token_is_ident(s->token.val) ? "keyword" : "token";
        break;
    }
    return js_parse_error(s, "Unexpected %s '%.*s'%s", kind, len, text, more);
}

static int js_parse_expect(JSParseState *s, int tok)
{
    if (s->token.val == tok)
        return next_token(s);
    return js_parse_error_unexpected(s, "");
}

/// `more` says what was expected, for a token that cannot begin another statement.
static int js_parse_expect_semi1(JSParseState *s, const char *more)
{
    if (s->token.val != ';') {
        /* automatic insertion of ';' */
        if (s->token.val == TOK_EOF || s->token.val == '}' || s->got_lf) {
            return 0;
        }
        return js_parse_error_unexpected(s, more);
    }
    return next_token(s);
}

static int js_parse_expect_semi(JSParseState *s)
{
    return js_parse_expect_semi1(s, "");
}

static int js_parse_error_variable_name(JSParseState *s, int tok)
{
    if (s->token.val >= TOK_FIRST_KEYWORD && token_is_ident(s->token.val) && tok != TOK_LET)
        return js_parse_error(s, "Cannot use the keyword '%.*s' as a %svariable name.",
                              (int)(s->buf_ptr - s->token.ptr), s->token.ptr,
                              tok == TOK_VAR ? "" : "lexical ");
    if (tok == TOK_LET)
        return js_parse_error_unexpected(s, "");
    return js_parse_error_unexpected(s, ". Expected a parameter pattern or a ')' in parameter list.");
}

static int js_parse_error_reserved_identifier(JSParseState *s)
{
    char buf1[ATOM_GET_STR_BUF_SIZE];
    return js_parse_error(s, "'%s' is a reserved identifier",
                          JS_AtomGetStr(s->ctx, buf1, sizeof(buf1),
                                        s->token.u.ident.atom));
}

static __exception int js_parse_template_part(JSParseState *s,
                                              const uint8_t *p)
{
    const uint8_t *p_next;
    uint32_t c;
    StringBuffer b_s, *b = &b_s;
    JSValue str;

    /* p points to the first byte of the template part */
    if (string_buffer_init(s->ctx, b, 32))
        goto fail;
    for(;;) {
        if (p >= s->buf_end)
            goto unexpected_eof;
        c = *p++;
        if (c == '`') {
            /* template end part */
            break;
        }
        if (c == '$' && *p == '{') {
            /* template start or middle part */
            p++;
            break;
        }
        if (c == '\\') {
            if (string_buffer_putc8(b, c))
                goto fail;
            if (p >= s->buf_end)
                goto unexpected_eof;
            c = *p++;
        }
        /* newline sequences are normalized as single '\n' bytes */
        if (c == '\r') {
            if (*p == '\n')
                p++;
            c = '\n';
        }
        if (c == '\n') {
            s->line_num++;
            s->line_start = p;
            s->eol = &p[-1];
            s->mark = p;
        } else if (c >= 0x80) {
            c = utf8_decode(p - 1, &p_next);
            if (p_next == p) {
                js_parse_error(s, "invalid UTF-8 sequence");
                goto fail;
            }
            p = p_next;
            if (c == CP_LS || c == CP_PS) {
                s->line_num++;
                s->line_start = p;
                s->eol = &p[-1];
                s->mark = p;
            }
        }
        if (string_buffer_putc(b, c))
            goto fail;
    }
    str = string_buffer_end(b);
    if (JS_IsException(str))
        return -1;
    s->token.val = TOK_TEMPLATE;
    s->token.u.str.sep = c;
    s->token.u.str.str = str;
    s->buf_ptr = p;
    return 0;

 unexpected_eof:
    js_parse_error(s, "unexpected end of string");
 fail:
    string_buffer_free(b);
    return -1;
}

static __exception int js_parse_string(JSParseState *s, int sep,
                                       bool do_throw, const uint8_t *p,
                                       JSToken *token, const uint8_t **pp)
{
    const uint8_t *p_next;
    int ret;
    uint32_t c;
    StringBuffer b_s, *b = &b_s;
    JSValue str;

    /* string */
    if (string_buffer_init(s->ctx, b, 32))
        goto fail;
    for(;;) {
        if (p >= s->buf_end)
            goto invalid_char;
        if (!js_parse_goes_on(s, p))
            goto fail;
        c = *p;
        if (c < 0x20) {
            if (sep == '`') {
                if (c == '\r') {
                    if (p[1] == '\n')
                        p++;
                    c = '\n';
                }
                /* do not update s->line_num */
            } else if (c == '\n' || c == '\r')
                goto invalid_char;
        }
        p++;
        if (c == sep)
            break;
        if (c == '$' && *p == '{' && sep == '`') {
            /* template start or middle part */
            p++;
            break;
        }
        if (c == '\\') {
            c = *p;
            switch(c) {
            case '\0':
                if (p >= s->buf_end) {
                    if (sep != '`')
                        goto invalid_char;
                    if (do_throw)
                        js_parse_error(s, "Unexpected end of input");
                    goto fail;
                }
                p++;
                break;
            case '\'':
            case '\"':
            case '\\':
                p++;
                break;
            case '\r':  /* accept DOS and MAC newline sequences */
                if (p[1] == '\n') {
                    p++;
                }
                /* fall thru */
            case '\n':
                /* ignore escaped newline sequence */
                p++;
                if (sep != '`') {
                    s->line_num++;
                    s->line_start = p;
                    s->eol = &p[-1];
                    s->mark = p;
                }
                continue;
            default:
                if (c == '0' && !(p[1] >= '0' && p[1] <= '9')) {
                    /* accept isolated \0 */
                    p++;
                    c = '\0';
                } else
                if ((c >= '0' && c <= '9')
                &&  (s->cur_func->is_strict_mode || sep == '`')) {
                    if (do_throw) {
                        js_parse_error(s, "%s are not allowed in %s",
                                       (c >= '8') ? "\\8 and \\9" : "Octal escape sequences",
                                       (sep == '`') ? "template strings" : "strict mode");
                    }
                    goto fail;
                } else if (c >= 0x80) {
                    c = utf8_decode(p, &p_next);
                    if (p_next == p + 1) {
                        goto invalid_utf8;
                    }
                    p = p_next;
                    /* LS or PS are skipped */
                    if (c == CP_LS || c == CP_PS) {
                        if (sep != '`') {
                            s->line_num++;
                            s->line_start = p;
                            s->eol = &p[-1];
                            s->mark = p;
                        }
                        continue;
                    }
                } else {
                    ret = lre_parse_escape(&p, true);
                    if (ret == -1) {
                        if (do_throw) {
                            js_parse_error(s, "Invalid %s escape sequence",
                                           c == 'u' ? "Unicode" : "hexadecimal");
                        }
                        goto fail;
                    } else if (ret < 0) {
                        /* ignore the '\' (could output a warning) */
                        p++;
                    } else {
                        c = ret;
                    }
                }
                break;
            }
        } else if (c >= 0x80) {
            c = utf8_decode(p - 1, &p_next);
            if (p_next == p)
                goto invalid_utf8;
            p = p_next;
            if (sep != '`' && (c == CP_LS || c == CP_PS)) {
                s->line_num++;
                s->line_start = p;
                s->eol = &p[-1];
                s->mark = p;
            }
        }
        if (string_buffer_putc(b, c))
            goto fail;
    }
    str = string_buffer_end(b);
    if (JS_IsException(str))
        return -1;
    token->val = TOK_STRING;
    token->u.str.sep = c;
    token->u.str.str = str;
    *pp = p;
    return 0;

 invalid_utf8:
    if (do_throw)
        js_parse_error(s, "invalid UTF-8 sequence");
    goto fail;
 invalid_char:
    if (do_throw)
        js_parse_error(s, "unexpected end of string");
 fail:
    string_buffer_free(b);
    return -1;
}

static inline bool token_is_pseudo_keyword(JSParseState *s, JSAtom atom) {
    return s->token.val == TOK_IDENT && s->token.u.ident.atom == atom &&
        !s->token.u.ident.has_escape;
}

/// Whether the token is this name, written without an escape.
static bool js_token_is_word(JSParseState *s, const char *word)
{
    size_t len = strlen(word);

    return s->token.val == TOK_IDENT &&
        (size_t)(s->buf_ptr - s->token.ptr) == len &&
        !memcmp(s->token.ptr, word, len);
}

static __exception int js_parse_regexp(JSParseState *s)
{
    const uint8_t *p, *p_next;
    bool in_class;
    StringBuffer b_s, *b = &b_s;
    StringBuffer b2_s, *b2 = &b2_s;
    uint32_t c;
    JSValue body_str, flags_str;

    p = s->buf_ptr;
    p++;
    in_class = false;
    if (string_buffer_init(s->ctx, b, 32))
        return -1;
    if (string_buffer_init(s->ctx, b2, 1))
        goto fail;
    for(;;) {
        if (p >= s->buf_end) {
        eof_error:
            js_parse_error(s, "unexpected end of regexp");
            goto fail;
        }
        if (!js_parse_goes_on(s, p))
            goto fail;
        c = *p++;
        if (c == '\n' || c == '\r') {
            goto eol_error;
        } else if (c == '/') {
            if (!in_class)
                break;
        } else if (c == '[') {
            in_class = true;
        } else if (c == ']') {
            /* XXX: incorrect as the first character in a class */
            in_class = false;
        } else if (c == '\\') {
            if (string_buffer_putc8(b, c))
                goto fail;
            c = *p++;
            if (c == '\n' || c == '\r')
                goto eol_error;
            else if (c == '\0' && p >= s->buf_end)
                goto eof_error;
            else if (c >= 0x80) {
                c = utf8_decode(p - 1, &p_next);
                if (p_next == p) {
                    goto invalid_utf8;
                }
                p = p_next;
                if (c == CP_LS || c == CP_PS)
                    goto eol_error;
            }
        } else if (c >= 0x80) {
            c = utf8_decode(p - 1, &p_next);
            if (p_next == p) {
            invalid_utf8:
                js_parse_error(s, "invalid UTF-8 sequence");
                goto fail;
            }
            p = p_next;
            /* LS or PS are considered as line terminator */
            if (c == CP_LS || c == CP_PS) {
            eol_error:
                js_parse_error(s, "unexpected line terminator in regexp");
                goto fail;
            }
        }
        if (string_buffer_putc(b, c))
            goto fail;
    }

    /* flags */
    for(;;) {
        c = utf8_decode(p, &p_next);
        /* no need to test for invalid UTF-8, 0xFFFD is not ident_next */
        if (!lre_js_is_ident_next(c))
            break;
        if (string_buffer_putc(b2, c))
            goto fail;
        p = p_next;
    }

    body_str = string_buffer_end(b);
    flags_str = string_buffer_end(b2);
    if (JS_IsException(body_str) ||
        JS_IsException(flags_str)) {
        JS_FreeValue(s->ctx, body_str);
        JS_FreeValue(s->ctx, flags_str);
        return -1;
    }
    s->token.val = TOK_REGEXP;
    s->token.u.regexp.body = body_str;
    s->token.u.regexp.flags = flags_str;
    s->buf_ptr = p;
    return 0;
 fail:
    string_buffer_free(b);
    string_buffer_free(b2);
    return -1;
}

#endif // QJS_DISABLE_PARSER

static __exception int ident_realloc(JSContext *ctx, char **pbuf, size_t *psize,
                                     char *static_buf)
{
    char *buf, *new_buf;
    size_t size, new_size;

    buf = *pbuf;
    size = *psize;
    if (size >= (SIZE_MAX / 3) * 2)
        new_size = SIZE_MAX;
    else
        new_size = size + (size >> 1);
    if (buf == static_buf) {
        new_buf = js_malloc(ctx, new_size);
        if (!new_buf)
            return -1;
        memcpy(new_buf, buf, size);
    } else {
        new_buf = js_realloc(ctx, buf, new_size);
        if (!new_buf)
            return -1;
    }
    *pbuf = new_buf;
    *psize = new_size;
    return 0;
}

#ifndef QJS_DISABLE_PARSER

/* convert a TOK_IDENT to a keyword when needed */
static void update_token_ident(JSParseState *s)
{
    // not a keyword, see is_using()
    if (s->token.u.ident.atom == JS_ATOM_using)
        return;
    if (s->token.u.ident.atom <= JS_ATOM_LAST_KEYWORD ||
        (s->token.u.ident.atom <= JS_ATOM_LAST_STRICT_KEYWORD &&
         s->cur_func->is_strict_mode) ||
        (s->token.u.ident.atom == JS_ATOM_yield &&
         ((s->cur_func->func_kind & JS_FUNC_GENERATOR) ||
          (s->cur_func->func_type == JS_PARSE_FUNC_ARROW &&
           !s->cur_func->in_function_body && s->cur_func->parent &&
           (s->cur_func->parent->func_kind & JS_FUNC_GENERATOR)))) ||
        (s->token.u.ident.atom == JS_ATOM_await &&
         (s->is_module ||
          (s->cur_func->func_kind & JS_FUNC_ASYNC) ||
          s->cur_func->func_type == JS_PARSE_FUNC_CLASS_STATIC_INIT ||
          (s->cur_func->func_type == JS_PARSE_FUNC_ARROW &&
           !s->cur_func->in_function_body && s->cur_func->parent &&
           ((s->cur_func->parent->func_kind & JS_FUNC_ASYNC) ||
            s->cur_func->parent->func_type == JS_PARSE_FUNC_CLASS_STATIC_INIT))))) {
        if (s->token.u.ident.has_escape) {
            s->token.u.ident.is_reserved = true;
            s->token.val = TOK_IDENT;
        } else {
            /* The keywords atoms are pre allocated */
            s->token.val = s->token.u.ident.atom - 1 + TOK_FIRST_KEYWORD;
        }
    }
}

/* if the current token is an identifier or keyword, reparse it
   according to the current function type */
static void reparse_ident_token(JSParseState *s)
{
    if (s->token.val == TOK_IDENT ||
        (s->token.val >= TOK_FIRST_KEYWORD &&
         s->token.val <= TOK_LAST_KEYWORD)) {
        s->token.val = TOK_IDENT;
        s->token.u.ident.is_reserved = false;
        update_token_ident(s);
    }
}

/* 'c' is the first character. Return JS_ATOM_NULL in case of error */
static JSAtom parse_ident(JSParseState *s, const uint8_t **pp,
                          bool *pident_has_escape, int c, bool is_private)
{
    const uint8_t *p, *p_next;
    char ident_buf[128], *buf;
    size_t ident_size, ident_pos;
    JSAtom atom = JS_ATOM_NULL;

    p = *pp;
    buf = ident_buf;
    ident_size = sizeof(ident_buf);
    ident_pos = 0;
    if (is_private)
        buf[ident_pos++] = '#';
    for(;;) {
        if (!js_parse_goes_on(s, p))
            goto done;
        if (c < 0x80) {
            buf[ident_pos++] = c;
        } else {
            ident_pos += utf8_encode((uint8_t*)buf + ident_pos, c);
        }
        c = *p;
        p_next = p + 1;
        if (c == '\\' && *p_next == 'u') {
            c = lre_parse_escape(&p_next, true);
            *pident_has_escape = true;
        } else if (c >= 0x80) {
            c = utf8_decode(p, &p_next);
            /* no need to test for invalid UTF-8, 0xFFFD is not ident_next */
        }
        if (!lre_js_is_ident_next(c))
            break;
        p = p_next;
        if (unlikely(ident_pos >= ident_size - UTF8_CHAR_LEN_MAX)) {
            if (ident_realloc(s->ctx, &buf, &ident_size, ident_buf))
                goto done;
        }
    }
    /* buf is pure ASCII or UTF-8 encoded */
    atom = JS_NewAtomLen(s->ctx, buf, ident_pos);
 done:
    if (unlikely(buf != ident_buf))
        js_free(s->ctx, buf);
    *pp = p;
    return atom;
}


static int js_parse_column(JSParseState *s, const uint8_t *ptr)
{
    if (s->col_line != s->line_start || ptr < s->col_ptr) {
        s->col_line = s->line_start;
        s->col_ptr = s->line_start;
        s->col_surplus = 0;
    }
    if (ptr > s->col_ptr) {
        s->col_surplus += js_utf8_surplus(s->col_ptr, ptr);
        s->col_ptr = ptr;
    }
    return ptr - s->line_start + 1 - s->col_surplus;
}

static __exception int next_token(JSParseState *s)
{
    const uint8_t *p, *p_next;
    int c;
    bool ident_has_escape;
    JSAtom atom;

    if (js_check_stack_overflow(s->ctx->rt, 1000)) {
        JS_ThrowStackOverflow(s->ctx);
        return -1;
    }
    if (js_parse_must_end(s) || js_poll_interrupts(s->ctx))
        return -1;

    free_token(s, &s->token);

    p = s->last_ptr = s->buf_ptr;
    s->got_lf = false;
    s->last_line_num = s->token.line_num;
    s->last_col_num = s->token.col_num;
    s->last_token_val = s->token.val;
 redo:
    s->token.line_num = s->line_num;
    s->token.col_num = s->col_num;
    s->token.ptr = p;
    s->token.line_start = s->line_start;
    c = *p;
    switch(c) {
    case 0:
        if (p >= s->buf_end) {
            s->token.val = TOK_EOF;
        } else {
            goto def_token;
        }
        break;
    case '`':
        if (js_parse_template_part(s, p + 1))
            goto fail;
        p = s->buf_ptr;
        break;
    case '\'':
    case '\"':
        if (js_parse_string(s, c, true, p + 1, &s->token, &p))
            goto fail;
        break;
    case '\r':  /* accept DOS and MAC newline sequences */
        if (p[1] == '\n') {
            p++;
        }
        /* fall thru */
    case '\n':
        p++;
    line_terminator:
        s->line_start = p;
        s->eol = &p[-1];
        s->mark = p;
        s->got_lf = true;
        s->line_num++;
        if (!js_parse_goes_on(s, p))
            goto fail;
        goto redo;
    case '\f':
    case '\v':
    case ' ':
    case '\t':
        s->mark = ++p;
        if (!js_parse_goes_on(s, p))
            goto fail;
        goto redo;
    case '/':
        if (p[1] == '*') {
            /* comment */
            p += 2;
            for(;;) {
                if (!js_parse_goes_on(s, p))
                    goto fail;
                if (*p == '\0' && p >= s->buf_end) {
                    js_parse_error(s, "unexpected end of comment");
                    goto fail;
                }
                if (p[0] == '*' && p[1] == '/') {
                    p += 2;
                    break;
                }
                if (*p == '\n') {
                    s->line_num++;
                    s->got_lf = true; /* considered as LF for ASI */
                    s->eol = p++;
                    s->line_start = p;
                    s->mark = p;
                } else if (*p == '\r') {
                    s->got_lf = true; /* considered as LF for ASI */
                    if (p[1] != '\n')
                        s->line_num++;
                    s->eol = p++;
                    s->line_start = p;
                    s->mark = p;
                } else if (*p >= 0x80) {
                    c = utf8_decode(p, &p);
                    /* ignore invalid UTF-8 in comments */
                    if (c == CP_LS || c == CP_PS) {
                        s->got_lf = true; /* considered as LF for ASI */
                        s->line_num++;
                        s->eol = p - 1;
                        s->line_start = p;
                        s->mark = p;
                    }
                } else {
                    p++;
                }
            }
            s->mark = p;
            goto redo;
        } else if (p[1] == '/') {
            /* line comment */
            p += 2;
            if ((*p == '#' || *p == '@') && !strncmp((const char *)p + 1, " sourceURL=", 11) && p + 12 > s->source_url)
                s->source_url = p + 12;
        skip_line_comment:
            for(;;) {
                if (!js_parse_goes_on(s, p))
                    goto fail;
                if (*p == '\0' && p >= s->buf_end)
                    break;
                if (*p == '\r' || *p == '\n')
                    break;
                if (*p >= 0x80) {
                    c = utf8_decode(p, &p);
                    /* ignore invalid UTF-8 in comments */
                    /* LS or PS are considered as line terminator */
                    if (c == CP_LS || c == CP_PS) {
                        goto line_terminator;
                    }
                } else {
                    p++;
                }
            }
            s->mark = p;
            goto redo;
        } else if (p[1] == '=') {
            p += 2;
            s->token.val = TOK_DIV_ASSIGN;
        } else {
            p++;
            s->token.val = c;
        }
        break;
    case '\\':
        if (p[1] == 'u') {
            const uint8_t *p1 = p + 1;
            int c1 = lre_parse_escape(&p1, true);
            if (c1 >= 0 && lre_js_is_ident_first(c1)) {
                c = c1;
                p = p1;
                ident_has_escape = true;
                goto has_ident;
            } else {
                /* XXX: syntax error? */
            }
        }
        goto def_token;
    case 'a': case 'b': case 'c': case 'd':
    case 'e': case 'f': case 'g': case 'h':
    case 'i': case 'j': case 'k': case 'l':
    case 'm': case 'n': case 'o': case 'p':
    case 'q': case 'r': case 's': case 't':
    case 'u': case 'v': case 'w': case 'x':
    case 'y': case 'z':
    case 'A': case 'B': case 'C': case 'D':
    case 'E': case 'F': case 'G': case 'H':
    case 'I': case 'J': case 'K': case 'L':
    case 'M': case 'N': case 'O': case 'P':
    case 'Q': case 'R': case 'S': case 'T':
    case 'U': case 'V': case 'W': case 'X':
    case 'Y': case 'Z':
    case '_':
    case '$':
        /* identifier */
        s->mark = p;
        p++;
        ident_has_escape = false;
    has_ident:
        atom = parse_ident(s, &p, &ident_has_escape, c, false);
        if (atom == JS_ATOM_NULL)
            goto fail;
        s->token.u.ident.atom = atom;
        s->token.u.ident.has_escape = ident_has_escape;
        s->token.u.ident.is_reserved = false;
        s->token.val = TOK_IDENT;
        update_token_ident(s);
        break;
    case '#':
        /* private name */
        {
            p++;
            c = *p;
            p_next = p + 1;
            if (c == '\\' && *p_next == 'u') {
                c = lre_parse_escape(&p_next, true);
            } else if (c >= 0x80) {
                c = utf8_decode(p, &p_next);
                if (p_next == p + 1)
                    goto invalid_utf8;
            }
            if (!lre_js_is_ident_first(c)) {
                js_parse_error(s, "invalid first character of private name");
                goto fail;
            }
            p = p_next;
            ident_has_escape = false; /* not used */
            atom = parse_ident(s, &p, &ident_has_escape, c, true);
            if (atom == JS_ATOM_NULL)
                goto fail;
            s->token.u.ident.atom = atom;
            s->token.val = TOK_PRIVATE_NAME;
        }
        break;
    case '.':
        if (p[1] == '.' && p[2] == '.') {
            p += 3;
            s->token.val = TOK_ELLIPSIS;
            break;
        }
        if (p[1] >= '0' && p[1] <= '9') {
            goto parse_number;
        } else {
            goto def_token;
        }
        break;
    case '0':
        /* in strict mode, octal literals are not accepted */
        if (is_digit(p[1]) && (s->cur_func->is_strict_mode)) {
            js_parse_error(s, "Octal literals are not allowed in strict mode");
            goto fail;
        }
        goto parse_number;
    case '1': case '2': case '3': case '4':
    case '5': case '6': case '7': case '8':
    case '9':
        /* number */
    parse_number:
        {
            JSValue ret;
            const uint8_t *p1;
            int flags;
            flags = ATOD_ACCEPT_BIN_OCT | ATOD_ACCEPT_LEGACY_OCTAL |
                ATOD_ACCEPT_UNDERSCORES | ATOD_ACCEPT_SUFFIX;
            ret = js_atof(s->ctx, (const char *)p, (const char **)&p, 0,
                          flags);
            if (JS_IsException(ret))
                goto fail;
            /* reject `10instanceof Number` */
            if (JS_VALUE_IS_NAN(ret) ||
                lre_js_is_ident_next(utf8_decode(p, &p1))) {
                bool is_nan = JS_VALUE_IS_NAN(ret);
                JS_FreeValue(s->ctx, ret);
                s->col_num = max_int(1, js_parse_column(s, s->mark));
                if (is_nan && s->token.ptr[0] == '0' && (s->token.ptr[1] | 0x20) == 'x')
                    js_parse_error(s, "No hexadecimal digits after '0x'");
                else
                    js_parse_error(s, "No identifiers allowed directly after numeric literal");
                goto fail;
            }
            s->token.val = TOK_NUMBER;
            s->token.u.num.val = ret;
        }
        break;
    case '*':
        if (p[1] == '=') {
            p += 2;
            s->token.val = TOK_MUL_ASSIGN;
        } else if (p[1] == '*') {
            if (p[2] == '=') {
                p += 3;
                s->token.val = TOK_POW_ASSIGN;
            } else {
                p += 2;
                s->token.val = TOK_POW;
            }
        } else {
            goto def_token;
        }
        break;
    case '%':
        if (p[1] == '=') {
            p += 2;
            s->token.val = TOK_MOD_ASSIGN;
        } else {
            goto def_token;
        }
        break;
    case '+':
        if (p[1] == '=') {
            p += 2;
            s->token.val = TOK_PLUS_ASSIGN;
        } else if (p[1] == '+') {
            p += 2;
            s->token.val = TOK_INC;
        } else {
            goto def_token;
        }
        break;
    case '-':
        if (p[1] == '=') {
            p += 2;
            s->token.val = TOK_MINUS_ASSIGN;
        } else if (p[1] == '-') {
            if (s->allow_html_comments && p[2] == '>' &&
                (s->got_lf || s->last_ptr == s->buf_start)) {
                /* Annex B: `-->` at beginning of line is an html comment end.
                   It extends to the end of the line.
                 */
                goto skip_line_comment;
            }
            p += 2;
            s->token.val = TOK_DEC;
        } else {
            goto def_token;
        }
        break;
    case '<':
        if (p[1] == '=') {
            p += 2;
            s->token.val = TOK_LTE;
        } else if (p[1] == '<') {
            if (p[2] == '=') {
                p += 3;
                s->token.val = TOK_SHL_ASSIGN;
            } else {
                p += 2;
                s->token.val = TOK_SHL;
            }
        } else if (s->allow_html_comments &&
                   p[1] == '!' && p[2] == '-' && p[3] == '-') {
            /* Annex B: handle `<!--` single line html comments */
            goto skip_line_comment;
        } else {
            goto def_token;
        }
        break;
    case '>':
        if (p[1] == '=') {
            p += 2;
            s->token.val = TOK_GTE;
        } else if (p[1] == '>') {
            if (p[2] == '>') {
                if (p[3] == '=') {
                    p += 4;
                    s->token.val = TOK_SHR_ASSIGN;
                } else {
                    p += 3;
                    s->token.val = TOK_SHR;
                }
            } else if (p[2] == '=') {
                p += 3;
                s->token.val = TOK_SAR_ASSIGN;
            } else {
                p += 2;
                s->token.val = TOK_SAR;
            }
        } else {
            goto def_token;
        }
        break;
    case '=':
        if (p[1] == '=') {
            if (p[2] == '=') {
                p += 3;
                s->token.val = TOK_STRICT_EQ;
            } else {
                p += 2;
                s->token.val = TOK_EQ;
            }
        } else if (p[1] == '>') {
            p += 2;
            s->token.val = TOK_ARROW;
        } else {
            goto def_token;
        }
        break;
    case '!':
        if (p[1] == '=') {
            if (p[2] == '=') {
                p += 3;
                s->token.val = TOK_STRICT_NEQ;
            } else {
                p += 2;
                s->token.val = TOK_NEQ;
            }
        } else {
            goto def_token;
        }
        break;
    case '&':
        if (p[1] == '=') {
            p += 2;
            s->token.val = TOK_AND_ASSIGN;
        } else if (p[1] == '&') {
            if (p[2] == '=') {
                p += 3;
                s->token.val = TOK_LAND_ASSIGN;
            } else {
                p += 2;
                s->token.val = TOK_LAND;
            }
        } else {
            goto def_token;
        }
        break;
    case '^':
        if (p[1] == '=') {
            p += 2;
            s->token.val = TOK_XOR_ASSIGN;
        } else {
            goto def_token;
        }
        break;
    case '|':
        if (p[1] == '=') {
            p += 2;
            s->token.val = TOK_OR_ASSIGN;
        } else if (p[1] == '|') {
            if (p[2] == '=') {
                p += 3;
                s->token.val = TOK_LOR_ASSIGN;
            } else {
                p += 2;
                s->token.val = TOK_LOR;
            }
        } else {
            goto def_token;
        }
        break;
    case '?':
        if (p[1] == '?') {
            if (p[2] == '=') {
                p += 3;
                s->token.val = TOK_DOUBLE_QUESTION_MARK_ASSIGN;
            } else {
                p += 2;
                s->token.val = TOK_DOUBLE_QUESTION_MARK;
            }
        } else if (p[1] == '.' && !(p[2] >= '0' && p[2] <= '9')) {
            p += 2;
            s->token.val = TOK_QUESTION_MARK_DOT;
        } else {
            goto def_token;
        }
        break;
    default:
        if (c >= 0x80) {  /* non-ASCII code-point */
            c = utf8_decode(p, &p_next);
            if (p_next == p + 1)
                goto invalid_utf8;
            p = p_next;
            switch(c) {
            case CP_PS:
            case CP_LS:
                /* XXX: should avoid incrementing line_number, but
                   needed to handle HTML comments */
                goto line_terminator;
            default:
                if (lre_is_space(c)) {
                    s->mark = p;
                    goto redo;
                } else if (lre_js_is_ident_first(c)) {
                    ident_has_escape = false;
                    goto has_ident;
                } else {
                    js_parse_error(s, "unexpected character");
                    goto fail;
                }
            }
        }
    def_token:
        s->token.val = c;
        p++;
        break;
    }
    if (s->token.ptr < s->line_start)
        s->token.col_num = s->token.ptr - s->token.line_start + 1 -
                           js_utf8_surplus(s->token.line_start, s->token.ptr);
    else
        s->token.col_num = js_parse_column(s, s->token.ptr);
    s->token.col_num = max_int(1, s->token.col_num);
    s->buf_ptr = p;

    //    dump_token(s, &s->token);
    return 0;

 invalid_utf8:
    js_parse_error(s, "invalid UTF-8 sequence");
 fail:
    s->token.val = TOK_ERROR;
    return -1;
}

#endif // QJS_DISABLE_PARSER

static int json_parse_error(JSParseState *s, const uint8_t *curp, const char *msg)
{
    const uint8_t *p, *line_start;
    int position = curp - s->buf_start;
    int line = 1;
    for (line_start = p = s->buf_start; p < curp; p++) {
        /* column count does not account for TABs nor wide characters */
        if (*p == '\r' || *p == '\n') {
            p += 1 + (p[0] == '\r' && p[1] == '\n');
            line++;
            line_start = p;
        }
    }
    return js_parse_error(s, "%s in JSON at position %d (line %d column %d)",
                          msg, position, line, (int)(p - line_start) + 1);
}

static int json_parse_string(JSParseState *s, const uint8_t **pp)
{
    const uint8_t *p, *p_next;
    int i;
    uint32_t c;
    StringBuffer b_s, *b = &b_s;

    if (string_buffer_init(s->ctx, b, 48))
        goto fail;

    p = *pp;
    for(;;) {
        if (p >= s->buf_end) {
            goto end_of_input;
        }

        if (!js_parse_goes_on(s, p))
            goto fail;

        // Fast path: batch consecutive ASCII characters
        const uint8_t *p_start = p;
        while (p < s->buf_end && *p != '"' && *p != '\\' && *p >= 0x20 && *p < 0x80) {
            if (!js_parse_goes_on(s, p))
                goto fail;
            p++;
        }

        // Write batched ASCII in one call
        if (p > p_start) {
            if (string_buffer_write8(b, p_start, p - p_start))
                goto fail;
        }

        if (p >= s->buf_end)
            goto end_of_input;

        c = *p++;
        if (c == '"')
            break;
        if (c < 0x20) {
            json_parse_error(s, p - 1, "Bad control character in string literal");
            goto fail;
        }
        if (c == '\\') {
            c = *p++;
            switch(c) {
            case 'b':   c = '\b'; break;
            case 'f':   c = '\f'; break;
            case 'n':   c = '\n'; break;
            case 'r':   c = '\r'; break;
            case 't':   c = '\t'; break;
            case '\"':  break;
            case '\\':  break;
            case '/':   break; /* for v8 compatibility */
            case 'u':
                c = 0;
                for(i = 0; i < 4; i++) {
                    int h = from_hex(*p++);
                    if (h < 0) {
                        json_parse_error(s, p - 1, "Bad Unicode escape");
                        goto fail;
                    }
                    c = (c << 4) | h;
                }
                break;
            default:
                if (p > s->buf_end)
                    goto end_of_input;
                json_parse_error(s, p - 1, "Bad escaped character");
                goto fail;
            }
        } else
        if (c >= 0x80) {
            c = utf8_decode(p - 1, &p_next);
            if (p_next == p) {
                json_parse_error(s, p - 1, "Bad UTF-8 sequence");
                goto fail;
            }
            p = p_next;
        }
        if (string_buffer_putc(b, c))
            goto fail;
    }
    s->token.val = TOK_STRING;
    s->token.u.str.sep = '"';
    s->token.u.str.str = string_buffer_end(b);
    *pp = p;
    return 0;

 end_of_input:
    js_parse_error(s, "Unexpected end of JSON input");
 fail:
    string_buffer_free(b);
    return -1;
}

static int json_parse_number(JSParseState *s, const uint8_t **pp)
{
    const uint8_t *p = *pp;
    const uint8_t *p_start = p;

    if (*p == '+' || *p == '-')
        p++;

    if (!is_digit(*p))
        return js_parse_error(s, "Unexpected token '%c'", *p_start);

    if (p[0] == '0' && is_digit(p[1]))
        return json_parse_error(s, p, "Unexpected number");

    while (is_digit(*p)) {
        if (!js_parse_goes_on(s, p))
            return -1;
        p++;
    }

    if (*p == '.') {
        p++;
        if (!is_digit(*p))
            return json_parse_error(s, p, "Unterminated fractional number");
        while (is_digit(*p)) {
            if (!js_parse_goes_on(s, p))
                return -1;
            p++;
        }
    }
    if (*p == 'e' || *p == 'E') {
        p++;
        if (*p == '+' || *p == '-')
            p++;
        if (!is_digit(*p))
            return json_parse_error(s, p, "Exponent part is missing a number");
        while (is_digit(*p)) {
            if (!js_parse_goes_on(s, p))
                return -1;
            p++;
        }
    }
    s->token.val = TOK_NUMBER;
    s->token.u.num.val = js_float64(strtod((const char *)p_start, NULL));
    *pp = p;
    return 0;
}

/* 'c' is the first character. Return JS_ATOM_NULL in case of error */
static JSAtom json_parse_ident(JSParseState *s, const uint8_t **pp, int c)
{
    const uint8_t *p;
    char ident_buf[128], *buf;
    size_t ident_size, ident_pos;
    JSAtom atom;

    p = *pp;
    buf = ident_buf;
    ident_size = sizeof(ident_buf);
    ident_pos = 0;
    for(;;) {
        if (!js_parse_goes_on(s, p)) {
            atom = JS_ATOM_NULL;
            goto done;
        }
        buf[ident_pos++] = c;
        c = *p;
        if (c >= 128 ||
            !((lre_id_continue_table_ascii[c >> 5] >> (c & 31)) & 1))
            break;
        p++;
        if (unlikely(ident_pos >= ident_size - UTF8_CHAR_LEN_MAX)) {
            if (ident_realloc(s->ctx, &buf, &ident_size, ident_buf)) {
                atom = JS_ATOM_NULL;
                goto done;
            }
        }
    }
    /* buf contains pure ASCII */
    atom = JS_NewAtomLen(s->ctx, buf, ident_pos);
 done:
    if (unlikely(buf != ident_buf))
        js_free(s->ctx, buf);
    *pp = p;
    return atom;
}

static __exception int json_next_token(JSParseState *s)
{
    const uint8_t *p, *p_next;
    int c;
    JSAtom atom;

    if (js_check_stack_overflow(s->ctx->rt, 1000)) {
        JS_ThrowStackOverflow(s->ctx);
        return -1;
    }

    json_free_token(s, &s->token);

    p = s->last_ptr = s->buf_ptr;
    s->last_line_num = s->token.line_num;
    s->last_col_num = s->token.col_num;
 redo:
    s->token.line_num = s->line_num;
    s->token.col_num = s->col_num;
    s->token.ptr = p;
    s->token.line_start = s->line_start;
    c = *p;
    switch(c) {
    case 0:
        if (p >= s->buf_end) {
            s->token.val = TOK_EOF;
        } else {
            goto def_token;
        }
        break;
    case '\'':
        /* JSON does not accept single quoted strings */
        goto def_token;
    case '\"':
        p++;
        if (json_parse_string(s, &p))
            goto fail;
        break;
    case '\r':  /* accept DOS and MAC newline sequences */
        if (p[1] == '\n') {
            p++;
        }
        /* fall thru */
    case '\n':
        s->line_num++;
        s->eol = p++;
        s->line_start = p;
        s->mark = p;
        if (!js_parse_goes_on(s, p))
            goto fail;
        goto redo;
    case '\f':
    case '\v':
        /* JSONWhitespace does not match <VT>, nor <FF> */
        goto def_token;
    case ' ':
    case '\t':
        p++;
        s->mark = p;
        if (!js_parse_goes_on(s, p))
            goto fail;
        goto redo;
    case '/':
        /* JSON does not accept comments */
        goto def_token;
    case 'a': case 'b': case 'c': case 'd':
    case 'e': case 'f': case 'g': case 'h':
    case 'i': case 'j': case 'k': case 'l':
    case 'm': case 'n': case 'o': case 'p':
    case 'q': case 'r': case 's': case 't':
    case 'u': case 'v': case 'w': case 'x':
    case 'y': case 'z':
    case 'A': case 'B': case 'C': case 'D':
    case 'E': case 'F': case 'G': case 'H':
    case 'I': case 'J': case 'K': case 'L':
    case 'M': case 'N': case 'O': case 'P':
    case 'Q': case 'R': case 'S': case 'T':
    case 'U': case 'V': case 'W': case 'X':
    case 'Y': case 'Z':
    case '_':
    case '$':
        /* identifier : only pure ascii characters are accepted */
        p++;
        atom = json_parse_ident(s, &p, c);
        if (atom == JS_ATOM_NULL)
            goto fail;
        s->token.u.ident.atom = atom;
        s->token.u.ident.has_escape = false;
        s->token.u.ident.is_reserved = false;
        s->token.val = TOK_IDENT;
        break;
    case '-':
        if (!is_digit(p[1])) {
            json_parse_error(s, p, "No number after minus sign");
            goto fail;
        }
        goto parse_number;
    case '0':
        if (is_digit(p[1])) {
            json_parse_error(s, p, "Unexpected number");
            goto fail;
        }
        goto parse_number;
    case '1': case '2': case '3': case '4':
    case '5': case '6': case '7': case '8':
    case '9':
        /* number */
    parse_number:
        if (json_parse_number(s, &p))
            goto fail;
        break;
    default:
        if (c >= 0x80) {
            c = utf8_decode(p, &p_next);
            if (p_next == p + 1) {
                js_parse_error(s, "Unexpected token '\\x%02x' in JSON", *p);
            } else {
                if (c > 0xFFFF) {
                    c = get_hi_surrogate(c);
                }
                js_parse_error(s, "Unexpected token '\\u%04x' in JSON", c);
            }
            goto fail;
        }
    def_token:
        s->token.val = c;
        p++;
        break;
    }
    s->token.col_num = js_parse_column(s, s->mark);
    s->buf_ptr = p;

    //    dump_token(s, &s->token);
    return 0;

 fail:
    s->token.val = TOK_ERROR;
    return -1;
}

#ifndef QJS_DISABLE_PARSER

/* only used for ':' and '=>', 'let' or 'function' look-ahead. *pp is
   only set if TOK_IMPORT is returned */
/* XXX: handle all unicode cases */
static int simple_next_token(const uint8_t **pp, bool no_line_terminator)
{
    const uint8_t *p;
    uint32_t c;

    /* skip spaces and comments */
    p = *pp;
    for (;;) {
        switch(c = *p++) {
        case '\r':
        case '\n':
            if (no_line_terminator)
                return '\n';
            continue;
        case ' ':
        case '\t':
        case '\v':
        case '\f':
            continue;
        case '/':
            if (*p == '/') {
                if (no_line_terminator)
                    return '\n';
                while (*p && *p != '\r' && *p != '\n')
                    p++;
                continue;
            }
            if (*p == '*') {
                while (*++p) {
                    if ((*p == '\r' || *p == '\n') && no_line_terminator)
                        return '\n';
                    if (*p == '*' && p[1] == '/') {
                        p += 2;
                        break;
                    }
                }
                continue;
            }
            break;
        case '=':
            if (*p == '>')
                return TOK_ARROW;
            break;
        default:
            if (lre_js_is_ident_first(c)) {
                if (c == 'i') {
                    if (p[0] == 'n' && !lre_js_is_ident_next(p[1])) {
                        return TOK_IN;
                    }
                    if (p[0] == 'm' && p[1] == 'p' && p[2] == 'o' &&
                        p[3] == 'r' && p[4] == 't' &&
                        !lre_js_is_ident_next(p[5])) {
                        *pp = p + 5;
                        return TOK_IMPORT;
                    }
                } else if (c == 'o' && *p == 'f' && !lre_js_is_ident_next(p[1])) {
                    return TOK_OF;
                } else if (c == 'e' &&
                           p[0] == 'x' && p[1] == 'p' && p[2] == 'o' &&
                           p[3] == 'r' && p[4] == 't' &&
                           !lre_js_is_ident_next(p[5])) {
                    *pp = p + 5;
                    return TOK_EXPORT;
                } else if (c == 'f' && p[0] == 'u' && p[1] == 'n' &&
                         p[2] == 'c' && p[3] == 't' && p[4] == 'i' &&
                         p[5] == 'o' && p[6] == 'n' && !lre_js_is_ident_next(p[7])) {
                    return TOK_FUNCTION;
                } else if (c == 'a' && p[0] == 'w' && p[1] == 'a' &&
                         p[2] == 'i' && p[3] == 't' && !lre_js_is_ident_next(p[4])) {
                    return TOK_AWAIT;
                } else if (c == 'u' && p[0] == 's' && p[1] == 'i' &&
                         p[2] == 'n' && p[3] == 'g' && !lre_js_is_ident_next(p[4])) {
                    return TOK_USING;
                }
                return TOK_IDENT;
            }
            break;
        }
        return c;
    }
}

static int peek_token(JSParseState *s, bool no_line_terminator)
{
    const uint8_t *p = s->buf_ptr;
    return simple_next_token(&p, no_line_terminator);
}

static void skip_shebang(const uint8_t **pp, const uint8_t *buf_end)
{
    const uint8_t *p = *pp;
    int c;

    if (p[0] == '#' && p[1] == '!') {
        p += 2;
        while (p < buf_end) {
            if (*p == '\n' || *p == '\r') {
                break;
            } else if (*p >= 0x80) {
                c = utf8_decode(p, &p);
                /* purposely ignore UTF-8 encoding errors in this comment line */
                if (c == CP_LS || c == CP_PS)
                    break;
            } else {
                p++;
            }
        }
        *pp = p;
    }
}

static inline int get_prev_opcode(JSFunctionDef *fd) {
    if (fd->last_opcode_pos < 0 || dbuf_error(&fd->byte_code))
        return OP_invalid;
    else
        return fd->byte_code.buf[fd->last_opcode_pos];
}

static bool js_is_live_code(JSParseState *s) {
    switch (get_prev_opcode(s->cur_func)) {
    case OP_tail_call:
    case OP_tail_call_method:
    case OP_return:
    case OP_return_undef:
    case OP_return_async:
    case OP_throw:
    case OP_throw_error:
    case OP_goto:
    case OP_goto8:
    case OP_goto16:
    case OP_ret:
        return false;
    default:
        return true;
    }
}

static void emit_u8(JSParseState *s, uint8_t val)
{
    dbuf_putc(&s->cur_func->byte_code, val);
}

static void emit_u16(JSParseState *s, uint16_t val)
{
    dbuf_put_u16(&s->cur_func->byte_code, val);
}

static void emit_u32(JSParseState *s, uint32_t val)
{
    dbuf_put_u32(&s->cur_func->byte_code, val);
}

static void emit_source_loc_at(JSParseState *s, int line_num, int col_num)
{
    JSFunctionDef *fd = s->cur_func;
    DynBuf *bc = &fd->byte_code;

    dbuf_putc(bc, OP_source_loc);
    dbuf_put_u32(bc, line_num);
    dbuf_put_u32(bc, col_num);
    fd->last_source_loc = (JSSourceLoc){ line_num, col_num };
}

static JSSourceLoc js_token_loc(JSParseState *s)
{
    return (JSSourceLoc){ s->token.line_num, s->token.col_num };
}

/// Whether the byte at `p` is the last one of a line terminator: LF, a CR without one, U+2028 or U+2029.
static bool js_ends_a_line(JSParseState *s, const uint8_t *p)
{
    if (*p == '\n' || (*p == '\r' && p[1] != '\n'))
        return true;
    return (*p == 0xa8 || *p == 0xa9) && p - s->buf_start >= 2 && p[-1] == 0x80 && p[-2] == 0xe2;
}

/// Where the token before this one ends. A `throw` is there, as in JavaScriptCore.
static JSSourceLoc js_last_token_end(JSParseState *s)
{
    const uint8_t *p, *end = s->last_ptr;
    JSSourceLoc loc = js_token_loc(s);
    int breaks = 0;

    for (p = end; p < s->token.ptr; p++)
        breaks += js_ends_a_line(s, p);
    if (!breaks) {
        loc.col_num -= s->token.ptr - end - js_utf8_surplus(end, s->token.ptr);
        return loc;
    }
    for (p = end; p > s->buf_start && !js_ends_a_line(s, p - 1); p--)
        continue;
    loc.line_num -= breaks;
    loc.col_num = end - p + 1 - js_utf8_surplus(p, end);
    return loc;
}

/// Writes a position that `set_source_loc` gives its value. Returns where it is.
static int emit_open_source_loc(JSParseState *s, JSSourceLoc loc)
{
    int pos = s->cur_func->byte_code.size;

    emit_source_loc_at(s, loc.line_num, loc.col_num);
    s->cur_func->last_source_loc = (JSSourceLoc){ 0 };
    return pos;
}

static void set_source_loc(JSParseState *s, int pos, JSSourceLoc loc)
{
    DynBuf *bc = &s->cur_func->byte_code;

    if (!dbuf_error(bc)) {
        put_u32(bc->buf + pos + 1, loc.line_num);
        put_u32(bc->buf + pos + 5, loc.col_num);
    }
}

/// Goes back to a position from before an operand that had some of its own.
static void emit_source_loc_again(JSParseState *s, JSSourceLoc loc)
{
    JSSourceLoc last = s->cur_func->last_source_loc;

    if (loc.line_num &&
        (last.line_num != loc.line_num || last.col_num != loc.col_num))
        emit_source_loc_at(s, loc.line_num, loc.col_num);
}

static void emit_source_range(JSParseState *s, const uint8_t *start,
                              const uint8_t *end)
{
    DynBuf *bc = &s->cur_func->byte_code;

    dbuf_putc(bc, OP_source_range);
    dbuf_put_u32(bc, start - s->buf_start);
    dbuf_put_u32(bc, end - s->buf_start);
}

static void set_source_range_end(JSParseState *s, int pos, const uint8_t *end)
{
    DynBuf *bc = &s->cur_func->byte_code;

    if (!dbuf_error(bc))
        put_u32(bc->buf + pos + 5, end - s->buf_start);
}

static void js_set_function_source(JSParseState *s, JSFunctionDef *fd,
                                   const uint8_t *start, const uint8_t *end)
{
    fd->source = fd->text->buf + (start - s->buf_start);
    fd->source_len = end - start;
}

static void emit_source_loc(JSParseState *s)
{
    emit_source_loc_at(s, s->token.line_num, s->token.col_num);
}

/// The last instruction stays the last one: get_prev_opcode() does not see a mark. Returns where it is.
static int emit_mark(JSParseState *s, JSMark mark, uint32_t value)
{
    DynBuf *bc = &s->cur_func->byte_code;
    int pos = bc->size;

    if (!JS_KEEPS_MARKS)
        return pos;
    s->cur_func->mark_size++;
    if (!dbuf_claim(bc, 5)) {
        bc->buf[pos] = OP_mark;
        put_u32(bc->buf + pos + 1, mark | value << 8);
        bc->size = pos + 5;
    }
    return pos;
}

static void set_mark_value(JSParseState *s, int pos, uint32_t value)
{
    DynBuf *bc = &s->cur_func->byte_code;

    if (JS_KEEPS_MARKS && !dbuf_error(bc))
        put_u32(bc->buf + pos + 1, bc->buf[pos + 1] | value << 8);
}

/// Pairs a preceding JS_MARK_CALL in pass 1 so resolve_variables() can drop the call mark if dead-code elimination removes the call instruction.
static void emit_call_end_mark(JSParseState *s)
{
    DynBuf *bc = &s->cur_func->byte_code;
    int pos = bc->size;

    if (!JS_KEEPS_MARKS)
        return;
    if (!dbuf_claim(bc, 5)) {
        bc->buf[pos] = OP_mark;
        put_u32(bc->buf + pos + 1, JS_MARK_CALL_END_INTERNAL);
        bc->size = pos + 5;
    }
}

static void emit_op(JSParseState *s, uint8_t val)
{
    JSFunctionDef *fd = s->cur_func;
    DynBuf *bc = &fd->byte_code;

    fd->last_opcode_pos = bc->size;
    dbuf_putc(bc, val);
}

/// Enters or leaves a scope.
static void emit_scope_op(JSParseState *s, int op, int scope)
{
    if (JS_KEEPS_MARKS)
        s->cur_func->mark_size++;
    emit_op(s, op);
    emit_u16(s, scope);
}

static void emit_atom(JSParseState *s, JSAtom name)
{
    DynBuf *bc = &s->cur_func->byte_code;
    if (dbuf_claim(bc, 4))
        return; /* not enough memory : don't duplicate the atom */
    put_u32(bc->buf + bc->size, JS_DupAtom(s->ctx, name));
    bc->size += 4;
}

static int update_label(JSFunctionDef *s, int label, int delta)
{
    LabelSlot *ls;

    assert(label >= 0 && label < s->label_count);
    ls = &s->label_slots[label];
    ls->ref_count += delta;
    assert(ls->ref_count >= 0);
    return ls->ref_count;
}

static int new_label_fd(JSFunctionDef *fd)
{
    int label;
    LabelSlot *ls;

    if (js_resize_array(fd->ctx, (void *)&fd->label_slots,
                            sizeof(fd->label_slots[0]),
                            &fd->label_size, fd->label_count + 1))
        return -1;
    label = fd->label_count++;
    ls = &fd->label_slots[label];
    ls->ref_count = 0;
    ls->pos = -1;
    ls->pos2 = -1;
    ls->addr = -1;
    ls->first_reloc = NULL;
    return label;
}

static int new_label(JSParseState *s)
{
    int label;
    label = new_label_fd(s->cur_func);
    if (unlikely(label < 0)) {
        dbuf_set_error(&s->cur_func->byte_code);
    }
    return label;
}

/* don't update the last opcode and don't emit line number info */
static void emit_label_raw(JSParseState *s, int label)
{
    emit_u8(s, OP_label);
    emit_u32(s, label);
    s->cur_func->label_slots[label].pos = s->cur_func->byte_code.size;
}

/* return the label ID offset */
static int emit_label(JSParseState *s, int label)
{
    if (label >= 0) {
        emit_op(s, OP_label);
        emit_u32(s, label);
        s->cur_func->label_slots[label].pos = s->cur_func->byte_code.size;
        return s->cur_func->byte_code.size - 4;
    } else {
        return -1;
    }
}

/* return label or -1 if dead code */
static int emit_goto(JSParseState *s, int opcode, int label)
{
    if (js_is_live_code(s)) {
        if (label < 0) {
            label = new_label(s);
            if (label < 0)
                return -1;
        }
        emit_op(s, opcode);
        emit_u32(s, label);
        s->cur_func->label_slots[label].ref_count++;
        return label;
    }
    return -1;
}

/* return the constant pool index. 'val' is not duplicated. */
static int cpool_add(JSParseState *s, JSValue val)
{
    JSFunctionDef *fd = s->cur_func;

    if (js_resize_array(s->ctx, (void *)&fd->cpool, sizeof(fd->cpool[0]),
                        &fd->cpool_size, fd->cpool_count + 1))
        return -1;
    fd->cpool[fd->cpool_count++] = val;
    return fd->cpool_count - 1;
}

static JSValue js_run_counted_block(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    JSRuntime *rt = ctx->rt;
    if (magic < rt->counted_count && argc > 0 && JS_VALUE_GET_TAG(argv[0]) == JS_TAG_INT) {
        JSCountedScript *script = rt->counted[magic];
        int range = JS_VALUE_GET_INT(argv[0]);
        if (range >= 0 && range < script->range_count && script->ranges[range].count < UINT32_MAX)
            script->ranges[range].count++;
    }
    return JS_UNDEFINED;
}

static int js_count_block(JSParseState *s, const uint8_t *start, JSCountedKind kind)
{
    JSCountedScript *script = s->counted;
    JSFunctionDef *fd = s->cur_func;

    if (likely(!script))
        return -1;
    if (js_resize_array(s->ctx, (void *)&script->ranges, sizeof(script->ranges[0]),
                        &script->range_size, script->range_count + 1))
        goto fail;
    if (!fd->counter_constant) {
        JSValue counter = JS_NewCFunctionMagic(s->ctx, js_run_counted_block, "", 1, JS_CFUNC_generic_magic, s->counted_index);
        if (JS_IsException(counter))
            goto fail;
        int constant = cpool_add(s, counter);
        if (constant < 0) {
            JS_FreeValue(s->ctx, counter);
            goto fail;
        }
        fd->counter_constant = constant + 1;
    }
    int range = script->range_count++;
    script->ranges[range] = (JSCountedRange){ start - s->buf_start, UINT32_MAX, 0, kind };
    emit_op(s, OP_push_const);
    emit_u32(s, fd->counter_constant - 1);
    emit_op(s, OP_push_i32);
    emit_u32(s, range);
    emit_op(s, OP_call);
    emit_u16(s, 1);
    emit_op(s, OP_drop);
    return range;
fail:
    s->counting_failed = true;
    return -1;
}

/// A block that is nothing but a function is left out: it would stand at the place of the function, with another count.
static void js_count_end(JSParseState *s, int range, const uint8_t *end)
{
    if (range < 0)
        return;
    JSCountedRange *ended = &s->counted->ranges[range];
    ended->end = end - s->buf_start;
    if (ended->kind == JS_COUNTED_FUNCTION) {
        s->counted_function = range;
    } else if (s->counted_function > range) {
        const JSCountedRange *function = &s->counted->ranges[s->counted_function];
        if (function->start == ended->start && function->end == ended->end)
            ended->end = ended->start;
    }
}

static int js_count_mark(JSParseState *s)
{
    return s->counted ? s->counted->range_count : 0;
}

static void js_count_close(JSParseState *s, int first, JSCountedKind kind, const uint8_t *end)
{
    for (int i = first; s->counted && i < s->counted->range_count; i++) {
        JSCountedRange *range = &s->counted->ranges[i];
        if (range->kind == kind && range->end == UINT32_MAX)
            range->end = end - s->buf_start;
    }
}

typedef struct JSCountedList {
    int first;
    bool left_before, left;
} JSCountedList;

static JSCountedList js_count_list_begin(JSParseState *s)
{
    JSCountedList list = { js_count_mark(s), s->left, false };
    s->left = false;
    return list;
}

static void js_count_after_statement(JSParseState *s, JSCountedList *list)
{
    if (!s->left || s->token.val == TOK_FUNCTION)
        return;
    s->left = false;
    list->left = true;
    if (s->token.val != '}' && s->token.val != TOK_EOF && s->token.val != TOK_CASE && s->token.val != TOK_DEFAULT)
        js_count_block(s, s->last_ptr, JS_COUNTED_REST);
}

static void js_count_list_end(JSParseState *s, const JSCountedList *list, const uint8_t *end)
{
    js_count_close(s, list->first, JS_COUNTED_REST, end);
    s->left = s->left || list->left || list->left_before;
}

static __exception int js_count_script(JSParseState *s, int eval_type)
{
    JSRuntime *rt = s->ctx->rt;
    if (likely(!rt->counts_blocks) || eval_type == JS_EVAL_TYPE_DIRECT || !s->filename || *s->filename == '<'
        || !strncmp(s->filename, "builtin:", 8) || rt->counted_count >= INT16_MAX)
        return 0;
    if (js_resize_array(s->ctx, (void *)&rt->counted, sizeof(rt->counted[0]), &rt->counted_size, rt->counted_count + 1))
        return -1;
    JSCountedScript *script = js_mallocz(s->ctx, sizeof(*script));
    if (!script)
        return -1;
    script->filename = js_strdup(s->ctx, s->filename);
    if (!script->filename) {
        js_free_rt(rt, script);
        return -1;
    }
    s->counted = script;
    s->counted_index = rt->counted_count;
    rt->counted[rt->counted_count++] = script;
    return 0;
}

/// The slot of a script that does not parse is free again.
static __exception int js_count_finish(JSParseState *s, bool is_parsed)
{
    JSCountedScript *script = s->counted;
    JSRuntime *rt = s->ctx->rt;
    if (!script)
        return is_parsed ? 0 : -1;
    s->counted = NULL;
    size_t length = s->buf_end - s->buf_start;
    uint32_t *units = is_parsed ? js_malloc(s->ctx, (length + 1) * sizeof(*units)) : NULL;
    if (!units) {
        rt->counted_count--;
        js_free_counted_script(rt, script);
        return -1;
    }
    uint32_t count = 0;
    for (size_t i = 0; i < length; i++) {
        units[i] = count;
        uint8_t byte = s->buf_start[i];
        if ((byte & 0xc0) != 0x80)
            count += byte >= 0xf0 ? 2 : 1;
    }
    units[length] = count;
    script->length = count;
    for (int i = 0; i < script->range_count; i++) {
        JSCountedRange *range = &script->ranges[i];
        range->start = units[min_uint32(range->start, length)];
        range->end = units[min_uint32(range->end, length)];
    }
    js_free_rt(rt, units);
    return 0;
}

static __exception int emit_push_const(JSParseState *s, JSValue val,
                                       bool as_atom)
{
    int idx;

    if (JS_VALUE_GET_TAG(val) == JS_TAG_STRING && as_atom) {
        JSAtom atom;
        /* warning: JS_NewAtomStr frees the string value */
        js_dup(val);
        atom = JS_NewAtomStr(s->ctx, JS_VALUE_GET_STRING(val));
        if (atom == JS_ATOM_NULL)
            return -1;
        if (!__JS_AtomIsTaggedInt(atom)) {
            emit_op(s, OP_push_atom_value);
            emit_u32(s, atom);
            return 0;
        }
    }

    idx = cpool_add(s, js_dup(val));
    if (idx < 0) {
        JS_FreeValue(s->ctx, val);
        return -1;
    }
    emit_op(s, OP_push_const);
    emit_u32(s, idx);
    return 0;
}

// caveat emptor: the table size must be a power of two in order for
// masking to work, and the load factor constant must be an odd number (5)
//
// f(n)=n+n/t is used to estimate the load factor but changing t to an
// even number introduces gaps in the output of f, sometimes "jumping"
// over the next power of two; it's at powers of two when the hash table
// must be resized
static int update_var_htab(JSContext *ctx, JSFunctionDef *fd)
{
    uint32_t i, j, k, m, *p;

    if (fd->var_count < 27) // 27 + 27/5 == 32
        return 0;
    k = fd->var_count - 1;
    m = fd->var_count + fd->var_count/5;
    if (m & (m - 1)) // unless power of two
        goto insert;
    m *= 2;
    p = js_realloc(ctx, fd->vars_htab, m * sizeof(*fd->vars_htab));
    if (!p)
        return -1;
    for (i = 0; i < m; i++)
        p[i] = UINT32_MAX;
    fd->vars_htab = p;
    k = 0;
    m--;
insert:
    m = UINT32_MAX >> clz32(m);
    do {
        i = hash32(fd->vars[k].var_name);
        j = 1;
        for (;;) {
            p = &fd->vars_htab[i & m];
            if (*p == UINT32_MAX)
                break;
            i += j;
            j += 1; // quadratic probing
        }
        *p = k++;
    } while (k < (uint32_t)fd->var_count);
    return 0;
}

static int find_var_htab(JSFunctionDef *fd, JSAtom var_name)
{
    uint32_t i, j, m, *p;

    i = hash32(var_name);
    j = 1;
    m = fd->var_count + fd->var_count/5;
    m = UINT32_MAX >> clz32(m);
    for (;;) {
        p = &fd->vars_htab[i & m];
        if (*p == UINT32_MAX)
            return -1;
        if (fd->vars[*p].var_name == var_name)
            return *p;
        i += j;
        j += 1; // quadratic probing
    }
    return -1; // pacify compiler
}

/* return the variable index or -1 if not found,
   add ARGUMENT_VAR_OFFSET for argument variables */
static int find_arg(JSContext *ctx, JSFunctionDef *fd, JSAtom name)
{
    int i;
    for(i = fd->arg_count; i-- > 0;) {
        if (fd->args[i].var_name == name)
            return i | ARGUMENT_VAR_OFFSET;
    }
    return -1;
}

/// Whether the parameter list binds `name`, by itself or in a pattern.
static bool is_parameter(JSContext *ctx, JSFunctionDef *fd, JSAtom name)
{
    int level = fd->has_parameter_expressions ? ARG_SCOPE_INDEX : 0;

    if (find_arg(ctx, fd, name) >= 0)
        return true;
    for (int i = 0; i < fd->parameter_var_count; i++) {
        if (fd->vars[i].var_name == name && fd->vars[i].scope_level == level)
            return true;
    }
    return false;
}

/// A variable of the whole function. With parameter expressions these are only the names that the body declares: its arguments are the values
/// that came in, and the parameters are variables of the argument scope (`find_parameter`). The name of a function expression is not found
/// here, everything else goes before it.
static int find_var(JSContext *ctx, JSFunctionDef *fd, JSAtom name)
{
    JSVarDef *vd;
    int i;

    if (fd->vars_htab) {
        i = find_var_htab(fd, name);
        if (i == -1)
            goto not_found;
        vd = &fd->vars[i];
        if (vd->scope_level == 0 && vd->var_kind != JS_VAR_FUNCTION_NAME)
            return i;
    }
    for(i = fd->var_count; i-- > 0;) {
        vd = &fd->vars[i];
        if (vd->var_name == name)
            if (vd->scope_level == 0 && vd->var_kind != JS_VAR_FUNCTION_NAME)
                return i;
    }
not_found:
    return fd->has_parameter_expressions ? -1 : find_arg(ctx, fd, name);
}

/* find a variable declaration in a given scope */
static int find_var_in_scope(JSContext *ctx, JSFunctionDef *fd,
                             JSAtom name, int scope_level)
{
    int scope_idx;
    for(scope_idx = fd->scopes[scope_level].first; scope_idx >= 0;
        scope_idx = fd->vars[scope_idx].scope_next) {
        if (fd->vars[scope_idx].scope_level != scope_level)
            break;
        if (fd->vars[scope_idx].var_name == name)
            return scope_idx;
    }
    return -1;
}

/// The parameter `name` of a function with parameter expressions, or -1. The body and the functions of the parameter list share it. The body
/// looks here after its own variables, when all parameters have their values.
static int find_parameter(JSContext *ctx, JSFunctionDef *fd, JSAtom name)
{
    return fd->has_parameter_expressions ? find_var_in_scope(ctx, fd, name, ARG_SCOPE_INDEX) : -1;
}

/* return true if scope == parent_scope or if scope is a child of
   parent_scope */
static bool is_child_scope(JSContext *ctx, JSFunctionDef *fd,
                           int scope, int parent_scope)
{
    while (scope >= 0) {
        if (scope == parent_scope)
            return true;
        scope = fd->scopes[scope].parent;
    }
    return false;
}

/* find a 'var' declaration in the same scope or a child scope */
static int find_var_in_child_scope(JSContext *ctx, JSFunctionDef *fd,
                                   JSAtom name, int scope_level)
{
    int i;
    for(i = 0; i < fd->var_count; i++) {
        JSVarDef *vd = &fd->vars[i];
        if (vd->var_name == name && vd->scope_level == 0) {
            if (is_child_scope(ctx, fd, vd->scope_next,
                               scope_level))
                return i;
        }
    }
    return -1;
}


static JSGlobalVar *find_global_var(JSFunctionDef *fd, JSAtom name)
{
    int i;
    for(i = 0; i < fd->global_var_count; i++) {
        JSGlobalVar *hf = &fd->global_vars[i];
        if (hf->var_name == name)
            return hf;
    }
    return NULL;

}

static JSGlobalVar *find_lexical_global_var(JSFunctionDef *fd, JSAtom name)
{
    JSGlobalVar *hf = find_global_var(fd, name);
    if (hf && hf->is_lexical)
        return hf;
    else
        return NULL;
}

static int find_lexical_decl(JSContext *ctx, JSFunctionDef *fd, JSAtom name,
                             int scope_idx, bool check_catch_var)
{
    while (scope_idx >= 0) {
        JSVarDef *vd = &fd->vars[scope_idx];
        if (vd->var_name == name &&
            (vd->is_lexical || (vd->var_kind == JS_VAR_CATCH &&
                                check_catch_var)))
            return scope_idx;
        scope_idx = vd->scope_next;
    }

    if (fd->is_eval && fd->eval_type == JS_EVAL_TYPE_GLOBAL) {
        if (find_lexical_global_var(fd, name))
            return GLOBAL_VAR_OFFSET;
    }
    return -1;
}

static bool is_in_loop(JSFunctionDef *fd)
{
    for (BlockEnv *top = fd->top_break; top; top = top->prev)
        if (top->label_cont != -1)
            return true;
    return false;
}

static int push_scope(JSParseState *s) {
    if (s->cur_func) {
        JSFunctionDef *fd = s->cur_func;
        int scope = fd->scope_count;
        /* XXX: should check for scope overflow */
        if ((fd->scope_count + 1) > fd->scope_size) {
            int new_size;
            JSVarScope *new_buf;
            /* XXX: potential arithmetic overflow */
            new_size = max_int(fd->scope_count + 1, fd->scope_size * 3 / 2);
            if (fd->scopes == fd->def_scope_array) {
                new_buf = js_realloc(s->ctx, NULL, new_size * sizeof(*fd->scopes));
                if (!new_buf)
                    goto fail;
                memcpy(new_buf, fd->scopes, fd->scope_count * sizeof(*fd->scopes));
            } else {
                new_buf = js_realloc(s->ctx, fd->scopes, new_size * sizeof(*fd->scopes));
                if (!new_buf)
                    goto fail;
            }
            fd->scopes = new_buf;
            fd->scope_size = new_size;
        }
        fd->scope_count++;
        fd->scopes[scope].parent = fd->scope_level;
        fd->scopes[scope].first = fd->scope_first;
        fd->scopes[scope].has_using = 0;
        fd->scopes[scope].is_await_using = 0;
        fd->scopes[scope].is_catch_pattern = 0;
        fd->scopes[scope].in_loop = is_in_loop(fd);
        fd->scopes[scope].using_label_catch = -1;
        fd->scopes[scope].using_label_end = -1;
#ifdef LOKMA_REGISTERS
        fd->scopes[scope].using_entry = NULL;
#endif
        emit_scope_op(s, OP_enter_scope, scope);
        return fd->scope_level = scope;
    }
    return 0;
fail:
    dbuf_set_error(&s->cur_func->byte_code);
    return -1;
}

static int get_first_lexical_var(JSFunctionDef *fd, int scope)
{
    while (scope >= 0) {
        int scope_idx = fd->scopes[scope].first;
        if (scope_idx >= 0)
            return scope_idx;
        scope = fd->scopes[scope].parent;
    }
    return -1;
}

static void pop_scope(JSParseState *s) {
    if (s->cur_func && !dbuf_error(&s->cur_func->byte_code)) {
        /* disable scoped variables */
        JSFunctionDef *fd = s->cur_func;
        int scope = fd->scope_level;
        emit_scope_op(s, OP_leave_scope, scope);
        fd->scope_level = fd->scopes[scope].parent;
        fd->scope_first = get_first_lexical_var(fd, fd->scope_level);
    }
}

/// Leaves the scopes from `scope` up to `scope_stop`. `turn_op` is for `turn_scope`, whose loop goes on with new variables, all
/// others are left by a jump.
static void close_scopes(JSParseState *s, int scope, int scope_stop, int turn_scope, int turn_op)
{
    while (scope > scope_stop) {
        emit_scope_op(s, scope == turn_scope ? turn_op : OP_leave_scope_jump, scope);
        scope = s->cur_func->scopes[scope].parent;
    }
}

/* return the variable index or -1 if error */
static int add_var(JSContext *ctx, JSFunctionDef *fd, JSAtom name)
{
    JSVarDef *vd;

    /* the local variable indexes are currently stored on 16 bits */
    if (fd->var_count >= JS_MAX_LOCAL_VARS) {
        // XXX: add_var() should take JSParseState *s and use js_parse_error
        JS_ThrowSyntaxError(ctx, "too many variables declared (only %d allowed)",
                            JS_MAX_LOCAL_VARS - 1);
        goto fail;
    }
    if (js_resize_array(ctx, (void **)&fd->vars, sizeof(fd->vars[0]),
                        &fd->var_size, fd->var_count + 1))
        goto fail;
    vd = &fd->vars[fd->var_count++];
    memset(vd, 0, sizeof(*vd));
    vd->var_name = JS_DupAtom(ctx, name);
    vd->func_pool_idx = -1;
    if (update_var_htab(ctx, fd)) {
        JS_FreeAtom(ctx, vd->var_name);
        fd->var_count--;
        goto fail;
    }
    return fd->var_count - 1;
 fail:
    fd->has_compile_error = true;
    return -1;
}

static int add_scope_var(JSContext *ctx, JSFunctionDef *fd, JSAtom name,
                         JSVarKindEnum var_kind)
{
    int idx = add_var(ctx, fd, name);
    if (idx >= 0) {
        JSVarDef *vd = &fd->vars[idx];
        vd->var_kind = var_kind;
        vd->scope_level = fd->scope_level;
        vd->scope_next = fd->scope_first;
        fd->scopes[fd->scope_level].first = idx;
        fd->scope_first = idx;
    }
    return idx;
}

static int add_func_var(JSContext *ctx, JSFunctionDef *fd, JSAtom name)
{
    int idx = fd->func_var_idx;
    if (idx < 0 && (idx = add_var(ctx, fd, name)) >= 0) {
        fd->func_var_idx = idx;
        fd->vars[idx].var_kind = JS_VAR_FUNCTION_NAME;
        if (fd->is_strict_mode)
            fd->vars[idx].is_const = true;
    }
    return idx;
}

/// `arguments` of a function with parameter expressions: a variable next to the parameters, or the parameter of that name.
static int add_arguments_arg(JSContext *ctx, JSFunctionDef *fd)
{
    int idx = find_var_in_scope(ctx, fd, JS_ATOM_arguments, ARG_SCOPE_INDEX);

    if (idx < 0 && (idx = add_var(ctx, fd, JS_ATOM_arguments)) >= 0) {
        fd->vars[idx].scope_next = fd->scopes[ARG_SCOPE_INDEX].first;
        fd->scopes[ARG_SCOPE_INDEX].first = idx;
        fd->vars[idx].scope_level = ARG_SCOPE_INDEX;
        fd->arguments_arg_idx = idx;
    }
    return idx;
}

static int add_arguments_var(JSContext *ctx, JSFunctionDef *fd)
{
    int idx = fd->arguments_var_idx;
    if (fd->has_parameter_expressions)
        return add_arguments_arg(ctx, fd);
    if (idx < 0 && (idx = find_arg(ctx, fd, JS_ATOM_arguments)) >= 0)
        return idx;
    if (idx < 0 && (idx = add_var(ctx, fd, JS_ATOM_arguments)) >= 0) {
        fd->arguments_var_idx = idx;
    }
    return idx;
}

static int add_arg(JSContext *ctx, JSFunctionDef *fd, JSAtom name)
{
    JSVarDef *vd;

    /* the local variable indexes are currently stored on 16 bits */
    if (fd->arg_count >= JS_MAX_LOCAL_VARS) {
        // XXX: add_arg() should take JSParseState *s and use js_parse_error
        JS_ThrowSyntaxError(ctx, "too many parameters in function definition (only %d allowed)",
                            JS_MAX_LOCAL_VARS - 1);
        goto fail;
    }
    if (js_resize_array(ctx, (void **)&fd->args, sizeof(fd->args[0]),
                        &fd->arg_size, fd->arg_count + 1))
        goto fail;
    vd = &fd->args[fd->arg_count++];
    memset(vd, 0, sizeof(*vd));
    vd->var_name = JS_DupAtom(ctx, name);
    vd->func_pool_idx = -1;
    return fd->arg_count - 1;
 fail:
    fd->has_compile_error = true;
    return -1;
}

/* add a global variable definition */
static JSGlobalVar *add_global_var(JSContext *ctx, JSFunctionDef *s,
                                     JSAtom name)
{
    JSGlobalVar *hf;

    if (js_resize_array(ctx, (void **)&s->global_vars,
                        sizeof(s->global_vars[0]),
                        &s->global_var_size, s->global_var_count + 1))
        return NULL;
    hf = &s->global_vars[s->global_var_count++];
    hf->cpool_idx = -1;
    hf->force_init = false;
    hf->is_lexical = false;
    hf->is_const = false;
    hf->scope_level = s->scope_level;
    hf->var_name = JS_DupAtom(ctx, name);
    return hf;
}

typedef enum {
    JS_VAR_DEF_WITH,
    JS_VAR_DEF_LET,
    JS_VAR_DEF_CLASS,
    JS_VAR_DEF_CONST,
    JS_VAR_DEF_FUNCTION_DECL, /* function declaration */
    JS_VAR_DEF_NEW_FUNCTION_DECL, /* async/generator function declaration */
    JS_VAR_DEF_CATCH,
    JS_VAR_DEF_VAR,
    JS_VAR_DEF_FUNCTION_VAR,
    JS_VAR_DEF_USING,
} JSVarDefEnum;

static int js_parse_error_redefinition(JSParseState *s, JSAtom name, JSVarDefEnum type)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    const char *text;

    switch (type) {
    case JS_VAR_DEF_VAR:
        text = "Cannot declare a var variable that shadows a let/const/class variable: '%s'.";
        break;
    case JS_VAR_DEF_FUNCTION_DECL:
    case JS_VAR_DEF_NEW_FUNCTION_DECL:
    case JS_VAR_DEF_FUNCTION_VAR:
        text = "Cannot declare a function that shadows a let/const/class/function variable '%s'.";
        break;
    case JS_VAR_DEF_CLASS:
        text = "Cannot declare a class twice: '%s'.";
        break;
    case JS_VAR_DEF_CONST:
        text = "Cannot declare a const variable twice: '%s'.";
        break;
    case JS_VAR_DEF_USING:
        text = "Cannot declare a using variable twice: '%s'.";
        break;
    default:
        text = "Cannot declare a let variable twice: '%s'.";
        break;
    }
    return js_parse_error(s, text, JS_AtomGetStr(s->ctx, buf, sizeof(buf), name));
}

static int define_var(JSParseState *s, JSFunctionDef *fd, JSAtom name,
                      JSVarDefEnum var_def_type)
{
    JSContext *ctx = s->ctx;
    JSVarDef *vd;
    int idx;

    switch (var_def_type) {
    case JS_VAR_DEF_WITH:
        idx = add_scope_var(ctx, fd, name, JS_VAR_NORMAL);
        break;

    case JS_VAR_DEF_LET:
    case JS_VAR_DEF_CLASS:
    case JS_VAR_DEF_CONST:
    case JS_VAR_DEF_USING:
    case JS_VAR_DEF_FUNCTION_DECL:
    case JS_VAR_DEF_NEW_FUNCTION_DECL:
        idx = find_lexical_decl(ctx, fd, name, fd->scope_first, true);
        if (idx >= 0) {
            if (idx < GLOBAL_VAR_OFFSET) {
                if (fd->vars[idx].scope_level == fd->scope_level) {
                    /* same scope: in non strict mode, functions
                       can be redefined (annex B.3.3.4). */
                    if (!(!fd->is_strict_mode &&
                          var_def_type == JS_VAR_DEF_FUNCTION_DECL &&
                          fd->vars[idx].var_kind == JS_VAR_FUNCTION_DECL)) {
                        goto redef_lex_error;
                    }
                } else if ((fd->vars[idx].var_kind == JS_VAR_CATCH || fd->scopes[fd->vars[idx].scope_level].is_catch_pattern) &&
                           fd->vars[idx].scope_level == fd->scopes[fd->scopes[fd->scope_level].parent].parent) {
                    goto redef_lex_error;
                }
            } else {
                if (fd->scope_level == fd->body_scope) {
                redef_lex_error:
                    /* redefining a scoped var in the same scope: error */
                    return js_parse_error_redefinition(s, name, var_def_type);
                }
            }
        }
        if (var_def_type != JS_VAR_DEF_FUNCTION_DECL &&
            var_def_type != JS_VAR_DEF_NEW_FUNCTION_DECL &&
            fd->scope_level == fd->body_scope &&
            is_parameter(ctx, fd, name)) {
            /* lexical variable redefines a parameter name */
            return js_parse_error_redefinition(s, name, var_def_type);
        }

        if (find_var_in_child_scope(ctx, fd, name, fd->scope_level) >= 0) {
            return js_parse_error_redefinition(s, name, var_def_type);
        }

        if (fd->is_global_var) {
            JSGlobalVar *hf;
            hf = find_global_var(fd, name);
            if (hf && is_child_scope(ctx, fd, hf->scope_level,
                                     fd->scope_level)) {
                return js_parse_error_redefinition(s, name, var_def_type);
            }
        }

        if (fd->is_eval &&
                (fd->eval_type == JS_EVAL_TYPE_GLOBAL ||
                fd->eval_type == JS_EVAL_TYPE_MODULE) &&
                fd->scope_level == fd->body_scope &&
                var_def_type != JS_VAR_DEF_USING) {
            JSGlobalVar *hf;
            hf = add_global_var(s->ctx, fd, name);
            if (!hf)
                return -1;
            hf->is_lexical = true;
            hf->is_const = (var_def_type == JS_VAR_DEF_CONST);
            idx = GLOBAL_VAR_OFFSET;
        } else {
            JSVarKindEnum var_kind;
            if (var_def_type == JS_VAR_DEF_FUNCTION_DECL)
                var_kind = JS_VAR_FUNCTION_DECL;
            else if (var_def_type == JS_VAR_DEF_NEW_FUNCTION_DECL)
                var_kind = JS_VAR_NEW_FUNCTION_DECL;
            else if (var_def_type == JS_VAR_DEF_USING)
                var_kind = JS_VAR_USING;
            else
                var_kind = JS_VAR_NORMAL;
            idx = add_scope_var(ctx, fd, name, var_kind);
            if (idx >= 0) {
                vd = &fd->vars[idx];
                vd->is_lexical = 1;
                vd->is_const = (var_def_type == JS_VAR_DEF_CONST ||
                                var_def_type == JS_VAR_DEF_USING);
            }
        }
        break;

    case JS_VAR_DEF_CATCH:
        idx = add_scope_var(ctx, fd, name, JS_VAR_CATCH);
        break;

    case JS_VAR_DEF_VAR:
    case JS_VAR_DEF_FUNCTION_VAR:
        if (find_lexical_decl(ctx, fd, name, fd->scope_first,
                              false) >= 0) {
       invalid_lexical_redefinition:
            /* error to redefine a var that inside a lexical scope */
            return js_parse_error_redefinition(s, name, var_def_type);
        }
        if (fd->is_global_var) {
            JSGlobalVar *hf;
            hf = find_global_var(fd, name);
            if (hf && (hf->is_lexical || hf->cpool_idx >= 0) &&
                fd->eval_type == JS_EVAL_TYPE_MODULE) {
                goto invalid_lexical_redefinition;
            }
            hf = add_global_var(s->ctx, fd, name);
            if (!hf)
                return -1;
            idx = GLOBAL_VAR_OFFSET;
        } else {
            /* if the variable already exists, don't add it again  */
            idx = find_var(ctx, fd, name);
            if (idx >= 0)
                break;
            idx = add_var(ctx, fd, name);
            if (idx >= 0) {
                if (name == JS_ATOM_arguments && fd->has_arguments_binding) {
                    if (!fd->has_parameter_expressions)
                        fd->arguments_var_idx = idx;
                    else if (add_arguments_arg(ctx, fd) < 0)
                        return -1;
                }
                fd->vars[idx].scope_next = fd->scope_level;
            }
        }
        break;
    default:
        abort();
    }
    return idx;
}

/* add a private field variable in the current scope */
static int add_private_class_field(JSParseState *s, JSFunctionDef *fd,
                                   JSAtom name, JSVarKindEnum var_kind, bool is_static)
{
    JSContext *ctx = s->ctx;
    JSVarDef *vd;
    int idx;

    idx = add_scope_var(ctx, fd, name, var_kind);
    if (idx < 0)
        return idx;
    vd = &fd->vars[idx];
    vd->is_lexical = 1;
    vd->is_const = 1;
    vd->is_static_private = is_static;
    return idx;
}

static __exception int js_parse_expr(JSParseState *s);
static __exception int js_parse_function_decl(JSParseState *s,
                                              JSParseFunctionEnum func_type,
                                              JSFunctionKindEnum func_kind,
                                              JSAtom func_name, const uint8_t *ptr,
                                              int start_line, int start_col);
static JSFunctionDef *js_parse_function_class_fields_init(JSParseState *s);
static __exception int js_parse_function_decl2(JSParseState *s,
                                               JSParseFunctionEnum func_type,
                                               JSFunctionKindEnum func_kind,
                                               JSAtom func_name,
                                               const uint8_t *ptr,
                                               int function_line_num,
                                               int function_col_num,
                                               JSParseExportEnum export_flag,
                                               JSFunctionDef **pfd);
static __exception int js_parse_assign_expr2(JSParseState *s, int parse_flags);
static __exception int js_parse_assign_expr(JSParseState *s);
static __exception int js_parse_unary(JSParseState *s, int parse_flags);
static void push_break_entry(JSFunctionDef *fd, BlockEnv *be,
                             JSAtom label_name,
                             int label_break, int label_cont,
                             int drop_count);
static void pop_break_entry(JSFunctionDef *fd);
static JSExportEntry *add_export_entry(JSParseState *s, JSModuleDef *m,
                                       JSAtom local_name, JSAtom export_name,
                                       JSExportTypeEnum export_type);

/* Note: all the fields are already sealed except length */
static int seal_template_obj(JSContext *ctx, JSValue obj)
{
    JSObject *p;
    JSShapeProperty *prs;

    p = JS_VALUE_GET_OBJ(obj);
    prs = find_own_property1(p, JS_ATOM_length);
    if (prs) {
        if (js_update_property_flags(ctx, p, &prs,
                                     prs->flags & ~(JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE)))
            return -1;
    }
    p->extensible = false;
    return 0;
}

static __exception int js_parse_template(JSParseState *s, int call, int *argc)
{
    JSContext *ctx = s->ctx;
    JSValue raw_array, template_object;
    JSToken cooked;
    int depth, ret;

    raw_array = JS_UNDEFINED; /* avoid warning */
    template_object = JS_UNDEFINED; /* avoid warning */
    if (call) {
        /* Create a template object: an array of cooked strings */
        /* Create an array of raw strings and store it to the raw property */
        template_object = JS_NewArray(ctx);
        if (JS_IsException(template_object))
            return -1;
        //        pool_idx = s->cur_func->cpool_count;
        ret = emit_push_const(s, template_object, 0);
        JS_FreeValue(ctx, template_object);
        if (ret)
            return -1;
        raw_array = JS_NewArray(ctx);
        if (JS_IsException(raw_array))
            return -1;
        if (JS_DefinePropertyValue(ctx, template_object, JS_ATOM_raw,
                                   raw_array, JS_PROP_THROW) < 0) {
            return -1;
        }
    }

    depth = 0;
    while (s->token.val == TOK_TEMPLATE) {
        const uint8_t *p = s->token.ptr + 1;
        cooked = s->token;
        if (call) {
            if (JS_DefinePropertyValueUint32(ctx, raw_array, depth,
                                             js_dup(s->token.u.str.str),
                                             JS_PROP_ENUMERABLE | JS_PROP_THROW) < 0) {
                return -1;
            }
            /* re-parse the string with escape sequences but do not throw a
               syntax error if it contains invalid sequences
             */
            if (js_parse_string(s, '`', false, p, &cooked, &p)) {
                if (JS_HasException(ctx))
                    return -1;
                cooked.u.str.str = JS_UNDEFINED;
            }
            if (JS_DefinePropertyValueUint32(ctx, template_object, depth,
                                             cooked.u.str.str,
                                             JS_PROP_ENUMERABLE | JS_PROP_THROW) < 0) {
                return -1;
            }
        } else {
            JSString *str;
            /* re-parse the string with escape sequences and throw a
               syntax error if it contains invalid sequences
             */
            JS_FreeValue(ctx, s->token.u.str.str);
            s->token.u.str.str = JS_UNDEFINED;
            if (js_parse_string(s, '`', true, p, &cooked, &p))
                return -1;
            str = JS_VALUE_GET_STRING(cooked.u.str.str);
            if (js_text_length(str) != 0 || depth == 0) {
                ret = emit_push_const(s, cooked.u.str.str, 1);
                JS_FreeValue(s->ctx, cooked.u.str.str);
                if (ret)
                    return -1;
                if (depth == 0) {
                    if (s->token.u.str.sep == '`')
                        goto done1;
                    emit_mark(s, JS_MARK_TEMPLATE, 0);
                } else {
                    emit_mark(s, JS_MARK_TEMPLATE_JOIN, 0);
                    emit_op(s, OP_add);
                }
                depth++;
            } else {
                JS_FreeValue(s->ctx, cooked.u.str.str);
            }
        }
        if (s->token.u.str.sep == '`')
            goto done;
        if (next_token(s))
            return -1;
        if (js_parse_expr(s))
            return -1;
        if (!call) {
            // ToString now, before the next substitution (ECMA-262 13.2.8.6);
            // OP_add throws on symbols, like ToString
            emit_mark(s, JS_MARK_TEMPLATE_JOIN, 0);
            emit_op(s, OP_to_propkey);
            emit_op(s, OP_add);
        }
        depth++;
        if (s->token.val != '}') {
            return js_parse_error(s, "expected '}' after template expression");
        }
        free_token(s, &s->token);
        /* Resume TOK_TEMPLATE parsing (s->token.line_num and
         * s->token.ptr are OK) */
        s->got_lf = false;
        s->last_line_num = s->token.line_num;
        s->last_col_num = s->token.col_num;
        if (js_parse_template_part(s, s->buf_ptr))
            return -1;
    }
    return js_parse_expect(s, TOK_TEMPLATE);

 done:
    if (call) {
        /* Seal the objects */
        if (seal_template_obj(ctx, raw_array) || seal_template_obj(ctx, template_object))
            return -1;
        *argc = depth + 1;
    } else {
        emit_mark(s, JS_MARK_TEMPLATE_END, 0);
    }
 done1:
    return next_token(s);
}


#define PROP_TYPE_IDENT 0
#define PROP_TYPE_VAR   1
#define PROP_TYPE_GET   2
#define PROP_TYPE_SET   3
#define PROP_TYPE_STAR  4
#define PROP_TYPE_ASYNC 5
#define PROP_TYPE_ASYNC_STAR 6

#define PROP_TYPE_PRIVATE (1 << 4)

static bool token_is_ident(int tok)
{
    /* Accept keywords and reserved words as property names */
    return (tok == TOK_IDENT ||
            (tok >= TOK_FIRST_KEYWORD &&
             tok <= TOK_LAST_KEYWORD));
}

static void js_callee_pos(JSParseState *s, int *line_num, int *col_num)
{
    if (token_is_ident(s->last_token_val) ||
        s->last_token_val == TOK_PRIVATE_NAME) {
        *line_num = s->last_line_num;
        *col_num = s->last_col_num;
    }
}

/* if the property is an expression, name = JS_ATOM_NULL */
static int __exception js_parse_property_name(JSParseState *s,
                                              JSAtom *pname,
                                              bool allow_method, bool allow_var,
                                              bool allow_private)
{
    int is_private = 0;
    bool is_non_reserved_ident;
    JSAtom name;
    int prop_type;

    prop_type = PROP_TYPE_IDENT;
    if (allow_method) {
        if (token_is_pseudo_keyword(s, JS_ATOM_get)
        ||  token_is_pseudo_keyword(s, JS_ATOM_set)) {
            /* get x(), set x() */
            name = JS_DupAtom(s->ctx, s->token.u.ident.atom);
            if (next_token(s))
                goto fail1;
            if (s->token.val == ':' || s->token.val == ',' ||
                s->token.val == '}' || s->token.val == '(' ||
                s->token.val == '=' || s->token.val == ';' ||
                (s->token.val == '*' && s->got_lf)) {
                is_non_reserved_ident = true;
                goto ident_found;
            }
            prop_type = PROP_TYPE_GET + (name == JS_ATOM_set);
            JS_FreeAtom(s->ctx, name);
        } else if (s->token.val == '*') {
            if (next_token(s))
                goto fail;
            prop_type = PROP_TYPE_STAR;
        } else if (token_is_pseudo_keyword(s, JS_ATOM_async) &&
                   peek_token(s, true) != '\n') {
            name = JS_DupAtom(s->ctx, s->token.u.ident.atom);
            if (next_token(s))
                goto fail1;
            if (s->token.val == ':' || s->token.val == ',' ||
                s->token.val == '}' || s->token.val == '(' ||
                s->token.val == '=' || s->token.val == ';') {
                is_non_reserved_ident = true;
                goto ident_found;
            }
            JS_FreeAtom(s->ctx, name);
            if (s->token.val == '*') {
                if (next_token(s))
                    goto fail;
                prop_type = PROP_TYPE_ASYNC_STAR;
            } else {
                prop_type = PROP_TYPE_ASYNC;
            }
        }
    }

    if (token_is_ident(s->token.val)) {
        /* variable can only be a non-reserved identifier */
        is_non_reserved_ident =
            (s->token.val == TOK_IDENT && !s->token.u.ident.is_reserved);
        /* keywords and reserved words have a valid atom */
        name = JS_DupAtom(s->ctx, s->token.u.ident.atom);
        if (next_token(s))
            goto fail1;
    ident_found:
        if (is_non_reserved_ident &&
            prop_type == PROP_TYPE_IDENT && allow_var) {
            if (!(s->token.val == ':' ||
                  (s->token.val == '(' && allow_method))) {
                prop_type = PROP_TYPE_VAR;
            }
        }
    } else if (s->token.val == TOK_STRING) {
        name = JS_ValueToAtom(s->ctx, s->token.u.str.str);
        if (name == JS_ATOM_NULL)
            goto fail;
        if (next_token(s))
            goto fail1;
    } else if (s->token.val == TOK_NUMBER) {
        JSValue val;
        val = s->token.u.num.val;
        name = JS_ValueToAtom(s->ctx, val);
        if (name == JS_ATOM_NULL)
            goto fail;
        if (next_token(s))
            goto fail1;
    } else if (s->token.val == '[') {
        if (next_token(s))
            goto fail;
        if (js_parse_expr(s))
            goto fail;
        if (js_parse_expect(s, ']'))
            goto fail;
        name = JS_ATOM_NULL;
    } else if (s->token.val == TOK_PRIVATE_NAME && allow_private) {
        name = JS_DupAtom(s->ctx, s->token.u.ident.atom);
        if (next_token(s))
            goto fail1;
        is_private = PROP_TYPE_PRIVATE;
    } else {
        goto invalid_prop;
    }
    if (prop_type != PROP_TYPE_IDENT && prop_type != PROP_TYPE_VAR &&
        s->token.val != '(') {
        JS_FreeAtom(s->ctx, name);
    invalid_prop:
        js_parse_error(s, "invalid property name");
        goto fail;
    }
    *pname = name;
    return prop_type | is_private;
 fail1:
    JS_FreeAtom(s->ctx, name);
 fail:
    *pname = JS_ATOM_NULL;
    return -1;
}

typedef struct JSParsePos {
    int last_line_num;
    int last_col_num;
    int last_token_val;
    int line_num;
    int col_num;
    bool got_lf;
    const uint8_t *ptr;
    const uint8_t *line_start;
    const uint8_t *eol;
    const uint8_t *mark;
    const uint8_t *col_line;
    const uint8_t *col_ptr;
    int col_surplus;
} JSParsePos;

static int js_parse_get_pos(JSParseState *s, JSParsePos *sp)
{
    sp->last_line_num = s->last_line_num;
    sp->last_col_num = s->last_col_num;
    sp->last_token_val = s->last_token_val;
    sp->line_num = s->token.line_num;
    sp->col_num = s->token.col_num;
    sp->ptr = s->token.ptr;
    sp->line_start = s->line_start;
    sp->eol = s->eol;
    sp->mark = s->mark;
    sp->col_line = s->col_line;
    sp->col_ptr = s->col_ptr;
    sp->col_surplus = s->col_surplus;
    sp->got_lf = s->got_lf;
    return 0;
}

static __exception int js_parse_seek_token(JSParseState *s, const JSParsePos *sp)
{
    s->token.line_num = sp->last_line_num;
    s->token.col_num = sp->last_col_num;
    s->line_num = sp->line_num;
    s->col_num = sp->col_num;
    s->buf_ptr = sp->ptr;
    s->asks_at = (uintptr_t)s->buf_ptr + 0x10000;
    s->line_start = sp->line_start;
    s->eol = sp->eol;
    s->mark = sp->mark;
    s->col_line = sp->col_line;
    s->col_ptr = sp->col_ptr;
    s->col_surplus = sp->col_surplus;
    s->got_lf = sp->got_lf;
    if (next_token(s))
        return -1;
    s->last_token_val = sp->last_token_val;
    return 0;
}

/* return true if a regexp literal is allowed after this token */
static bool is_regexp_allowed(int tok)
{
    switch (tok) {
    case TOK_NUMBER:
    case TOK_STRING:
    case TOK_REGEXP:
    case TOK_DEC:
    case TOK_INC:
    case TOK_NULL:
    case TOK_FALSE:
    case TOK_TRUE:
    case TOK_THIS:
    case TOK_PRIVATE_NAME:
    case ')':
    case ']':
    case '}': /* XXX: regexp may occur after */
    case TOK_IDENT:
        return false;
    default:
        return true;
    }
}

#define SKIP_HAS_SEMI       (1 << 0)
#define SKIP_HAS_ELLIPSIS   (1 << 1)
#define SKIP_HAS_ASSIGNMENT (1 << 2)
#define SKIP_HAS_COMPUTED_KEY (1 << 3)

/* XXX: improve speed with early bailout */
/* XXX: no longer works if regexps are present. Could use previous
   regexp parsing heuristics to handle most cases */
/// Drops an error of a look at the tokens ahead, which the parser finds again when it comes there. Running out of memory is not dropped:
/// it says so to the parser, which stops at its next token. A stop that the host wants stays as it is, and the look is over: returns true.
static bool js_parse_forget_error(JSParseState *s)
{
    if (js_is_stopped(s->ctx))
        return true;
    if (js_ran_out_of_memory(s->ctx) && s->cur_func)
        dbuf_set_error(&s->cur_func->byte_code);
    JS_FreeValue(s->ctx, JS_GetException(s->ctx));
    return false;
}

/// Looks behind the closing bracket and goes back. `*ptok` is the token there, `*pbits` what lies between the brackets. If it fails, the parser is
/// not back at its token, so nothing may be read on.
static __exception int js_parse_skip_parens_token(JSParseState *s, int *ptok, int *pbits, bool no_line_terminator)
{
    char state[256];
    size_t level = 0;
    JSParsePos pos;
    int last_tok, tok = TOK_EOF;
    int c, tok_len, bits = 0;

    /* protect from underflow */
    state[level++] = 0;

    js_parse_get_pos(s, &pos);
    last_tok = 0;
    for (;;) {
        switch(s->token.val) {
        case '(':
        case '[':
        case '{':
            if (level >= sizeof(state))
                goto done;
            if (s->token.val == '[' && state[level - 1] == '{' && (last_tok == '{' || last_tok == ','))
                bits |= SKIP_HAS_COMPUTED_KEY;
            state[level++] = s->token.val;
            break;
        case ')':
            if (state[--level] != '(')
                goto done;
            break;
        case ']':
            if (state[--level] != '[')
                goto done;
            break;
        case '}':
            c = state[--level];
            if (c == '`') {
                /* continue the parsing of the template */
                free_token(s, &s->token);
                /* Resume TOK_TEMPLATE parsing (s->token.line_num and
                 * s->token.ptr are OK) */
                s->got_lf = false;
                s->last_line_num = s->token.line_num;
                s->last_col_num = s->token.col_num;
                if (js_parse_template_part(s, s->buf_ptr)) {
                    js_parse_forget_error(s);
                    goto done;
                }
                goto handle_template;
            } else if (c != '{') {
                goto done;
            }
            break;
        case TOK_TEMPLATE:
        handle_template:
            if (s->token.u.str.sep != '`') {
                /* '${' inside the template : closing '}' and continue
                   parsing the template */
                if (level >= sizeof(state))
                    goto done;
                state[level++] = '`';
            }
            break;
        case TOK_EOF:
            goto done;
        case ';':
            if (level == 2) {
                bits |= SKIP_HAS_SEMI;
            }
            break;
        case TOK_ELLIPSIS:
            if (level == 2) {
                bits |= SKIP_HAS_ELLIPSIS;
            }
            break;
        case '=':
            bits |= SKIP_HAS_ASSIGNMENT;
            break;

        case TOK_DIV_ASSIGN:
            tok_len = 2;
            goto parse_regexp;
        case '/':
            tok_len = 1;
        parse_regexp:
            if (is_regexp_allowed(last_tok)) {
                const uint8_t *next = s->buf_ptr;
                s->buf_ptr -= tok_len;
                if (js_parse_regexp(s)) {
                    if (js_parse_forget_error(s))
                        goto done;
                    s->buf_ptr = next;
                }
            }
            break;
        }
        /* last_tok is only used to recognize regexps */
        if (last_tok == '.' ||
            (last_tok == TOK_QUESTION_MARK_DOT && s->token.val != '(' && s->token.val != '[') ||
            (s->token.val == TOK_TEMPLATE && s->token.u.str.sep == '`')) {
            last_tok = TOK_IDENT;
        } else if (s->token.val == TOK_IDENT &&
                   (token_is_pseudo_keyword(s, JS_ATOM_of) ||
                    token_is_pseudo_keyword(s, JS_ATOM_yield))) {
            last_tok = TOK_OF;
        } else {
            last_tok = s->token.val;
        }
        if (next_token(s)) {
            js_parse_forget_error(s);
            break;
        }
        if (level <= 1) {
            tok = s->token.val;
            if (token_is_pseudo_keyword(s, JS_ATOM_of))
                tok = TOK_OF;
            if (no_line_terminator && s->last_line_num != s->token.line_num)
                tok = '\n';
            break;
        }
    }
 done:
    if (pbits) {
        *pbits = bits;
    }
    *ptok = tok;
    return js_parse_seek_token(s, &pos);
}

static void set_object_name(JSParseState *s, JSAtom name)
{
    JSFunctionDef *fd = s->cur_func;
    int opcode;

    opcode = get_prev_opcode(fd);
    if (opcode == OP_set_name) {
        /* XXX: should free atom after OP_set_name? */
        fd->byte_code.size = fd->last_opcode_pos;
        fd->last_opcode_pos = -1;
        emit_op(s, OP_set_name);
        emit_atom(s, name);
    } else if (opcode == OP_set_class_name) {
        int define_class_pos;
        JSAtom atom;
        define_class_pos = fd->last_opcode_pos + 1 -
            get_u32(fd->byte_code.buf + fd->last_opcode_pos + 1);
        assert(fd->byte_code.buf[define_class_pos] == OP_define_class);
        /* for consistency we free the previous atom which is
           JS_ATOM_empty_string */
        atom = get_u32(fd->byte_code.buf + define_class_pos + 1);
        JS_FreeAtom(s->ctx, atom);
        put_u32(fd->byte_code.buf + define_class_pos + 1,
                JS_DupAtom(s->ctx, name));
        fd->last_opcode_pos = -1;
    }
}

static void set_object_name_computed(JSParseState *s)
{
    JSFunctionDef *fd = s->cur_func;
    int opcode;

    opcode = get_prev_opcode(fd);
    if (opcode == OP_set_name) {
        /* XXX: should free atom after OP_set_name? */
        fd->byte_code.size = fd->last_opcode_pos;
        fd->last_opcode_pos = -1;
        emit_op(s, OP_set_name_computed);
    } else if (opcode == OP_set_class_name) {
        int define_class_pos;
        define_class_pos = fd->last_opcode_pos + 1 -
            get_u32(fd->byte_code.buf + fd->last_opcode_pos + 1);
        assert(fd->byte_code.buf[define_class_pos] == OP_define_class);
        fd->byte_code.buf[define_class_pos] = OP_define_class_computed;
        fd->last_opcode_pos = -1;
    }
}

/// The fields at the start of an object literal whose values wait on the stack.
typedef struct JSLiteralFields {
    JSAtom names[32];
    int count;
    /// The object is made, so what follows is defined on it.
    bool is_made;
} JSLiteralFields;

/// Whether the next field can wait for its object. A number has its place in front of the names, and a name that comes twice only one. The
/// fields of the literals around wait as well, and a deep literal must not fill the stack of its function with them.
static bool js_field_can_wait(const JSParseState *s, const JSLiteralFields *fields, JSAtom name)
{
    if (fields->is_made || fields->count == countof(fields->names) || name == JS_ATOM_NULL || __JS_AtomIsTaggedInt(name)
        || s->cur_func->waiting_fields >= 1000)
        return false;
    for (int i = 0; i < fields->count; i++)
        if (fields->names[i] == name)
            return false;
    return true;
}

static void js_make_literal(JSParseState *s, JSLiteralFields *fields)
{
    if (fields->is_made)
        return;
    fields->is_made = true;
    s->cur_func->waiting_fields -= fields->count;
    if (!fields->count) {
        emit_op(s, OP_object);
        return;
    }
    emit_op(s, OP_make_object);
    emit_u16(s, fields->count);
    for (int i = 0; i < fields->count; i++) {
        emit_op(s, OP_name_field);
        emit_atom(s, fields->names[i]);
    }
}

static __exception int js_parse_object_fields(JSParseState *s, JSLiteralFields *fields);

static __exception int js_parse_object_literal(JSParseState *s)
{
    JSLiteralFields fields = { .count = 0 };
    int ret = js_parse_object_fields(s, &fields);

    for (int i = 0; i < fields.count; i++)
        JS_FreeAtom(s->ctx, fields.names[i]);
    return ret;
}

static __exception int js_parse_object_fields(JSParseState *s, JSLiteralFields *fields)
{
    JSAtom name = JS_ATOM_NULL;
    const uint8_t *start_ptr;
    int start_line, start_col, prop_type;
    bool has_proto;

    if (next_token(s))
        goto fail;
    has_proto = false;
    while (s->token.val != '}') {
        /* specific case for getter/setter */
        start_ptr = s->token.ptr;
        start_line = s->token.line_num;
        start_col = s->token.col_num;

        if (s->token.val == TOK_ELLIPSIS) {
            js_make_literal(s, fields);
            if (next_token(s))
                return -1;
            if (js_parse_assign_expr(s))
                return -1;
            emit_op(s, OP_null);  /* dummy excludeList */
            emit_op(s, OP_copy_data_properties);
            emit_u8(s, 2 | (1 << 2) | (0 << 5));
            emit_op(s, OP_drop); /* pop excludeList */
            emit_op(s, OP_drop); /* pop src object */
            goto next;
        }

        if (s->token.val == '[' || s->token.val == '*' || token_is_pseudo_keyword(s, JS_ATOM_get) ||
            token_is_pseudo_keyword(s, JS_ATOM_set) || token_is_pseudo_keyword(s, JS_ATOM_async))
            js_make_literal(s, fields);
        int name_line = s->token.line_num, name_col = s->token.col_num;
        prop_type = js_parse_property_name(s, &name, true, true, false);
        if (prop_type < 0)
            goto fail;
        if (s->token.val == '(' || (name == JS_ATOM___proto__ && prop_type != PROP_TYPE_VAR) || !js_field_can_wait(s, fields, name))
            js_make_literal(s, fields);

        if (prop_type == PROP_TYPE_VAR) {
            /* shortcut for x: x */
            emit_source_loc_at(s, name_line, name_col);
            emit_op(s, OP_scope_get_var);
            emit_atom(s, name);
            emit_u16(s, s->cur_func->scope_level);
            if (!fields->is_made)
                goto waits;
            emit_op(s, OP_define_field);
            emit_atom(s, name);
        } else if (s->token.val == '(') {
            bool is_getset = (prop_type == PROP_TYPE_GET ||
                              prop_type == PROP_TYPE_SET);
            JSParseFunctionEnum func_type;
            JSFunctionKindEnum func_kind;
            int op_flags;

            func_kind = JS_FUNC_NORMAL;
            if (is_getset) {
                func_type = JS_PARSE_FUNC_GETTER + prop_type - PROP_TYPE_GET;
            } else {
                func_type = JS_PARSE_FUNC_METHOD;
                if (prop_type == PROP_TYPE_STAR)
                    func_kind = JS_FUNC_GENERATOR;
                else if (prop_type == PROP_TYPE_ASYNC)
                    func_kind = JS_FUNC_ASYNC;
                else if (prop_type == PROP_TYPE_ASYNC_STAR)
                    func_kind = JS_FUNC_ASYNC_GENERATOR;
            }
            if (js_parse_function_decl(s, func_type, func_kind, JS_ATOM_NULL,
                                       start_ptr, start_line, start_col))
                goto fail;
            if (name == JS_ATOM_NULL) {
                emit_op(s, OP_define_method_computed);
            } else {
                emit_op(s, OP_define_method);
                emit_atom(s, name);
            }
            if (is_getset) {
                op_flags = OP_DEFINE_METHOD_GETTER +
                    prop_type - PROP_TYPE_GET;
            } else {
                op_flags = OP_DEFINE_METHOD_METHOD;
            }
            emit_u8(s, op_flags | OP_DEFINE_METHOD_ENUMERABLE);
        } else {
            if (js_parse_expect(s, ':'))
                goto fail;
            if (name == JS_ATOM_NULL)
                emit_op(s, OP_to_propkey);
            if (js_parse_assign_expr(s))
                goto fail;
            if (name == JS_ATOM_NULL) {
                set_object_name_computed(s);
                emit_op(s, OP_define_array_el);
                emit_op(s, OP_drop);
            } else if (name == JS_ATOM___proto__) {
                if (has_proto) {
                    js_parse_error(s, "duplicate __proto__ property name");
                    goto fail;
                }
                emit_op(s, OP_set_proto);
                has_proto = true;
            } else {
                set_object_name(s, name);
                if (!fields->is_made) {
                waits:
                    fields->names[fields->count++] = name;
                    s->cur_func->waiting_fields++;
                    goto next;
                }
                emit_op(s, OP_define_field);
                emit_atom(s, name);
            }
        }
        JS_FreeAtom(s->ctx, name);
    next:
        name = JS_ATOM_NULL;
        if (s->token.val != ',')
            break;
        if (next_token(s))
            goto fail;
    }
    js_make_literal(s, fields);
    if (s->token.val != '}') {
        js_parse_error_unexpected(s, ". Expected '}' to end an object literal.");
        goto fail;
    }
    if (next_token(s))
        goto fail;
    return 0;
 fail:
    JS_FreeAtom(s->ctx, name);
    return -1;
}

/* allow the 'in' binary operator */
#define PF_IN_ACCEPTED  (1 << 0)
/* allow function calls parsing in js_parse_postfix_expr() */
#define PF_POSTFIX_CALL (1 << 1)
/* allow the exponentiation operator in js_parse_unary() */
#define PF_POW_ALLOWED  (1 << 2)
/* forbid the exponentiation operator in js_parse_unary() */
#define PF_POW_FORBIDDEN (1 << 3)
#define PF_AWAIT_USING   (1 << 4)

static __exception int js_parse_postfix_expr(JSParseState *s, int parse_flags);

static __exception int js_parse_left_hand_side_expr(JSParseState *s)
{
    return js_parse_postfix_expr(s, PF_POSTFIX_CALL);
}

/* find field in the current scope */
static int find_private_class_field(JSContext *ctx, JSFunctionDef *fd,
                                    JSAtom name, int scope_level)
{
    int idx;
    idx = fd->scopes[scope_level].first;
    while (idx != -1) {
        if (fd->vars[idx].scope_level != scope_level)
            break;
        if (fd->vars[idx].var_name == name)
            return idx;
        idx = fd->vars[idx].scope_next;
    }
    return -1;
}

/* initialize the class fields, called by the constructor. Note:
   super() can be called in an arrow function, so <this> and
   <class_fields_init> can be variable references */
static void emit_class_field_init(JSParseState *s)
{
    int label_next;

    emit_op(s, OP_scope_get_var);
    emit_atom(s, JS_ATOM_class_fields_init);
    emit_u16(s, s->cur_func->scope_level);

    /* no need to call the class field initializer if not defined */
    emit_op(s, OP_dup);
    label_next = emit_goto(s, OP_if_false, -1);

    emit_op(s, OP_scope_get_var);
    emit_atom(s, JS_ATOM_this);
    emit_u16(s, 0);

    emit_op(s, OP_swap);

    emit_op(s, OP_call_method);
    emit_u16(s, 0);

    emit_label(s, label_next);
    emit_op(s, OP_drop);
}

/* build a private setter function name from the private getter name */
static JSAtom get_private_setter_name(JSContext *ctx, JSAtom name)
{
    return js_atom_concat_str(ctx, name, "<set>");
}

typedef struct {
    JSFunctionDef *fields_init_fd;
    int computed_fields_count;
    bool need_brand;
    int brand_push_pos;
    bool is_static;
} ClassFieldsDef;

static __exception int emit_class_init_start(JSParseState *s,
                                             ClassFieldsDef *cf)
{
    int label_add_brand;

    cf->fields_init_fd = js_parse_function_class_fields_init(s);
    if (!cf->fields_init_fd)
        return -1;

    s->cur_func = cf->fields_init_fd;

    if (!cf->is_static) {
        /* add the brand to the newly created instance */
        /* XXX: would be better to add the code only if needed, maybe in a
           later pass */
        emit_op(s, OP_push_false); /* will be patched later */
        cf->brand_push_pos = cf->fields_init_fd->last_opcode_pos;
        label_add_brand = emit_goto(s, OP_if_false, -1);

        emit_op(s, OP_scope_get_var);
        emit_atom(s, JS_ATOM_this);
        emit_u16(s, 0);

        emit_op(s, OP_scope_get_var);
        emit_atom(s, JS_ATOM_home_object);
        emit_u16(s, 0);

        emit_op(s, OP_add_brand);

        emit_label(s, label_add_brand);
    }
    s->cur_func = s->cur_func->parent;
    return 0;
}

/// Whether an initializer of a class makes or calls a function, so that a field may be one that holds the object.
static bool js_fields_may_hold_self(const JSFunctionDef *fd)
{
    const uint8_t *code = fd->byte_code.buf;

    for (size_t at = 0; at < fd->byte_code.size; at += opcode_info[code[at]].size)
        if (code[at] == OP_fclosure || code[at] == OP_call || code[at] == OP_call_method || code[at] == OP_apply)
            return true;
    return false;
}

static void emit_class_init_end(JSParseState *s, ClassFieldsDef *cf)
{
    int cpool_idx;

    s->cur_func = cf->fields_init_fd;
    if (!cf->is_static && js_fields_may_hold_self(cf->fields_init_fd)) {
        emit_op(s, OP_special_object);
        emit_u8(s, OP_SPECIAL_OBJECT_HOLDS_SELF);
        emit_op(s, OP_drop);
    }
    emit_op(s, OP_return_undef);
    s->cur_func = s->cur_func->parent;

    cpool_idx = cpool_add(s, JS_NULL);
    cf->fields_init_fd->parent_cpool_idx = cpool_idx;
    emit_op(s, OP_fclosure);
    emit_u32(s, cpool_idx);
    emit_op(s, OP_set_home_object);
}

static void emit_return(JSParseState *s, bool hasval);
static void emit_return_awaited(JSParseState *s, bool hasval);

static JSFunctionDef *js_new_function_def(JSContext *ctx,
                                          JSFunctionDef *parent,
                                          bool is_eval,
                                          bool is_func_expr,
                                          const char *filename,
                                          int line_num,
                                          int col_num);

static __exception int js_parse_class_default_ctor(JSParseState *s,
                                                   bool has_super,
                                                   JSFunctionDef **pfd)
{
    JSParseFunctionEnum func_type;
    JSFunctionDef *fd = s->cur_func;

    fd = js_new_function_def(s->ctx, fd, false, false, s->filename,
                             s->token.line_num, s->token.col_num);
    if (!fd)
        return -1;

    s->cur_func = fd;
    fd->has_home_object = true;
    fd->super_allowed = true;
    fd->has_prototype = false;
    fd->has_this_binding = true;
    fd->new_target_allowed = true;

    push_scope(s);  /* enter body scope */
    fd->body_scope = fd->scope_level;
    if (has_super) {
        fd->is_derived_class_constructor = true;
        fd->super_call_allowed = true;
        fd->arguments_allowed = true;
        fd->has_arguments_binding = true;
        func_type = JS_PARSE_FUNC_DERIVED_CLASS_CONSTRUCTOR;
        emit_op(s, OP_init_ctor);
        // TODO(bnoordhuis) roll into OP_init_ctor
        emit_op(s, OP_scope_put_var_init);
        emit_atom(s, JS_ATOM_this);
        emit_u16(s, 0);
        emit_class_field_init(s);
    } else {
        func_type = JS_PARSE_FUNC_CLASS_CONSTRUCTOR;
        /* error if not invoked as a constructor */
        emit_op(s, OP_check_ctor);
        emit_class_field_init(s);
    }

    fd->func_kind = JS_FUNC_NORMAL;
    fd->func_type = func_type;
    emit_return(s, false);

    s->cur_func = fd->parent;
    if (pfd)
        *pfd = fd;

    int idx;
    /* the real object will be set at the end of the compilation */
    idx = cpool_add(s, JS_NULL);
    fd->parent_cpool_idx = idx;

    return 0;
}


static __exception int js_parse_class(JSParseState *s, bool is_class_expr,
                                      JSParseExportEnum export_flag)
{
    JSContext *ctx = s->ctx;
    JSFunctionDef *fd = s->cur_func;
    JSAtom name = JS_ATOM_NULL, class_name = JS_ATOM_NULL, class_name1;
    JSAtom class_var_name = JS_ATOM_NULL;
    JSFunctionDef *method_fd, *ctor_fd;
    int class_name_var_idx, prop_type, ctor_cpool_offset;
    int class_flags = 0, i, define_class_offset;
    bool is_static, is_private, is_strict_mode;
    const uint8_t *class_start_ptr = s->token.ptr;
    const uint8_t *start_ptr;
    ClassFieldsDef class_fields[2];
    JSSourceLoc class_loc = js_token_loc(s), heritage_loc = { 0 };

    /* classes are parsed and executed in strict mode */
    is_strict_mode = fd->is_strict_mode;
    fd->is_strict_mode = true;
    if (next_token(s))
        goto fail;
    if (s->token.val == TOK_IDENT) {
        if (s->token.u.ident.is_reserved) {
            js_parse_error_reserved_identifier(s);
            goto fail;
        }
        class_name = JS_DupAtom(ctx, s->token.u.ident.atom);
        if (next_token(s))
            goto fail;
    } else if (!is_class_expr && export_flag != JS_PARSE_EXPORT_DEFAULT) {
        js_parse_error(s, "class statement requires a name");
        goto fail;
    }
    if (!is_class_expr) {
        if (class_name == JS_ATOM_NULL)
            class_var_name = JS_ATOM__default_; /* export default */
        else
            class_var_name = class_name;
        class_var_name = JS_DupAtom(ctx, class_var_name);
    }

    push_scope(s);

    if (s->token.val == TOK_EXTENDS) {
        class_flags = JS_DEFINE_CLASS_HAS_HERITAGE;
        if (next_token(s))
            goto fail;
        heritage_loc = js_token_loc(s);
        if (js_parse_left_hand_side_expr(s))
            goto fail;
    } else {
        emit_op(s, OP_undefined);
    }

    /* add a 'const' definition for the class name */
    if (class_name != JS_ATOM_NULL) {
        class_name_var_idx = define_var(s, fd, class_name, JS_VAR_DEF_CONST);
        if (class_name_var_idx < 0)
            goto fail;
    }

    if (js_parse_expect(s, '{'))
        goto fail;

    /* this scope contains the private fields */
    push_scope(s);

    emit_op(s, OP_push_const);
    ctor_cpool_offset = fd->byte_code.size;
    emit_u32(s, 0); /* will be patched at the end of the class parsing */

    if (class_name == JS_ATOM_NULL) {
        if (class_var_name != JS_ATOM_NULL)
            class_name1 = JS_ATOM_default;
        else
            class_name1 = JS_ATOM_empty_string;
    } else {
        class_name1 = class_name;
    }

    emit_source_loc_again(s, heritage_loc);
    emit_op(s, OP_define_class);
    emit_atom(s, class_name1);
    emit_u8(s, class_flags);
    define_class_offset = fd->last_opcode_pos;

    for(i = 0; i < 2; i++) {
        ClassFieldsDef *cf = &class_fields[i];
        cf->fields_init_fd = NULL;
        cf->computed_fields_count = 0;
        cf->need_brand = false;
        cf->is_static = i;
    }

    ctor_fd = NULL;
    while (s->token.val != '}') {
        if (s->token.val == ';') {
            if (next_token(s))
                goto fail;
            continue;
        }
        is_static = false;
        if (s->token.val == TOK_STATIC) {
            int next = peek_token(s, false);
            if (!(next == ';' || next == '}' || next == '(' || next == '='))
                is_static = true;
        }
        prop_type = -1;
        if (is_static) {
            if (next_token(s))
                goto fail;
            if (s->token.val == '{') {
                ClassFieldsDef *cf = &class_fields[is_static];
                if (!cf->fields_init_fd)
                    if (emit_class_init_start(s, cf))
                        goto fail;
                s->cur_func = cf->fields_init_fd;
                // stack is now: <empty>
                JSFunctionDef *init;
                if (js_parse_function_decl2(s, JS_PARSE_FUNC_CLASS_STATIC_INIT,
                                            JS_FUNC_NORMAL, JS_ATOM_NULL,
                                            s->token.ptr,
                                            s->token.line_num,
                                            s->token.col_num,
                                            JS_PARSE_EXPORT_NONE, &init) < 0) {
                    goto fail;
                }
                // stack is now: fclosure
                push_scope(s);
                emit_op(s, OP_scope_get_var);
                emit_atom(s, JS_ATOM_this);
                emit_u16(s, 0);
                // stack is now: fclosure this
                if (class_name != JS_ATOM_NULL) {
                    // TODO(bnoordhuis) pass as argument to init method?
                    emit_op(s, OP_dup);
                    emit_op(s, OP_scope_put_var_init);
                    emit_atom(s, class_name);
                    emit_u16(s, s->cur_func->scope_level);
                }
                emit_op(s, OP_swap);
                // stack is now: this fclosure
                emit_op(s, OP_call_method);
                emit_u16(s, 0);
                // stack is now: returnvalue
                emit_op(s, OP_drop);
                // stack is now: <empty>
                pop_scope(s);
                s->cur_func = s->cur_func->parent;
                continue;
            }
            /* allow "static" field name */
            if (s->token.val == ';' || s->token.val == '=' || s->token.val == '}') {
                is_static = false;
                name = JS_DupAtom(ctx, JS_ATOM_static);
                prop_type = PROP_TYPE_IDENT;
            }
        }
        if (is_static)
            emit_op(s, OP_swap);
        start_ptr = s->token.ptr;
        if (prop_type < 0) {
            prop_type = js_parse_property_name(s, &name, true, false, true);
            if (prop_type < 0)
                goto fail;
        }
        is_private = prop_type & PROP_TYPE_PRIVATE;
        prop_type &= ~PROP_TYPE_PRIVATE;

        if ((name == JS_ATOM_constructor && !is_static &&
             prop_type != PROP_TYPE_IDENT) ||
            (name == JS_ATOM_prototype && is_static) ||
            name == JS_ATOM_hash_constructor) {
            js_parse_error(s, "%s", name == JS_ATOM_prototype && is_static
                           ? "Cannot declare a static method named 'prototype'." : "invalid method name");
            goto fail;
        }
        if (prop_type == PROP_TYPE_GET || prop_type == PROP_TYPE_SET) {
            bool is_set = prop_type - PROP_TYPE_GET;
            JSFunctionDef *method_fd;

            if (is_private) {
                int idx, var_kind, is_static1;
                idx = find_private_class_field(ctx, fd, name, fd->scope_level);
                if (idx >= 0) {
                    var_kind = fd->vars[idx].var_kind;
                    is_static1 = fd->vars[idx].is_static_private;
                    if (var_kind == JS_VAR_PRIVATE_FIELD ||
                        var_kind == JS_VAR_PRIVATE_METHOD ||
                        var_kind == JS_VAR_PRIVATE_GETTER_SETTER ||
                        var_kind == (JS_VAR_PRIVATE_GETTER + is_set) ||
                        (var_kind == (JS_VAR_PRIVATE_GETTER + 1 - is_set) &&
                         is_static != is_static1)) {
                        goto private_field_already_defined;
                    }
                    fd->vars[idx].var_kind = JS_VAR_PRIVATE_GETTER_SETTER;
                } else {
                    if (add_private_class_field(s, fd, name,
                                                JS_VAR_PRIVATE_GETTER + is_set, is_static) < 0)
                        goto fail;
                }
                class_fields[is_static].need_brand = true;
            }

            if (js_parse_function_decl2(s, JS_PARSE_FUNC_GETTER + is_set,
                                        JS_FUNC_NORMAL, JS_ATOM_NULL,
                                        start_ptr,
                                        s->token.line_num,
                                        s->token.col_num,
                                        JS_PARSE_EXPORT_NONE, &method_fd))
                goto fail;
            if (is_private) {
                method_fd->need_home_object = true; /* needed for brand check */
                emit_op(s, OP_set_home_object);
                /* XXX: missing function name */
                emit_op(s, OP_scope_put_var_init);
                if (is_set) {
                    JSAtom setter_name;
                    int ret;

                    setter_name = get_private_setter_name(ctx, name);
                    if (setter_name == JS_ATOM_NULL)
                        goto fail;
                    emit_atom(s, setter_name);
                    ret = add_private_class_field(s, fd, setter_name,
                                                  JS_VAR_PRIVATE_SETTER, is_static);
                    JS_FreeAtom(ctx, setter_name);
                    if (ret < 0)
                        goto fail;
                } else {
                    emit_atom(s, name);
                }
                emit_u16(s, s->cur_func->scope_level);
            } else {
                if (name == JS_ATOM_NULL) {
                    emit_op(s, OP_define_method_computed);
                } else {
                    emit_op(s, OP_define_method);
                    emit_atom(s, name);
                }
                emit_u8(s, OP_DEFINE_METHOD_GETTER + is_set);
            }
        } else if (prop_type == PROP_TYPE_IDENT && s->token.val != '(') {
            ClassFieldsDef *cf = &class_fields[is_static];
            JSAtom field_var_name = JS_ATOM_NULL;

            /* class field */

            /* XXX: spec: not consistent with method name checks */
            if (name == JS_ATOM_constructor || (is_static && name == JS_ATOM_prototype)) {
                js_parse_error(s, "invalid field name");
                goto fail;
            }

            if (is_private) {
                if (find_private_class_field(ctx, fd, name,
                                             fd->scope_level) >= 0) {
                    goto private_field_already_defined;
                }
                if (add_private_class_field(s, fd, name,
                                            JS_VAR_PRIVATE_FIELD, is_static) < 0)
                    goto fail;
                emit_op(s, OP_private_symbol);
                emit_atom(s, name);
                emit_op(s, OP_scope_put_var_init);
                emit_atom(s, name);
                emit_u16(s, s->cur_func->scope_level);
            }

            if (!cf->fields_init_fd) {
                if (emit_class_init_start(s, cf))
                    goto fail;
            }
            if (name == JS_ATOM_NULL ) {
                /* save the computed field name into a variable */
                field_var_name = js_atom_concat_num(ctx, JS_ATOM_computed_field + is_static, cf->computed_fields_count);
                if (field_var_name == JS_ATOM_NULL)
                    goto fail;
                if (define_var(s, fd, field_var_name, JS_VAR_DEF_CONST) < 0) {
                    JS_FreeAtom(ctx, field_var_name);
                    goto fail;
                }
                emit_op(s, OP_to_propkey);
                emit_op(s, OP_scope_put_var_init);
                emit_atom(s, field_var_name);
                emit_u16(s, s->cur_func->scope_level);
            }
            s->cur_func = cf->fields_init_fd;
            emit_op(s, OP_scope_get_var);
            emit_atom(s, JS_ATOM_this);
            emit_u16(s, 0);

            // expose class name to static initializers
            if (is_static && class_name != JS_ATOM_NULL) {
                emit_op(s, OP_dup);
                emit_op(s, OP_scope_put_var_init);
                emit_atom(s, class_name);
                emit_u16(s, s->cur_func->scope_level);
            }

            if (name == JS_ATOM_NULL) {
                emit_op(s, OP_scope_get_var);
                emit_atom(s, field_var_name);
                emit_u16(s, s->cur_func->scope_level);
                cf->computed_fields_count++;
                JS_FreeAtom(ctx, field_var_name);
            } else if (is_private) {
                emit_op(s, OP_scope_get_var);
                emit_atom(s, name);
                emit_u16(s, s->cur_func->scope_level);
            }

            if (s->token.val == '=') {
                if (next_token(s))
                    goto fail;
                if (js_parse_assign_expr(s))
                    goto fail;
            } else {
                emit_op(s, OP_undefined);
            }
            if (is_private) {
                set_object_name_computed(s);
                emit_op(s, OP_define_private_field);
            } else if (name == JS_ATOM_NULL) {
                set_object_name_computed(s);
                emit_op(s, OP_define_array_el);
                emit_op(s, OP_drop);
            } else {
                set_object_name(s, name);
                emit_op(s, OP_define_field);
                emit_atom(s, name);
            }
            s->cur_func = s->cur_func->parent;
            if (js_parse_expect_semi1(s, ". Expected a ';' following a class field."))
                goto fail;
        } else {
            JSParseFunctionEnum func_type;
            JSFunctionKindEnum func_kind;

            func_type = JS_PARSE_FUNC_METHOD;
            func_kind = JS_FUNC_NORMAL;
            if (prop_type == PROP_TYPE_STAR) {
                func_kind = JS_FUNC_GENERATOR;
            } else if (prop_type == PROP_TYPE_ASYNC) {
                func_kind = JS_FUNC_ASYNC;
            } else if (prop_type == PROP_TYPE_ASYNC_STAR) {
                func_kind = JS_FUNC_ASYNC_GENERATOR;
            } else if (name == JS_ATOM_constructor && !is_static) {
                if (ctor_fd) {
                    js_parse_error(s, "property constructor appears more than once");
                    goto fail;
                }
                if (class_flags & JS_DEFINE_CLASS_HAS_HERITAGE)
                    func_type = JS_PARSE_FUNC_DERIVED_CLASS_CONSTRUCTOR;
                else
                    func_type = JS_PARSE_FUNC_CLASS_CONSTRUCTOR;
            }
            if (is_private) {
                class_fields[is_static].need_brand = true;
            }
            if (js_parse_function_decl2(s, func_type, func_kind, JS_ATOM_NULL,
                                        start_ptr,
                                        s->token.line_num,
                                        s->token.col_num,
                                        JS_PARSE_EXPORT_NONE, &method_fd))
                goto fail;
            if (func_type == JS_PARSE_FUNC_DERIVED_CLASS_CONSTRUCTOR ||
                func_type == JS_PARSE_FUNC_CLASS_CONSTRUCTOR) {
                ctor_fd = method_fd;
            } else if (is_private) {
                method_fd->need_home_object = true; /* needed for brand check */
                if (find_private_class_field(ctx, fd, name,
                                             fd->scope_level) >= 0) {
                private_field_already_defined:
                    js_parse_error(s, "private class field is already defined");
                    goto fail;
                }
                if (add_private_class_field(s, fd, name,
                                            JS_VAR_PRIVATE_METHOD, is_static) < 0)
                    goto fail;
                emit_op(s, OP_set_home_object);
                emit_op(s, OP_set_name);
                emit_atom(s, name);
                emit_op(s, OP_scope_put_var_init);
                emit_atom(s, name);
                emit_u16(s, s->cur_func->scope_level);
            } else {
                if (name == JS_ATOM_NULL) {
                    emit_op(s, OP_define_method_computed);
                } else {
                    emit_op(s, OP_define_method);
                    emit_atom(s, name);
                }
                emit_u8(s, OP_DEFINE_METHOD_METHOD);
            }
        }
        if (is_static)
            emit_op(s, OP_swap);
        JS_FreeAtom(ctx, name);
        name = JS_ATOM_NULL;
    }

    if (s->token.val != '}') {
        js_parse_error(s, "expecting '%c'", '}');
        goto fail;
    }

    if (!ctor_fd) {
        if (js_parse_class_default_ctor(s, class_flags & JS_DEFINE_CLASS_HAS_HERITAGE, &ctor_fd))
            goto fail;
    }
    /* patch the constant pool index for the constructor */
    if (!dbuf_error(&fd->byte_code))
        put_u32(fd->byte_code.buf + ctor_cpool_offset, ctor_fd->parent_cpool_idx);

    /* store the class source code in the constructor. */
    js_set_function_source(s, ctor_fd, class_start_ptr, s->buf_ptr);

    /* consume the '}' */
    if (next_token(s))
        goto fail;

    {
        ClassFieldsDef *cf = &class_fields[0];
        int var_idx;

        if (cf->need_brand) {
            /* add a private brand to the prototype */
            emit_op(s, OP_dup);
            emit_op(s, OP_null);
            emit_op(s, OP_swap);
            emit_op(s, OP_add_brand);

            /* define the brand field in 'this' of the initializer */
            if (!cf->fields_init_fd) {
                if (emit_class_init_start(s, cf))
                    goto fail;
            }
            /* patch the start of the function to enable the
               OP_add_brand_instance code */
            if (!dbuf_error(&cf->fields_init_fd->byte_code))
                cf->fields_init_fd->byte_code.buf[cf->brand_push_pos] = OP_push_true;
        }

        /* store the function to initialize the fields to that it can be
           referenced by the constructor */
        var_idx = define_var(s, fd, JS_ATOM_class_fields_init,
                             JS_VAR_DEF_CONST);
        if (var_idx < 0)
            goto fail;
        if (cf->fields_init_fd) {
            emit_class_init_end(s, cf);
        } else {
            emit_op(s, OP_undefined);
        }
        emit_op(s, OP_scope_put_var_init);
        emit_atom(s, JS_ATOM_class_fields_init);
        emit_u16(s, s->cur_func->scope_level);
    }

    /* drop the prototype */
    emit_op(s, OP_drop);

    if (class_fields[1].need_brand) {
        /* add a private brand to the class */
        emit_op(s, OP_dup);
        emit_op(s, OP_dup);
        emit_op(s, OP_add_brand);
    }

    /* initialize the static fields */
    if (class_fields[1].fields_init_fd != NULL) {
        ClassFieldsDef *cf = &class_fields[1];
        emit_op(s, OP_dup);
        emit_class_init_end(s, cf);
        emit_source_loc_again(s, class_loc);
        emit_op(s, OP_call_method);
        emit_u16(s, 0);
        emit_op(s, OP_drop);
    }

    if (class_name != JS_ATOM_NULL) {
        /* store the class name in the scoped class name variable (it
           is independent from the class statement variable
           definition) */
        emit_op(s, OP_dup);
        emit_op(s, OP_scope_put_var_init);
        emit_atom(s, class_name);
        emit_u16(s, fd->scope_level);
    }
    pop_scope(s);
    pop_scope(s);

    /* the class statements have a block level scope */
    if (class_var_name != JS_ATOM_NULL) {
        if (define_var(s, fd, class_var_name, JS_VAR_DEF_CLASS) < 0)
            goto fail;
        emit_op(s, OP_scope_put_var_init);
        emit_atom(s, class_var_name);
        emit_u16(s, fd->scope_level);
    } else {
        if (class_name == JS_ATOM_NULL) {
            /* cannot use OP_set_name because the name of the class
               must be defined before the static initializers are
               executed */
            emit_op(s, OP_set_class_name);
            emit_u32(s, fd->last_opcode_pos + 1 - define_class_offset);
        }
    }

    if (export_flag != JS_PARSE_EXPORT_NONE) {
        if (!add_export_entry(s, fd->module,
                              class_var_name,
                              export_flag == JS_PARSE_EXPORT_NAMED ? class_var_name : JS_ATOM_default,
                              JS_EXPORT_TYPE_LOCAL))
            goto fail;
    }

    JS_FreeAtom(ctx, class_name);
    JS_FreeAtom(ctx, class_var_name);
    fd->is_strict_mode = is_strict_mode;
    return 0;
 fail:
    JS_FreeAtom(ctx, name);
    JS_FreeAtom(ctx, class_name);
    JS_FreeAtom(ctx, class_var_name);
    fd->is_strict_mode = is_strict_mode;
    return -1;
}

static __exception int js_parse_array_literal(JSParseState *s)
{
    uint32_t idx;
    bool need_length;

    if (next_token(s))
        return -1;
    /* small regular arrays are created on the stack */
    idx = 0;
    while (s->token.val != ']' && idx < 32) {
        if (s->token.val == ',' || s->token.val == TOK_ELLIPSIS)
            break;
        if (js_parse_assign_expr(s))
            return -1;
        idx++;
        /* accept trailing comma */
        if (s->token.val == ',') {
            if (next_token(s))
                return -1;
        } else
        if (s->token.val != ']')
            goto done;
    }
    emit_op(s, OP_array_from);
    emit_u16(s, idx);

    /* larger arrays and holes are handled with explicit indices */
    need_length = false;
    while (s->token.val != ']' && idx < 0x7fffffff) {
        if (s->token.val == TOK_ELLIPSIS)
            break;
        need_length = true;
        if (s->token.val != ',') {
            if (js_parse_assign_expr(s))
                return -1;
            emit_op(s, OP_define_field);
            emit_u32(s, __JS_AtomFromUInt32(idx));
            need_length = false;
        }
        idx++;
        /* accept trailing comma */
        if (s->token.val == ',') {
            if (next_token(s))
                return -1;
        } else if (s->token.val != ']') {
            goto done;
        }
    }
    if (s->token.val == ']') {
        if (need_length) {
            /* Set the length: Cannot use OP_define_field because
               length is not configurable */
            emit_op(s, OP_dup);
            emit_op(s, OP_push_i32);
            emit_u32(s, idx);
            emit_op(s, OP_put_field);
            emit_atom(s, JS_ATOM_length);
        }
        goto done;
    }

    /* huge arrays and spread elements require a dynamic index on the stack */
    emit_op(s, OP_push_i32);
    emit_u32(s, idx);

    /* stack has array, index */
    while (s->token.val != ']') {
        if (s->token.val == TOK_ELLIPSIS) {
            JSSourceLoc loc;
            if (next_token(s))
                return -1;
            loc = js_token_loc(s);
            if (js_parse_assign_expr(s))
                return -1;
            emit_source_loc_again(s, loc);
            emit_op(s, OP_append);
        } else {
            need_length = true;
            if (s->token.val != ',') {
                if (js_parse_assign_expr(s))
                    return -1;
                /* a idx val */
                emit_op(s, OP_define_array_el);
                need_length = false;
            }
            emit_op(s, OP_inc);
        }
        if (s->token.val != ',')
            break;
        if (next_token(s))
            return -1;
    }
    if (need_length) {
        /* Set the length: cannot use OP_define_field because
           length is not configurable */
        emit_op(s, OP_dup1);    /* array length - array array length */
        emit_op(s, OP_put_field);
        emit_atom(s, JS_ATOM_length);
    } else {
        emit_op(s, OP_drop);    /* array length - array */
    }
done:
    if (s->token.val != ']')
        return js_parse_error_unexpected(s, ". Expected either a closing ']' or a ',' following an array element.");
    return next_token(s);
}

/* check if scope chain contains a with statement */
static bool has_with_scope(JSFunctionDef *s, int scope_level)
{
    while (s) {
        /* no with in strict mode */
        if (!s->is_strict_mode) {
            int scope_idx = s->scopes[scope_level].first;
            while (scope_idx >= 0) {
                JSVarDef *vd = &s->vars[scope_idx];
                if (vd->var_name == JS_ATOM__with_)
                    return true;
                scope_idx = vd->scope_next;
            }
        }
        /* check parent scopes */
        scope_level = s->parent_scope_level;
        s = s->parent;
    }
    return false;
}

/// Whether the last value is that of a call, which sloppy code may assign to: the call runs, then the assignment throws.
static bool js_is_call(JSFunctionDef *fd)
{
    switch (get_prev_opcode(fd)) {
    case OP_call:
    case OP_call_method:
    case OP_eval:
    case OP_apply_eval:
        return true;
    case OP_apply:
        return get_u16(fd->byte_code.buf + fd->last_opcode_pos + 1) == 0;
    default:
        return false;
    }
}

static const char *js_step_of_no_reference(JSParseState *s, int tok)
{
    bool is_postfix = s->token.val == tok && !s->got_lf;

    if (tok == TOK_INC)
        return is_postfix ? "Postfix ++ operator applied to value that is not a reference."
                          : "Prefix ++ operator applied to value that is not a reference.";
    return is_postfix ? "Postfix -- operator applied to value that is not a reference."
                      : "Prefix -- operator applied to value that is not a reference.";
}

/// Puts an error in the place of the target of an assignment. What follows it is never reached, so any target will do.
static int js_emit_not_a_reference(JSParseState *s, int tok)
{
    const char *text = "Left side of assignment is not a reference.";
    JSAtom atom;

    if (tok == TOK_FOR)
        text = s->token.val == TOK_IN ? "Left side of for-in statement is not a reference."
                                      : "Left side of for-of statement is not a reference.";
    else if (tok == TOK_INC || tok == TOK_DEC)
        text = js_step_of_no_reference(s, tok);
    atom = JS_NewAtom(s->ctx, text);
    if (atom == JS_ATOM_NULL)
        return -1;
    emit_op(s, OP_drop);
    emit_op(s, OP_throw_error);
    emit_atom(s, atom);
    emit_u8(s, JS_THROW_NOT_A_REFERENCE);
    JS_FreeAtom(s->ctx, atom);
    emit_op(s, OP_undefined);
    emit_op(s, OP_undefined);
    emit_op(s, OP_get_array_el);
    return 0;
}

static __exception int get_lvalue(JSParseState *s, int *popcode, int *pscope,
                                  JSAtom *pname, int *plabel, int *pdepth, bool keep,
                                  int tok)
{
    JSFunctionDef *fd;
    int opcode, scope, label, depth;
    JSAtom name;

    /* we check the last opcode to get the lvalue type */
    fd = s->cur_func;
    if (!fd->is_strict_mode && js_is_call(fd) &&
        (tok == TOK_FOR || tok == TOK_INC || tok == TOK_DEC || tok == '=' ||
         (tok >= TOK_MUL_ASSIGN && tok <= TOK_POW_ASSIGN)) &&
        js_emit_not_a_reference(s, tok))
        return -1;
    scope = 0;
    name = JS_ATOM_NULL;
    label = -1;
    depth = 0;
    switch(opcode = get_prev_opcode(fd)) {
    case OP_scope_get_var:
        name = get_u32(fd->byte_code.buf + fd->last_opcode_pos + 1);
        scope = get_u16(fd->byte_code.buf + fd->last_opcode_pos + 5);
        if ((name == JS_ATOM_arguments || name == JS_ATOM_eval) &&
            fd->is_strict_mode) {
            return js_parse_error(s, "Cannot modify '%s' in strict mode.", name == JS_ATOM_eval ? "eval" : "arguments");
        }
        if (name == JS_ATOM_this || name == JS_ATOM_new_target)
            goto invalid_lvalue;
        if (has_with_scope(fd, scope)) {
            depth = 2;  /* will generate OP_get_ref_value */
        } else {
            depth = 0;
        }
        break;
    case OP_get_field:
        name = get_u32(fd->byte_code.buf + fd->last_opcode_pos + 1);
        depth = 1;
        break;
    case OP_scope_get_private_field:
        name = get_u32(fd->byte_code.buf + fd->last_opcode_pos + 1);
        scope = get_u16(fd->byte_code.buf + fd->last_opcode_pos + 5);
        depth = 1;
        break;
    case OP_get_array_el:
        depth = 2;
        break;
    case OP_get_super_value:
        depth = 3;
        break;
    default:
    invalid_lvalue:
        if (tok == TOK_FOR) {
            return js_parse_error(s, "Left side of assignment is not a reference.");
        } else if (tok == TOK_INC || tok == TOK_DEC) {
            return js_parse_error(s, "%s", js_step_of_no_reference(s, tok));
        } else if (tok == '[' || tok == '{') {
            return js_parse_error(s, "Invalid destructuring assignment target.");
        } else {
            return js_parse_error(s, "invalid assignment left-hand side");
        }
    }
    /* remove the last opcode */
    fd->byte_code.size = fd->last_opcode_pos;
    fd->last_opcode_pos = -1;

    if (keep) {
        /* get the value but keep the object/fields on the stack */
        switch(opcode) {
        case OP_scope_get_var:
            if (depth != 0) {
                label = new_label(s);
                if (label < 0)
                    return -1;
                emit_op(s, OP_scope_make_ref);
                emit_atom(s, name);
                emit_u32(s, label);
                emit_u16(s, scope);
                update_label(fd, label, 1);
                emit_op(s, OP_get_ref_value);
                opcode = OP_get_ref_value;
            } else {
                emit_op(s, OP_scope_get_var);
                emit_atom(s, name);
                emit_u16(s, scope);
            }
            break;
        case OP_get_field:
            emit_op(s, OP_get_field2);
            emit_atom(s, name);
            break;
        case OP_scope_get_private_field:
            emit_op(s, OP_scope_get_private_field2);
            emit_atom(s, name);
            emit_u16(s, scope);
            break;
        case OP_get_array_el:
            /* XXX: replace by a single opcode ? */
            emit_op(s, OP_to_propkey2);
            emit_op(s, OP_dup2);
            emit_op(s, OP_get_array_el);
            break;
        case OP_get_super_value:
            emit_op(s, OP_to_propkey2);
            emit_op(s, OP_dup3);
            emit_op(s, OP_get_super_value);
            break;
        default:
            abort();
        }
    } else {
        switch(opcode) {
        case OP_scope_get_var:
            if (depth != 0) {
                label = new_label(s);
                if (label < 0)
                    return -1;
                emit_op(s, OP_scope_make_ref);
                emit_atom(s, name);
                emit_u32(s, label);
                emit_u16(s, scope);
                update_label(fd, label, 1);
                opcode = OP_get_ref_value;
            }
            break;
        default:
            break;
        }
    }

    *popcode = opcode;
    *pscope = scope;
    /* name has refcount for OP_get_field and OP_get_ref_value,
       and JS_ATOM_NULL for other opcodes */
    *pname = name;
    *plabel = label;
    if (pdepth)
        *pdepth = depth;
    return 0;
}

typedef enum {
    PUT_LVALUE_NOKEEP, /* [depth] v -> */
    PUT_LVALUE_NOKEEP_DEPTH, /* [depth] v -> , keep depth (currently
                                just disable optimizations) */
    PUT_LVALUE_KEEP_TOP,  /* [depth] v -> v */
    PUT_LVALUE_KEEP_SECOND, /* [depth] v0 v -> v0 */
    PUT_LVALUE_NOKEEP_BOTTOM, /* v [depth] -> */
} PutLValueEnum;

/* name has a live reference. 'is_let' is only used with opcode =
   OP_scope_get_var which is never generated by get_lvalue(). */
static void put_lvalue(JSParseState *s, int opcode, int scope,
                       JSAtom name, int label, PutLValueEnum special,
                       bool is_let)
{
    switch(opcode) {
    case OP_scope_get_var:
        /* depth = 0 */
        switch(special) {
        case PUT_LVALUE_NOKEEP:
        case PUT_LVALUE_NOKEEP_DEPTH:
        case PUT_LVALUE_KEEP_SECOND:
        case PUT_LVALUE_NOKEEP_BOTTOM:
            break;
        case PUT_LVALUE_KEEP_TOP:
            emit_op(s, OP_dup);
            break;
        default:
            abort();
        }
        break;
    case OP_get_field:
    case OP_scope_get_private_field:
        /* depth = 1 */
        switch(special) {
        case PUT_LVALUE_NOKEEP:
        case PUT_LVALUE_NOKEEP_DEPTH:
            break;
        case PUT_LVALUE_KEEP_TOP:
            emit_op(s, OP_insert2); /* obj v -> v obj v */
            break;
        case PUT_LVALUE_KEEP_SECOND:
            emit_op(s, OP_perm3); /* obj v0 v -> v0 obj v */
            break;
        case PUT_LVALUE_NOKEEP_BOTTOM:
            emit_op(s, OP_swap);
            break;
        default:
            abort();
        }
        break;
    case OP_get_array_el:
    case OP_get_ref_value:
        /* depth = 2 */
        if (opcode == OP_get_ref_value) {
            JS_FreeAtom(s->ctx, name);
            emit_label(s, label);
        }
        switch(special) {
        case PUT_LVALUE_NOKEEP:
            emit_op(s, OP_nop); /* will trigger optimization */
            break;
        case PUT_LVALUE_NOKEEP_DEPTH:
            break;
        case PUT_LVALUE_KEEP_TOP:
            emit_op(s, OP_insert3); /* obj prop v -> v obj prop v */
            break;
        case PUT_LVALUE_KEEP_SECOND:
            emit_op(s, OP_perm4); /* obj prop v0 v -> v0 obj prop v */
            break;
        case PUT_LVALUE_NOKEEP_BOTTOM:
            emit_op(s, OP_rot3l);
            break;
        default:
            abort();
        }
        break;
    case OP_get_super_value:
        /* depth = 3 */
        switch(special) {
        case PUT_LVALUE_NOKEEP:
        case PUT_LVALUE_NOKEEP_DEPTH:
            break;
        case PUT_LVALUE_KEEP_TOP:
            emit_op(s, OP_insert4); /* this obj prop v -> v this obj prop v */
            break;
        case PUT_LVALUE_KEEP_SECOND:
            emit_op(s, OP_perm5); /* this obj prop v0 v -> v0 this obj prop v */
            break;
        case PUT_LVALUE_NOKEEP_BOTTOM:
            emit_op(s, OP_rot4l);
            break;
        default:
            abort();
        }
        break;
    default:
        break;
    }

    switch(opcode) {
    case OP_scope_get_var:  /* val -- */
        emit_op(s, is_let ? OP_scope_put_var_init : OP_scope_put_var);
        emit_u32(s, name);  /* has refcount */
        emit_u16(s, scope);
        break;
    case OP_get_field:
        emit_op(s, OP_put_field);
        emit_u32(s, name);  /* name has refcount */
        break;
    case OP_scope_get_private_field:
        emit_op(s, OP_scope_put_private_field);
        emit_u32(s, name);  /* name has refcount */
        emit_u16(s, scope);
        break;
    case OP_get_array_el:
        emit_op(s, OP_put_array_el);
        break;
    case OP_get_ref_value:
        emit_op(s, OP_put_ref_value);
        break;
    case OP_get_super_value:
        emit_op(s, OP_put_super_value);
        break;
    default:
        abort();
    }
}

static __exception int js_parse_expr_paren(JSParseState *s)
{
    if (js_parse_expect(s, '('))
        return -1;
    if (js_parse_expr(s))
        return -1;
    if (js_parse_expect(s, ')'))
        return -1;
    return 0;
}

static int js_unsupported_keyword(JSParseState *s, JSAtom atom)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    return js_parse_error(s, "unsupported keyword: %s",
                          JS_AtomGetStr(s->ctx, buf, sizeof(buf), atom));
}

static __exception int js_define_var(JSParseState *s, JSAtom name, int tok)
{
    JSFunctionDef *fd = s->cur_func;
    JSVarDefEnum var_def_type;

    if (name == JS_ATOM_yield && fd->func_kind == JS_FUNC_GENERATOR) {
        return js_parse_error(s, "yield is a reserved identifier");
    }
    if ((name == JS_ATOM_arguments || name == JS_ATOM_eval)
    &&  fd->is_strict_mode) {
        return js_parse_error(s, "invalid variable name in strict mode");
    }
    if (tok == TOK_LET || tok == TOK_CONST) {
        if (name == JS_ATOM_let)
            return js_parse_error(s, "invalid lexical variable name 'let'");
        // |undefined| is allowed as an identifier except at the global
        // scope of a classic script; sloppy or strict doesn't matter
        if (name == JS_ATOM_undefined
        && fd->scope_level == 1
        && fd->is_global_var
        && !fd->module) {
            return js_parse_error(s, "'undefined' already declared");
        }
    }
    switch(tok) {
    case TOK_LET:
        var_def_type = JS_VAR_DEF_LET;
        break;
    case TOK_CONST:
        var_def_type = JS_VAR_DEF_CONST;
        break;
    case TOK_VAR:
        var_def_type = JS_VAR_DEF_VAR;
        break;
    case TOK_USING:
        var_def_type = JS_VAR_DEF_USING;
        break;
    case TOK_CATCH:
        var_def_type = JS_VAR_DEF_CATCH;
        break;
    default:
        abort();
    }
    if (define_var(s, fd, name, var_def_type) < 0)
        return -1;
    return 0;
}

static void js_emit_spread_code(JSParseState *s, int depth)
{
    int label_rest_next, label_rest_done;

    /* XXX: could check if enum object is an actual array and optimize
       slice extraction. enumeration record and target array are in a
       different order from OP_append case. */
    /* enum_rec xxx -- enum_rec xxx array 0 */
    emit_op(s, OP_array_from);
    emit_u16(s, 0);
    emit_op(s, OP_push_i32);
    emit_u32(s, 0);
    emit_label(s, label_rest_next = new_label(s));
    emit_op(s, OP_for_of_next);
    emit_u8(s, 2 + depth);
    label_rest_done = emit_goto(s, OP_if_true, -1);
    /* array idx val -- array idx */
    emit_op(s, OP_define_array_el);
    emit_op(s, OP_inc);
    emit_goto(s, OP_goto, label_rest_next);
    emit_label(s, label_rest_done);
    /* enum_rec xxx array idx undef -- enum_rec xxx array */
    emit_op(s, OP_drop);
    emit_op(s, OP_drop);
}

static int js_parse_check_duplicate_parameter(JSParseState *s, JSAtom name)
{
    /* Check for duplicate parameter names */
    JSFunctionDef *fd = s->cur_func;
    int i, level = fd->has_parameter_expressions ? ARG_SCOPE_INDEX : 0;
    for (i = 0; i < fd->arg_count; i++) {
        if (fd->args[i].var_name == name)
            goto duplicate;
    }
    for (i = 0; i < fd->var_count; i++) {
        if (fd->vars[i].var_name == name && fd->vars[i].scope_level == level)
            goto duplicate;
    }
    return 0;

duplicate:
    return js_parse_error(s, "Duplicate parameter name not allowed in this context");
}

static JSAtom js_parse_destructuring_var(JSParseState *s, int tok, bool is_arg)
{
    JSAtom name;

    if (!(s->token.val == TOK_IDENT && !s->token.u.ident.is_reserved)
    ||  (s->cur_func->is_strict_mode &&
         (s->token.u.ident.atom == JS_ATOM_eval || s->token.u.ident.atom == JS_ATOM_arguments))) {
        js_parse_error(s, "invalid destructuring target");
        return JS_ATOM_NULL;
    }
    name = JS_DupAtom(s->ctx, s->token.u.ident.atom);
    if (is_arg && js_parse_check_duplicate_parameter(s, name))
        goto fail;
    if (next_token(s))
        goto fail;

    return name;
fail:
    JS_FreeAtom(s->ctx, name);
    return JS_ATOM_NULL;
}

/* Return -1 if error, 0 if no initializer, 1 if an initializer is
   present at the top level. */
/// An object pattern has the position that its value ends with. The value of `= value` is known after the pattern was compiled. Its
/// callers leave no value, or `undefined`, on the stack in that case.
static int js_parse_destructuring_element(JSParseState *s, int tok,
                                          bool is_arg, bool hasval,
                                          int has_ellipsis, // tri-state
                                          bool allow_initializer,
                                          bool export_flag)
{
    int label_parse, label_assign, label_done, label_lvalue, depth_lvalue;
    int start_addr, assign_addr;
    JSAtom prop_name, var_name;
    int opcode, scope, tok1, skip_bits;
    bool has_initializer;
    const uint8_t *target_start = NULL, *target_end = NULL;
    int value_loc_pos = -1;
    JSSourceLoc pattern_loc, target_loc = { 0 };
    bool is_initialized = !hasval || get_prev_opcode(s->cur_func) == OP_undefined;

    label_lvalue = -1;

    if (has_ellipsis < 0) {
        /* pre-parse destructuration target for spread detection */
        if (js_parse_skip_parens_token(s, &tok1, &skip_bits, false))
            return -1;
        has_ellipsis = skip_bits & SKIP_HAS_ELLIPSIS;
    }

    label_parse = new_label(s);
    label_assign = new_label(s);

    emit_mark(s, JS_MARK_PATTERN, s->token.val == '[' ? JS_PATTERN_ARRAY : JS_PATTERN_OBJECT);
    start_addr = s->cur_func->byte_code.size;
    emit_mark(s, JS_MARK_PATTERN_INITIALIZER_BEHIND, 0);
    if (hasval) {
        /* consume value from the stack */
        emit_op(s, OP_dup);
        emit_op(s, OP_undefined);
        emit_op(s, OP_strict_eq);
        emit_goto(s, OP_if_true, label_parse);
        emit_label(s, label_assign);
    } else {
        emit_goto(s, OP_goto, label_parse);
        emit_label(s, label_assign);
        /* leave value on the stack */
        emit_op(s, OP_dup);
    }
    assign_addr = s->cur_func->byte_code.size;
    pattern_loc = js_token_loc(s);
    if (s->token.val == '{') {
        if (is_initialized)
            value_loc_pos = emit_open_source_loc(s, s->cur_func->last_source_loc);
        if (next_token(s))
            return -1;
        /* throw an exception if the value cannot be converted to an object */
        emit_op(s, OP_to_object);
        if (has_ellipsis) {
            /* add excludeList on stack just below src object */
            emit_op(s, OP_object);
            emit_op(s, OP_swap);
        }
        while (s->token.val != '}') {
            int prop_type;
            if (s->token.val == TOK_ELLIPSIS) {
                if (!has_ellipsis) {
                    JS_ThrowInternalError(s->ctx, "unexpected ellipsis token");
                    return -1;
                }
                if (next_token(s))
                    return -1;
                if (tok) {
                    var_name = js_parse_destructuring_var(s, tok, is_arg);
                    if (var_name == JS_ATOM_NULL)
                        return -1;
                    opcode = OP_scope_get_var;
                    scope = s->cur_func->scope_level;
                    label_lvalue = -1;
                    depth_lvalue = 0;
                } else {
                    target_start = s->token.ptr;
                    if (js_parse_left_hand_side_expr(s))
                        return -1;
                    target_end = s->last_ptr;
                    target_loc = pattern_loc;

                    if (get_lvalue(s, &opcode, &scope, &var_name,
                                   &label_lvalue, &depth_lvalue, false, '{'))
                        return -1;
                }
                if (s->token.val != '}') {
                    js_parse_error(s, "assignment rest property must be last");
                    goto var_error;
                }
                emit_op(s, OP_object);  /* target */
                emit_op(s, OP_copy_data_properties);
                emit_u8(s, 0 | ((depth_lvalue + 1) << 2) | ((depth_lvalue + 2) << 5));
                goto set_val;
            }
            prop_type = js_parse_property_name(s, &prop_name, false, true, false);
            if (prop_type < 0)
                return -1;
            var_name = JS_ATOM_NULL;
            opcode = OP_scope_get_var;
            scope = s->cur_func->scope_level;
            label_lvalue = -1;
            depth_lvalue = 0;
            if (prop_type == PROP_TYPE_IDENT) {
                if (js_parse_expect(s, ':'))
                    goto prop_error;
                tok1 = TOK_EOF;
                if ((s->token.val == '[' || s->token.val == '{') && js_parse_skip_parens_token(s, &tok1, &skip_bits, false))
                    goto prop_error;
                if (tok1 == ',' || tok1 == '=' || tok1 == '}') {
                    if (prop_name == JS_ATOM_NULL) {
                        /* computed property name on stack */
                        if (has_ellipsis) {
                            /* define the property in excludeList */
                            emit_op(s, OP_to_propkey); /* avoid calling ToString twice */
                            emit_op(s, OP_perm3); /* TOS: src excludeList prop */
                            emit_op(s, OP_null); /* TOS: src excludeList prop null */
                            emit_op(s, OP_define_array_el); /* TOS: src excludeList prop */
                            emit_op(s, OP_perm3); /* TOS: excludeList src prop */
                        }
                        /* get the computed property from the source object */
                        emit_op(s, OP_get_array_el2);
                    } else {
                        /* named property */
                        if (has_ellipsis) {
                            /* define the property in excludeList */
                            emit_op(s, OP_swap); /* TOS: src excludeList */
                            emit_op(s, OP_null); /* TOS: src excludeList null */
                            emit_op(s, OP_define_field); /* TOS: src excludeList */
                            emit_atom(s, prop_name);
                            emit_op(s, OP_swap); /* TOS: excludeList src */
                        }
                        /* get the named property from the source object */
                        emit_op(s, OP_get_field2);
                        emit_u32(s, prop_name);
                    }
                    if (js_parse_destructuring_element(s, tok, is_arg, true, -1, true, export_flag) < 0)
                        return -1;
                    if (s->token.val == '}')
                        break;
                    /* accept a trailing comma before the '}' */
                    if (js_parse_expect(s, ','))
                        return -1;
                    continue;
                }
                if (prop_name == JS_ATOM_NULL) {
                    emit_op(s, OP_to_propkey2);
                    if (has_ellipsis) {
                        /* define the property in excludeList */
                        emit_op(s, OP_perm3);
                        emit_op(s, OP_null);
                        emit_op(s, OP_define_array_el);
                        emit_op(s, OP_perm3);
                    }
                    /* source prop -- source source prop */
                    emit_op(s, OP_dup1);
                } else {
                    if (has_ellipsis) {
                        /* define the property in excludeList */
                        emit_op(s, OP_swap);
                        emit_op(s, OP_null);
                        emit_op(s, OP_define_field);
                        emit_atom(s, prop_name);
                        emit_op(s, OP_swap);
                    }
                    /* source -- source source */
                    emit_op(s, OP_dup);
                }
                if (tok) {
                    var_name = js_parse_destructuring_var(s, tok, is_arg);
                    if (var_name == JS_ATOM_NULL)
                        goto prop_error;
                } else {
                    target_start = s->token.ptr;
                    if (js_parse_left_hand_side_expr(s))
                        goto prop_error;
                    target_end = s->last_ptr;
                    target_loc = (JSSourceLoc){ s->last_line_num, s->last_col_num };
                lvalue:
                    if (get_lvalue(s, &opcode, &scope, &var_name,
                                   &label_lvalue, &depth_lvalue, false, '{'))
                        goto prop_error;
                    /* swap ref and lvalue object if any */
                    if (prop_name == JS_ATOM_NULL) {
                        switch(depth_lvalue) {
                        case 0:
                            break;
                        case 1:
                            /* source prop x -> x source prop */
                            emit_op(s, OP_rot3r);
                            break;
                        case 2:
                            /* source prop x y -> x y source prop */
                            emit_op(s, OP_swap2);   /* t p2 s p1 */
                            break;
                        case 3:
                            /* source prop x y z -> x y z source prop */
                            emit_op(s, OP_rot5l);
                            emit_op(s, OP_rot5l);
                            break;
                        default:
                            abort();
                        }
                    } else {
                        switch(depth_lvalue) {
                        case 0:
                            break;
                        case 1:
                            /* source x -> x source */
                            emit_op(s, OP_swap);
                            break;
                        case 2:
                            /* source x y -> x y source */
                            emit_op(s, OP_rot3l);
                            break;
                        case 3:
                            /* source x y z -> x y z source */
                            emit_op(s, OP_rot4l);
                            break;
                        default:
                            abort();
                        }
                    }
                }
                if (prop_name == JS_ATOM_NULL) {
                    /* computed property name on stack */
                    /* XXX: should have OP_get_array_el2x with depth */
                    /* source prop -- val */
                    emit_op(s, OP_get_array_el);
                } else {
                    /* named property */
                    /* XXX: should have OP_get_field2x with depth */
                    /* source -- val */
                    emit_op(s, OP_get_field);
                    emit_u32(s, prop_name);
                }
            } else {
                /* prop_type = PROP_TYPE_VAR, cannot be a computed property */
                if (is_arg && js_parse_check_duplicate_parameter(s, prop_name))
                    goto prop_error;
                if (s->cur_func->is_strict_mode &&
                    (prop_name == JS_ATOM_eval || prop_name == JS_ATOM_arguments)) {
                    js_parse_error(s, "invalid destructuring target");
                    goto prop_error;
                }
                if (has_ellipsis) {
                    /* define the property in excludeList */
                    emit_op(s, OP_swap);
                    emit_op(s, OP_null);
                    emit_op(s, OP_define_field);
                    emit_atom(s, prop_name);
                    emit_op(s, OP_swap);
                }
                if (!tok || tok == TOK_VAR) {
                    /* generate reference */
                    /* source -- source source */
                    emit_op(s, OP_dup);
                    emit_op(s, OP_scope_get_var);
                    emit_atom(s, prop_name);
                    emit_u16(s, s->cur_func->scope_level);
                    goto lvalue;
                }
                var_name = JS_DupAtom(s->ctx, prop_name);
                /* source -- source val */
                emit_op(s, OP_get_field2);
                emit_u32(s, prop_name);
            }
        set_val:
            if (tok) {
                if (js_define_var(s, var_name, tok))
                    goto var_error;
                if (export_flag) {
                    if (!add_export_entry(s, s->cur_func->module, var_name, var_name,
                                          JS_EXPORT_TYPE_LOCAL))
                        goto var_error;
                }
                scope = s->cur_func->scope_level;
            }
            if (s->token.val == '=') {  /* handle optional default value */
                int label_hasval;
                emit_op(s, OP_dup);
                emit_op(s, OP_undefined);
                emit_op(s, OP_strict_eq);
                label_hasval = emit_goto(s, OP_if_false, -1);
                if (next_token(s))
                    goto var_error;
                emit_op(s, OP_drop);
                int fallback = js_count_block(s, s->last_ptr, JS_COUNTED_BLOCK);
                if (js_parse_assign_expr(s))
                    goto var_error;
                js_count_end(s, fallback, s->last_ptr);
                if (opcode == OP_scope_get_var || opcode == OP_get_ref_value)
                    set_object_name(s, var_name);
                emit_label(s, label_hasval);
            }
            /* store value into lvalue object */
            if (target_end) {
                emit_source_loc_again(s, target_loc);
                emit_source_range(s, target_start, target_end);
            }
            put_lvalue(s, opcode, scope, var_name, label_lvalue,
                       PUT_LVALUE_NOKEEP_DEPTH,
                       (tok == TOK_CONST || tok == TOK_LET));
            if (s->token.val == '}')
                break;
            /* accept a trailing comma before the '}' */
            if (js_parse_expect(s, ','))
                return -1;
        }
        /* drop the source object */
        emit_op(s, OP_drop);
        if (has_ellipsis) {
            emit_op(s, OP_drop); /* pop excludeList */
        }
        if (next_token(s))
            return -1;
    } else if (s->token.val == '[') {
        bool has_spread;
        int enum_depth;
        int range_pos;
        const uint8_t *start_ptr = s->token.ptr;
        BlockEnv block_env;

        emit_source_loc_again(s, pattern_loc);
        if (next_token(s))
            return -1;
        /* the block environment is only needed in generators in case
           'yield' triggers a 'return' */
        push_break_entry(s->cur_func, &block_env,
                         JS_ATOM_NULL, -1, -1, 2);
        block_env.has_iterator = true;
        block_env.iterator_loc = pattern_loc;
        range_pos = s->cur_func->byte_code.size;
        emit_source_range(s, start_ptr, start_ptr);
        emit_op(s, OP_for_of_start);
        has_spread = false;
        while (s->token.val != ']') {
            /* get the next value */
            if (s->token.val == TOK_ELLIPSIS) {
                if (next_token(s))
                    return -1;
                if (s->token.val == ',' || s->token.val == ']')
                    return js_parse_error(s, "missing binding pattern");
                has_spread = true;
            }
            tok1 = TOK_EOF;
            if ((s->token.val == '[' || s->token.val == '{') && js_parse_skip_parens_token(s, &tok1, &skip_bits, false))
                return -1;
            if (s->token.val == ',') {
                /* do nothing, skip the value, has_spread is false */
                emit_op(s, OP_for_of_next);
                emit_u8(s, 0);
                emit_op(s, OP_drop);
                emit_op(s, OP_drop);
            } else if (tok1 == ',' || tok1 == '=' || tok1 == ']') {
                if (has_spread) {
                    if (tok1 == '=')
                        return js_parse_error(s, "rest element cannot have a default value");
                    js_emit_spread_code(s, 0);
                } else {
                    emit_op(s, OP_for_of_next);
                    emit_u8(s, 0);
                    emit_op(s, OP_drop);
                }
                if (js_parse_destructuring_element(s, tok, is_arg, true, skip_bits & SKIP_HAS_ELLIPSIS, true, export_flag) < 0)
                    return -1;
            } else {
                var_name = JS_ATOM_NULL;
                enum_depth = 0;
                if (tok) {
                    var_name = js_parse_destructuring_var(s, tok, is_arg);
                    if (var_name == JS_ATOM_NULL)
                        goto var_error;
                    if (js_define_var(s, var_name, tok))
                        goto var_error;
                    if (export_flag) {
                        if (!add_export_entry(s, s->cur_func->module, var_name, var_name,
                                              JS_EXPORT_TYPE_LOCAL))
                            goto var_error;
                    }
                    opcode = OP_scope_get_var;
                    scope = s->cur_func->scope_level;
                } else {
                    target_start = s->token.ptr;
                    if (js_parse_left_hand_side_expr(s))
                        return -1;
                    target_end = s->last_ptr;
                    if (get_lvalue(s, &opcode, &scope, &var_name,
                                   &label_lvalue, &enum_depth, false, '[')) {
                        return -1;
                    }
                }
                if (has_spread) {
                    js_emit_spread_code(s, enum_depth);
                } else {
                    emit_op(s, OP_for_of_next);
                    emit_u8(s, enum_depth);
                    emit_op(s, OP_drop);
                }
                if (s->token.val == '=' && !has_spread) {
                    /* handle optional default value */
                    int label_hasval;
                    emit_op(s, OP_dup);
                    emit_op(s, OP_undefined);
                    emit_op(s, OP_strict_eq);
                    label_hasval = emit_goto(s, OP_if_false, -1);
                    if (next_token(s))
                        goto var_error;
                    emit_op(s, OP_drop);
                    int fallback = js_count_block(s, s->last_ptr, JS_COUNTED_BLOCK);
                    if (js_parse_assign_expr(s))
                        goto var_error;
                    js_count_end(s, fallback, s->last_ptr);
                    if (opcode == OP_scope_get_var || opcode == OP_get_ref_value)
                        set_object_name(s, var_name);
                    emit_label(s, label_hasval);
                }
                /* store value into lvalue object */
                emit_source_loc_again(s, pattern_loc);
                if (target_end)
                    emit_source_range(s, target_start, target_end);
                put_lvalue(s, opcode, scope, var_name,
                           label_lvalue, PUT_LVALUE_NOKEEP_DEPTH,
                           (tok == TOK_CONST || tok == TOK_LET));
            }
            if (s->token.val == ']')
                break;
            if (has_spread)
                return js_parse_error(s, "rest element must be the last one");
            /* accept a trailing comma before the ']' */
            if (js_parse_expect(s, ','))
                return -1;
        }
        /* close iterator object:
           if completed, enum_obj has been replaced by undefined */
        emit_source_loc_again(s, pattern_loc);
        set_source_range_end(s, range_pos, s->buf_ptr);
        emit_op(s, OP_iterator_close);
        pop_break_entry(s->cur_func);
        if (next_token(s))
            return -1;
    } else {
        return js_parse_error(s, "invalid assignment syntax");
    }
    if (s->token.val == '=' && allow_initializer) {
        label_done = emit_goto(s, OP_goto, -1);
        if (next_token(s))
            return -1;
        emit_mark(s, JS_MARK_PATTERN_INITIALIZER, 0);
        emit_label(s, label_parse);
        if (hasval)
            emit_op(s, OP_drop);
        pattern_loc = s->cur_func->last_source_loc;
        s->cur_func->last_source_loc = (JSSourceLoc){ 0 };
        int fallback = hasval ? js_count_block(s, s->last_ptr, JS_COUNTED_BLOCK) : -1;
        if (js_parse_assign_expr(s))
            return -1;
        js_count_end(s, fallback, s->last_ptr);
        if (!s->cur_func->last_source_loc.line_num)
            s->cur_func->last_source_loc = pattern_loc;
        else if (value_loc_pos >= 0)
            set_source_loc(s, value_loc_pos, s->cur_func->last_source_loc);
        emit_goto(s, OP_goto, label_assign);
        emit_label(s, label_done);
        has_initializer = true;
    } else {
        /* normally hasval is true except if
           js_parse_skip_parens_token() was wrong in the parsing */
        //        assert(hasval);
        if (!hasval) {
            js_parse_error(s, "too complicated destructuring expression");
            return -1;
        }
        /* remove test and decrement label ref count */
        memset(s->cur_func->byte_code.buf + start_addr, OP_nop,
               assign_addr - start_addr);
        if (label_parse >= 0)
            s->cur_func->label_slots[label_parse].ref_count--;
        has_initializer = false;
    }
    emit_mark(s, JS_MARK_PATTERN_END, 0);
    return has_initializer;

 prop_error:
    JS_FreeAtom(s->ctx, prop_name);
 var_error:
    JS_FreeAtom(s->ctx, var_name);
    return -1;
}

typedef enum FuncCallType {
    FUNC_CALL_NORMAL,
    FUNC_CALL_NEW,
    FUNC_CALL_SUPER_CTOR,
    FUNC_CALL_TEMPLATE,
} FuncCallType;

static void optional_chain_test(JSParseState *s, int *poptional_chaining_label,
                                int drop_count)
{
    int label_next, i;
    if (*poptional_chaining_label < 0)
        *poptional_chaining_label = new_label(s);
   /* XXX: could be more efficient with a specific opcode */
    emit_op(s, OP_dup);
    emit_op(s, OP_is_undefined_or_null);
    label_next = emit_goto(s, OP_if_false, -1);
    for(i = 0; i < drop_count; i++)
        emit_op(s, OP_drop);
    emit_op(s, OP_undefined);
    emit_goto(s, OP_goto, *poptional_chaining_label);
    emit_label(s, label_next);
    js_count_block(s, s->chain_start, JS_COUNTED_CHAIN);
}

static void js_note_import_meta(JSFunctionDef *fd)
{
    while (fd->parent)
        fd = fd->parent;
    if (fd->module)
        fd->module->has_import_meta = true;
}

/* allowed parse_flags: PF_POSTFIX_CALL */
/// Without PF_POSTFIX_CALL it reads what `new` constructs: the first arguments behind it belong to that `new`, and an optional chain is refused.
static __exception int js_parse_postfix_expr(JSParseState *s, int parse_flags)
{
    FuncCallType call_type;
    int optional_chaining_label;
    int import_line_num, import_col_num;
    JSImportPhase import_phase;
    bool is_meta;
    int new_line_num = 0, new_col_num = 0;
    JSSourceLoc super_loc = { 0, 0 };
    int super_this_end = -1;
    bool accept_lparen = (parse_flags & PF_POSTFIX_CALL) != 0;
    const uint8_t *start_ptr = s->new_ptr ? s->new_ptr : s->token.ptr;

    s->new_ptr = NULL;

    call_type = FUNC_CALL_NORMAL;
    switch(s->token.val) {
    case TOK_NUMBER:
        {
            JSValue val;
            val = s->token.u.num.val;

            if (JS_VALUE_GET_TAG(val) == JS_TAG_INT) {
                emit_op(s, OP_push_i32);
                emit_u32(s, JS_VALUE_GET_INT(val));
            } else if (JS_VALUE_GET_TAG(val) == JS_TAG_SHORT_BIG_INT) {
                int64_t v;
                v = JS_VALUE_GET_SHORT_BIG_INT(val);
                if (v >= INT32_MIN && v <= INT32_MAX) {
                    emit_op(s, OP_push_bigint_i32);
                    emit_u32(s, v);
                } else {
                    goto large_number;
                }
            } else {
            large_number:
                if (emit_push_const(s, val, 0) < 0)
                    return -1;
            }
        }
        if (next_token(s))
            return -1;
        break;
    case TOK_TEMPLATE:
        if (js_parse_template(s, 0, NULL))
            return -1;
        break;
    case TOK_STRING:
        if (emit_push_const(s, s->token.u.str.str, 1))
            return -1;
        if (next_token(s))
            return -1;
        break;

    case TOK_DIV_ASSIGN:
        s->buf_ptr -= 2;
        goto parse_regexp;
    case '/':
        s->buf_ptr--;
    parse_regexp:
        {
            JSValue str;
            int ret, backtrace_flags;
            if (!s->ctx->compile_regexp)
                return js_parse_error(s, "RegExp is not supported");
            /* the previous token is '/' or '/=', so no need to free */
            if (js_parse_regexp(s))
                return -1;
            ret = emit_push_const(s, s->token.u.regexp.body, 0);
            str = s->ctx->compile_regexp(s->ctx, s->token.u.regexp.body,
                                         s->token.u.regexp.flags);
            if (JS_IsException(str)) {
                /* add the line number info */
                backtrace_flags = 0;
                if (s->cur_func && s->cur_func->backtrace_barrier)
                    backtrace_flags = JS_BACKTRACE_FLAG_SINGLE_LEVEL;
                build_backtrace(s->ctx, s->ctx->rt->current_exception, JS_UNDEFINED,
                                s->filename,
                                s->token.line_num,
                                s->token.col_num,
                                backtrace_flags);
                return -1;
            }
            ret = emit_push_const(s, str, 0);
            JS_FreeValue(s->ctx, str);
            if (ret)
                return -1;
            /* we use a specific opcode to be sure the correct
               function is called (otherwise the bytecode would have
               to be verified by the RegExp constructor) */
            emit_op(s, OP_regexp);
            if (next_token(s))
                return -1;
        }
        break;
    case '(':
        if (js_parse_expr_paren(s))
            return -1;
        break;
    case TOK_FUNCTION:
        if (js_parse_function_decl(s, JS_PARSE_FUNC_EXPR,
                                   JS_FUNC_NORMAL, JS_ATOM_NULL,
                                   s->token.ptr,
                                   s->token.line_num,
                                   s->token.col_num))
            return -1;
        break;
    case TOK_CLASS:
        if (js_parse_class(s, true, JS_PARSE_EXPORT_NONE))
            return -1;
        break;
    case TOK_NULL:
        if (next_token(s))
            return -1;
        emit_op(s, OP_null);
        break;
    case TOK_THIS:
        if (next_token(s))
            return -1;
        emit_op(s, OP_scope_get_var);
        emit_atom(s, JS_ATOM_this);
        emit_u16(s, 0);
        break;
    case TOK_FALSE:
        if (next_token(s))
            return -1;
        emit_op(s, OP_push_false);
        break;
    case TOK_TRUE:
        if (next_token(s))
            return -1;
        emit_op(s, OP_push_true);
        break;
    case TOK_IDENT:
        {
            JSAtom name;
            int identifier_line_num = s->token.line_num;
            int identifier_col_num = js_parse_column(s, s->token.ptr);
            if (s->token.u.ident.is_reserved) {
                return js_parse_error_reserved_identifier(s);
            }
            if (token_is_pseudo_keyword(s, JS_ATOM_async) &&
                peek_token(s, true) != '\n') {
                const uint8_t *source_ptr;
                int source_line_num;
                int source_col_num;

                source_ptr = s->token.ptr;
                source_line_num = s->token.line_num;
                source_col_num = s->token.col_num;
                if (next_token(s))
                    return -1;
                if (s->token.val == TOK_FUNCTION) {
                    if (js_parse_function_decl(s, JS_PARSE_FUNC_EXPR,
                                               JS_FUNC_ASYNC, JS_ATOM_NULL,
                                               source_ptr,
                                               source_line_num,
                                               source_col_num))
                        return -1;
                } else {
                    name = JS_DupAtom(s->ctx, JS_ATOM_async);
                    goto do_get_var;
                }
            } else {
                if (s->token.u.ident.atom == JS_ATOM_arguments &&
                    !s->cur_func->arguments_allowed) {
                    js_parse_error(s, "'arguments' identifier is not allowed in class field initializer");
                    return -1;
                }
                name = JS_DupAtom(s->ctx, s->token.u.ident.atom);
                if (next_token(s)) { /* update line number before emitting code */
                    JS_FreeAtom(s->ctx, name);
                    return -1;
                }
            do_get_var:
                if (s->columns_at_callee_end) {
                    JSSourceLoc end = js_last_token_end(s);
                    identifier_line_num = end.line_num;
                    identifier_col_num = end.col_num;
                }
                emit_source_loc_at(s, identifier_line_num, identifier_col_num);
                emit_op(s, OP_scope_get_var);
                emit_u32(s, name);
                emit_u16(s, s->cur_func->scope_level);
            }
        }
        break;
    case '{':
    case '[':
        {
            int skip_bits, tok = TOK_EOF;
            if (s->token.ptr == s->assign_ptr && js_parse_skip_parens_token(s, &tok, &skip_bits, false))
                return -1;
            if (tok == '=') {
                if (js_parse_destructuring_element(s, 0, false, false, skip_bits & SKIP_HAS_ELLIPSIS, true, false) < 0)
                    return -1;
            } else {
                if (s->token.val == '{') {
                    if (js_parse_object_literal(s))
                        return -1;
                } else {
                    if (js_parse_array_literal(s))
                        return -1;
                }
            }
        }
        break;
    case TOK_NEW:
        new_line_num = s->token.line_num;
        new_col_num = s->token.col_num;
        if (next_token(s))
            return -1;
        if (s->token.val == '.') {
            if (next_token(s))
                return -1;
            if (!token_is_pseudo_keyword(s, JS_ATOM_target))
                return js_parse_error(s, "expecting target");
            if (!s->cur_func->new_target_allowed)
                return js_parse_error(s, "new.target only allowed within functions");
            if (next_token(s))
                return -1;
            emit_op(s, OP_scope_get_var);
            emit_atom(s, JS_ATOM_new_target);
            emit_u16(s, 0);
        } else {
            emit_source_loc(s);
            s->new_ptr = start_ptr;
            if (js_parse_postfix_expr(s, 0))
                return -1;
            if (s->token.val != '(') {
                /* new operator on an object */
                emit_source_loc_at(s, new_line_num, new_col_num);
                emit_mark(s, JS_MARK_CALL, 0);
                emit_op(s, OP_dup);
                emit_source_range(s, start_ptr, s->last_ptr);
                emit_op(s, OP_call_constructor);
                emit_u16(s, 0);
                emit_call_end_mark(s);
            } else {
                accept_lparen = true;
                call_type = FUNC_CALL_NEW;
            }
        }
        break;
    case TOK_SUPER:
        super_loc = js_token_loc(s);
        if (next_token(s))
            return -1;
        if (s->token.val == '(') {
            if (!s->cur_func->super_call_allowed)
                return js_parse_error(s, "super() is only valid in a derived class constructor");
            // `new super()`: the operand of `new` is parsed without the
            // call, so nothing would be pushed for it
            if (!accept_lparen)
                return js_parse_error(s, "'super' keyword unexpected here");
            call_type = FUNC_CALL_SUPER_CTOR;
        } else if (s->token.val == '.' || s->token.val == '[') {
            if (!s->cur_func->super_allowed)
                return js_parse_error(s, "'super' is only valid in a method");
            emit_op(s, OP_scope_get_var);
            emit_atom(s, JS_ATOM_this);
            emit_u16(s, 0);
            super_this_end = s->cur_func->byte_code.size;
            emit_op(s, OP_nop);
            emit_op(s, OP_scope_get_var);
            emit_atom(s, JS_ATOM_home_object);
            emit_u16(s, 0);
            emit_op(s, OP_get_super);
        } else {
            return js_parse_error(s, "invalid use of 'super'");
        }
        break;
    case TOK_IMPORT:
        import_line_num = s->token.line_num;
        import_col_num = s->token.col_num;
        import_phase = JS_IMPORT_PHASE_EVALUATION;
        is_meta = false;
        if (next_token(s))
            return -1;
        if (s->token.val == '.') {
            if (next_token(s))
                return -1;
            if (js_token_is_word(s, "defer"))
                import_phase = JS_IMPORT_PHASE_DEFER;
            else if (js_token_is_word(s, "source"))
                import_phase = JS_IMPORT_PHASE_SOURCE;
            else
                is_meta = true;
            if (!is_meta && next_token(s))
                return -1;
        }
        if (is_meta) {
            if (!token_is_pseudo_keyword(s, JS_ATOM_meta))
                return js_parse_error_unexpected(s, ". \"import.\" can only be followed with meta, defer or source.");
            if (!s->is_module)
                return js_parse_error(s, "import.meta only valid in module code");
            if (next_token(s))
                return -1;
            js_note_import_meta(s->cur_func);
            emit_op(s, OP_special_object);
            emit_u8(s, OP_SPECIAL_OBJECT_IMPORT_META);
        } else {
            if (js_parse_expect(s, '('))
                return -1;
            if (!accept_lparen)
                return js_parse_error(s, "invalid use of 'import()'");
            if (js_parse_assign_expr(s))
                return -1;
            if (s->token.val == ',') {
                if (next_token(s))
                    return -1;
                if (s->token.val != ')') {
                    if (js_parse_assign_expr(s))
                        return -1;
                    /* accept a trailing comma */
                    if (s->token.val == ',') {
                        if (next_token(s))
                            return -1;
                    }
                } else {
                    emit_op(s, OP_undefined);
                }
            } else {
                emit_op(s, OP_undefined);
            }
            if (js_parse_expect(s, ')'))
                return -1;
            emit_source_loc_at(s, import_line_num, import_col_num);
            emit_op(s, OP_import);
            emit_u8(s, import_phase);
        }
        break;
    default:
        return js_parse_error_unexpected(s, "");
    }

    optional_chaining_label = -1;
    int chain_first = js_count_mark(s);
    for(;;) {
        JSFunctionDef *fd = s->cur_func;
        bool has_optional_chain = false;
        int line_num = s->token.line_num;
        int col_num = s->token.col_num;

        if (s->token.val == TOK_QUESTION_MARK_DOT) {
            /* optional chaining */
            if (!(parse_flags & PF_POSTFIX_CALL))
                return js_parse_error(s, "Cannot call constructor in an optional chain.");
            s->chain_start = s->last_ptr;
            if (next_token(s))
                return -1;
            has_optional_chain = true;
            if (s->token.val == '(' || s->token.val == '[') {
                line_num = s->token.line_num;
                col_num = s->token.col_num;
            }
            if (s->token.val == '(' && accept_lparen) {
                goto parse_func_call;
            } else if (s->token.val == '[') {
                goto parse_array_access;
            } else {
                goto parse_property;
            }
        } else if (s->token.val == TOK_TEMPLATE &&
                   call_type == FUNC_CALL_NORMAL) {
            if (optional_chaining_label >= 0) {
                return js_parse_error(s, "template literal cannot appear in an optional chain");
            }
            call_type = FUNC_CALL_TEMPLATE;
            if (!s->columns_at_callee_end)
                js_callee_pos(s, &line_num, &col_num);
            goto parse_func_call2;
        } else if (s->token.val == '(' && accept_lparen) {
            int opcode, arg_count, drop_count;

            /* function call */
        parse_func_call:
            if (s->columns_at_callee_end) {
                JSSourceLoc end = js_last_token_end(s);
                line_num = end.line_num;
                col_num = end.col_num;
            } else if (!has_optional_chain) {
                js_callee_pos(s, &line_num, &col_num);
            }
            if (next_token(s))
                return -1;

            if (call_type == FUNC_CALL_NORMAL) {
            parse_func_call2:
                switch(opcode = get_prev_opcode(fd)) {
                case OP_get_field:
                    /* keep the object on the stack */
                    fd->byte_code.buf[fd->last_opcode_pos] = OP_get_field2;
                    drop_count = 2;
                    break;
                case OP_get_field_opt_chain:
                    {
                        int opt_chain_label, next_label;
                        opt_chain_label = get_u32(fd->byte_code.buf +
                                                  fd->last_opcode_pos + 1 + 4 + 1);
                        /* keep the object on the stack */
                        fd->byte_code.buf[fd->last_opcode_pos] = OP_get_field2;
                        fd->byte_code.size = fd->last_opcode_pos + 1 + 4;
                        next_label = emit_goto(s, OP_goto, -1);
                        emit_label(s, opt_chain_label);
                        /* need an additional undefined value for the
                           case where the optional field does not
                           exists */
                        emit_op(s, OP_undefined);
                        emit_label(s, next_label);
                        drop_count = 2;
                        opcode = OP_get_field;
                    }
                    break;
                case OP_scope_get_private_field:
                    /* keep the object on the stack */
                    fd->byte_code.buf[fd->last_opcode_pos] = OP_scope_get_private_field2;
                    drop_count = 2;
                    break;
                case OP_get_array_el:
                    /* keep the object on the stack */
                    fd->byte_code.buf[fd->last_opcode_pos] = OP_get_array_el2;
                    drop_count = 2;
                    break;
                case OP_get_array_el_opt_chain:
                    {
                        int opt_chain_label, next_label;
                        opt_chain_label = get_u32(fd->byte_code.buf +
                                                  fd->last_opcode_pos + 1 + 1);
                        /* keep the object on the stack */
                        fd->byte_code.buf[fd->last_opcode_pos] = OP_get_array_el2;
                        fd->byte_code.size = fd->last_opcode_pos + 1;
                        next_label = emit_goto(s, OP_goto, -1);
                        emit_label(s, opt_chain_label);
                        /* need an additional undefined value for the
                           case where the optional field does not
                           exists */
                        emit_op(s, OP_undefined);
                        emit_label(s, next_label);
                        drop_count = 2;
                        opcode = OP_get_array_el;
                    }
                    break;
                case OP_scope_get_var:
                    {
                        JSAtom name;
                        int scope;
                        name = get_u32(fd->byte_code.buf + fd->last_opcode_pos + 1);
                        scope = get_u16(fd->byte_code.buf + fd->last_opcode_pos + 5);
                        if (name == JS_ATOM_eval && call_type == FUNC_CALL_NORMAL && !has_optional_chain) {
                            /* direct 'eval' */
                            opcode = OP_eval;
                        } else {
                            /* verify if function name resolves to a simple
                               get_loc/get_arg: a function call inside a `with`
                               statement can resolve to a method call of the
                               `with` context object
                             */
                            /* XXX: always generate the OP_scope_get_ref
                               and remove it in variable resolution
                               pass ? */
                            if (has_with_scope(fd, scope)) {
                                opcode = OP_scope_get_ref;
                                fd->byte_code.buf[fd->last_opcode_pos] = opcode;
                            }
                        }
                        drop_count = 1;
                    }
                    break;
                case OP_get_super_value:
                    if (super_this_end >= 0) {
                        fd->byte_code.buf[super_this_end] = OP_dup;
                    } else {
                        fd->byte_code.size = fd->last_opcode_pos;
                        emit_op(s, OP_dup3);
                        emit_op(s, OP_get_super_value);
                        emit_op(s, OP_nip);
                        emit_op(s, OP_nip);
                    }
                    /* on stack: this func_obj */
                    opcode = OP_get_array_el;
                    drop_count = 2;
                    break;
                default:
                    opcode = OP_invalid;
                    drop_count = 1;
                    break;
                }
                if (has_optional_chain) {
                    optional_chain_test(s, &optional_chaining_label,
                                        drop_count);
                }
            } else {
                opcode = OP_invalid;
            }

            int marked = emit_mark(s, JS_MARK_CALL, 0);
            if (call_type == FUNC_CALL_TEMPLATE) {
                if (js_parse_template(s, 1, &arg_count))
                    return -1;
                goto emit_func_call;
            } else if (call_type == FUNC_CALL_SUPER_CTOR) {
                emit_op(s, OP_scope_get_var);
                emit_atom(s, JS_ATOM_this_active_func);
                emit_u16(s, 0);

                emit_op(s, OP_get_super);

                emit_op(s, OP_scope_get_var);
                emit_atom(s, JS_ATOM_new_target);
                emit_u16(s, 0);
            } else if (call_type == FUNC_CALL_NEW) {
                emit_op(s, OP_dup); /* new.target = function */
            }

            /* parse arguments */
            arg_count = 0;
            while (s->token.val != ')') {
                if (arg_count >= 65535) {
                    return js_parse_error(s, "too many arguments in function call (only %d allowed)",
                                          65535 - 1);
                }
                if (s->token.val == TOK_ELLIPSIS)
                    break;
                if (js_parse_assign_expr(s))
                    return -1;
                arg_count++;
                if (s->token.val == ')')
                    break;
                /* accept a trailing comma before the ')' */
                if (js_parse_expect(s, ','))
                    return -1;
            }
            if (s->token.val == TOK_ELLIPSIS) {
                set_mark_value(s, marked, arg_count | JS_CALL_HAS_SPREAD);
                emit_op(s, OP_array_from);
                emit_u16(s, arg_count);
                emit_op(s, OP_push_i32);
                emit_u32(s, arg_count);

                /* on stack: array idx */
                while (s->token.val != ')') {
                    if (s->token.val == TOK_ELLIPSIS) {
                        JSSourceLoc loc;
                        if (next_token(s))
                            return -1;
                        loc = js_token_loc(s);
                        if (js_parse_assign_expr(s))
                            return -1;
                        emit_source_loc_again(s, loc);
                        /* XXX: could pass is_last indicator? */
                        emit_op(s, OP_append);
                    } else {
                        if (js_parse_assign_expr(s))
                            return -1;
                        /* array idx val */
                        emit_op(s, OP_define_array_el);
                        emit_op(s, OP_inc);
                    }
                    if (s->token.val == ')')
                        break;
                    /* accept a trailing comma before the ')' */
                    if (js_parse_expect(s, ','))
                        return -1;
                }
                if (next_token(s))
                    return -1;
                /* drop the index */
                emit_op(s, OP_drop);

                /* apply function call */
                if (call_type == FUNC_CALL_NEW)
                    emit_source_loc_at(s, new_line_num, new_col_num);
                emit_source_loc_at(s, line_num, col_num);
                emit_source_range(s, start_ptr, s->last_ptr);
                switch(opcode) {
                case OP_get_field:
                case OP_scope_get_private_field:
                case OP_get_array_el:
                case OP_scope_get_ref:
                    /* obj func array -> func obj array */
                    emit_op(s, OP_perm3);
                    emit_op(s, OP_apply);
                    emit_u16(s, call_type == FUNC_CALL_NEW);
                    emit_call_end_mark(s);
                    break;
                case OP_eval:
                    emit_op(s, OP_apply_eval);
                    emit_u16(s, fd->scope_level);
                    emit_call_end_mark(s);
                    fd->has_eval_call = true;
                    break;
                default:
                    if (call_type == FUNC_CALL_SUPER_CTOR) {
                        emit_op(s, OP_apply);
                        emit_u16(s, 1);
                        emit_call_end_mark(s);
                        /* set the 'this' value */
                        emit_op(s, OP_dup);
                        emit_op(s, OP_scope_put_var_init);
                        emit_atom(s, JS_ATOM_this);
                        emit_u16(s, 0);

                        emit_class_field_init(s);
                    } else if (call_type == FUNC_CALL_NEW) {
                        /* obj func array -> func obj array */
                        emit_op(s, OP_perm3);
                        emit_op(s, OP_apply);
                        emit_u16(s, 1);
                        emit_call_end_mark(s);
                    } else {
                        /* func array -> func undef array */
                        emit_op(s, OP_undefined);
                        emit_op(s, OP_swap);
                        emit_op(s, OP_apply);
                        emit_u16(s, 0);
                        emit_call_end_mark(s);
                    }
                    break;
                }
            } else {
                if (next_token(s))
                    return -1;
            emit_func_call:
                set_mark_value(s, marked, arg_count);
                if (call_type == FUNC_CALL_NEW)
                    emit_source_loc_at(s, new_line_num, new_col_num);
                emit_source_loc_at(s, line_num, col_num);
                emit_source_range(s, start_ptr, s->last_ptr);
                switch(opcode) {
                case OP_get_field:
                case OP_scope_get_private_field:
                case OP_get_array_el:
                case OP_scope_get_ref:
                    emit_op(s, OP_call_method);
                    emit_u16(s, arg_count);
                    emit_call_end_mark(s);
                    break;
                case OP_eval:
                    emit_op(s, OP_eval);
                    emit_u16(s, arg_count);
                    emit_u16(s, fd->scope_level);
                    emit_call_end_mark(s);
                    fd->has_eval_call = true;
                    break;
                default:
                    if (call_type == FUNC_CALL_SUPER_CTOR) {
                        emit_op(s, OP_call_constructor);
                        emit_u16(s, arg_count);
                        emit_call_end_mark(s);

                        /* set the 'this' value */
                        emit_op(s, OP_dup);
                        emit_op(s, OP_scope_put_var_init);
                        emit_atom(s, JS_ATOM_this);
                        emit_u16(s, 0);

                        emit_class_field_init(s);
                    } else if (call_type == FUNC_CALL_NEW) {
                        emit_op(s, OP_call_constructor);
                        emit_u16(s, arg_count);
                        emit_call_end_mark(s);
                    } else {
                        emit_op(s, OP_call);
                        emit_u16(s, arg_count);
                        emit_call_end_mark(s);
                    }
                    break;
                }
            }
            if (call_type == FUNC_CALL_TEMPLATE)
                fd->last_opcode_pos = -1;
            call_type = FUNC_CALL_NORMAL;
            accept_lparen = (parse_flags & PF_POSTFIX_CALL) != 0;
        } else if (s->token.val == '.') {
            if (next_token(s))
                return -1;
        parse_property:
            if (s->token.val == TOK_PRIVATE_NAME) {
                /* private class field */
                if (get_prev_opcode(fd) == OP_get_super) {
                    return js_parse_error(s, "private class field forbidden after super");
                }
                if (has_optional_chain) {
                    optional_chain_test(s, &optional_chaining_label, 1);
                }
                emit_source_loc_at(s, line_num, col_num);
                emit_source_range(s, start_ptr, s->buf_ptr);
                emit_op(s, OP_scope_get_private_field);
                emit_atom(s, s->token.u.ident.atom);
                emit_u16(s, s->cur_func->scope_level);
            } else {
                if (!token_is_ident(s->token.val)) {
                    return js_parse_error(s, "expecting field name");
                }
                if (get_prev_opcode(fd) == OP_get_super) {
                    JSValue val;
                    int ret;
                    val = JS_AtomToValue(s->ctx, s->token.u.ident.atom);
                    ret = emit_push_const(s, val, 1);
                    JS_FreeValue(s->ctx, val);
                    if (ret)
                        return -1;
                    emit_source_loc_at(s, super_loc.line_num, super_loc.col_num);
                    emit_source_range(s, start_ptr, s->buf_ptr);
                    emit_op(s, OP_get_super_value);
                } else {
                    if (has_optional_chain) {
                        optional_chain_test(s, &optional_chaining_label, 1);
                    }
                    emit_source_loc_at(s, line_num, col_num);
                    emit_source_range(s, start_ptr, s->buf_ptr);
                    emit_op(s, OP_get_field);
                    emit_atom(s, s->token.u.ident.atom);
                }
            }
            if (next_token(s))
                return -1;
        } else if (s->token.val == '[') {
            int prev_op;

        parse_array_access:
            prev_op = get_prev_opcode(fd);
            if (has_optional_chain) {
                optional_chain_test(s, &optional_chaining_label, 1);
            }
            if (next_token(s))
                return -1;
            if (js_parse_expr(s))
                return -1;
            if (js_parse_expect(s, ']'))
                return -1;
            if (prev_op == OP_get_super) {
                emit_source_loc_at(s, super_loc.line_num, super_loc.col_num);
                emit_source_range(s, start_ptr, s->last_ptr);
                emit_op(s, OP_get_super_value);
            } else {
                emit_source_loc_at(s, line_num, col_num);
                emit_source_range(s, start_ptr, s->last_ptr);
                emit_op(s, OP_get_array_el);
            }
        } else {
            break;
        }
    }
    if (optional_chaining_label >= 0) {
        JSFunctionDef *fd = s->cur_func;
        int opcode;
        js_count_close(s, chain_first, JS_COUNTED_CHAIN, s->last_ptr);
        emit_label_raw(s, optional_chaining_label);
        /* modify the last opcode so that it is an indicator of an
           optional chain */
        opcode = get_prev_opcode(fd);
        if (opcode == OP_get_field || opcode == OP_get_array_el) {
            if (opcode == OP_get_field)
                opcode = OP_get_field_opt_chain;
            else
                opcode = OP_get_array_el_opt_chain;
            fd->byte_code.buf[fd->last_opcode_pos] = opcode;
        } else {
            fd->last_opcode_pos = -1;
        }
    }
    return 0;
}

static __exception int js_parse_delete(JSParseState *s)
{
    JSFunctionDef *fd = s->cur_func;
    JSAtom name;
    int opcode;
    const uint8_t *start_ptr = s->token.ptr;

    if (next_token(s))
        return -1;
    if (js_parse_unary(s, PF_POW_FORBIDDEN))
        return -1;
    switch(opcode = get_prev_opcode(fd)) {
    case OP_get_field:
    case OP_get_field_opt_chain:
        {
            JSValue val;
            int ret, opt_chain_label, next_label;
            if (opcode == OP_get_field_opt_chain) {
                opt_chain_label = get_u32(fd->byte_code.buf +
                                          fd->last_opcode_pos + 1 + 4 + 1);
            } else {
                opt_chain_label = -1;
            }
            name = get_u32(fd->byte_code.buf + fd->last_opcode_pos + 1);
            fd->byte_code.size = fd->last_opcode_pos;
            val = JS_AtomToValue(s->ctx, name);
            ret = emit_push_const(s, val, 1);
            JS_FreeValue(s->ctx, val);
            JS_FreeAtom(s->ctx, name);
            if (ret)
                return ret;
            emit_source_loc_at(s, s->last_line_num, s->last_col_num);
            emit_source_range(s, start_ptr, s->last_ptr);
            emit_op(s, OP_delete);
            if (opt_chain_label >= 0) {
                next_label = emit_goto(s, OP_goto, -1);
                emit_label(s, opt_chain_label);
                /* if the optional chain is not taken, return 'true' */
                emit_op(s, OP_drop);
                emit_op(s, OP_push_true);
                emit_label(s, next_label);
            }
            fd->last_opcode_pos = -1;
        }
        break;
    case OP_get_array_el:
        fd->byte_code.size = fd->last_opcode_pos;
        fd->last_opcode_pos = -1;
        emit_source_loc_at(s, s->last_line_num, s->last_col_num);
        emit_source_range(s, start_ptr, s->last_ptr);
        emit_op(s, OP_delete);
        break;
    case OP_get_array_el_opt_chain:
        {
            int opt_chain_label, next_label;
            opt_chain_label = get_u32(fd->byte_code.buf +
                                      fd->last_opcode_pos + 1 + 1);
            fd->byte_code.size = fd->last_opcode_pos;
            emit_source_loc_at(s, s->last_line_num, s->last_col_num);
            emit_source_range(s, start_ptr, s->last_ptr);
            emit_op(s, OP_delete);
            next_label = emit_goto(s, OP_goto, -1);
            emit_label(s, opt_chain_label);
            /* if the optional chain is not taken, return 'true' */
            emit_op(s, OP_drop);
            emit_op(s, OP_push_true);
            emit_label(s, next_label);
            fd->last_opcode_pos = -1;
        }
        break;
    case OP_scope_get_var:
        /* 'delete this': this is not a reference */
        name = get_u32(fd->byte_code.buf + fd->last_opcode_pos + 1);
        if (name == JS_ATOM_this || name == JS_ATOM_new_target)
            goto ret_true;
        if (fd->is_strict_mode) {
            return js_parse_error(s, "cannot delete a direct reference in strict mode");
        } else {
            fd->byte_code.buf[fd->last_opcode_pos] = OP_scope_delete_var;
        }
        break;
    case OP_scope_get_private_field:
        return js_parse_error(s, "cannot delete a private class field");
    case OP_get_super_value:
        fd->byte_code.size = fd->last_opcode_pos;
        fd->last_opcode_pos = -1;
        emit_op(s, OP_throw_error);
        emit_atom(s, JS_ATOM_NULL);
        emit_u8(s, JS_THROW_ERROR_DELETE_SUPER);
        break;
    default:
    ret_true:
        emit_op(s, OP_drop);
        emit_op(s, OP_push_true);
        break;
    }
    return 0;
}

static __exception int js_parse_var(JSParseState *s, int parse_flags, int tok,
                                    bool export_flag);

static bool js_is_member_lvalue(int opcode)
{
    return opcode == OP_get_field || opcode == OP_get_array_el ||
        opcode == OP_scope_get_private_field || opcode == OP_get_super_value;
}

/* allowed parse_flags: PF_POW_ALLOWED, PF_POW_FORBIDDEN */
static __exception int js_parse_unary(JSParseState *s, int parse_flags)
{
    int await_line_num, await_col_num;
    int op;
    JSSourceLoc start = { s->token.line_num, s->token.col_num };

    switch(s->token.val) {
    case '+':
    case '-':
    case '!':
    case '~':
    case TOK_VOID:
        op = s->token.val;
        if (next_token(s))
            return -1;
        if (js_parse_unary(s, PF_POW_FORBIDDEN))
            return -1;
        switch(op) {
        case '-':
            emit_source_loc_again(s, start);
            emit_op(s, OP_neg);
            break;
        case '+':
            emit_source_loc_again(s, start);
            emit_op(s, OP_plus);
            break;
        case '!':
            emit_op(s, OP_lnot);
            break;
        case '~':
            emit_source_loc_again(s, start);
            emit_op(s, OP_not);
            break;
        case TOK_VOID:
            emit_op(s, OP_drop);
            emit_op(s, OP_undefined);
            break;
        default:
            abort();
        }
        parse_flags = 0;
        break;
    case TOK_DEC:
    case TOK_INC:
        {
            int opcode, op, scope, label;
            JSAtom name;
            op = s->token.val;
            if (next_token(s))
                return -1;
            start = (JSSourceLoc){ s->token.line_num, s->token.col_num };
            if (js_parse_unary(s, 0))
                return -1;
            if (get_lvalue(s, &opcode, &scope, &name, &label, NULL, true, op))
                return -1;
            emit_op(s, OP_dec + op - TOK_DEC);
            if (js_is_member_lvalue(opcode))
                emit_source_loc_again(s, start);
            put_lvalue(s, opcode, scope, name, label, PUT_LVALUE_KEEP_TOP,
                       false);
        }
        break;
    case TOK_TYPEOF:
        {
            JSFunctionDef *fd;
            if (next_token(s))
                return -1;
            if (js_parse_unary(s, PF_POW_FORBIDDEN))
                return -1;
            /* reference access should not return an exception, so we
               patch the get_var */
            fd = s->cur_func;
            if (get_prev_opcode(fd) == OP_scope_get_var) {
                fd->byte_code.buf[fd->last_opcode_pos] = OP_scope_get_var_undef;
            }
            emit_op(s, OP_typeof);
            parse_flags = 0;
        }
        break;
    case TOK_DELETE:
        if (js_parse_delete(s))
            return -1;
        parse_flags = 0;
        break;
    case TOK_AWAIT:
        if (!(s->cur_func->func_kind & JS_FUNC_ASYNC))
            return js_parse_error(s, "unexpected 'await' keyword");
        if (!s->cur_func->in_function_body)
            return js_parse_error(s, "await in default expression");
        s->left = true;
        await_line_num = s->token.line_num;
        await_col_num = s->token.col_num;
        if (next_token(s))
            return -1;
        if (js_parse_unary(s, PF_POW_FORBIDDEN))
            return -1;
        if (s->cur_func->module)
            emit_source_loc_at(s, await_line_num, await_col_num);
        emit_op(s, OP_await);
        s->cur_func->has_await = true;
        parse_flags = 0;
        break;
    default:
        if (js_parse_postfix_expr(s, PF_POSTFIX_CALL))
            return -1;
        if (!s->got_lf &&
            (s->token.val == TOK_DEC || s->token.val == TOK_INC)) {
            int opcode, op, scope, label;
            JSAtom name;
            op = s->token.val;
            if (get_lvalue(s, &opcode, &scope, &name, &label, NULL, true, op))
                return -1;
            emit_op(s, OP_post_dec + op - TOK_DEC);
            if (js_is_member_lvalue(opcode))
                emit_source_loc_at(s, s->last_line_num, s->last_col_num);
            put_lvalue(s, opcode, scope, name, label, PUT_LVALUE_KEEP_SECOND,
                       false);
            if (next_token(s))
                return -1;
        }
        break;
    }
    if (parse_flags & (PF_POW_ALLOWED | PF_POW_FORBIDDEN)) {
        if (s->token.val == TOK_POW) {
            /* Strict ES7 exponentiation syntax rules: To solve
               conficting semantics between different implementations
               regarding the precedence of prefix operators and the
               postifx exponential, ES7 specifies that -2**2 is a
               syntax error. */
            if (parse_flags & PF_POW_FORBIDDEN)
                return js_parse_error(s, "unparenthesized unary expression can't appear on the left-hand side of '**'");
            if (next_token(s))
                return -1;
            if (js_parse_unary(s, PF_POW_ALLOWED))
                return -1;
            emit_source_loc_again(s, s->binary_loc);
            emit_op(s, OP_pow);
        }
    }
    return 0;
}

static bool js_is_string_token(int tok)
{
    return tok == TOK_STRING || tok == TOK_TEMPLATE;
}

/// The operators of an expression without parentheses share the position where it starts, whatever their precedence. A chain of
/// additions that makes a string has the positions of its operands.
/* allowed parse_flags: PF_IN_ACCEPTED */
static __exception int js_parse_expr_binary(JSParseState *s, int level,
                                            int parse_flags)
{
    int op, opcode, add_count = 0;
    const uint8_t *start_ptr = s->token.ptr;
    const uint8_t *end_ptr = s->buf_ptr;
    int first_token = s->token.val;
    bool is_string;

    if (level == 0) {
        return js_parse_unary(s, PF_POW_ALLOWED);
    } else if (s->token.val == TOK_PRIVATE_NAME &&
               (parse_flags & PF_IN_ACCEPTED) && level == 4 &&
               peek_token(s, false) == TOK_IN) {
        JSAtom atom;
        atom = JS_DupAtom(s->ctx, s->token.u.ident.atom);
        if (next_token(s))
            goto fail_private_in;
        if (s->token.val != TOK_IN)
            goto fail_private_in;
        if (next_token(s))
            goto fail_private_in;
        if (js_parse_expr_binary(s, level - 1, parse_flags)) {
        fail_private_in:
            JS_FreeAtom(s->ctx, atom);
            return -1;
        }
        emit_source_range(s, start_ptr, s->last_ptr);
        emit_op(s, OP_scope_in_private_field);
        emit_atom(s, atom);
        emit_u16(s, s->cur_func->scope_level);
        JS_FreeAtom(s->ctx, atom);
        return 0;
    } else {
        if (js_parse_expr_binary(s, level - 1, parse_flags))
            return -1;
    }
    is_string = js_is_string_token(first_token) && s->last_ptr == end_ptr;
    for(;;) {
        JSSourceLoc loc = s->binary_loc;
        op = s->token.val;
        switch(level) {
        case 1:
            switch(op) {
            case '*':
                opcode = OP_mul;
                break;
            case '/':
                opcode = OP_div;
                break;
            case '%':
                opcode = OP_mod;
                break;
            default:
                return 0;
            }
            break;
        case 2:
            switch(op) {
            case '+':
                opcode = OP_add;
                break;
            case '-':
                opcode = OP_sub;
                break;
            default:
                return 0;
            }
            break;
        case 3:
            switch(op) {
            case TOK_SHL:
                opcode = OP_shl;
                break;
            case TOK_SAR:
                opcode = OP_sar;
                break;
            case TOK_SHR:
                opcode = OP_shr;
                break;
            default:
                return 0;
            }
            break;
        case 4:
            switch(op) {
            case '<':
                opcode = OP_lt;
                break;
            case '>':
                opcode = OP_gt;
                break;
            case TOK_LTE:
                opcode = OP_lte;
                break;
            case TOK_GTE:
                opcode = OP_gte;
                break;
            case TOK_INSTANCEOF:
                opcode = OP_instanceof;
                break;
            case TOK_IN:
                if (parse_flags & PF_IN_ACCEPTED) {
                    opcode = OP_in;
                } else {
                    return 0;
                }
                break;
            default:
                return 0;
            }
            break;
        case 5:
            switch(op) {
            case TOK_EQ:
                opcode = OP_eq;
                break;
            case TOK_NEQ:
                opcode = OP_neq;
                break;
            case TOK_STRICT_EQ:
                opcode = OP_strict_eq;
                break;
            case TOK_STRICT_NEQ:
                opcode = OP_strict_neq;
                break;
            default:
                return 0;
            }
            break;
        case 6:
            switch(op) {
            case '&':
                opcode = OP_and;
                break;
            default:
                return 0;
            }
            break;
        case 7:
            switch(op) {
            case '^':
                opcode = OP_xor;
                break;
            default:
                return 0;
            }
            break;
        case 8:
            switch(op) {
            case '|':
                opcode = OP_or;
                break;
            default:
                return 0;
            }
            break;
        default:
            abort();
        }
        if (next_token(s))
            return -1;
        if (opcode == OP_in || opcode == OP_instanceof)
            loc = (JSSourceLoc){ s->token.line_num, s->token.col_num };
        first_token = s->token.val;
        end_ptr = s->buf_ptr;
        if (js_parse_expr_binary(s, level - 1, parse_flags))
            return -1;
        if (opcode == OP_add) {
            bool was_string = is_string;
            if (js_is_string_token(first_token) && s->last_ptr == end_ptr)
                is_string = true;
            if ((is_string && s->token.val == '+') ||
                (was_string && add_count > 0))
                loc.line_num = 0;
            add_count++;
        } else {
            is_string = false;
            add_count = 0;
        }
        if (opcode == OP_eq || opcode == OP_neq || opcode == OP_strict_eq ||
            opcode == OP_strict_neq)
            loc.line_num = 0;
        emit_source_loc_again(s, loc);
        if (opcode == OP_in || opcode == OP_instanceof)
            emit_source_range(s, start_ptr, s->last_ptr);
        emit_op(s, opcode);
    }
    return 0;
}

/* allowed parse_flags: PF_IN_ACCEPTED */
static __exception int js_parse_logical_and_or(JSParseState *s, int op,
                                               int parse_flags)
{
    int label1;

    if (op == TOK_LAND) {
        if (js_parse_expr_binary(s, 8, parse_flags))
            return -1;
    } else {
        if (js_parse_logical_and_or(s, TOK_LAND, parse_flags))
            return -1;
    }
    if (s->token.val == op) {
        label1 = new_label(s);

        for(;;) {
            const uint8_t *left_end = s->last_ptr;
            if (next_token(s))
                return -1;
            emit_op(s, OP_dup);
            emit_goto(s, op == TOK_LAND ? OP_if_false : OP_if_true, label1);
            emit_op(s, OP_drop);
            int right = js_count_block(s, left_end, JS_COUNTED_BLOCK);

            if (op == TOK_LAND) {
                if (js_parse_expr_binary(s, 8, parse_flags))
                    return -1;
            } else {
                if (js_parse_logical_and_or(s, TOK_LAND, parse_flags))
                    return -1;
            }
            js_count_end(s, right, s->last_ptr);
            if (s->token.val != op) {
                if (s->token.val == TOK_DOUBLE_QUESTION_MARK)
                    return js_parse_error(s, "cannot mix ?? with && or ||");
                break;
            }
        }

        emit_label(s, label1);
    }
    return 0;
}

static __exception int js_parse_coalesce_expr(JSParseState *s, int parse_flags)
{
    int label1;
    JSSourceLoc outer = s->binary_loc;

    s->binary_loc = (JSSourceLoc){ s->token.line_num, s->token.col_num };
    if (js_parse_logical_and_or(s, TOK_LOR, parse_flags))
        return -1;
    if (s->token.val == TOK_DOUBLE_QUESTION_MARK) {
        label1 = new_label(s);
        for(;;) {
            const uint8_t *left_end = s->last_ptr;
            if (next_token(s))
                return -1;

            emit_op(s, OP_dup);
            emit_op(s, OP_is_undefined_or_null);
            emit_goto(s, OP_if_false, label1);
            emit_op(s, OP_drop);
            int right = js_count_block(s, left_end, JS_COUNTED_BLOCK);

            if (js_parse_expr_binary(s, 8, parse_flags))
                return -1;
            js_count_end(s, right, s->last_ptr);
            if (s->token.val != TOK_DOUBLE_QUESTION_MARK)
                break;
        }
        emit_label(s, label1);
    }
    s->binary_loc = outer;
    return 0;
}

/* allowed parse_flags: PF_IN_ACCEPTED */
static __exception int js_parse_cond_expr(JSParseState *s, int parse_flags)
{
    int label1, label2;

    if (js_parse_coalesce_expr(s, parse_flags))
        return -1;
    if (s->token.val == '?') {
        if (next_token(s))
            return -1;
        label1 = emit_goto(s, OP_if_false, -1);

        int arm = js_count_block(s, s->last_ptr, JS_COUNTED_BLOCK);
        if (js_parse_assign_expr(s))
            return -1;
        js_count_end(s, arm, s->last_ptr);
        const uint8_t *arm_end = s->last_ptr;
        if (js_parse_expect(s, ':'))
            return -1;

        label2 = emit_goto(s, OP_goto, -1);

        emit_label(s, label1);

        arm = js_count_block(s, arm_end, JS_COUNTED_BLOCK);
        if (js_parse_assign_expr2(s, parse_flags & PF_IN_ACCEPTED))
            return -1;
        js_count_end(s, arm, s->last_ptr);

        emit_label(s, label2);
    }
    return 0;
}

/* allowed parse_flags: PF_IN_ACCEPTED */
static __exception int js_parse_assign_expr2(JSParseState *s, int parse_flags)
{
    int opcode, op, scope;
    JSAtom name0 = JS_ATOM_NULL;
    JSAtom name;
    const uint8_t *start_ptr = s->token.ptr;

    s->assign_ptr = start_ptr;
    if (s->token.val == TOK_YIELD) {
        bool is_star = false, is_async;
        JSSourceLoc loc;

        if (!(s->cur_func->func_kind & JS_FUNC_GENERATOR))
            return js_parse_error(s, "unexpected 'yield' keyword");
        if (!s->cur_func->in_function_body)
            return js_parse_error(s, "yield in default expression");
        s->left = true;
        if (next_token(s))
            return -1;
        /* XXX: is there a better method to detect 'yield' without
           parameters ? */
        if (s->token.val != ';' && s->token.val != ')' &&
            s->token.val != ']' && s->token.val != '}' &&
            s->token.val != ',' && s->token.val != ':' && !s->got_lf) {
            if (s->token.val == '*') {
                is_star = true;
                if (next_token(s))
                    return -1;
            }
            loc = js_token_loc(s);
            if (js_parse_assign_expr2(s, parse_flags))
                return -1;
            if (is_star)
                emit_source_loc_again(s, loc);
        } else {
            emit_op(s, OP_undefined);
        }
        is_async = (s->cur_func->func_kind == JS_FUNC_ASYNC_GENERATOR);

        if (is_star) {
            int label_loop, label_return, label_next;
            int label_return1, label_yield, label_throw, label_throw1;
            int label_throw2;

            label_loop = new_label(s);
            label_yield = new_label(s);

            emit_source_range(s, start_ptr, s->last_ptr);
            emit_op(s, is_async ? OP_for_await_of_start : OP_for_of_start);

            /* remove the catch offset (XXX: could avoid pushing back
               undefined) */
            emit_op(s, OP_drop);
            emit_op(s, OP_undefined);

            emit_op(s, OP_undefined); /* initial value */

            emit_label(s, label_loop);
            emit_source_range(s, start_ptr, s->last_ptr);
            emit_op(s, OP_iterator_next);
            if (is_async)
                emit_op(s, OP_await);
            emit_op(s, OP_check_object);
            emit_op(s, OP_get_field2);
            emit_atom(s, JS_ATOM_done);
            label_next = emit_goto(s, OP_if_true, -1); /* end of loop */
            emit_label(s, label_yield);
            if (is_async) {
                /* OP_async_yield_star takes the value as parameter */
                emit_op(s, OP_get_field);
                emit_atom(s, JS_ATOM_value);
                emit_op(s, OP_async_yield_star);
            } else {
                /* OP_yield_star takes (value, done) as parameter */
                emit_op(s, OP_yield_star);
            }
            emit_op(s, OP_dup);
            label_return = emit_goto(s, OP_if_true, -1);
            emit_op(s, OP_drop);
            emit_goto(s, OP_goto, label_loop);

            emit_label(s, label_return);
            emit_op(s, OP_push_i32);
            emit_u32(s, 2);
            emit_op(s, OP_strict_eq);
            label_throw = emit_goto(s, OP_if_true, -1);

            /* return handling */
            emit_op(s, OP_iterator_call);
            emit_u8(s, 0);
            label_return1 = emit_goto(s, OP_if_true, -1);
            if (is_async)
                emit_op(s, OP_await);
            emit_op(s, OP_check_object);
            emit_op(s, OP_get_field2);
            emit_atom(s, JS_ATOM_done);
            emit_goto(s, OP_if_false, label_yield);

            emit_op(s, OP_get_field);
            emit_atom(s, JS_ATOM_value);
            if (is_async) {
                emit_op(s, OP_nip);
                emit_op(s, OP_nip);
                emit_op(s, OP_nip);
                emit_return_awaited(s, true);
            }

            emit_label(s, label_return1);
            emit_op(s, OP_nip);
            emit_op(s, OP_nip);
            emit_op(s, OP_nip);
            emit_return(s, true);

            /* throw handling */
            emit_label(s, label_throw);
            emit_op(s, OP_iterator_call);
            emit_u8(s, 1);
            label_throw1 = emit_goto(s, OP_if_true, -1);
            if (is_async)
                emit_op(s, OP_await);
            emit_op(s, OP_check_object);
            emit_op(s, OP_get_field2);
            emit_atom(s, JS_ATOM_done);
            emit_goto(s, OP_if_false, label_yield);
            emit_goto(s, OP_goto, label_next);
            /* close the iterator and throw a type error exception */
            emit_label(s, label_throw1);
            emit_op(s, OP_iterator_call);
            emit_u8(s, 2);
            label_throw2 = emit_goto(s, OP_if_true, -1);
            if (is_async)
                emit_op(s, OP_await);
            emit_label(s, label_throw2);

            emit_op(s, OP_throw_error);
            emit_atom(s, JS_ATOM_NULL);
            emit_u8(s, JS_THROW_ERROR_ITERATOR_THROW);

            emit_label(s, label_next);
            emit_op(s, OP_get_field);
            emit_atom(s, JS_ATOM_value);
            emit_op(s, OP_nip); /* keep the value associated with
                                   done = true */
            emit_op(s, OP_nip);
            emit_op(s, OP_nip);
        } else {
            int label_next;

            if (is_async)
                emit_op(s, OP_await);
            emit_op(s, OP_yield);
            label_next = emit_goto(s, OP_if_false, -1);
            emit_return(s, true);
            emit_label(s, label_next);
        }
        return 0;
    } else if (s->token.val == '(') {
        int tok;
        if (js_parse_skip_parens_token(s, &tok, NULL, true))
            return -1;
        if (tok == TOK_ARROW)
            return js_parse_function_decl(s, JS_PARSE_FUNC_ARROW,
                                          JS_FUNC_NORMAL, JS_ATOM_NULL,
                                          s->token.ptr, s->token.line_num,
                                          s->token.col_num);
    } else if (token_is_pseudo_keyword(s, JS_ATOM_async)) {
        const uint8_t *source_ptr;
        int tok, source_line_num, source_col_num;
        JSParsePos pos;

        /* fast test */
        tok = peek_token(s, true);
        if (tok == TOK_FUNCTION || tok == '\n')
            goto next;

        source_ptr = s->token.ptr;
        source_line_num = s->token.line_num;
        source_col_num = s->token.col_num;
        js_parse_get_pos(s, &pos);
        if (next_token(s))
            return -1;
        tok = TOK_EOF;
        if (s->token.val == '(' && js_parse_skip_parens_token(s, &tok, NULL, true))
            return -1;
        if (tok == TOK_ARROW ||
            (s->token.val == TOK_IDENT && !s->token.u.ident.is_reserved &&
             peek_token(s, true) == TOK_ARROW)) {
            return js_parse_function_decl(s, JS_PARSE_FUNC_ARROW,
                                          JS_FUNC_ASYNC, JS_ATOM_NULL,
                                          source_ptr, source_line_num,
                                          source_col_num);
        } else {
            /* undo the token parsing */
            if (js_parse_seek_token(s, &pos))
                return -1;
        }
    } else if (s->token.val == TOK_IDENT &&
               peek_token(s, true) == TOK_ARROW) {
        return js_parse_function_decl(s, JS_PARSE_FUNC_ARROW,
                                      JS_FUNC_NORMAL, JS_ATOM_NULL,
                                      s->token.ptr, s->token.line_num,
                                      s->token.col_num);
    }
 next:
    if (s->token.val == TOK_IDENT) {
        /* name0 is used to check for OP_set_name pattern, not duplicated */
        name0 = s->token.u.ident.atom;
    }
    if (js_parse_cond_expr(s, parse_flags))
        return -1;

    op = s->token.val;
    if (op == '=' || (op >= TOK_MUL_ASSIGN && op <= TOK_POW_ASSIGN)) {
        int label;
        JSSourceLoc loc = s->cur_func->last_source_loc;
        JSSourceLoc op_loc = { s->token.line_num, s->token.col_num };
        if (next_token(s))
            return -1;
        if (get_lvalue(s, &opcode, &scope, &name, &label, NULL, (op != '='), op) < 0)
            return -1;

        if (js_parse_assign_expr2(s, parse_flags)) {
            JS_FreeAtom(s->ctx, name);
            return -1;
        }

        if (op == '=') {
            if ((opcode == OP_get_ref_value || opcode == OP_scope_get_var) && name == name0) {
                set_object_name(s, name);
            }
        } else {
            emit_op(s, op - TOK_MUL_ASSIGN + OP_mul);
        }
        if (op == '=')
            emit_source_loc_again(s, loc);
        else if (js_is_member_lvalue(opcode))
            emit_source_loc_again(s, op_loc);
        emit_source_range(s, start_ptr, s->last_ptr);
        put_lvalue(s, opcode, scope, name, label, PUT_LVALUE_KEEP_TOP, false);
    } else if (op >= TOK_LAND_ASSIGN && op <= TOK_DOUBLE_QUESTION_MARK_ASSIGN) {
        int label, label1, depth_lvalue, label2;
        JSSourceLoc op_loc = js_token_loc(s);

        if (next_token(s))
            return -1;
        if (get_lvalue(s, &opcode, &scope, &name, &label,
                       &depth_lvalue, true, op) < 0)
            return -1;

        emit_op(s, OP_dup);
        if (op == TOK_DOUBLE_QUESTION_MARK_ASSIGN)
            emit_op(s, OP_is_undefined_or_null);
        label1 = emit_goto(s, op == TOK_LOR_ASSIGN ? OP_if_true : OP_if_false,
                           -1);
        emit_op(s, OP_drop);

        int assigned = js_count_block(s, s->last_ptr, JS_COUNTED_BLOCK);
        if (js_parse_assign_expr2(s, parse_flags)) {
            JS_FreeAtom(s->ctx, name);
            return -1;
        }
        js_count_end(s, assigned, s->last_ptr);

        if ((opcode == OP_get_ref_value || opcode == OP_scope_get_var) && name == name0) {
            set_object_name(s, name);
        }

        switch(depth_lvalue) {
        case 0:
            emit_op(s, OP_dup);
            break;
        case 1:
            emit_op(s, OP_insert2);
            break;
        case 2:
            emit_op(s, OP_insert3);
            break;
        case 3:
            emit_op(s, OP_insert4);
            break;
        default:
            abort();
        }

        if (js_is_member_lvalue(opcode))
            emit_source_loc_again(s, op_loc);
        emit_source_range(s, start_ptr, s->last_ptr);
        /* XXX: we disable the OP_put_ref_value optimization by not
           using put_lvalue() otherwise depth_lvalue is not correct */
        put_lvalue(s, opcode, scope, name, label, PUT_LVALUE_NOKEEP_DEPTH,
                   false);
        label2 = emit_goto(s, OP_goto, -1);

        emit_label(s, label1);

        /* remove the lvalue stack entries */
        while (depth_lvalue != 0) {
            emit_op(s, OP_nip);
            depth_lvalue--;
        }

        emit_label(s, label2);
    }
    return 0;
}

static __exception int js_parse_assign_expr(JSParseState *s)
{
    return js_parse_assign_expr2(s, PF_IN_ACCEPTED);
}

/* allowed parse_flags: PF_IN_ACCEPTED */
static __exception int js_parse_expr2(JSParseState *s, int parse_flags)
{
    bool comma = false;
    for(;;) {
        if (js_parse_assign_expr2(s, parse_flags))
            return -1;
        if (comma) {
            /* prevent get_lvalue from using the last expression
               as an lvalue. This also prevents the conversion of
               of get_var to get_ref for method lookup in function
               call inside `with` statement.
             */
            s->cur_func->last_opcode_pos = -1;
        }
        if (s->token.val != ',')
            break;
        comma = true;
        if (next_token(s))
            return -1;
        emit_op(s, OP_drop);
    }
    return 0;
}

static __exception int js_parse_expr(JSParseState *s)
{
    return js_parse_expr2(s, PF_IN_ACCEPTED);
}

static void push_break_entry(JSFunctionDef *fd, BlockEnv *be,
                             JSAtom label_name,
                             int label_break, int label_cont,
                             int drop_count)
{
    be->prev = fd->top_break;
    fd->top_break = be;
    be->label_name = label_name;
    be->label_break = label_break;
    be->label_cont = label_cont;
    be->drop_count = drop_count;
    be->label_finally = -1;
    be->scope_level = fd->scope_level;
    be->cont_scope_level = fd->scope_level;
    be->has_iterator = false;
    be->is_async_iterator = false;
    be->is_regular_stmt = false;
    be->has_using = false;
    be->using_scope_level = -1;
    be->iterator_loc = (JSSourceLoc){ 0 };
}

static void pop_break_entry(JSFunctionDef *fd)
{
    BlockEnv *be;
    be = fd->top_break;
    fd->top_break = be->prev;
}

static void emit_iterator_close(JSParseState *s, bool is_async,
                                bool preserve_completion)
{
    int label_no_return, label_done;

    if (!is_async) {
        emit_op(s, OP_iterator_close);
        return;
    }

    if (preserve_completion) {
        /* iter_obj next completion -> completion iter_obj */
        emit_op(s, OP_nip);
        emit_op(s, OP_swap);
    } else {
        /* iter_obj next catch_offset -> iter_obj */
        emit_op(s, OP_drop);
        emit_op(s, OP_drop);
    }
    emit_op(s, OP_dup);
    emit_op(s, OP_is_undefined);
    label_done = emit_goto(s, OP_if_true, -1);
    emit_op(s, OP_get_field2);
    emit_atom(s, JS_ATOM_return);
    /* completion? iter_obj return_func */
    emit_op(s, OP_dup);
    emit_op(s, OP_is_undefined_or_null);
    label_no_return = emit_goto(s, OP_if_true, -1);
    emit_op(s, OP_call_method);
    emit_u16(s, 0);
    emit_op(s, OP_await);
    emit_op(s, OP_check_object);
    emit_goto(s, OP_goto, label_done);
    emit_label(s, label_no_return);
    emit_op(s, OP_drop);
    emit_label(s, label_done);
    emit_op(s, OP_drop);
}

/// The end of a `for await` loop whose body threw: calls `return` of the iterator, waits for it and throws the error on,
/// whatever became of the call. `var_open` is false while `next` is called: an iterator that failed is not closed.
/// iter_obj next error ->
static void emit_async_iterator_close_on_throw(JSParseState *s, int var_open)
{
    int label_not_open, label_failed, label_no_return, label_called, label_throw;

    emit_op(s, OP_nip);
    emit_op(s, OP_swap);
    emit_op(s, OP_get_loc);
    emit_u16(s, var_open);
    label_not_open = emit_goto(s, OP_if_false, -1);
    emit_op(s, OP_put_loc);
    emit_u16(s, var_open);
    label_failed = emit_goto(s, OP_catch, -1);
    emit_op(s, OP_get_loc);
    emit_u16(s, var_open);
    emit_op(s, OP_get_field2);
    emit_atom(s, JS_ATOM_return);
    emit_op(s, OP_dup);
    emit_op(s, OP_is_undefined_or_null);
    label_no_return = emit_goto(s, OP_if_true, -1);
    emit_op(s, OP_call_method);
    emit_u16(s, 0);
    emit_op(s, OP_await);
    label_called = emit_goto(s, OP_goto, -1);
    emit_label(s, label_no_return);
    emit_op(s, OP_drop);
    emit_label(s, label_called);
    emit_op(s, OP_drop);
    emit_op(s, OP_drop);
    label_throw = emit_goto(s, OP_goto, -1);
    emit_label(s, label_failed);
    emit_label(s, label_not_open);
    emit_op(s, OP_drop);
    emit_label(s, label_throw);
    emit_op(s, OP_undefined);
    emit_op(s, OP_put_loc);
    emit_u16(s, var_open);
    emit_op(s, OP_throw);
}

static __exception int emit_break(JSParseState *s, JSAtom name, int is_cont)
{
    BlockEnv *top;
    int i, scope_level;

    scope_level = s->cur_func->scope_level;
    top = s->cur_func->top_break;
    while (top != NULL) {
        bool goes_on = is_cont && top->label_cont != -1 && (name == JS_ATOM_NULL || top->label_name == name);
        close_scopes(s, scope_level, top->scope_level, goes_on ? top->cont_scope_level : -1, OP_leave_scope_fresh);
        scope_level = top->scope_level;
        if (goes_on) {
            close_scopes(s, scope_level, top->cont_scope_level, scope_level, OP_leave_scope_copy);
            emit_goto(s, OP_goto, top->label_cont);
            return 0;
        }
        if (!is_cont && top->label_break != -1) {
            if (top->label_name == name ||
                (name == JS_ATOM_NULL && !top->is_regular_stmt)) {
                emit_goto(s, OP_goto, top->label_break);
                return 0;
            }
        }
        i = 0;
        if (top->has_iterator) {
            emit_source_loc_again(s, top->iterator_loc);
            emit_iterator_close(s, top->is_async_iterator, false);
            i += 3;
        }
        for(; i < top->drop_count; i++)
            emit_op(s, OP_drop);
        if (top->has_using) {
            emit_op(s, OP_using_dispose_init);
            emit_op(s, OP_dispose_scope);
            emit_u16(s, top->using_scope_level);
            emit_op(s, OP_using_dispose_end);
        }
        if (top->label_finally != -1) {
            /* must push dummy value to keep same stack depth */
            emit_op(s, OP_undefined);
            emit_goto(s, OP_gosub, top->label_finally);
            emit_op(s, OP_drop);
        }
        top = top->prev;
    }
    if (name == JS_ATOM_NULL) {
        if (is_cont)
            return js_parse_error(s, "continue must be inside a loop");
        else
            return js_parse_error(s, "break must be inside a loop or switch");
    } else {
        return js_parse_error(s, "break/continue label not found");
    }
}

/* execute the finally blocks before return */
static void emit_return(JSParseState *s, bool hasval)
{
    if (s->cur_func->func_kind != JS_FUNC_NORMAL) {
        if (!hasval) {
            /* no value: direct return in case of async generator */
            emit_op(s, OP_undefined);
            hasval = true;
        } else if (s->cur_func->func_kind == JS_FUNC_ASYNC_GENERATOR) {
            /* the await must be done before handling the "finally" in
               case it raises an exception */
            emit_op(s, OP_await);
        }
    }
    emit_return_awaited(s, hasval);
}

/// The part of a `return` that comes after the `await` of an async generator.
static void emit_return_awaited(JSParseState *s, bool hasval)
{
    BlockEnv *top;

    top = s->cur_func->top_break;
    while (top != NULL) {
        if (top->has_iterator || top->label_finally != -1 ||
            top->has_using) {
            if (!hasval) {
                emit_op(s, OP_undefined);
                hasval = true;
            }
            /* Remove the stack elements up to and including the catch
               offset. When 'yield' is used in an expression we have
               no easy way to count them, so we use this specific
               instruction instead. */
            emit_op(s, OP_nip_catch);
            /* stack: iter_obj next ret_val */
            if (top->has_iterator) {
                emit_source_loc_again(s, top->iterator_loc);
                if (top->is_async_iterator) {
                    emit_iterator_close(s, true, true);
                } else {
                    emit_op(s, OP_rot3r);
                    emit_op(s, OP_undefined); /* dummy catch offset */
                    emit_op(s, OP_iterator_close);
                }
            } else if (top->has_using) {
                /* Dispose using variables. The return value is on TOS.
                   stack: ret_val */
                emit_op(s, OP_using_dispose_init);  /* initial error_state */
                emit_op(s, OP_dispose_scope);
                emit_u16(s, top->using_scope_level);
                emit_op(s, OP_using_dispose_end);
                /* stack: ret_val */
            } else {
                /* execute the "finally" block */
                emit_goto(s, OP_gosub, top->label_finally);
            }
        }
        top = top->prev;
    }
    if (s->cur_func->is_derived_class_constructor) {
        int label_return;

        /* 'this' can be uninitialized, so it may be accessed only if
           the derived class constructor does not return an object */
        if (hasval) {
            emit_op(s, OP_check_ctor_return);
            label_return = emit_goto(s, OP_if_false, -1);
            emit_op(s, OP_drop);
        } else {
            label_return = -1;
        }

        /* XXX: if this is not initialized, should throw the
           ReferenceError in the caller realm */
        emit_op(s, OP_scope_get_var);
        emit_atom(s, JS_ATOM_this);
        emit_u16(s, 0);

        emit_label(s, label_return);
        emit_op(s, OP_return);
    } else if (s->cur_func->func_kind != JS_FUNC_NORMAL) {
        emit_op(s, OP_return_async);
    } else {
        emit_op(s, hasval ? OP_return : OP_return_undef);
    }
}

#define DECL_MASK_FUNC  (1 << 0) /* allow normal function declaration */
/* ored with DECL_MASK_FUNC if function declarations are allowed with a label */
#define DECL_MASK_FUNC_WITH_LABEL (1 << 1)
#define DECL_MASK_OTHER (1 << 2) /* all other declarations */
#define DECL_MASK_ALL   (DECL_MASK_FUNC | DECL_MASK_FUNC_WITH_LABEL | DECL_MASK_OTHER)

static __exception int js_parse_statement_or_decl(JSParseState *s,
                                                  int decl_mask);

static __exception int js_parse_statement(JSParseState *s)
{
    return js_parse_statement_or_decl(s, 0);
}

#ifdef LOKMA_REGISTERS
/// The hidden variables of one resource, side by side: the value, its method and, for `await using`, whether the declaration was reached. Gives the place of the first one, -1 for an error.
static int js_define_using_slot(JSParseState *s, bool is_await)
{
    static const uint8_t kinds[] = { JS_VAR_USING, JS_VAR_USING_METHOD, JS_VAR_USING_REACHED };
    JSFunctionDef *fd = s->cur_func;
    int value_idx = -1;

    for (int i = 0; i < 2 + is_await; i++) {
        int idx = add_scope_var(s->ctx, fd, JS_ATOM__using_dispose_, kinds[i]);
        if (idx < 0)
            return -1;
        if (i == 0)
            value_idx = idx;
    }
    if (is_await)
        fd->scopes[fd->scope_level].is_await_using = 1;
    return value_idx;
}

/// value -> value. Looks for the method and keeps the resource.
static void emit_using_check(JSParseState *s, bool is_await, int value_idx)
{
    emit_op(s, OP_dup);
    emit_op(s, OP_put_loc);
    emit_u16(s, value_idx);
    emit_op(s, OP_dup);
    emit_op(s, OP_using_check);
    emit_u8(s, is_await);
    emit_op(s, OP_put_loc);
    emit_u16(s, value_idx + 1);
    if (is_await) {
        emit_op(s, OP_push_true);
        emit_op(s, OP_put_loc);
        emit_u16(s, value_idx + 2);
    }
}

/// From here on the scope is a `try` with a `finally`, up to js_end_using_scope().
static __exception int js_begin_using_scope(JSParseState *s, int scope)
{
    JSFunctionDef *fd = s->cur_func;
    BlockEnv *be = fd->scopes[scope].using_entry;

    if (!be)
        return js_parse_error(s, "using declaration not allowed here");
    int label_catch = new_label(s), label_end = new_label(s), label_finally = new_label(s);

    fd->has_try = true;
    fd->scopes[scope].has_using = 1;
    fd->scopes[scope].using_label_catch = label_catch;
    fd->scopes[scope].using_label_end = label_end;
    fd->scopes[scope].using_label_finally = label_finally;
    fd->scopes[scope].using_mark = emit_mark(s, JS_MARK_TRY, 0);
    emit_goto(s, OP_catch, label_catch);
    push_break_entry(fd, be, JS_ATOM_NULL, -1, -1, 1);
    be->label_finally = label_finally;
    return 0;
}

/// The end of the text of the scope: the `finally` block with OP_dispose_scope in it, as TOK_TRY writes its own.
static void js_end_using_scope(JSParseState *s, int scope)
{
    const JSVarScope vs = s->cur_func->scopes[scope];

    pop_break_entry(s->cur_func);
    if (js_is_live_code(s)) {
        emit_source_loc(s);
        emit_op(s, OP_drop);
        emit_op(s, OP_undefined);
        emit_goto(s, OP_gosub, vs.using_label_finally);
        emit_op(s, OP_drop);
        emit_goto(s, OP_goto, vs.using_label_end);
    }
    emit_mark(s, JS_MARK_TRY_RETHROW, 0);
    emit_label(s, vs.using_label_catch);
    emit_source_loc(s);
    emit_op(s, OP_keep_thrown);
    emit_goto(s, OP_gosub, vs.using_label_finally);
    emit_op(s, OP_throw);
    emit_mark(s, JS_MARK_TRY_FINALLY, 0);
    emit_label(s, vs.using_label_finally);
    emit_op(s, OP_dispose_scope);
    emit_u16(s, scope);
    emit_op(s, OP_ret);
    emit_label(s, vs.using_label_end);
    emit_mark(s, JS_MARK_TRY_END, 0);
    set_mark_value(s, vs.using_mark, JS_TRY_HAS_FINALLY | JS_TRY_IS_USING);
}
#endif

static __exception int js_parse_block(JSParseState *s)
{
    JSFunctionDef *fd = s->cur_func;

    if (js_parse_expect(s, '{'))
        return -1;
    if (s->token.val != '}') {
        BlockEnv using_be;
        int has_using_be = 0;
        int scope_level;

        push_scope(s);
        scope_level = fd->scope_level;
#ifdef LOKMA_REGISTERS
        fd->scopes[scope_level].using_entry = &using_be;
#endif
        JSCountedList list = js_count_list_begin(s);
        for(;;) {
            if (js_parse_statement_or_decl(s, DECL_MASK_ALL))
                return -1;
            js_count_after_statement(s, &list);
#ifndef LOKMA_REGISTERS
            if (!has_using_be && fd->scopes[scope_level].has_using) {
                has_using_be = 1;
                push_break_entry(fd, &using_be, JS_ATOM_NULL, -1, -1, 1);
                using_be.has_using = true;
                using_be.using_scope_level = scope_level;
            }
#endif
            if (s->token.val == '}')
                break;
        }
        js_count_list_end(s, &list, s->buf_ptr);
#ifdef LOKMA_REGISTERS
        has_using_be = fd->scopes[scope_level].has_using;
#endif
        if (has_using_be) {
#ifdef LOKMA_REGISTERS
            js_end_using_scope(s, scope_level);
#else
            int label_catch = fd->scopes[scope_level].using_label_catch;
            int label_end = fd->scopes[scope_level].using_label_end;

            pop_break_entry(fd);

            if (js_is_live_code(s)) {
                emit_source_loc(s);
                emit_op(s, OP_drop);  /* drop catch_offset */
                emit_op(s, OP_using_dispose_init);  /* initial error_state: no error */
                emit_op(s, OP_dispose_scope);
                emit_u16(s, scope_level);
                emit_op(s, OP_using_dispose_end);
                emit_goto(s, OP_goto, label_end);
            }

            emit_label(s, label_catch);
            /* Stack: exception_value (= initial error_state) */
            emit_source_loc(s);
            emit_op(s, OP_keep_thrown);
            emit_op(s, OP_dispose_scope);
            emit_u16(s, scope_level);
            /* Stack: final_error_state (original or SuppressedError) */
            emit_op(s, OP_throw);

            emit_label(s, label_end);
#endif
        }
        pop_scope(s);
    }
    if (next_token(s))
        return -1;
    return 0;
}

/* allowed parse_flags: PF_IN_ACCEPTED */
static __exception int js_parse_var(JSParseState *s, int parse_flags, int tok,
                                    bool export_flag)
{
    JSContext *ctx = s->ctx;
    JSFunctionDef *fd = s->cur_func;
    JSAtom name = JS_ATOM_NULL;

    for (;;) {
        if (s->token.val == TOK_IDENT) {
            if (s->token.u.ident.is_reserved) {
                return js_parse_error_reserved_identifier(s);
            }
            name = JS_DupAtom(ctx, s->token.u.ident.atom);
            if (name == JS_ATOM_let &&
                (tok == TOK_LET || tok == TOK_CONST || tok == TOK_USING)) {
                js_parse_error(s, "'let' is not a valid lexical identifier");
                goto var_error;
            }
#ifndef LOKMA_REGISTERS
            int using_method_idx = -1;
#endif
            int using_value_idx = -1;
            bool is_module_using = tok == TOK_USING && fd->is_eval &&
                fd->eval_type == JS_EVAL_TYPE_MODULE &&
                fd->scope_level == fd->body_scope;
            if (next_token(s))
                goto var_error;
            if (js_define_var(s, name, is_module_using ? TOK_CONST : tok))
                goto var_error;
#ifdef LOKMA_REGISTERS
            if (tok == TOK_USING) {
                using_value_idx = js_define_using_slot(s, (parse_flags & PF_AWAIT_USING) != 0);
                if (using_value_idx < 0)
                    goto var_error;
            }
#else
            if (is_module_using) {
                using_value_idx = add_scope_var(ctx, fd,
                                                JS_ATOM__using_dispose_,
                                                JS_VAR_USING);
                if (using_value_idx < 0)
                    goto var_error;
                fd->vars[using_value_idx].is_lexical = 1;
                fd->vars[using_value_idx].is_const = 1;
            }
            if (tok == TOK_USING) {
                /* Allocate a paired hidden local for the cached dispose
                   method. Must be allocated immediately after the value
                   var so OP_using_dispose can locate it at value_idx + 1.
                */
                using_method_idx = add_scope_var(ctx, fd,
                                                 JS_ATOM__using_dispose_,
                                                 JS_VAR_USING_METHOD);
                if (using_method_idx < 0)
                    goto var_error;
                fd->vars[using_method_idx].is_lexical = 1;
                fd->vars[using_method_idx].is_const = 1;
            }
#endif
            if (export_flag) {
                if (!add_export_entry(s, s->cur_func->module, name, name,
                                      JS_EXPORT_TYPE_LOCAL))
                    goto var_error;
            }

            if (s->token.val == '=') {
                if (next_token(s))
                    goto var_error;
                if (tok == TOK_VAR) {
                    /* Must make a reference for proper `with` semantics */
                    int opcode, scope, label;
                    JSAtom name1;

                    emit_op(s, OP_scope_get_var);
                    emit_atom(s, name);
                    emit_u16(s, fd->scope_level);
                    if (get_lvalue(s, &opcode, &scope, &name1, &label, NULL, false, '=') < 0)
                        goto var_error;
                    if (js_parse_assign_expr2(s, parse_flags)) {
                        JS_FreeAtom(ctx, name1);
                        goto var_error;
                    }
                    set_object_name(s, name);
                    put_lvalue(s, opcode, scope, name1, label,
                               PUT_LVALUE_NOKEEP, false);
                } else {
                    bool init;

#ifdef LOKMA_REGISTERS
                    if (tok == TOK_USING && !fd->scopes[fd->scope_level].has_using &&
                        js_begin_using_scope(s, fd->scope_level))
                        goto var_error;

#else
                    if (tok == TOK_USING) {
                        bool is_await = (parse_flags & PF_AWAIT_USING) != 0;

                        if (!fd->scopes[fd->scope_level].has_using) {
                            // first using declaration in this scope
                            fd->scopes[fd->scope_level].has_using = 1;
                            fd->scopes[fd->scope_level].using_label_catch =
                                new_label(s);
                            fd->scopes[fd->scope_level].using_label_end =
                                new_label(s);

                            emit_goto(s, OP_catch,
                                fd->scopes[fd->scope_level].using_label_catch);
                        }
                        if (is_await)
                            fd->scopes[fd->scope_level].is_await_using = 1;
                    }

#endif
                    if (js_parse_assign_expr2(s, parse_flags))
                        goto var_error;
                    set_object_name(s, name);

#ifdef LOKMA_REGISTERS
                    if (tok == TOK_USING)
                        emit_using_check(s, (parse_flags & PF_AWAIT_USING) != 0, using_value_idx);

#else
                    if (tok == TOK_USING) {
                        emit_op(s, OP_using_check);
                        emit_u8(s, (parse_flags & PF_AWAIT_USING) != 0);
                        // stack: value method. By index, all the hidden
                        // variables have the same name
                        emit_op(s, OP_put_loc);
                        emit_u16(s, using_method_idx);
                        if (using_value_idx >= 0) {
                            emit_op(s, OP_dup);
                            emit_op(s, OP_put_loc);
                            emit_u16(s, using_value_idx);
                        }
                    }

#endif
                    init = (tok == TOK_CONST || tok == TOK_LET || tok == TOK_USING);
                    emit_op(s, init ? OP_scope_put_var_init : OP_scope_put_var);
                    emit_atom(s, name);
                    emit_u16(s, fd->scope_level);
                }
            } else {
                if (tok == TOK_CONST || tok == TOK_USING) {
                    js_parse_error(s, "missing initializer for variable");
                    goto var_error;
                }
                if (tok == TOK_LET) {
                    /* initialize lexical variable upon entering its scope */
                    emit_op(s, OP_undefined);
                    emit_op(s, OP_scope_put_var_init);
                    emit_atom(s, name);
                    emit_u16(s, fd->scope_level);
                }
            }
            JS_FreeAtom(ctx, name);
        } else {
            int skip_bits, next = TOK_EOF;
            if ((s->token.val == '[' || s->token.val == '{') && js_parse_skip_parens_token(s, &next, &skip_bits, false))
                return -1;
            if (next == '=') {
                /* using declarations do not allow binding patterns */
                if (tok == TOK_USING) {
                    return js_parse_error(s, "binding patterns are not allowed in using declarations");
                }
                emit_op(s, OP_undefined);
                if (js_parse_destructuring_element(s, tok, false, true, skip_bits & SKIP_HAS_ELLIPSIS, true, export_flag) < 0)
                    return -1;
            } else {
                return js_parse_error_variable_name(s, tok);
            }
        }
        if (s->token.val != ',')
            break;
        if (next_token(s))
            return -1;
    }
    return 0;

 var_error:
    JS_FreeAtom(ctx, name);
    return -1;
}

/* test if the current token is a label. Use simplistic look-ahead scanner */
static bool is_label(JSParseState *s)
{
    return (s->token.val == TOK_IDENT && !s->token.u.ident.is_reserved &&
            peek_token(s, false) == ':');
}

/* test if the current token is a let keyword. Use simplistic look-ahead scanner */
static int is_let(JSParseState *s, int decl_mask)
{
    int res = false;

    if (token_is_pseudo_keyword(s, JS_ATOM_let)) {
        JSParsePos pos;
        js_parse_get_pos(s, &pos);
        for (;;) {
            if (next_token(s)) {
                res = -1;
                break;
            }
            if (s->token.val == '[') {
                /* let [ is a syntax restriction:
                   it never introduces an ExpressionStatement */
                res = true;
                break;
            }
            if (s->token.val == '{' ||
                (s->token.val == TOK_IDENT && !s->token.u.ident.is_reserved) ||
                s->token.val == TOK_LET ||
                s->token.val == TOK_YIELD ||
                s->token.val == TOK_AWAIT) {
                /* Check for possible ASI if not scanning for Declaration */
                /* XXX: should also check that `{` introduces a BindingPattern,
                   but Firefox does not and rejects eval("let=1;let\n{if(1)2;}") */
                if (s->last_line_num == s->token.line_num || (decl_mask & DECL_MASK_OTHER)) {
                    res = true;
                    break;
                }
                break;
            }
            break;
        }
        if (js_parse_seek_token(s, &pos)) {
            res = -1;
        }
    }
    return res;
}

// 1 if `using` starts a using declaration, 0 if it's an identifier,
// -1 on error. `using of` is an identifier in a for-of head.
static int is_using(JSParseState *s, bool is_for_of)
{
    int res = false;
    if (token_is_pseudo_keyword(s, JS_ATOM_using)) {
        JSParsePos pos;
        js_parse_get_pos(s, &pos);
        if (next_token(s))
            return -1;
        /* No line terminator allowed between `using` and the binding */
        if (s->last_line_num == s->token.line_num) {
            if (s->token.val == TOK_IDENT && !s->token.u.ident.is_reserved) {
                if (!(is_for_of && s->token.u.ident.atom == JS_ATOM_of)) {
                    res = true;
                }
            }
        }
        if (js_parse_seek_token(s, &pos))
            res = -1;
    }
    return res;
}

/* XXX: handle IteratorClose when exiting the loop before the
   enumeration is done */
static __exception int js_parse_for_in_of(JSParseState *s, int label_name,
                                          bool is_async,
                                          JSSourceLoc start_loc)
{
    JSContext *ctx = s->ctx;
    JSFunctionDef *fd = s->cur_func;
    JSAtom var_name;
    bool has_initializer, is_for_of, has_destructuring;
    int tok, tok1, opcode, scope, block_scope_level;
    int label_next, label_expr, label_cont, label_body, label_break;
    int label_throw = -1, label_end, var_open = -1;
    int pos_next, pos_expr, target_loc_pos = -1;
    JSSourceLoc of_loc;
    BlockEnv break_entry;
    const uint8_t *start_ptr, *end_ptr;

    has_initializer = false;
    has_destructuring = false;
    is_for_of = false;
    block_scope_level = fd->scope_level;
    label_cont = new_label(s);
    label_body = new_label(s);
    label_break = new_label(s);
    label_next = new_label(s);

    /* create scope for the lexical variables declared in the enumeration
       expressions. XXX: Not completely correct because of weird capturing
       semantics in `for (i of o) a.push(function(){return i})` */
    push_scope(s);

    /* local for_in scope starts here so individual elements
       can be closed in statement. */
    push_break_entry(s->cur_func, &break_entry,
                     label_name, label_break, label_cont, 1);
    break_entry.scope_level = block_scope_level;

    int loop = emit_mark(s, JS_MARK_LOOP, JS_LOOP_FOR_IN);
    label_expr = emit_goto(s, OP_goto, -1);

    pos_next = s->cur_func->byte_code.size;
    emit_mark(s, JS_MARK_LOOP_TARGET, 0);
    emit_label(s, label_next);

    tok = s->token.val;
    switch (is_let(s, DECL_MASK_OTHER)) {
    case true:
        tok = TOK_LET;
        break;
    case false:
        break;
    default:
        return -1;
    }
    bool is_await_using = false;
    if (tok == TOK_AWAIT) {
        int u;
        // 'await' is also a token in the plain functions of a module and
        // in class static blocks, where there is nothing to await in
        if (!(s->cur_func->func_kind & JS_FUNC_ASYNC))
            return js_parse_error(s, "unexpected 'await' keyword");
        if (next_token(s))
            return -1;
        u = is_using(s, false);
        if (u < 0)
            return -1;
        if (!u)
            return js_parse_error(s, "'using' expected");
        tok = TOK_USING;
        is_await_using = true;
        s->cur_func->has_await = true;
    } else if (token_is_pseudo_keyword(s, JS_ATOM_using)) {
        int u = is_using(s, true);
        if (u < 0)
            return -1;
        if (u)
            tok = TOK_USING;
    }
    start_ptr = s->token.ptr;
    if (tok == TOK_VAR || tok == TOK_LET || tok == TOK_CONST || tok == TOK_USING) {
        if (next_token(s))
            return -1;
        if (s->token.val != '[' && s->token.val != '{')
            start_ptr = s->token.ptr;

        if (!(s->token.val == TOK_IDENT && !s->token.u.ident.is_reserved)) {
            if (s->token.val == '[' || s->token.val == '{') {
                target_loc_pos = emit_open_source_loc(s, js_token_loc(s));
                if (js_parse_destructuring_element(s, tok, false, true, -1, false, false) < 0)
                    return -1;
                has_destructuring = true;
            } else {
                return js_parse_error_variable_name(s, tok);
            }
            var_name = JS_ATOM_NULL;
        } else {
            bool init;
            var_name = JS_DupAtom(ctx, s->token.u.ident.atom);
            if (var_name == JS_ATOM_let &&
                (tok == TOK_LET || tok == TOK_CONST || tok == TOK_USING)) {
                JS_FreeAtom(s->ctx, var_name);
                return js_parse_error(s, "'let' is not a valid lexical identifier");
            }
            if (next_token(s)) {
                JS_FreeAtom(s->ctx, var_name);
                return -1;
            }
            if (js_define_var(s, var_name, tok)) {
                JS_FreeAtom(s->ctx, var_name);
                return -1;
            }
#ifdef LOKMA_REGISTERS
            if (tok == TOK_USING) {
                int vi = js_define_using_slot(s, is_await_using);
                if (vi < 0) {
                    JS_FreeAtom(s->ctx, var_name);
                    return -1;
                }
                emit_using_check(s, is_await_using, vi);
            }
#else
            if (tok == TOK_USING) {
                int mi = add_scope_var(ctx, fd, JS_ATOM__using_dispose_,
                                       JS_VAR_USING_METHOD);
                if (mi < 0) {
                    JS_FreeAtom(s->ctx, var_name);
                    return -1;
                }
                fd->vars[mi].is_lexical = 1;
                fd->vars[mi].is_const = 1;
                emit_op(s, OP_using_check);
                emit_u8(s, is_await_using);
                emit_op(s, OP_put_loc);
                emit_u16(s, mi);
            }
#endif
            init = (tok == TOK_CONST || tok == TOK_LET || tok == TOK_USING);
            emit_op(s, init ? OP_scope_put_var_init : OP_scope_put_var);
            emit_atom(s, var_name);
            emit_u16(s, fd->scope_level);
#ifdef LOKMA_REGISTERS
            if (tok == TOK_USING)
                fd->scopes[fd->scope_level].has_using = 1;
#else
            if (tok == TOK_USING) {
                if (!fd->scopes[fd->scope_level].has_using) {
                    fd->scopes[fd->scope_level].has_using = 1;
                    fd->scopes[fd->scope_level].using_label_catch = new_label(s);
                    fd->scopes[fd->scope_level].using_label_end = new_label(s);
                }
                if (is_await_using)
                    fd->scopes[fd->scope_level].is_await_using = 1;
            }
#endif
        }
    } else if (!is_async && token_is_pseudo_keyword(s, JS_ATOM_async) && peek_token(s, false) == TOK_OF) {
        return js_parse_error(s, "'for of' expression cannot start with 'async'");
    } else {
        int skip_bits;
        tok1 = TOK_EOF;
        if ((s->token.val == '[' || s->token.val == '{') && js_parse_skip_parens_token(s, &tok1, &skip_bits, false))
            return -1;
        if (tok1 == TOK_IN || tok1 == TOK_OF) {
            target_loc_pos = emit_open_source_loc(s, js_token_loc(s));
            if (js_parse_destructuring_element(s, 0, false, true, skip_bits & SKIP_HAS_ELLIPSIS, true, false) < 0)
                return -1;
        } else {
            int lvalue_label;
            if (js_parse_left_hand_side_expr(s))
                return -1;
            if (get_lvalue(s, &opcode, &scope, &var_name, &lvalue_label,
                           NULL, false, TOK_FOR))
                return -1;
            if (opcode == OP_scope_get_var) {
                target_loc_pos = emit_open_source_loc(s, js_token_loc(s));
            }
            put_lvalue(s, opcode, scope, var_name, lvalue_label,
                       PUT_LVALUE_NOKEEP_BOTTOM, false);
        }
        var_name = JS_ATOM_NULL;
    }
    emit_goto(s, OP_goto, label_body);

    pos_expr = s->cur_func->byte_code.size;
    emit_label(s, label_expr);
    if (s->token.val == '=') {
        /* XXX: potential scoping issue if inside `with` statement */
        has_initializer = true;
        /* parse and evaluate initializer prior to evaluating the
           object (only used with "for in" with a non lexical variable
           in non strict mode */
        if (next_token(s) || js_parse_assign_expr2(s, 0)) {
            JS_FreeAtom(ctx, var_name);
            return -1;
        }
        if (var_name != JS_ATOM_NULL) {
            emit_op(s, OP_scope_put_var);
            emit_atom(s, var_name);
            emit_u16(s, fd->scope_level);
        }
    }
    JS_FreeAtom(ctx, var_name);

    of_loc = js_token_loc(s);
    if (target_loc_pos >= 0)
        set_source_loc(s, target_loc_pos, of_loc);
    if (token_is_pseudo_keyword(s, JS_ATOM_of)) {
        is_for_of = true;
        break_entry.iterator_loc = of_loc;
        if (has_initializer)
            goto initializer_error;
    } else if (s->token.val == TOK_IN) {
        if (is_async)
            return js_parse_error(s, "'for await' loop should be used with 'of'");
        if (tok == TOK_USING)
            return js_parse_error(s, "using declaration not allowed in for-in");
        if (has_initializer &&
            (tok != TOK_VAR || fd->is_strict_mode || has_destructuring)) {
        initializer_error:
            return js_parse_error(s, "a declaration in the head of a for-%s loop can't have an initializer",
                                  is_for_of ? "of" : "in");
        }
    } else {
        return js_parse_error(s, "expected 'of' or 'in' in for control expression");
    }
    if (next_token(s))
        return -1;
    if (is_for_of) {
        if (js_parse_assign_expr(s))
            return -1;
    } else {
        if (js_parse_expr(s))
            return -1;
    }
    if (is_for_of)
        set_mark_value(s, loop, is_async ? JS_LOOP_FOR_AWAIT : JS_LOOP_FOR_OF);
    /* close the scope after having evaluated the expression so that
       the TDZ values are in the closures */
    close_scopes(s, fd->scope_level, block_scope_level, fd->scope_level, OP_leave_scope_fresh);
    end_ptr = s->last_ptr;
    if (is_for_of) {
        /* set has_iterator after the iterable expression is parsed so
           that a yield in the expression does not try to close a
           not-yet-created iterator */
        break_entry.has_iterator = true;
        break_entry.is_async_iterator = is_async;
        break_entry.drop_count += 2;
        if (is_async) {
            var_open = add_var(ctx, fd, JS_ATOM__ret_);
            if (var_open < 0)
                return -1;
            emit_source_loc_again(s, of_loc);
            emit_source_range(s, start_ptr, s->last_ptr);
            emit_op(s, OP_for_await_of_start);
            emit_op(s, OP_drop);
            label_throw = emit_goto(s, OP_catch, -1);
        } else {
            emit_source_loc_again(s, of_loc);
            emit_source_range(s, start_ptr, s->last_ptr);
            emit_op(s, OP_for_of_start);
        }
        /* on stack: enum_rec */
    } else {
        emit_op(s, OP_for_in_start);
        /* on stack: enum_obj */
    }
    emit_goto(s, OP_goto, label_cont);

    if (js_parse_expect(s, ')'))
        return -1;

    {
        /* move the `next` code here */
        DynBuf *bc = &s->cur_func->byte_code;
        int chunk_size = pos_expr - pos_next;
        int offset = bc->size - pos_next;
        int i;
        dbuf_claim(bc, chunk_size);
        if (js_parse_must_end(s))
            return -1;
        dbuf_put(bc, bc->buf + pos_next, chunk_size);
        memset(bc->buf + pos_next, OP_nop, chunk_size);
        /* `next` part ends with a goto */
        s->cur_func->last_opcode_pos = bc->size - 5;
        /* relocate labels */
        for (i = label_cont; i < s->cur_func->label_count; i++) {
            LabelSlot *ls = &s->cur_func->label_slots[i];
            if (ls->pos >= pos_next && ls->pos < pos_expr)
                ls->pos += offset;
        }
        fd->last_source_loc = (JSSourceLoc){ 0 };
    }

    emit_mark(s, JS_MARK_LOOP_BODY, 0);
    emit_label(s, label_body);
    {
        bool scope_has_using = fd->scopes[fd->scope_level].has_using;
        int using_scope_level = fd->scope_level;
        BlockEnv using_be;
        int had_using_be = 0;

        if (scope_has_using) {
#ifdef LOKMA_REGISTERS
            fd->scopes[using_scope_level].using_entry = &using_be;
            if (js_begin_using_scope(s, using_scope_level))
                return -1;
#else
            emit_goto(s, OP_catch, fd->scopes[using_scope_level].using_label_catch);
            push_break_entry(fd, &using_be, JS_ATOM_NULL, -1, -1, 1);
            using_be.has_using = true;
            using_be.using_scope_level = using_scope_level;
            had_using_be = 1;
#endif
        }

        int body = js_count_block(s, s->token.ptr, JS_COUNTED_BLOCK);
        if (js_parse_statement(s))
            return -1;
        js_count_end(s, body, s->last_ptr);

        if (had_using_be) {
            pop_break_entry(fd);
        }

#ifdef LOKMA_REGISTERS
        if (scope_has_using)
            js_end_using_scope(s, using_scope_level);
#else
        if (scope_has_using && js_is_live_code(s)) {
            emit_op(s, OP_drop);
            emit_op(s, OP_using_dispose_init);
            emit_op(s, OP_dispose_scope);
            emit_u16(s, using_scope_level);
            emit_op(s, OP_using_dispose_end);
            emit_goto(s, OP_goto,
                      fd->scopes[using_scope_level].using_label_end);
        }

        if (scope_has_using) {
            emit_label(s, fd->scopes[using_scope_level].using_label_catch);
            emit_op(s, OP_keep_thrown);
            emit_op(s, OP_dispose_scope);
            emit_u16(s, using_scope_level);
            emit_op(s, OP_throw);

            emit_label(s, fd->scopes[using_scope_level].using_label_end);
        }
#endif
    }

    close_scopes(s, fd->scope_level, block_scope_level, fd->scope_level, OP_leave_scope_fresh);

    emit_mark(s, JS_MARK_LOOP_STEP, 0);
    emit_label(s, label_cont);
    if (is_for_of) {
        emit_source_loc_again(s, of_loc);
        if (is_async) {
            emit_op(s, OP_push_false);
            emit_op(s, OP_put_loc);
            emit_u16(s, var_open);
            /* call the next method */
            /* stack: iter_obj next catch_offset */
            emit_op(s, OP_dup3);
            emit_op(s, OP_drop);
            emit_op(s, OP_call_method);
            emit_u16(s, 0);
            /* get the result of the promise */
            if (s->cur_func->module)
                emit_source_loc_again(s, start_loc);
            emit_op(s, OP_await);
            emit_source_loc_again(s, of_loc);
            /* unwrap the value and done values */
            emit_op(s, OP_iterator_get_value_done);
            emit_op(s, OP_push_true);
            emit_op(s, OP_put_loc);
            emit_u16(s, var_open);
        } else {
            emit_source_range(s, start_ptr, end_ptr);
            emit_op(s, OP_for_of_next);
            emit_u8(s, 0);
        }
    } else {
        emit_op(s, OP_for_in_next);
    }
    /* on stack: enum_rec / enum_obj value bool */
    emit_goto(s, OP_if_false, label_next);
    emit_mark(s, JS_MARK_LOOP_CLOSE, 0);
    /* drop the undefined value from for_xx_next */
    emit_op(s, OP_drop);

    emit_label(s, label_break);
    if (is_for_of) {
        /* close and drop enum_rec */
        emit_source_loc_again(s, of_loc);
        emit_iterator_close(s, is_async, false);
        if (is_async) {
            label_end = emit_goto(s, OP_goto, -1);
            emit_label(s, label_throw);
            emit_async_iterator_close_on_throw(s, var_open);
            emit_label(s, label_end);
        }
    } else {
        emit_op(s, OP_drop);
    }
    emit_mark(s, JS_MARK_LOOP_END, 0);
    pop_break_entry(s->cur_func);
    pop_scope(s);
    return 0;
}

static void set_eval_ret_undefined(JSParseState *s)
{
    if (s->cur_func->eval_ret_idx >= 0) {
        emit_op(s, OP_undefined);
        emit_op(s, OP_put_loc);
        emit_u16(s, s->cur_func->eval_ret_idx);
    }
}

static __exception int js_parse_statement_or_decl(JSParseState *s,
                                                  int decl_mask)
{
    JSContext *ctx = s->ctx;
    JSAtom label_name;
    int tok;

    /* specific label handling */
    /* XXX: support multiple labels on loop statements */
    label_name = JS_ATOM_NULL;
    if (is_label(s)) {
        BlockEnv *be;

        label_name = JS_DupAtom(ctx, s->token.u.ident.atom);

        for (be = s->cur_func->top_break; be; be = be->prev) {
            if (be->label_name == label_name) {
                js_parse_error(s, "duplicate label name");
                goto fail;
            }
        }

        if (next_token(s))
            goto fail;
        if (js_parse_expect(s, ':'))
            goto fail;
        if (s->token.val != TOK_FOR
        &&  s->token.val != TOK_DO
        &&  s->token.val != TOK_WHILE) {
            /* labelled regular statement */
            JSFunctionDef *fd = s->cur_func;
            int label_break, mask;
            BlockEnv break_entry;

            label_break = new_label(s);
            push_break_entry(fd, &break_entry, label_name, label_break, -1, 0);
            fd->top_break->is_regular_stmt = 1;
            if (!fd->is_strict_mode &&
                (decl_mask & DECL_MASK_FUNC_WITH_LABEL)) {
                mask = DECL_MASK_FUNC | DECL_MASK_FUNC_WITH_LABEL;
            } else {
                mask = 0;
            }
            if (js_parse_statement_or_decl(s, mask))
                goto fail;
            emit_label(s, label_break);
            pop_break_entry(fd);
            goto done;
        }
    }

    switch(tok = s->token.val) {
    case '{':
        if (js_parse_block(s))
            goto fail;
        break;
    case TOK_RETURN:
        s->left = true;
        if (s->cur_func->is_eval) {
            js_parse_error(s, "return not in a function");
            goto fail;
        }
        if (s->cur_func->func_type == JS_PARSE_FUNC_CLASS_STATIC_INIT) {
            js_parse_error(s, "return in a static initializer block");
            goto fail;
        }
        if (next_token(s))
            goto fail;
        if (s->token.val != ';' && s->token.val != '}' && !s->got_lf) {
            if (js_parse_expr(s))
                goto fail;
            emit_return(s, true);
        } else {
            emit_return(s, false);
        }
        if (js_parse_expect_semi(s))
            goto fail;
        break;
    case TOK_THROW:
        s->left = true;
        if (next_token(s))
            goto fail;
        if (s->got_lf) {
            js_parse_error(s, "line terminator not allowed after throw");
            goto fail;
        }
        emit_source_loc(s);
        if (js_parse_expr(s))
            goto fail;
        emit_source_loc_again(s, js_last_token_end(s));
        emit_op(s, OP_throw);
        if (js_parse_expect_semi1(s, ". Expected a ';' after a throw statement."))
            goto fail;
        break;
    case TOK_AWAIT:
        /* Check for 'await using' declaration */
        if (s->cur_func->func_kind & JS_FUNC_ASYNC) {
            JSParsePos pos;
            int u;
            js_parse_get_pos(s, &pos);
            if (next_token(s)) /* skip 'await' */
                goto fail;
            u = is_using(s, false);
            if (u < 0)
                goto fail;
            if (u) {
                if (!(decl_mask & DECL_MASK_OTHER)) {
                    js_parse_error(s, "lexical declarations can't appear in single-statement context");
                    goto fail;
                }
                s->cur_func->has_await = true;
                if (next_token(s)) /* skip 'using' */
                    goto fail;
                if (js_parse_var(s, PF_IN_ACCEPTED | PF_AWAIT_USING, TOK_USING, /*export_flag*/false))
                    goto fail;
                if (js_parse_expect_semi(s))
                    goto fail;
                break;
            }
            /* Not 'await using': restore to parse as expression */
            if (js_parse_seek_token(s, &pos))
                goto fail;
        }
        goto hasexpr;
    case TOK_LET:
    case TOK_CONST:
    haslet:
        if (!(decl_mask & DECL_MASK_OTHER)) {
            js_parse_error(s, "lexical declarations can't appear in single-statement context");
            goto fail;
        }
        /* fall thru */
    case TOK_VAR:
        if (next_token(s))
            goto fail;
        if (js_parse_var(s, PF_IN_ACCEPTED, tok, /*export_flag*/false))
            goto fail;
        if (js_parse_expect_semi1(s, ". Expected ';' after variable declaration."))
            goto fail;
        break;
    case TOK_IF:
        {
            int label1, label2, mask;
            if (next_token(s))
                goto fail;
            /* create a new scope for `let f;if(1) function f(){}` */
            push_scope(s);
            set_eval_ret_undefined(s);
            if (js_parse_expr_paren(s))
                goto fail;
            label1 = emit_goto(s, OP_if_false, -1);
            if (s->cur_func->is_strict_mode)
                mask = 0;
            else
                mask = DECL_MASK_FUNC; /* Annex B.3.4 */

            int range = js_count_block(s, s->token.ptr, JS_COUNTED_BLOCK);
            if (js_parse_statement_or_decl(s, mask))
                goto fail;
            js_count_end(s, range, s->last_ptr);

            if (s->token.val == TOK_ELSE) {
                label2 = emit_goto(s, OP_goto, -1);
                const uint8_t *consequent_end = s->last_ptr;
                if (next_token(s))
                    goto fail;

                emit_label(s, label1);
                range = js_count_block(s, consequent_end, JS_COUNTED_BLOCK);
                if (js_parse_statement_or_decl(s, mask))
                    goto fail;
                js_count_end(s, range, s->last_ptr);

                label1 = label2;
            }
            emit_label(s, label1);
            pop_scope(s);
        }
        break;
    case TOK_WHILE:
        {
            int label_cont, label_break;
            BlockEnv break_entry;

            label_cont = new_label(s);
            label_break = new_label(s);

            push_break_entry(s->cur_func, &break_entry,
                             label_name, label_break, label_cont, 0);

            if (next_token(s))
                goto fail;

            set_eval_ret_undefined(s);

            emit_mark(s, JS_MARK_LOOP, JS_LOOP_WHILE);
            emit_mark(s, JS_MARK_LOOP_TEST, 0);
            emit_label(s, label_cont);
            if (js_parse_expr_paren(s))
                goto fail;
            emit_goto(s, OP_if_false, label_break);
            emit_mark(s, JS_MARK_LOOP_TEST_END, 0);
            emit_mark(s, JS_MARK_LOOP_BODY, 0);

            int body = js_count_block(s, s->token.ptr, JS_COUNTED_BLOCK);
            if (js_parse_statement(s))
                goto fail;
            js_count_end(s, body, s->last_ptr);
            emit_goto(s, OP_goto, label_cont);

            emit_label(s, label_break);
            emit_mark(s, JS_MARK_LOOP_END, 0);

            pop_break_entry(s->cur_func);
        }
        break;
    case TOK_DO:
        {
            int label_cont, label_break, label1;
            BlockEnv break_entry;

            label_cont = new_label(s);
            label_break = new_label(s);
            label1 = new_label(s);

            push_break_entry(s->cur_func, &break_entry,
                             label_name, label_break, label_cont, 0);

            if (next_token(s))
                goto fail;

            emit_mark(s, JS_MARK_LOOP, JS_LOOP_DO);
            emit_mark(s, JS_MARK_LOOP_BODY, 0);
            emit_label(s, label1);

            set_eval_ret_undefined(s);

            int body = js_count_block(s, s->token.ptr, JS_COUNTED_BLOCK);
            if (js_parse_statement(s))
                goto fail;
            js_count_end(s, body, s->last_ptr);

            emit_mark(s, JS_MARK_LOOP_TEST, 0);
            emit_label(s, label_cont);
            int condition = js_count_block(s, s->last_ptr, JS_COUNTED_BLOCK);
            if (js_parse_expect(s, TOK_WHILE))
                goto fail;
            if (js_parse_expr_paren(s))
                goto fail;
            /* Insert semicolon if missing */
            if (s->token.val == ';') {
                if (next_token(s))
                    goto fail;
            }
            emit_goto(s, OP_if_true, label1);
            js_count_end(s, condition, s->last_ptr);
            emit_mark(s, JS_MARK_LOOP_TEST_END, 0);

            emit_label(s, label_break);
            emit_mark(s, JS_MARK_LOOP_END, 0);

            pop_break_entry(s->cur_func);
        }
        break;
    case TOK_FOR:
        {
            int label_cont, label_break, label_body, label_test;
            int pos_cont, pos_body, block_scope_level;
            int for_scope_level;
            BlockEnv break_entry;
            int tok, bits;
            bool is_async;
            JSSourceLoc start_loc = js_token_loc(s);

            if (next_token(s))
                goto fail;

            set_eval_ret_undefined(s);
            bits = 0;
            is_async = false;
            if (s->token.val == '(') {
                if (js_parse_skip_parens_token(s, &tok, &bits, false))
                    goto fail;
            } else if (s->token.val == TOK_AWAIT) {
                if (!(s->cur_func->func_kind & JS_FUNC_ASYNC)) {
                    js_parse_error(s, "for await is only valid in asynchronous functions");
                    goto fail;
                }
                is_async = true;
                s->left = true;
                if (next_token(s))
                    goto fail;
                s->cur_func->has_await = true;
            }
            if (js_parse_expect(s, '('))
                goto fail;

            if (!(bits & SKIP_HAS_SEMI)) {
                /* parse for/in or for/of */
                if (js_parse_for_in_of(s, label_name, is_async, start_loc))
                    goto fail;
                break;
            }
            block_scope_level = s->cur_func->scope_level;

            /* create scope for the lexical variables declared in the initial,
               test and increment expressions */
            push_scope(s);
            for_scope_level = s->cur_func->scope_level;
#ifdef LOKMA_REGISTERS
            BlockEnv using_be;
            s->cur_func->scopes[for_scope_level].using_entry = &using_be;
#endif
            /* initial expression */
            tok = s->token.val;
            if (tok != ';') {
                switch (is_let(s, DECL_MASK_OTHER)) {
                case true:
                    tok = TOK_LET;
                    break;
                case false:
                    break;
                default:
                    goto fail;
                }
                if (tok != TOK_VAR && tok != TOK_LET && tok != TOK_CONST &&
                    token_is_pseudo_keyword(s, JS_ATOM_using)) {
                    int u = is_using(s, false);
                    if (u < 0)
                        goto fail;
                    if (u)
                        tok = TOK_USING;
                }
                if (tok == TOK_AWAIT &&
                    (s->cur_func->func_kind & JS_FUNC_ASYNC)) {
                    /* Check for `await using` declaration head */
                    JSParsePos pos;
                    int u;
                    js_parse_get_pos(s, &pos);
                    if (next_token(s)) /* skip 'await' */
                        goto fail;
                    u = is_using(s, false);
                    if (u < 0)
                        goto fail;
                    if (u) {
                        s->cur_func->has_await = true;
                        tok = TOK_USING;
                        if (next_token(s)) /* skip 'using' */
                            goto fail;
                        if (js_parse_var(s, PF_IN_ACCEPTED | PF_AWAIT_USING,
                                         TOK_USING, false))
                            goto fail;
                        goto for_init_done;
                    }
                    if (js_parse_seek_token(s, &pos))
                        goto fail;
                }
                if (tok == TOK_VAR
                || tok == TOK_LET
                || tok == TOK_CONST
                || tok == TOK_USING) {
                    int pf = 0;
                    if (tok == TOK_USING && is_async)
                        pf |= PF_AWAIT_USING;
                    if (next_token(s))
                        goto fail;
                    if (js_parse_var(s, pf, tok, /*export_flag*/false))
                        goto fail;
                } else {
                    if (js_parse_expr2(s, false))
                        goto fail;
                    emit_op(s, OP_drop);
                }

            for_init_done:
                /* close the closures before the first iteration */
                close_scopes(s, for_scope_level, block_scope_level, for_scope_level, OP_leave_scope_copy);
            }
            if (js_parse_expect(s, ';'))
                goto fail;

            label_test = new_label(s);
            label_cont = new_label(s);
            label_body = new_label(s);
            label_break = new_label(s);

            push_break_entry(s->cur_func, &break_entry,
                             label_name, label_break, label_cont, 0);
            break_entry.cont_scope_level = block_scope_level;
#ifndef LOKMA_REGISTERS
            if (s->cur_func->scopes[for_scope_level].has_using) {
                break_entry.has_using = true;
                break_entry.using_scope_level = for_scope_level;
                break_entry.drop_count = 1; /* catch_offset from OP_catch */
            }
#endif

            emit_mark(s, JS_MARK_LOOP, JS_LOOP_FOR);
            /* test expression */
            if (s->token.val == ';') {
                /* no test expression */
                label_test = label_body;
            } else {
                emit_mark(s, JS_MARK_LOOP_TEST, 0);
                emit_label(s, label_test);
                if (js_parse_expr(s))
                    goto fail;
                emit_goto(s, OP_if_false, label_break);
                emit_mark(s, JS_MARK_LOOP_TEST_END, 0);
            }
            if (js_parse_expect(s, ';'))
                goto fail;

            if (s->token.val == ')') {
                /* no end expression */
                break_entry.label_cont = label_cont = label_test;
                pos_cont = 0; /* avoid warning */
            } else {
                /* skip the end expression */
                emit_goto(s, OP_goto, label_body);

                pos_cont = s->cur_func->byte_code.size;
                emit_mark(s, JS_MARK_LOOP_STEP, 0);
                emit_label(s, label_cont);
                if (js_parse_expr(s))
                    goto fail;
                emit_op(s, OP_drop);
                if (label_test != label_body)
                    emit_goto(s, OP_goto, label_test);
            }
            if (js_parse_expect(s, ')'))
                goto fail;

            pos_body = s->cur_func->byte_code.size;
            emit_mark(s, JS_MARK_LOOP_BODY, 0);
            emit_label(s, label_body);
            int body = js_count_block(s, s->token.ptr, JS_COUNTED_BLOCK);
            if (js_parse_statement(s))
                goto fail;
            js_count_end(s, body, s->last_ptr);

            /* close the closures before the next iteration */
            close_scopes(s, for_scope_level, block_scope_level, for_scope_level, OP_leave_scope_copy);

            if (label_test != label_body && label_cont != label_test) {
                /* move the increment code here */
                DynBuf *bc = &s->cur_func->byte_code;
                int chunk_size = pos_body - pos_cont;
                int offset = bc->size - pos_cont;
                int i;
                dbuf_claim(bc, chunk_size);
                if (js_parse_must_end(s))
                    goto fail;
                dbuf_put(bc, bc->buf + pos_cont, chunk_size);
                memset(bc->buf + pos_cont, OP_nop, chunk_size);
                /* increment part ends with a goto */
                s->cur_func->last_opcode_pos = bc->size - 5;
                s->cur_func->last_source_loc = (JSSourceLoc){ 0 };
                /* relocate labels */
                for (i = label_cont; i < s->cur_func->label_count; i++) {
                    LabelSlot *ls = &s->cur_func->label_slots[i];
                    if (ls->pos >= pos_cont && ls->pos < pos_body)
                        ls->pos += offset;
                }
            } else {
                emit_goto(s, OP_goto, label_cont);
            }

            emit_label(s, label_break);
            emit_mark(s, JS_MARK_LOOP_END, 0);

            pop_break_entry(s->cur_func);

            if (s->cur_func->scopes[for_scope_level].has_using) {
#ifdef LOKMA_REGISTERS
                js_end_using_scope(s, for_scope_level);
#else
                int label_catch = s->cur_func->scopes[for_scope_level].using_label_catch;
                int label_end = s->cur_func->scopes[for_scope_level].using_label_end;

                /* Normal exit: drop catch_offset, dispose */
                emit_op(s, OP_drop);
                emit_op(s, OP_using_dispose_init);
                emit_op(s, OP_dispose_scope);
                emit_u16(s, for_scope_level);
                emit_op(s, OP_using_dispose_end);
                emit_goto(s, OP_goto, label_end);

                /* Catch handler: exception on stack */
                emit_label(s, label_catch);
                emit_op(s, OP_keep_thrown);
                emit_op(s, OP_dispose_scope);
                emit_u16(s, for_scope_level);
                emit_op(s, OP_throw);

                emit_label(s, label_end);
#endif
            }
            pop_scope(s);
        }
        break;
    case TOK_BREAK:
    case TOK_CONTINUE:
        s->left = true;
        {
            int is_cont = s->token.val - TOK_BREAK;
            int label;

            if (next_token(s))
                goto fail;
            if (!s->got_lf && s->token.val == TOK_IDENT && !s->token.u.ident.is_reserved)
                label = s->token.u.ident.atom;
            else
                label = JS_ATOM_NULL;
            if (emit_break(s, label, is_cont))
                goto fail;
            if (label != JS_ATOM_NULL) {
                if (next_token(s))
                    goto fail;
            }
            if (js_parse_expect_semi(s))
                goto fail;
        }
        break;
    case TOK_SWITCH:
        {
            int label_case, label_break, label1;
            int default_label_pos;
            BlockEnv break_entry;

            if (next_token(s))
                goto fail;

            set_eval_ret_undefined(s);
            if (js_parse_expr_paren(s))
                goto fail;

            push_scope(s);
            emit_mark(s, JS_MARK_SWITCH, 0);
            label_break = new_label(s);
            push_break_entry(s->cur_func, &break_entry,
                             label_name, label_break, -1, 1);

            if (js_parse_expect(s, '{'))
                goto fail;

            default_label_pos = -1;
            label_case = -1;
            int clause = -1;
            JSCountedList list = js_count_list_begin(s);
            while (s->token.val != '}') {
                if (s->token.val == TOK_CASE || s->token.val == TOK_DEFAULT) {
                    js_count_end(s, clause, s->last_ptr);
                    js_count_list_end(s, &list, s->token.ptr);
                    list = js_count_list_begin(s);
                    clause = -1;
                }
                if (s->token.val == TOK_CASE) {
                    const uint8_t *clause_start = s->token.ptr;
                    label1 = -1;
                    if (label_case >= 0) {
                        /* skip the case if needed */
                        label1 = emit_goto(s, OP_goto, -1);
                    }
                    emit_label(s, label_case);
                    label_case = -1;
                    for (;;) {
                        /* parse a sequence of case clauses */
                        if (next_token(s))
                            goto fail;
                        emit_mark(s, JS_MARK_SWITCH_CASE, 0);
                        emit_op(s, OP_dup);
                        if (js_parse_expr(s))
                            goto fail;
                        if (js_parse_expect(s, ':'))
                            goto fail;
                        emit_op(s, OP_strict_eq);
                        if (s->token.val == TOK_CASE) {
                            label1 = emit_goto(s, OP_if_true, label1);
                        } else {
                            label_case = emit_goto(s, OP_if_false, -1);
                            emit_mark(s, JS_MARK_SWITCH_CLAUSE, 0);
                            emit_label(s, label1);
                            clause = js_count_block(s, clause_start, JS_COUNTED_BLOCK);
                            break;
                        }
                    }
                } else if (s->token.val == TOK_DEFAULT) {
                    const uint8_t *clause_start = s->token.ptr;
                    if (next_token(s))
                        goto fail;
                    if (js_parse_expect(s, ':'))
                        goto fail;
                    if (default_label_pos >= 0) {
                        js_parse_error(s, "duplicate default");
                        goto fail;
                    }
                    if (label_case < 0) {
                        /* falling thru direct from switch expression */
                        label_case = emit_goto(s, OP_goto, -1);
                    }
                    /* Emit a dummy label opcode. Label will be patched after
                       the end of the switch body. Do not use emit_label(s, 0)
                       because it would clobber label 0 address, preventing
                       proper optimizer operation.
                     */
                    emit_mark(s, JS_MARK_SWITCH_DEFAULT, 0);
                    emit_op(s, OP_label);
                    emit_u32(s, 0);
                    default_label_pos = s->cur_func->byte_code.size - 4;
                    clause = js_count_block(s, clause_start, JS_COUNTED_BLOCK);
                } else {
                    if (label_case < 0) {
                        /* falling thru direct from switch expression */
                        js_parse_error(s, "invalid switch statement");
                        goto fail;
                    }
                    // early error
                    if (token_is_pseudo_keyword(s, JS_ATOM_using)) {
                        int u = is_using(s, false);
                        if (u < 0)
                            goto fail;
                        if (u) {
                            js_parse_error(s, "using declaration is not allowed in this context");
                            goto fail;
                        }
                    }
                    if (s->token.val == TOK_AWAIT &&
                        (s->cur_func->func_kind & JS_FUNC_ASYNC)) {
                        JSParsePos pos;
                        int u;
                        js_parse_get_pos(s, &pos);
                        if (next_token(s))
                            goto fail;
                        u = is_using(s, false);
                        if (u < 0)
                            goto fail;
                        if (js_parse_seek_token(s, &pos))
                            goto fail;
                        if (u) {
                            js_parse_error(s, "await using declaration is not allowed in this context");
                            goto fail;
                        }
                    }
                    if (js_parse_statement_or_decl(s, DECL_MASK_ALL))
                        goto fail;
                    js_count_after_statement(s, &list);
                }
            }
            js_count_end(s, clause, s->last_ptr);
            js_count_list_end(s, &list, s->token.ptr);
            if (js_parse_expect(s, '}'))
                goto fail;
            if (js_parse_must_end(s))
                goto fail;
            if (default_label_pos >= 0) {
                /* Ugly patch for the `default` label, shameful and risky */
                put_u32(s->cur_func->byte_code.buf + default_label_pos,
                        label_case);
                s->cur_func->label_slots[label_case].pos = default_label_pos + 4;
            } else {
                emit_label(s, label_case);
            }
            emit_label(s, label_break);
            emit_op(s, OP_drop); /* drop the switch expression */
            emit_mark(s, JS_MARK_SWITCH_END, 0);

            pop_break_entry(s->cur_func);
            pop_scope(s);
        }
        break;
    case TOK_TRY:
        {
            int label_catch, label_catch2, label_finally, label_end;
            JSAtom name;
            BlockEnv block_env;

            s->cur_func->has_try = true;
            set_eval_ret_undefined(s);
            if (next_token(s))
                goto fail;
            label_catch = new_label(s);
            label_catch2 = new_label(s);
            label_finally = new_label(s);
            label_end = new_label(s);

            int marked = emit_mark(s, JS_MARK_TRY, 0);
            int parts = 0;
            emit_goto(s, OP_catch, label_catch);

            push_break_entry(s->cur_func, &block_env,
                             JS_ATOM_NULL, -1, -1, 1);
            block_env.label_finally = label_finally;

            if (js_parse_block(s))
                goto fail;

            pop_break_entry(s->cur_func);

            if (js_is_live_code(s)) {
                /* drop the catch offset */
                emit_op(s, OP_drop);
                /* must push dummy value to keep same stack size */
                emit_op(s, OP_undefined);
                emit_goto(s, OP_gosub, label_finally);
                emit_op(s, OP_drop);

                emit_goto(s, OP_goto, label_end);
            }

            if (s->token.val == TOK_CATCH) {
                const uint8_t *catch_start = s->last_ptr;
                if (next_token(s))
                    goto fail;

                parts |= JS_TRY_HAS_CATCH;
                emit_mark(s, JS_MARK_TRY_CATCH, 0);
                emit_label(s, label_catch);
                push_scope(s);  /* catch variable */

                if (s->token.val == '{') {
                    /* support optional-catch-binding feature */
                    emit_op(s, OP_drop);    /* pop the exception object */
                } else {
                    if (js_parse_expect(s, '('))
                        goto fail;
                    if (!(s->token.val == TOK_IDENT && !s->token.u.ident.is_reserved)) {
                        if (s->token.val == '[' || s->token.val == '{') {
                            /* XXX: TOK_LET is not completely correct */
                            s->cur_func->scopes[s->cur_func->scope_level].is_catch_pattern = true;
                            if (js_parse_destructuring_element(s, TOK_LET, false, true, -1, true, false) < 0)
                                goto fail;
                        } else {
                            js_parse_error(s, "identifier expected");
                            goto fail;
                        }
                    } else {
                        name = JS_DupAtom(ctx, s->token.u.ident.atom);
                        if (next_token(s)
                        ||  js_define_var(s, name, TOK_CATCH) < 0) {
                            JS_FreeAtom(ctx, name);
                            goto fail;
                        }
                        /* store the exception value in the catch variable */
                        emit_op(s, OP_scope_put_var);
                        emit_u32(s, name);
                        emit_u16(s, s->cur_func->scope_level);
                    }
                    if (js_parse_expect(s, ')'))
                        goto fail;
                }
                /* XXX: should keep the address to nop it out if there is no finally block */
                emit_goto(s, OP_catch, label_catch2);

                push_scope(s);  /* catch block */
                push_break_entry(s->cur_func, &block_env, JS_ATOM_NULL,
                                 -1, -1, 1);
                block_env.label_finally = label_finally;

                int caught = js_count_block(s, catch_start, JS_COUNTED_BLOCK);
                if (js_parse_block(s))
                    goto fail;
                js_count_end(s, caught, s->last_ptr);

                pop_break_entry(s->cur_func);
                pop_scope(s);  /* catch block */
                pop_scope(s);  /* catch variable */

                if (js_is_live_code(s)) {
                    /* drop the catch2 offset */
                    emit_op(s, OP_drop);
                    /* XXX: should keep the address to nop it out if there is no finally block */
                    /* must push dummy value to keep same stack size */
                    emit_op(s, OP_undefined);
                    emit_goto(s, OP_gosub, label_finally);
                    emit_op(s, OP_drop);
                    emit_goto(s, OP_goto, label_end);
                }
                /* catch exceptions thrown in the catch block to execute the
                 * finally clause and rethrow the exception */
                emit_mark(s, JS_MARK_TRY_RETHROW, 0);
                emit_label(s, label_catch2);
                emit_op(s, OP_keep_thrown);
                /* catch value is at TOS, no need to push undefined */
                emit_goto(s, OP_gosub, label_finally);
                emit_op(s, OP_throw);

            } else if (s->token.val == TOK_FINALLY) {
                /* finally without catch : execute the finally clause
                 * and rethrow the exception */
                emit_mark(s, JS_MARK_TRY_RETHROW, 0);
                emit_label(s, label_catch);
                emit_op(s, OP_keep_thrown);
                /* catch value is at TOS, no need to push undefined */
                emit_goto(s, OP_gosub, label_finally);
                emit_op(s, OP_throw);
            } else {
                js_parse_error(s, "expecting catch or finally");
                goto fail;
            }
            emit_mark(s, JS_MARK_TRY_FINALLY, 0);
            emit_label(s, label_finally);
            if (s->token.val == TOK_FINALLY) {
                parts |= JS_TRY_HAS_FINALLY;
                int saved_eval_ret_idx = 0; /* avoid warning */
                const uint8_t *finally_start = s->last_ptr;

                if (next_token(s))
                    goto fail;
                /* on the stack: ret_value gosub_ret_value */
                push_break_entry(s->cur_func, &block_env, JS_ATOM_NULL,
                                 -1, -1, 2);

                if (s->cur_func->eval_ret_idx >= 0) {
                    /* 'finally' updates eval_ret only if not a normal
                       termination */
                    saved_eval_ret_idx =
                        add_var(s->ctx, s->cur_func, JS_ATOM__ret_);
                    if (saved_eval_ret_idx < 0)
                        goto fail;
                    emit_op(s, OP_get_loc);
                    emit_u16(s, s->cur_func->eval_ret_idx);
                    emit_op(s, OP_put_loc);
                    emit_u16(s, saved_eval_ret_idx);
                    set_eval_ret_undefined(s);
                }

                int finalized = js_count_block(s, finally_start, JS_COUNTED_BLOCK);
                if (js_parse_block(s))
                    goto fail;
                js_count_end(s, finalized, s->last_ptr);

                if (s->cur_func->eval_ret_idx >= 0) {
                    emit_op(s, OP_get_loc);
                    emit_u16(s, saved_eval_ret_idx);
                    emit_op(s, OP_put_loc);
                    emit_u16(s, s->cur_func->eval_ret_idx);
                }
                pop_break_entry(s->cur_func);
            }
            emit_op(s, OP_ret);
            emit_label(s, label_end);
            emit_mark(s, JS_MARK_TRY_END, 0);
            set_mark_value(s, marked, parts);
        }
        break;
    case ';':
        /* empty statement */
        if (next_token(s))
            goto fail;
        break;
    case TOK_WITH:
        if (s->cur_func->is_strict_mode) {
            js_parse_error(s, "invalid keyword: with");
            goto fail;
        } else {
            int with_idx;
            const uint8_t *start_ptr, *end_ptr;

            if (next_token(s))
                goto fail;

            start_ptr = s->token.ptr + 1;
            if (js_parse_expr_paren(s))
                goto fail;
            emit_source_loc_at(s, s->last_line_num, s->last_col_num);
            end_ptr = s->last_ptr - 1;
            while (start_ptr < end_ptr && lre_is_space_byte(*start_ptr))
                start_ptr++;
            while (end_ptr > start_ptr && lre_is_space_byte(end_ptr[-1]))
                end_ptr--;

            push_scope(s);
            with_idx = define_var(s, s->cur_func, JS_ATOM__with_,
                                  JS_VAR_DEF_WITH);
            if (with_idx < 0)
                goto fail;
            emit_source_range(s, start_ptr, end_ptr);
            emit_op(s, OP_to_object);
            emit_op(s, OP_put_loc);
            emit_u16(s, with_idx);

            set_eval_ret_undefined(s);
            if (js_parse_statement(s))
                goto fail;

            /* Popping scope drops lexical context for the with object variable */
            pop_scope(s);
        }
        break;
    case TOK_FUNCTION:
        /* ES6 Annex B.3.2 and B.3.3 semantics */
        if (!(decl_mask & DECL_MASK_FUNC))
            goto func_decl_error;
        if (!(decl_mask & DECL_MASK_OTHER) && peek_token(s, false) == '*')
            goto func_decl_error;
        goto parse_func_var;
    case TOK_IDENT:
        if (s->token.u.ident.is_reserved) {
            js_parse_error_reserved_identifier(s);
            goto fail;
        }
        /* Determine if `let` introduces a Declaration or an ExpressionStatement */
        switch (is_let(s, decl_mask)) {
        case true:
            tok = TOK_LET;
            goto haslet;
        case false:
            break;
        default:
            goto fail;
        }
        if (token_is_pseudo_keyword(s, JS_ATOM_using)) {
            int u = is_using(s, false);
            if (u < 0)
                goto fail;
            if (u) {
                JSFunctionDef *fd = s->cur_func;
                if (!(decl_mask & DECL_MASK_OTHER)) {
                    js_parse_error(s, "lexical declarations can't appear in single-statement context");
                    goto fail;
                }
                if (fd->is_eval &&
                    (fd->eval_type == JS_EVAL_TYPE_GLOBAL ||
                     fd->eval_type == JS_EVAL_TYPE_DIRECT ||
                     fd->eval_type == JS_EVAL_TYPE_INDIRECT) &&
                    fd->scope_level == fd->body_scope) {
                    js_parse_error(s, "using declaration is not allowed at the top level of a script");
                    goto fail;
                }
                if (next_token(s))
                    goto fail;
                if (js_parse_var(s, PF_IN_ACCEPTED, TOK_USING, /*export_flag*/false))
                    goto fail;
                if (js_parse_expect_semi(s))
                    goto fail;
                break;
            }
        }
        if (token_is_pseudo_keyword(s, JS_ATOM_async) &&
            peek_token(s, true) == TOK_FUNCTION) {
            if (!(decl_mask & DECL_MASK_OTHER)) {
            func_decl_error:
                js_parse_error(s, "function declarations can't appear in single-statement context");
                goto fail;
            }
        parse_func_var:
            if (js_parse_function_decl(s, JS_PARSE_FUNC_VAR,
                                       JS_FUNC_NORMAL, JS_ATOM_NULL,
                                       s->token.ptr,
                                       s->token.line_num,
                                       s->token.col_num))
                goto fail;
            break;
        }
        goto hasexpr;

    case TOK_CLASS:
        if (!(decl_mask & DECL_MASK_OTHER)) {
            js_parse_error(s, "class declarations can't appear in single-statement context");
            goto fail;
        }
        if (js_parse_class(s, false, JS_PARSE_EXPORT_NONE))
            return -1;
        break;

    case TOK_DEBUGGER:
        /* currently no debugger, so just skip the keyword */
        if (next_token(s))
            goto fail;
        if (js_parse_expect_semi(s))
            goto fail;
        break;

    case TOK_ENUM:
    case TOK_EXPORT:
    case TOK_EXTENDS:
        js_unsupported_keyword(s, s->token.u.ident.atom);
        goto fail;

    default:
    hasexpr:
        emit_source_loc(s);
        if (js_parse_expr(s))
            goto fail;
        if (s->cur_func->eval_ret_idx >= 0) {
            /* store the expression value so that it can be returned
               by eval() */
            emit_op(s, OP_put_loc);
            emit_u16(s, s->cur_func->eval_ret_idx);
            s->cur_func->has_completion_value = true;
        } else {
            emit_op(s, OP_drop); /* drop the result */
        }
        if (js_parse_expect_semi(s))
            goto fail;
        break;
    }
done:
    JS_FreeAtom(ctx, label_name);
    return 0;
fail:
    JS_FreeAtom(ctx, label_name);
    return -1;
}

#endif // QJS_DISABLE_PARSER

/* 'name' is freed */
static JSModuleDef *js_new_module_def(JSContext *ctx, JSAtom name)
{
    JSModuleDef *m;
    m = js_mallocz(ctx, sizeof(*m));
    if (!m) {
        JS_FreeAtom(ctx, name);
        return NULL;
    }
    JS_REF_COUNT(m) = 1;
    JS_CELL_KIND(m, JS_TAG_MODULE);
    m->module_name = name;
    WriteBarrier_initialize(&m->module_ns, JS_UNDEFINED);
    WriteBarrier_initialize(&m->deferred_ns, JS_UNDEFINED);
    WriteBarrier_initialize(&m->func_obj, JS_UNDEFINED);
    WriteBarrier_initialize(&m->eval_exception, JS_UNDEFINED);
    WriteBarrier_initialize(&m->completion, JS_UNDEFINED);
    WriteBarrier_initialize(&m->meta_obj, JS_UNDEFINED);
    WriteBarrier_initialize(&m->promise, JS_UNDEFINED);
    WriteBarrier_initialize(&m->resolving_funcs[0], JS_UNDEFINED);
    WriteBarrier_initialize(&m->resolving_funcs[1], JS_UNDEFINED);
    WriteBarrier_initialize(&m->private_value, JS_UNDEFINED);
    WriteBarrier_initialize(&m->attributes, JS_UNDEFINED);
    list_add_tail(&m->link, &ctx->loaded_modules);
    return m;
}

static void js_mark_module_def(JSRuntime *rt, JSModuleDef *m,
                               JS_MarkFunc *mark_func)
{
    int i;

    for(i = 0; i < m->req_module_entries_count; i++) {
        JSReqModuleEntry *rme = &m->req_module_entries[i];
        WriteBarrier_mark(rt, &rme->attributes, mark_func);
    }

    for(i = 0; i < m->export_entries_count; i++) {
        JSExportEntry *me = &m->export_entries[i];
        if (me->export_type == JS_EXPORT_TYPE_LOCAL &&
            me->u.local.var_ref) {
            mark_func(rt, &me->u.local.var_ref->header);
        }
    }

    WriteBarrier_mark(rt, &m->module_ns, mark_func);
    WriteBarrier_mark(rt, &m->deferred_ns, mark_func);
    WriteBarrier_mark(rt, &m->func_obj, mark_func);
    WriteBarrier_mark(rt, &m->eval_exception, mark_func);
    WriteBarrier_mark(rt, &m->completion, mark_func);
    if (m->body)
        mark_func(rt, &m->body->header);
    WriteBarrier_mark(rt, &m->meta_obj, mark_func);
    WriteBarrier_mark(rt, &m->promise, mark_func);
    WriteBarrier_mark(rt, &m->resolving_funcs[0], mark_func);
    WriteBarrier_mark(rt, &m->resolving_funcs[1], mark_func);
    WriteBarrier_mark(rt, &m->private_value, mark_func);
    WriteBarrier_mark(rt, &m->attributes, mark_func);
}

