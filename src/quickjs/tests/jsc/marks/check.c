/// The marks of the parser behind resolve_variables(). `check cases <file>`: for each line `source => marks` of the file, are these the
/// marks of the function? `check nest [--allow-refused]`: for each file named on the input, does all that begins end, one inside of the
/// other, in the order that the sections have, with the scopes that the function has, and do names and calls fit? marks.sh puts the call
/// of Marks_beside() into the compiler.
#include CHECK_ENGINE

static const char *const mark_names[JS_MARK_COUNT] = {
    [JS_MARK_SCOPE_ENTER] = "enter", [JS_MARK_SCOPE_LEAVE] = "leave", [JS_MARK_SCOPE_LEAVE_JUMP] = "jump", [JS_MARK_SCOPE_COPY] = "copy",
    [JS_MARK_SCOPE_FRESH] = "fresh", [JS_MARK_LOOP] = "loop", [JS_MARK_LOOP_TEST] = "test", [JS_MARK_LOOP_TEST_END] = "tested",
    [JS_MARK_LOOP_BODY] = "body", [JS_MARK_LOOP_STEP] = "step", [JS_MARK_LOOP_TARGET] = "target", [JS_MARK_LOOP_CLOSE] = "close",
    [JS_MARK_LOOP_END] = "looped", [JS_MARK_SWITCH] = "switch", [JS_MARK_SWITCH_CASE] = "case", [JS_MARK_SWITCH_CLAUSE] = "clause",
    [JS_MARK_SWITCH_DEFAULT] = "default", [JS_MARK_SWITCH_END] = "switched", [JS_MARK_TEMPLATE] = "template",
    [JS_MARK_TEMPLATE_JOIN] = "join", [JS_MARK_TEMPLATE_END] = "joined", [JS_MARK_TRY] = "try", [JS_MARK_TRY_CATCH] = "catch",
    [JS_MARK_TRY_RETHROW] = "rethrow", [JS_MARK_TRY_FINALLY] = "finally", [JS_MARK_TRY_END] = "tried", [JS_MARK_CALL] = "call",
    [JS_MARK_PATTERN] = "pattern", [JS_MARK_PATTERN_INITIALIZER_BEHIND] = "behind", [JS_MARK_PATTERN_INITIALIZER] = "initializer",
    [JS_MARK_PATTERN_END] = "matched",
};

static bool nesting;
static DynBuf seen;
static bool seen_any;
static size_t functions, faults, counts[JS_MARK_COUNT], captured, names;

static void fault(JSFunctionDef *fd, int at, const char *what)
{
    if (faults++ < 12)
        printf("fault: %s at mark %d, function of line %d\n", what, at, fd->line_num);
}

/// `<` begins, `>` ends, `|` is a section of what is open.
static char mark_side(JSMark mark)
{
    switch (mark) {
    case JS_MARK_LOOP: case JS_MARK_SWITCH: case JS_MARK_TEMPLATE: case JS_MARK_TRY: case JS_MARK_PATTERN: case JS_MARK_SCOPE_ENTER:
        return '<';
    case JS_MARK_LOOP_END: case JS_MARK_SWITCH_END: case JS_MARK_TEMPLATE_END: case JS_MARK_TRY_END: case JS_MARK_PATTERN_END:
    case JS_MARK_SCOPE_LEAVE:
        return '>';
    default:
        return '|';
    }
}

static JSMark mark_begin(JSMark mark)
{
    if (mark <= JS_MARK_SCOPE_FRESH)
        return JS_MARK_SCOPE_ENTER;
    if (mark <= JS_MARK_LOOP_END)
        return JS_MARK_LOOP;
    if (mark <= JS_MARK_SWITCH_END)
        return JS_MARK_SWITCH;
    if (mark <= JS_MARK_TEMPLATE_END)
        return JS_MARK_TEMPLATE;
    if (mark <= JS_MARK_TRY_END)
        return JS_MARK_TRY;
    return JS_MARK_PATTERN;
}

typedef struct Open { JSMark begin, last; uint32_t value; bool has_test, has_body, has_step; } Open;

/// May `next` follow `last` inside of the same construct?
static bool mark_follows(const Open *open, JSMark next)
{
    JSMark last = open->last;
    switch (open->begin) {
    case JS_MARK_LOOP:
        switch ((JSLoopKind)open->value) {
        case JS_LOOP_WHILE:
            return next == last + 1 ? last <= JS_MARK_LOOP_TEST_END : last == JS_MARK_LOOP_BODY && next == JS_MARK_LOOP_END;
        case JS_LOOP_DO:
            return (last == JS_MARK_LOOP && next == JS_MARK_LOOP_BODY) || (last == JS_MARK_LOOP_BODY && next == JS_MARK_LOOP_TEST) ||
                   (last == JS_MARK_LOOP_TEST && next == JS_MARK_LOOP_TEST_END) || (last == JS_MARK_LOOP_TEST_END && next == JS_MARK_LOOP_END);
        case JS_LOOP_FOR:
            if (last == JS_MARK_LOOP)
                return next == JS_MARK_LOOP_TEST || next == JS_MARK_LOOP_STEP || next == JS_MARK_LOOP_BODY;
            if (last == JS_MARK_LOOP_TEST)
                return next == JS_MARK_LOOP_TEST_END;
            if (last == JS_MARK_LOOP_TEST_END)
                return next == JS_MARK_LOOP_BODY;
            if (last == JS_MARK_LOOP_STEP)
                return open->has_body ? next == JS_MARK_LOOP_END : next == JS_MARK_LOOP_BODY;
            if (last == JS_MARK_LOOP_BODY)
                return next == JS_MARK_LOOP_END || (next == JS_MARK_LOOP_STEP && !open->has_step && open->has_test);
            return false;
        case JS_LOOP_FOR_IN: case JS_LOOP_FOR_OF: case JS_LOOP_FOR_AWAIT:
            return (last == JS_MARK_LOOP && next == JS_MARK_LOOP_TARGET) || (last == JS_MARK_LOOP_TARGET && next == JS_MARK_LOOP_BODY) ||
                   (last == JS_MARK_LOOP_BODY && next == JS_MARK_LOOP_STEP) || (last == JS_MARK_LOOP_STEP && next == JS_MARK_LOOP_CLOSE) ||
                   (last == JS_MARK_LOOP_CLOSE && next == JS_MARK_LOOP_END);
        }
        return false;
    case JS_MARK_SWITCH:
        return next != JS_MARK_SWITCH_CLAUSE || last == JS_MARK_SWITCH_CASE;
    case JS_MARK_TEMPLATE:
        return next == JS_MARK_TEMPLATE_JOIN || last == JS_MARK_TEMPLATE_JOIN;
    case JS_MARK_TRY:
        if (last == JS_MARK_TRY)
            return next == (open->value & JS_TRY_HAS_CATCH ? JS_MARK_TRY_CATCH : JS_MARK_TRY_RETHROW);
        return next == last + 1 && (next != JS_MARK_TRY_END || open->value);
    case JS_MARK_PATTERN:
        return next == last + 1 || (last == JS_MARK_PATTERN && next == JS_MARK_PATTERN_END);
    default:
        return true;
    }
}

static bool is_call_opcode(int op)
{
    switch (op) {
    case OP_call:
    case OP_call_method:
    case OP_call_constructor:
    case OP_tail_call:
    case OP_tail_call_method:
    case OP_eval:
    case OP_apply:
    case OP_apply_eval:
        return true;
    default:
        return false;
    }
}

static void check_marks(JSFunctionDef *fd)
{
    Open *open = malloc(sizeof(*open) * (fd->mark_count + 1));
    int depth = 0;
    for (int at = 0; at < fd->mark_count; at++) {
        JSMark mark = js_source_mark(fd->marks[at].operand);
        uint32_t value = js_source_mark_value(fd->marks[at].operand);
        if (mark >= JS_MARK_COUNT) {
            fault(fd, at, "unknown mark");
            break;
        }
        counts[mark]++;
        if (at && fd->marks[at].pos < fd->marks[at - 1].pos)
            fault(fd, at, "not sorted");
        if (fd->marks[at].pos > fd->byte_code.size)
            fault(fd, at, "behind the code");
        if (mark == JS_MARK_CALL)
            continue;
        if (mark <= JS_MARK_SCOPE_FRESH && value >= (uint32_t)fd->scope_count)
            fault(fd, at, "no such scope");
        if (mark == JS_MARK_SCOPE_LEAVE_JUMP || mark == JS_MARK_SCOPE_COPY || mark == JS_MARK_SCOPE_FRESH) {
            int found = depth - 1;
            while (found >= 0 && (open[found].begin != JS_MARK_SCOPE_ENTER || open[found].value != value))
                found--;
            if (found < 0)
                fault(fd, at, "leaves a scope that is not open");
            continue;
        }
        if (mark_side(mark) == '<') {
            open[depth++] = (Open){ mark, mark, value, false, false, false };
            continue;
        }
        if (!depth || open[depth - 1].begin != mark_begin(mark)) {
            fault(fd, at, "does not belong to what is open");
            break;
        }
        if (!mark_follows(&open[depth - 1], mark))
            fault(fd, at, "wrong order");
        if (mark == JS_MARK_SCOPE_LEAVE && open[depth - 1].value != value)
            fault(fd, at, "leaves another scope");
        if (mark == JS_MARK_LOOP_TEST)
            open[depth - 1].has_test = true;
        else if (mark == JS_MARK_LOOP_BODY)
            open[depth - 1].has_body = true;
        else if (mark == JS_MARK_LOOP_STEP)
            open[depth - 1].has_step = true;
        open[depth - 1].last = mark;
        if (mark_side(mark) == '>')
            depth--;
    }
    while (depth--)
        if (open[depth].begin != JS_MARK_SCOPE_ENTER || open[depth].value != (uint32_t)fd->body_scope)
            fault(fd, fd->mark_count, "something stays open");
    free(open);
}

/// The instructions that marks stand in front of, by their numbers: what the doc comments of JSMark promise.
static void check_places(JSFunctionDef *fd)
{
    const uint8_t *code = fd->byte_code.buf;
    uint8_t *starts = calloc(1, fd->byte_code.size + 1);
    int mark_at = 0;
    int pending_calls = 0;
    for (size_t pos = 0; pos < fd->byte_code.size; pos += opcode_info[code[pos]].size) {
        int op = code[pos];
        starts[pos] = 1;
        while (mark_at < fd->mark_count && fd->marks[mark_at].pos <= pos) {
            if (js_source_mark(fd->marks[mark_at].operand) == JS_MARK_CALL)
                pending_calls++;
            mark_at++;
        }
        if (op == OP_mark || (op >= OP_enter_scope && op <= OP_leave_scope_fresh))
            fault(fd, (int)pos, "a mark in the code");
        if (is_call_opcode(op) && pending_calls > 0)
            pending_calls--;
        if (op == OP_get_var_ref || op == OP_put_var_ref || op == OP_set_var_ref || op == OP_get_var_ref_check || op == OP_put_var_ref_check) {
            int index = get_u16(code + pos + 1);
            names++;
            if (index >= fd->closure_var_count || fd->closure_var[index].var_name == JS_ATOM_NULL)
                fault(fd, (int)pos, "a variable of a closure without a name");
        }
    }
    while (mark_at < fd->mark_count) {
        if (js_source_mark(fd->marks[mark_at].operand) == JS_MARK_CALL)
            pending_calls++;
        mark_at++;
    }
    if (pending_calls > 0)
        fault(fd, fd->mark_count, "call mark without a matching call instruction");
    starts[fd->byte_code.size] = 1;
    for (int at = 0; at < fd->mark_count; at++) {
        uint32_t pos = fd->marks[at].pos;
        if (pos > fd->byte_code.size || !starts[pos]) {
            fault(fd, at, "in the middle of an instruction");
            continue;
        }
        JSMark mark = js_source_mark(fd->marks[at].operand);
        if (mark == JS_MARK_CALL && pos >= fd->byte_code.size)
            fault(fd, at, "call mark at end of code");
        if (at && mark == js_source_mark(fd->marks[at - 1].operand) && pos == fd->marks[at - 1].pos)
            continue;
        if (at + 1 < fd->mark_count && fd->marks[at + 1].pos == pos)
            continue;
        while (pos < fd->byte_code.size && (code[pos] == OP_source_loc || code[pos] == OP_source_range))
            pos += opcode_info[code[pos]].size;
        int op = pos < fd->byte_code.size ? code[pos] : OP_invalid;
        if (mark == JS_MARK_TRY && op != OP_catch)
            fault(fd, at, "try without its catch");
        if (mark == JS_MARK_SWITCH_CASE && op != OP_dup)
            fault(fd, at, "case without its dup");
        if (mark == JS_MARK_TEMPLATE_JOIN && op != OP_add && op != OP_to_propkey)
            fault(fd, at, "join without its add");
        if ((mark == JS_MARK_LOOP_STEP || mark == JS_MARK_TRY_CATCH || mark == JS_MARK_PATTERN_INITIALIZER) && op != OP_label)
            fault(fd, at, "without its label");
        if (mark == JS_MARK_PATTERN_INITIALIZER_BEHIND && op != OP_dup && op != OP_goto)
            fault(fd, at, "no jump to the initializer");
    }
    free(starts);
}

static void Marks_beside(JSContext *ctx, JSFunctionDef *fd)
{
    functions++;
    if (nesting) {
        for (int i = 0; i < fd->closure_var_count; i++)
            if (fd->closure_var[i].var_name == JS_ATOM__using_dispose_)
                fault(fd, i, "hidden resource captured by eval");
        check_marks(fd);
        check_places(fd);
        for (int i = 0; i < fd->var_count; i++)
            captured += fd->vars[i].is_captured;
        return;
    }
    if (!fd->parent || fd->parent->parent)
        return;
    seen_any = true;
    seen.size = 0;
    for (int at = 0; at < fd->mark_count; at++) {
        JSMark mark = js_source_mark(fd->marks[at].operand);
        uint32_t value = js_source_mark_value(fd->marks[at].operand);
        dbuf_printf(&seen, "%s%s", seen.size ? " " : "", mark_names[mark]);
        if (mark == JS_MARK_CALL && value & JS_CALL_HAS_SPREAD)
            dbuf_printf(&seen, "%u...", value & JS_CALL_ARGUMENTS);
        else if (value || mark <= JS_MARK_LOOP || mark == JS_MARK_CALL)
            dbuf_printf(&seen, "%u", value);
    }
    dbuf_putc(&seen, 0);
}

static int compile(JSContext *ctx, const char *text, size_t size, int type)
{
    JSValue code = JS_Eval(ctx, text, size, "file.js", type | JS_EVAL_FLAG_COMPILE_ONLY);
    bool failed = JS_IsException(code);
    if (failed)
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, code);
    return failed;
}

static JSModuleDef *empty_module(JSContext *ctx, const char *name, void *opaque)
{
    return JS_NewCModule(ctx, name, NULL);
}

int main(int argc, char **argv)
{
    bool allow_refused = false;
    if (argc < 2)
        return 2;
    if (!strcmp(argv[1], "nest")) {
        nesting = true;
        if (argc == 3 && !strcmp(argv[2], "--allow-refused"))
            allow_refused = true;
        else if (argc != 2)
            return 2;
    } else if (!strcmp(argv[1], "cases")) {
        if (argc != 3)
            return 2;
    } else {
        return 2;
    }

    FILE *input = nesting ? stdin : fopen(argv[2], "r");
    if (!input) {
        perror(argv[2]);
        return 2;
    }

    char *line = NULL;
    size_t capacity = 0;
    size_t lines = 0, wrong = 0, accepted = 0, rejected = 0;
    ssize_t read_len;
    while ((read_len = getline(&line, &capacity, input)) >= 0) {
        while (read_len > 0 && (line[read_len - 1] == '\n' || line[read_len - 1] == '\r'))
            line[--read_len] = 0;
        if (!*line)
            continue;
        JSRuntime *rt = JS_NewRuntime();
        JS_SetMaxStackSize(rt, 6 << 20);
        JS_SetModuleLoaderFunc(rt, NULL, empty_module, NULL);
        if (nesting) {
            FILE *file = fopen(line, "rb");
            long length = -1;
            if (!file || fseek(file, 0, SEEK_END) || (length = ftell(file)) < 0) {
                perror(line);
                if (file)
                    fclose(file);
                JS_FreeRuntime(rt);
                wrong++;
                continue;
            }
            rewind(file);
            size_t size = (size_t)length;
            char *text = malloc(size + 1);
            if (!text || fread(text, 1, size, file) != size) {
                fprintf(stderr, "cannot read %s\n", line);
                free(text);
                fclose(file);
                JS_FreeRuntime(rt);
                wrong++;
                continue;
            }
            text[size] = 0;
            fclose(file);
            size_t before = faults;
            bool ok = false;
            for (int module = 0; module < 2; module++) {
                JSContext *ctx = JS_NewContext(rt);
                if (!compile(ctx, text, size, module ? JS_EVAL_TYPE_MODULE : JS_EVAL_TYPE_GLOBAL))
                    ok = true;
                JS_FreeContext(ctx);
            }
            if (ok) {
                accepted++;
            } else {
                rejected++;
                if (!allow_refused) {
                    if (wrong < 12)
                        printf("refused %s\n", line);
                    wrong++;
                }
            }
            if (faults != before && faults <= 12)
                printf("in %s\n", line);
            free(text);
            lines++;
        } else {
            char *arrow = NULL;
            for (char *next = line; (next = strstr(next, " => ")); next += 4)
                arrow = next;
            if (!arrow) {
                fprintf(stderr, "missing expected marks for %s\n", line);
                JS_FreeRuntime(rt);
                wrong++;
                continue;
            }
            JSContext *ctx = JS_NewContext(rt);
            *arrow = 0;
            dbuf_init(&seen);
            seen_any = false;
            int failed = compile(ctx, line, strlen(line), JS_EVAL_TYPE_GLOBAL);
            lines++;
            const char *actual = !seen_any ? "nothing" : (seen.buf && !dbuf_error(&seen) ? (const char *)seen.buf : "");
            if (failed || dbuf_error(&seen) || strcmp(actual, arrow + 4)) {
                wrong++;
                printf("%s\n  wanted %s\n  got    %s%s\n", line, arrow + 4, actual, failed ? ", an error" : "");
            }
            dbuf_free(&seen);
            JS_FreeContext(ctx);
        }
        JS_FreeRuntime(rt);
    }
    int io_error = ferror(input);
    free(line);
    if (!nesting)
        fclose(input);
    if (nesting) {
        printf("files %zu, accepted %zu, rejected %zu, functions %zu, faults %zu, captured %zu, closure names %zu\n",
               lines, accepted, rejected, functions, faults, captured, names);
        for (int mark = 0; mark < JS_MARK_COUNT; mark++)
            printf("%s%s %zu", mark ? ", " : "", mark_names[mark], counts[mark]);
        printf("\n");
    } else {
        printf("cases %zu, wrong %zu\n", lines, wrong);
    }
    return io_error || !lines || (nesting && !accepted) || !functions || faults || wrong;
}
