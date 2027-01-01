/*******************************************************************/
/* object list */

typedef struct {
    JSObject *obj;
    uint32_t hash_next; /* -1 if no next entry */
} JSObjectListEntry;

/* XXX: reuse it to optimize weak references */
typedef struct {
    JSObjectListEntry *object_tab;
    int object_count;
    int object_size;
    uint32_t *hash_table;
    uint32_t hash_size;
} JSObjectList;

static void js_object_list_init(JSObjectList *s)
{
    memset(s, 0, sizeof(*s));
}

// hash_size is a power of two, 4 or more. Pointers are aligned, so their
// low bits, and those of a multiple, are the same for all objects.
static uint32_t js_object_list_get_hash(JSObject *p, uint32_t hash_size)
{
    return hash_uintptr((uintptr_t)p) >> (1 + clz_uintptr(hash_size));
}

static int js_object_list_resize_hash(JSContext *ctx, JSObjectList *s,
                                 uint32_t new_hash_size)
{
    JSObjectListEntry *e;
    uint32_t i, h, *new_hash_table;

    new_hash_table = js_malloc(ctx, sizeof(new_hash_table[0]) * new_hash_size);
    if (!new_hash_table)
        return -1;
    js_free(ctx, s->hash_table);
    s->hash_table = new_hash_table;
    s->hash_size = new_hash_size;

    for(i = 0; i < s->hash_size; i++) {
        s->hash_table[i] = -1;
    }
    for(i = 0; i < s->object_count; i++) {
        e = &s->object_tab[i];
        h = js_object_list_get_hash(e->obj, s->hash_size);
        e->hash_next = s->hash_table[h];
        s->hash_table[h] = i;
    }
    return 0;
}

/* the reference count of 'obj' is not modified. Return 0 if OK, -1 if
   memory error */
static int js_object_list_add(JSContext *ctx, JSObjectList *s, JSObject *obj)
{
    JSObjectListEntry *e;
    uint32_t h, new_hash_size;

    if (js_resize_array(ctx, (void *)&s->object_tab,
                        sizeof(s->object_tab[0]),
                        &s->object_size, s->object_count + 1))
        return -1;
    if (unlikely((s->object_count + 1) >= s->hash_size)) {
        new_hash_size = max_uint32(s->hash_size, 4);
        while (new_hash_size <= s->object_count)
            new_hash_size *= 2;
        if (js_object_list_resize_hash(ctx, s, new_hash_size))
            return -1;
    }
    e = &s->object_tab[s->object_count++];
    h = js_object_list_get_hash(obj, s->hash_size);
    e->obj = obj;
    e->hash_next = s->hash_table[h];
    s->hash_table[h] = s->object_count - 1;
    return 0;
}

/* return -1 if not present or the object index */
static int js_object_list_find(JSContext *ctx, JSObjectList *s, JSObject *obj)
{
    JSObjectListEntry *e;
    uint32_t h, p;

    /* must test empty size because there is no hash table */
    if (s->object_count == 0)
        return -1;
    h = js_object_list_get_hash(obj, s->hash_size);
    p = s->hash_table[h];
    while (p != -1) {
        e = &s->object_tab[p];
        if (e->obj == obj)
            return p;
        p = e->hash_next;
    }
    return -1;
}

static void js_object_list_end(JSContext *ctx, JSObjectList *s)
{
    js_free(ctx, s->object_tab);
    js_free(ctx, s->hash_table);
}

/*******************************************************************/
/* binary object writer & reader */

typedef enum BCTagEnum {
    BC_TAG_NULL = 1,
    BC_TAG_UNDEFINED,
    BC_TAG_BOOL_FALSE,
    BC_TAG_BOOL_TRUE,
    BC_TAG_INT32,
    BC_TAG_FLOAT64,
    BC_TAG_STRING,
    BC_TAG_OBJECT,
    BC_TAG_ARRAY,
    BC_TAG_BIG_INT,
    BC_TAG_TEMPLATE_OBJECT,
    BC_TAG_FUNCTION_BYTECODE,
    BC_TAG_MODULE,
    BC_TAG_TYPED_ARRAY,
    BC_TAG_ARRAY_BUFFER,
    BC_TAG_SHARED_ARRAY_BUFFER,
    BC_TAG_REGEXP,
    BC_TAG_DATE,
    BC_TAG_OBJECT_VALUE,
    BC_TAG_OBJECT_REFERENCE,
    BC_TAG_MAP,
    BC_TAG_SET,
    BC_TAG_SYMBOL,
    BC_TAG_BLOCK_COUNTER,
    BC_TAG_HOST_OBJECT,
} BCTagEnum;

#define BC_VERSION 38

typedef struct {
    JSAtom atom;
    JSValue value;
} BCHeldEntry;

typedef struct BCWriterState {
    JSContext *ctx;
    DynBuf dbuf;
    bool allow_bytecode;
    bool allow_sab;
    bool allow_reference;
    bool allow_source;
    bool allow_debug;
    bool gives_places;
    bool gives_sizes;
    JSSourceText *text;
    const char *place;
    uint32_t first_atom;
    uint32_t *atom_to_idx;
    int atom_to_idx_size;
    JSAtom *idx_to_atom;
    int idx_to_atom_count;
    int idx_to_atom_size;
    uint8_t **sab_tab;
    int sab_tab_len;
    int sab_tab_size;
    /* list of referenced objects (used if allow_reference = true) */
    JSObjectList object_list;
    JSSeenObjects seen;
    /// What stands in the objects, maps and sets that are being written, all of it taken before the first of it is written: a getter deep in one
    /// value can change the container that the value stands in.
    BCHeldEntry *held;
    int held_count;
    int held_size;
} BCWriterState;

/// Takes over both references.
static int bc_hold(BCWriterState *s, JSAtom atom, JSValue value)
{
    if (js_resize_array(s->ctx, (void **)&s->held, sizeof(s->held[0]), &s->held_size, s->held_count + 1)) {
        JS_FreeAtom(s->ctx, atom);
        JS_FreeValue(s->ctx, value);
        return -1;
    }
    s->held[s->held_count].atom = atom;
    s->held[s->held_count++].value = value;
    return 0;
}

static void bc_drop_held(BCWriterState *s, int base)
{
    while (s->held_count > base) {
        BCHeldEntry *entry = &s->held[--s->held_count];
        JS_FreeAtom(s->ctx, entry->atom);
        JS_FreeValue(s->ctx, entry->value);
    }
}

#ifdef ENABLE_DUMPS // JS_DUMP_READ_OBJECT
static const char * const bc_tag_str[] = {
    "invalid",
    "null",
    "undefined",
    "false",
    "true",
    "int32",
    "float64",
    "string",
    "object",
    "array",
    "BigInt",
    "template",
    "function",
    "module",
    "TypedArray",
    "ArrayBuffer",
    "SharedArrayBuffer",
    "RegExp",
    "Date",
    "ObjectValue",
    "ObjectReference",
    "Map",
    "Set",
    "Symbol",
    "BlockCounter",
    "HostObject",
};

static const char *bc_tag_name(uint8_t tag)
{
    if (tag >= countof(bc_tag_str))
        return "<bad tag>";
    return bc_tag_str[tag];
}
#endif

static void bc_put_u8(BCWriterState *s, uint8_t v)
{
    dbuf_putc(&s->dbuf, v);
}

static void bc_put_u16(BCWriterState *s, uint16_t v)
{
    dbuf_put_u16(&s->dbuf, v);
}

static __maybe_unused void bc_put_u32(BCWriterState *s, uint32_t v)
{
    dbuf_put_u32(&s->dbuf, v);
}

static void bc_put_u64(BCWriterState *s, uint64_t v)
{
    dbuf_put(&s->dbuf, (uint8_t *)&v, sizeof(v));
}

static void bc_put_leb128(BCWriterState *s, uint32_t v)
{
    dbuf_put_leb128(&s->dbuf, v);
}

static void bc_put_sleb128(BCWriterState *s, int32_t v)
{
    dbuf_put_sleb128(&s->dbuf, v);
}

static void bc_set_flags(uint32_t *pflags, int *pidx, uint32_t val, int n)
{
    *pflags = *pflags | (val << *pidx);
    *pidx += n;
}

static int bc_atom_to_idx(BCWriterState *s, uint32_t *pres, JSAtom atom)
{
    uint32_t v;

    if (atom < s->first_atom || __JS_AtomIsTaggedInt(atom)) {
        *pres = atom;
        return 0;
    }
    atom -= s->first_atom;
    if (atom < s->atom_to_idx_size && s->atom_to_idx[atom] != 0) {
        *pres = s->atom_to_idx[atom];
        return 0;
    }
    if (atom >= s->atom_to_idx_size) {
        int old_size, i;
        old_size = s->atom_to_idx_size;
        if (js_resize_array(s->ctx, (void **)&s->atom_to_idx,
                            sizeof(s->atom_to_idx[0]), &s->atom_to_idx_size,
                            atom + 1))
            return -1;
        /* XXX: could add a specific js_resize_array() function to do it */
        for(i = old_size; i < s->atom_to_idx_size; i++)
            s->atom_to_idx[i] = 0;
    }
    if (js_resize_array(s->ctx, (void **)&s->idx_to_atom,
                        sizeof(s->idx_to_atom[0]),
                        &s->idx_to_atom_size, s->idx_to_atom_count + 1))
        goto fail;

    v = s->idx_to_atom_count++;
    s->idx_to_atom[v] = JS_DupAtom(s->ctx, atom + s->first_atom);
    v += s->first_atom;
    s->atom_to_idx[atom] = v;
    *pres = v;
    return 0;
 fail:
    *pres = 0;
    return -1;
}

static int bc_put_atom(BCWriterState *s, JSAtom atom)
{
    uint32_t v;

    if (__JS_AtomIsTaggedInt(atom)) {
        v = (__JS_AtomToUInt32(atom) << 1) | 1;
    } else {
        if (bc_atom_to_idx(s, &v, atom)) {
            dbuf_set_error(&s->dbuf);
            return -1;
        }
        v <<= 1;
    }
    bc_put_leb128(s, v);
    return 0;
}

static uint32_t bc_csum(const uint8_t *p, size_t n)
{
    uint32_t a, b, c, h;
    size_t i;

    h = 0;
    for (i = 0; i+4 < n; i += 4) {
        h += get_u32(p+i);
        h *= 0x9e370001;
    }
    a = b = c = 0;
    switch (n-i) {
    case 3:
        c = (uint32_t)p[i+2];
    case 2:
        b = (uint32_t)p[i+1];
    case 1:
        a = (uint32_t)p[i+0];
    case 0:
        break;
    }
    h += a | b<<8 | c<<16;
    h *= 0x9e370001;
    return h;
}

static int JS_WriteFunctionBytecode(BCWriterState *s,
                                    const JSFunctionBytecode *b)
{
    int pos, len, bc_len, op;
    JSAtom atom;
    uint8_t *bc_buf;
    uint32_t val;

    bc_len = b->byte_code_len;
    bc_buf = js_malloc(s->ctx, bc_len);
    if (!bc_buf)
        return -1;
    memcpy(bc_buf, b->byte_code_buf, bc_len);

    pos = 0;
    while (pos < bc_len) {
        op = bc_buf[pos];
        len = short_opcode_info(op).size;
        switch(short_opcode_info(op).fmt) {
        case OP_FMT_atom:
        case OP_FMT_atom_u8:
        case OP_FMT_atom_u16:
        case OP_FMT_atom_label_u8:
        case OP_FMT_atom_label_u16:
            atom = get_u32(bc_buf + pos + 1);
            if (bc_atom_to_idx(s, &val, atom))
                goto fail;
            put_u32(bc_buf + pos + 1, val);
            break;
        default:
            break;
        }
        pos += len;
    }

    dbuf_put(&s->dbuf, bc_buf, bc_len);

    js_free(s->ctx, bc_buf);
    return 0;
 fail:
    js_free(s->ctx, bc_buf);
    return -1;
}

static void JS_WriteString(BCWriterState *s, JSString *p)
{
    int i;
    bc_put_leb128(s, ((uint32_t)js_text_length(p) << 1) | js_text_is_wide(p));
    if (js_text_is_wide(p)) {
        for(i = 0; i < js_text_length(p); i++)
            bc_put_u16(s, str16(p)[i]);
    } else {
        dbuf_put(&s->dbuf, str8(p), js_text_length(p));
    }
}

static int JS_WriteBigInt(BCWriterState *s, JSValueConst obj)
{
    JSBigIntBuf buf;
    JSBigInt *p;
    uint32_t len, i, count;
    js_limb_t *limbs;
#ifdef LOKMA_CORE
    js_limb_t local[8];
#endif
    js_limb_t v, b;
    int shift;

    bc_put_u8(s, BC_TAG_BIG_INT);

    if (JS_VALUE_GET_TAG(obj) == JS_TAG_SHORT_BIG_INT)
        p = js_bigint_set_short(&buf, obj);
    else
        p = JS_VALUE_GET_PTR(obj);
#ifdef LOKMA_CORE
    count = js_bigint_limb_count(p);
    limbs = count <= countof(local) ? local : js_malloc(s->ctx, count * sizeof(*limbs));
    if (!limbs)
        return -1;
    js_bigint_write_limbs(p, limbs, count);
#else
    count = p->len;
    limbs = p->tab;
#endif
    if (count == 1 && limbs[0] == 0) {
        /* zero case */
        len = 0;
    } else {
        /* compute the length of the two's complement representation
           in bytes */
        len = count * (JS_LIMB_BITS / 8);
        v = limbs[count - 1];
        shift = JS_LIMB_BITS - 8;
        while (shift > 0) {
            b = (v >> shift) & 0xff;
            if (b != 0x00 && b != 0xff)
                break;
            if ((b & 1) != ((v >> (shift - 1)) & 1))
                break;
            shift -= 8;
            len--;
        }
    }
    bc_put_leb128(s, len);
    if (len > 0) {
        for(i = 0; i < (len / (JS_LIMB_BITS / 8)); i++) {
            bc_put_u32(s, limbs[i]);
        }
        for(i = 0; i < len % (JS_LIMB_BITS / 8); i++) {
            bc_put_u8(s, (limbs[count - 1] >> (i * 8)) & 0xff);
        }
    }
#ifdef LOKMA_CORE
    if (limbs != local)
        js_free(s->ctx, limbs);
#endif
    return 0;
}

static int JS_WriteObjectRec(BCWriterState *s, JSValueConst obj);

static no_inline int js_count_units(const char *p, const char *end)
{
    int count = 0;

    for (; p < end; p++)
        count += ((uint8_t)*p & 0xC0) != 0x80 ? 1 + ((uint8_t)*p >= 0xF0) : 0;
    return count;
}

/// The length of the function and how far it starts behind the function that was written before it, in UTF-16 units of the text.
static no_inline void js_write_source_place(BCWriterState *s, const JSFunctionBytecode *b)
{
    int distance;

    if (!s->text) {
        s->text = b->text;
        s->place = b->text->buf;
    }
    assert(b->text == s->text);
    distance = js_count_units(s->place, b->source) - js_count_units(b->source, s->place);
    s->place = b->source;
    dbuf_put_leb128(&s->dbuf, js_count_units(b->source, b->source + b->source_len) + 2);
    dbuf_put_sleb128(&s->dbuf, distance);
}

/// A function says whether its text is the one that was written last. For those among the constants of `b` that is the text of `b`, so that they can be
/// read without what stands in front of them.
static void js_writer_goes_into(BCWriterState *s, const JSFunctionBytecode *b)
{
    if (!s->gives_places)
        s->text = b->has_place ? NULL : b->text;
}

static no_inline __attribute__((minsize)) int JS_WriteFunctionTag(BCWriterState *s, JSValueConst obj)
{
    JSFunctionBytecode *b = JS_VALUE_GET_PTR(obj);
    uint32_t flags;
    int idx, i;
    size_t body = 0;

    if (js_is_unread(b) && js_read_body(b))
        return -1;

    bc_put_u8(s, BC_TAG_FUNCTION_BYTECODE);
    flags = idx = 0;
    bc_set_flags(&flags, &idx, b->has_prototype, 1);
    bc_set_flags(&flags, &idx, b->has_simple_parameter_list, 1);
    bc_set_flags(&flags, &idx, b->is_derived_class_constructor, 1);
    bc_set_flags(&flags, &idx, b->need_home_object, 1);
    bc_set_flags(&flags, &idx, b->func_kind, 2);
    bc_set_flags(&flags, &idx, b->new_target_allowed, 1);
    bc_set_flags(&flags, &idx, b->super_call_allowed, 1);
    bc_set_flags(&flags, &idx, b->super_allowed, 1);
    bc_set_flags(&flags, &idx, b->arguments_allowed, 1);
    bc_set_flags(&flags, &idx, b->backtrace_barrier, 1);
    bc_set_flags(&flags, &idx, s->allow_debug, 1);
    bc_set_flags(&flags, &idx, s->gives_sizes, 1);
    assert(idx <= 16);
    bc_put_u16(s, flags);
    bc_put_u8(s, b->is_strict_mode);
    bc_put_atom(s, b->func_name);

    bc_put_leb128(s, b->arg_count);
    bc_put_leb128(s, b->var_count);
    bc_put_leb128(s, b->defined_arg_count);
    bc_put_leb128(s, b->stack_size);
    bc_put_leb128(s, b->var_ref_count);
    bc_put_leb128(s, b->closure_var_count);
    if (s->allow_debug) {
        bc_put_atom(s, b->filename);
        bc_put_leb128(s, b->line_num);
        bc_put_leb128(s, b->col_num);
        uint32_t tables = js_pc2line_len(b);
        bc_put_leb128(s, js_pc2line_len(b));
        if (s->gives_places && b->source) {
            js_write_source_place(s, b);
        } else if (s->allow_source && b->text && !b->has_place) {
            bc_put_leb128(s, b->text == s->text ? 1 : 2);
            if (b->text != s->text) {
                s->text = b->text;
                bc_put_leb128(s, b->text->len);
                dbuf_put(&s->dbuf, b->text->buf, b->text->len + 1);
            }
            bc_put_leb128(s, b->source_len);
            if (b->source_len)
                bc_put_leb128(s, b->source - b->text->buf);
            bc_put_leb128(s, b->ranges_len);
            tables += b->ranges_len;
        } else {
            bc_put_leb128(s, 0);
        }
        dbuf_put(&s->dbuf, b->pc2line_buf, tables);
    }
    if (s->gives_sizes) {
        bc_put_u32(s, 0);
        body = s->dbuf.size;
    }

    bc_put_leb128(s, b->cpool_count);
    bc_put_leb128(s, b->byte_code_len);
    /* XXX: this field is redundant */
    bc_put_leb128(s, b->vardefs ? b->arg_count + b->var_count : 0);
    for(i = 0; i < b->closure_var_count; i++) {
        JSClosureVar *cv = &b->closure_var[i];
        bc_put_atom(s, cv->var_name);
        bc_put_leb128(s, cv->var_idx);
        flags = idx = 0;
        bc_set_flags(&flags, &idx, cv->closure_type, 3);
        bc_set_flags(&flags, &idx, cv->is_const, 1);
        bc_set_flags(&flags, &idx, cv->is_lexical, 1);
        bc_set_flags(&flags, &idx, cv->var_kind, 4);
        assert(idx <= 16);
        bc_put_leb128(s, flags);
    }

    if (b->vardefs) {
        for(i = 0; i < b->arg_count + b->var_count; i++) {
            JSVarDef *vd = &b->vardefs[i];
            bc_put_atom(s, vd->var_name);
            bc_put_leb128(s, vd->scope_level);
            bc_put_leb128(s, vd->scope_next + 1);
            flags = idx = 0;
            bc_set_flags(&flags, &idx, vd->var_kind, 4);
            bc_set_flags(&flags, &idx, vd->is_const, 1);
            bc_set_flags(&flags, &idx, vd->is_lexical, 1);
            bc_set_flags(&flags, &idx, vd->is_captured, 1);
            assert(idx <= 8);
            bc_put_u8(s, flags);
            if (vd->is_captured)
                bc_put_leb128(s, vd->var_ref_idx);
        }
    }

    // write constant pool before code so code can be disassembled
    // on the fly at read time
    js_writer_goes_into(s, b);
    for(i = 0; i < b->cpool_count; i++) {
        if (JS_WriteObjectRec(s, b->cpool[i]))
            goto fail;
        js_writer_goes_into(s, b);
    }

    if (JS_WriteFunctionBytecode(s, b))
        goto fail;

    if (body && !dbuf_error(&s->dbuf))
        put_u32(s->dbuf.buf + body - 4, s->dbuf.size - body);
    return 0;
 fail:
    return -1;
}

static int JS_WriteModule(BCWriterState *s, JSValueConst obj)
{
    JSModuleDef *m = JS_VALUE_GET_PTR(obj);
    int i;

    bc_put_u8(s, BC_TAG_MODULE);
    bc_put_atom(s, m->module_name);

    bc_put_leb128(s, m->req_module_entries_count);
    for(i = 0; i < m->req_module_entries_count; i++) {
        JSReqModuleEntry *rme = &m->req_module_entries[i];
        bc_put_atom(s, rme->module_name);
        bc_put_u8(s, rme->phase);
    }

    bc_put_leb128(s, m->export_entries_count);
    for(i = 0; i < m->export_entries_count; i++) {
        JSExportEntry *me = &m->export_entries[i];
        bc_put_u8(s, me->export_type);
        if (me->export_type == JS_EXPORT_TYPE_LOCAL) {
            if (me->u.local.var_idx < 0) {
                JS_ThrowTypeError(s->ctx, "cannot serialize a synthetic module binding");
                return -1;
            }
            bc_put_leb128(s, me->u.local.var_idx);
        } else {
            bc_put_leb128(s, me->u.req_module_idx);
            bc_put_atom(s, me->local_name);
        }
        bc_put_atom(s, me->export_name);
    }

    bc_put_leb128(s, m->star_export_entries_count);
    for(i = 0; i < m->star_export_entries_count; i++) {
        JSStarExportEntry *se = &m->star_export_entries[i];
        bc_put_leb128(s, se->req_module_idx);
    }

    bc_put_leb128(s, m->import_entries_count);
    for(i = 0; i < m->import_entries_count; i++) {
        JSImportEntry *mi = &m->import_entries[i];
        bc_put_leb128(s, mi->var_idx);
        bc_put_atom(s, mi->import_name);
        bc_put_leb128(s, mi->req_module_idx);
    }

    bc_put_u8(s, m->has_tla);
    return JS_WriteObjectRec(s, WriteBarrier_get(&m->func_obj));
}

static int JS_WriteArray(BCWriterState *s, JSValueConst obj)
{
    JSObject *p = JS_VALUE_GET_OBJ(obj);
    uint32_t i, len;
    JSValue val;
    int ret;
    bool is_template;

    if (s->allow_bytecode && !js_is_extensible(p)) {
        /* not extensible array: we consider it is a
           template when we are saving bytecode */
        bc_put_u8(s, BC_TAG_TEMPLATE_OBJECT);
        is_template = true;
    } else {
        bc_put_u8(s, BC_TAG_ARRAY);
        is_template = false;
    }
    if (js_get_length32(s->ctx, &len, obj))
        goto fail1;
    bc_put_leb128(s, len);
    for(i = 0; i < len; i++) {
        val = JS_GetPropertyUint32(s->ctx, obj, i);
        if (JS_IsException(val))
            goto fail1;
        ret = JS_WriteObjectRec(s, val);
        JS_FreeValue(s->ctx, val);
        if (ret)
            goto fail1;
    }
    if (is_template) {
        val = JS_GetProperty(s->ctx, obj, JS_ATOM_raw);
        if (JS_IsException(val))
            goto fail1;
        ret = JS_WriteObjectRec(s, val);
        JS_FreeValue(s->ctx, val);
        if (ret)
            goto fail1;
    }
    return 0;
 fail1:
    return -1;
}

static int JS_WriteObjectTag(BCWriterState *s, JSValueConst obj)
{
    JSObject *p = JS_VALUE_GET_OBJ(obj);
    JSPlace place;
    JSAtom name;
    uint32_t cursor = 0;
    int base = s->held_count, end, i;

    bc_put_u8(s, BC_TAG_OBJECT);
    while (js_next_own(p, &cursor, &name, &place)) {
        if (!(place.attributes & JS_PROP_ENUMERABLE))
            continue;
        if (place.attributes & JS_PROP_TMASK) {
            JS_ThrowTypeError(s->ctx, "only value properties are supported");
            return -1;
        }
        if (bc_hold(s, JS_DupAtom(s->ctx, name), js_dup(js_place_get(p, place))))
            return -1;
    }
    end = s->held_count;
    bc_put_leb128(s, end - base);
    for(i = base; i < end; i++) {
        bc_put_atom(s, s->held[i].atom);
        if (JS_WriteObjectRec(s, s->held[i].value))
            return -1;
    }
    bc_drop_held(s, base);
    return 0;
}

static int JS_WriteTypedArray(BCWriterState *s, JSValueConst obj)
{
    JSObject *p = JS_VALUE_GET_OBJ(obj);
    JSTypedArray *ta = js_fields(p, typed_array);

    bc_put_u8(s, BC_TAG_TYPED_ARRAY);
    bc_put_u8(s, js_class_of(p) - JS_CLASS_UINT8C_ARRAY);
    bc_put_leb128(s, js_elements_length(p));
    bc_put_leb128(s, ta->offset);
    if (JS_WriteObjectRec(s, JS_MKPTR(JS_TAG_OBJECT, ta->buffer)))
        return -1;
    return 0;
}

static int JS_WriteArrayBuffer(BCWriterState *s, JSValueConst obj)
{
    JSObject *p = JS_VALUE_GET_OBJ(obj);
    JSArrayBuffer *abuf = js_fields(p, array_buffer);
    if (abuf->detached) {
        JS_ThrowTypeErrorDetachedArrayBuffer(s->ctx);
        return -1;
    }
    bc_put_u8(s, BC_TAG_ARRAY_BUFFER);
    bc_put_leb128(s, abuf->byte_length);
    bc_put_leb128(s, abuf->max_byte_length);
    dbuf_put(&s->dbuf, abuf->data, abuf->byte_length);
    return 0;
}

static int JS_WriteSharedArrayBuffer(BCWriterState *s, JSValueConst obj)
{
    JSObject *p = JS_VALUE_GET_OBJ(obj);
    JSArrayBuffer *abuf = js_fields(p, array_buffer);
    assert(!abuf->detached); /* SharedArrayBuffer are never detached */
    bc_put_u8(s, BC_TAG_SHARED_ARRAY_BUFFER);
    bc_put_leb128(s, abuf->byte_length);
    bc_put_leb128(s, abuf->max_byte_length);
    bc_put_u64(s, (uintptr_t)abuf->data);
    if (js_resize_array(s->ctx, (void **)&s->sab_tab, sizeof(s->sab_tab[0]),
                        &s->sab_tab_size, s->sab_tab_len + 1))
        return -1;
    /* keep the SAB pointer so that the user can clone it or free it */
    s->sab_tab[s->sab_tab_len++] = abuf->data;
    return 0;
}

static int JS_WriteRegExp(BCWriterState *s, JSRegExp regexp)
{
    JSString *bc = regexp.bytecode;
    assert(!js_text_is_wide(bc));
    JS_WriteString(s, regexp.pattern);
    JS_WriteString(s, bc);
    return 0;
}

static int JS_WriteMap(BCWriterState *s, struct JSMapState *map_state);
static int JS_WriteSet(BCWriterState *s, struct JSMapState *map_state);

void JS_SetHostObjects(JSRuntime *rt, const JSHostObjects *hooks)
{
    rt->host_objects = hooks ? *hooks : (JSHostObjects){ 0 };
}

static int JS_WriteHostObject(BCWriterState *s, JSValueConst obj)
{
    JSRuntime *rt = s->ctx->rt;
    uint8_t *bytes = NULL;
    size_t size = 0;

    if (rt->host_objects.write(s->ctx, obj, &bytes, &size, rt->host_objects.opaque) < 0)
        return -1;
    if (size > INT32_MAX) {
        js_free(s->ctx, bytes);
        JS_ThrowRangeError(s->ctx, "the data of a host object is too large");
        return -1;
    }
    bc_put_u8(s, BC_TAG_HOST_OBJECT);
    bc_put_leb128(s, size);
    dbuf_put(&s->dbuf, bytes, size);
    js_free(s->ctx, bytes);
    return 0;
}

/// The host is asked while the values of a script are written or read, also for each hole of a list. A program is written and read whole: a context
/// that is being made reads parts of itself.
static int JS_WriteObjectRec(BCWriterState *s, JSValueConst obj)
{
    uint32_t tag;

    if (js_check_stack_overflow(s->ctx->rt, 0)) {
        JS_ThrowStackOverflow(s->ctx);
        return -1;
    }

    if (!s->allow_bytecode && js_poll_interrupts(s->ctx))
        return -1;

    tag = JS_VALUE_GET_NORM_TAG(obj);
    switch(tag) {
    case JS_TAG_NULL:
        bc_put_u8(s, BC_TAG_NULL);
        break;
    case JS_TAG_UNDEFINED:
        bc_put_u8(s, BC_TAG_UNDEFINED);
        break;
    case JS_TAG_BOOL:
        bc_put_u8(s, BC_TAG_BOOL_FALSE + JS_VALUE_GET_INT_LIKE(obj));
        break;
    case JS_TAG_INT:
        bc_put_u8(s, BC_TAG_INT32);
        bc_put_sleb128(s, JS_VALUE_GET_INT(obj));
        break;
    case JS_TAG_FLOAT64:
        {
            JSFloat64Union u;
            bc_put_u8(s, BC_TAG_FLOAT64);
            u.d = JS_VALUE_GET_FLOAT64(obj);
            bc_put_u64(s, u.u64);
        }
        break;
    case JS_TAG_STRING:
        {
            JSString *p = JS_VALUE_GET_STRING(obj);
            bc_put_u8(s, BC_TAG_STRING);
            JS_WriteString(s, p);
        }
        break;
    case JS_TAG_STRING_ROPE:
        {
            JSValue str;
            int ret;
            str = JS_ToString(s->ctx, obj);
            if (JS_IsException(str))
                goto fail;
            ret = JS_WriteObjectRec(s, str);
            JS_FreeValue(s->ctx, str);
            if (ret)
                goto fail;
        }
        break;
    case JS_TAG_FUNCTION_BYTECODE:
        if (!s->allow_bytecode)
            goto invalid_tag;
        if (JS_WriteFunctionTag(s, obj))
            goto fail;
        break;
    case JS_TAG_MODULE:
        if (!s->allow_bytecode)
            goto invalid_tag;
        if (JS_WriteModule(s, obj))
            goto fail;
        break;
    case JS_TAG_OBJECT:
        {
            JSObject *p = JS_VALUE_GET_OBJ(obj);
            int ret, class_id = js_class_of(p);
            if (!s->allow_sab && class_id == JS_CLASS_SHARED_ARRAY_BUFFER)
                goto invalid_tag;
            if (s->allow_reference) {
                int idx = js_object_list_find(s->ctx, &s->object_list, p);
                if (idx >= 0) {
                    bc_put_u8(s, BC_TAG_OBJECT_REFERENCE);
                    bc_put_leb128(s, idx);
                    break;
                }
                if (js_object_list_add(s->ctx, &s->object_list, p))
                    goto fail;
                js_dup(obj);
            } else {
                JSSeenResult seen = js_seen_add(&s->seen, p);
                if (seen != JS_SEEN_ADDED) {
                    if (seen == JS_SEEN_DUPLICATE)
                        JS_ThrowTypeError(s->ctx, "circular reference");
                    goto fail;
                }
            }
            switch(class_id) {
            case JS_CLASS_ARRAY:
                ret = JS_WriteArray(s, obj);
                break;
            case JS_CLASS_OBJECT:
                ret = JS_WriteObjectTag(s, obj);
                break;
            case JS_CLASS_ARRAY_BUFFER:
                ret = JS_WriteArrayBuffer(s, obj);
                break;
            case JS_CLASS_SHARED_ARRAY_BUFFER:
                ret = JS_WriteSharedArrayBuffer(s, obj);
                break;
            case JS_CLASS_REGEXP:
                bc_put_u8(s, BC_TAG_REGEXP);
                ret = JS_WriteRegExp(s, js_fields(p, regexp));
                break;
            case JS_CLASS_DATE:
                bc_put_u8(s, BC_TAG_DATE);
                ret = JS_WriteObjectRec(s, WriteBarrier_get(&js_fields(p, object_data)));
                break;
            case JS_CLASS_NUMBER:
            case JS_CLASS_STRING:
            case JS_CLASS_BOOLEAN:
            case JS_CLASS_BIG_INT:
                bc_put_u8(s, BC_TAG_OBJECT_VALUE);
                ret = JS_WriteObjectRec(s, WriteBarrier_get(&js_fields(p, object_data)));
                break;
            case JS_CLASS_MAP:
                bc_put_u8(s, BC_TAG_MAP);
                ret = JS_WriteMap(s, js_fields(p, map_state));
                break;
            case JS_CLASS_SET:
                bc_put_u8(s, BC_TAG_SET);
                ret = JS_WriteSet(s, js_fields(p, map_state));
                break;
            default:
                if (js_class_of(p) == JS_CLASS_C_FUNCTION && js_fields(p, cfunc).c_function.generic_magic == js_run_counted_block) {
                    bc_put_u8(s, BC_TAG_BLOCK_COUNTER);
                    bc_put_leb128(s, js_fields(p, cfunc).magic);
                    ret = 0;
                } else if (is_typed_array(js_class_of(p))) {
                    ret = JS_WriteTypedArray(s, obj);
                } else if (!s->allow_bytecode && s->ctx->rt->host_objects.write) {
                    ret = JS_WriteHostObject(s, obj);
                } else {
                    JS_ThrowTypeError(s->ctx, "unsupported object class");
                    ret = -1;
                }
                break;
            }
            if (!s->allow_reference)
                js_seen_remove(&s->seen, p);
            if (ret)
                goto fail;
        }
        break;
    case JS_TAG_SHORT_BIG_INT:
    case JS_TAG_BIG_INT:
        if (JS_WriteBigInt(s, obj))
            goto fail;
        break;
    case JS_TAG_SYMBOL:
        {
            JSAtomStruct *p = JS_VALUE_GET_PTR(obj);
            if (js_text_kind(p) != JS_ATOM_TYPE_GLOBAL_SYMBOL && js_text_kind(p) != JS_ATOM_TYPE_SYMBOL) {
                JS_ThrowTypeError(s->ctx, "unsupported symbol type");
                goto fail;
            }
            JSAtom atom = js_get_atom_index(s->ctx->rt, p);
            bc_put_u8(s, BC_TAG_SYMBOL);
            bc_put_atom(s, atom);
        }
        break;
    default:
    invalid_tag:
        JS_ThrowInternalError(s->ctx, "unsupported tag (%d)", tag);
        goto fail;
    }
    return 0;

 fail:
    return -1;
}

/* create the atom table */
static int JS_WriteObjectAtoms(BCWriterState *s)
{
    JSRuntime *rt = s->ctx->rt;
    DynBuf dbuf1;
    int i, atoms_size;

    dbuf1 = s->dbuf;
    js_dbuf_init(s->ctx, &s->dbuf);
    bc_put_u8(s, BC_VERSION);
    bc_put_u32(s, 0); // checksum, filled in after serialization

    bc_put_leb128(s, s->idx_to_atom_count);
    for(i = 0; i < s->idx_to_atom_count; i++) {
        JSAtom atom = s->idx_to_atom[i];
        if (__JS_AtomIsConst(atom)) {
            if (atom < 64) {
                bc_put_u8(s, 0x80 | atom);
            } else {
                bc_put_u8(s, 0xC0 | (atom & 0x3F));
                bc_put_leb128(s, atom >> 6);
            }
        } else {
            JSAtomStruct *p = js_atom_string(rt, atom);
            uint8_t type = js_text_kind(p);
            assert(type != JS_ATOM_TYPE_PRIVATE);
            bc_put_u8(s, type);
            JS_WriteString(s, p);
        }
    }
    if (dbuf_error(&dbuf1) || dbuf_error(&s->dbuf))
        goto fail;

    /* move the atoms at the start */
    /* XXX: could just append dbuf1 data, but it uses more memory if
       dbuf1 is larger than dbuf */
    atoms_size = s->dbuf.size;
    if (dbuf_claim(&dbuf1, atoms_size))
        goto fail;
    memmove(dbuf1.buf + atoms_size, dbuf1.buf, dbuf1.size);
    memcpy(dbuf1.buf, s->dbuf.buf, atoms_size);
    dbuf1.size += atoms_size;
    dbuf_free(&s->dbuf);
    s->dbuf = dbuf1;
    return 0;
 fail:
    dbuf_free(&dbuf1);
    JS_ThrowOutOfMemory(s->ctx);
    return -1;
}

static void bc_writer_free(BCWriterState *s)
{
    int i;

    js_seen_end(&s->seen);
    bc_drop_held(s, 0);
    js_free(s->ctx, s->held);
    for(i = 0; i < s->object_list.object_count; i++)
        JS_FreeValue(s->ctx, JS_MKPTR(JS_TAG_OBJECT, s->object_list.object_tab[i].obj));
    js_object_list_end(s->ctx, &s->object_list);
    for(i = 0; i < s->idx_to_atom_count; i++)
        JS_FreeAtom(s->ctx, s->idx_to_atom[i]);
    js_free(s->ctx, s->atom_to_idx);
    js_free(s->ctx, s->idx_to_atom);
}

uint8_t *JS_WriteObject2(JSContext *ctx, size_t *psize, JSValueConst obj,
                         int flags, JSSABTab *psab_tab)
{
    BCWriterState ss, *s = &ss;
    uint32_t h;
    DynBuf *d;

    memset(s, 0, sizeof(*s));
    s->ctx = ctx;
    s->allow_bytecode = ((flags & JS_WRITE_OBJ_BYTECODE) != 0);
    s->allow_sab = ((flags & JS_WRITE_OBJ_SAB) != 0);
    s->allow_reference = ((flags & JS_WRITE_OBJ_REFERENCE) != 0);
    s->allow_source = ((flags & JS_WRITE_OBJ_STRIP_SOURCE) == 0);
    s->allow_debug = ((flags & JS_WRITE_OBJ_STRIP_DEBUG) == 0);
    s->gives_places = ((flags & JS_WRITE_OBJ_SOURCE_PLACES) != 0);
    s->gives_sizes = ((flags & JS_WRITE_OBJ_IMAGE) != 0);
    /* XXX: could use a different version when bytecode is included */
    if (s->allow_bytecode)
        s->first_atom = JS_ATOM_END;
    else
        s->first_atom = 1;
    js_dbuf_init(ctx, &s->dbuf);
    js_object_list_init(&s->object_list);
#ifdef LOKMA_CORE
    js_seen_begin(&s->seen);
#else
    js_seen_begin(ctx, &s->seen);
#endif

    if (JS_WriteObjectRec(s, obj))
        goto fail;
    if (JS_WriteObjectAtoms(s))
        goto fail;
    bc_writer_free(s);
    *psize = s->dbuf.size;
    if (psab_tab) {
        psab_tab->tab = s->sab_tab;
        psab_tab->len = s->sab_tab_len;
    } else {
        js_free(ctx, s->sab_tab);
    }
    // don't include version and checksum fields in checksum
    d = &s->dbuf;
    h = bc_csum(&d->buf[5], d->size - 5);
    put_u32(&d->buf[1], h);
    return d->buf;
 fail:
    bc_writer_free(s);
    js_free(ctx, s->sab_tab);
    dbuf_free(&s->dbuf);
    *psize = 0;
    if (psab_tab) {
        psab_tab->tab = NULL;
        psab_tab->len = 0;
    }
    return NULL;
}

uint8_t *JS_WriteObject(JSContext *ctx, size_t *psize, JSValueConst obj,
                        int flags)
{
    return JS_WriteObject2(ctx, psize, obj, flags, NULL);
}

typedef struct BCReaderState {
    JSContext *ctx;
    const uint8_t *buf_start, *ptr, *buf_end;
    uint32_t first_atom;
    uint32_t idx_to_atom_count;
    JSAtom *idx_to_atom;
    int error_state;
    bool allow_sab;
    bool allow_bytecode;
    bool allow_reference;
    bool is_rom_data;
    bool is_builtin;
    bool is_inside; /// Reads the constants of a function.
    const JSCodeImage *image;
    JSSourceText *text;
    JSString *program;
    uint32_t source_pos;
    /* object references */
    JSObject **objects;
    int objects_count;
    int objects_size;
    /* SAB references */
    uint8_t **sab_tab;
    int sab_tab_len;
    int sab_tab_size;
    /* used for JS_DUMP_READ_OBJECT */
    const uint8_t *ptr_last;
    int level;
} BCReaderState;

#ifdef ENABLE_DUMPS // JS_DUMP_READ_OBJECT
static void JS_PRINTF_FORMAT_ATTR(2, 3) bc_read_trace(BCReaderState *s, JS_PRINTF_FORMAT const char *fmt, ...) {
    va_list ap;
    int i, n, n0;

    if (!check_dump_flag(s->ctx->rt, JS_DUMP_READ_OBJECT))
        return;

    if (!s->ptr_last)
        s->ptr_last = s->buf_start;

    n = n0 = 0;
    if (s->ptr > s->ptr_last || s->ptr == s->buf_start) {
        n0 = printf("%04x: ", (int)(s->ptr_last - s->buf_start));
        n += n0;
    }
    for (i = 0; s->ptr_last < s->ptr; i++) {
        if ((i & 7) == 0 && i > 0) {
            printf("\n%*s", n0, "");
            n = n0;
        }
        n += printf(" %02x", *s->ptr_last++);
    }
    if (*fmt == '}')
        s->level--;
    if (n < 32 + s->level * 2) {
        printf("%*s", 32 + s->level * 2 - n, "");
    }
    va_start(ap, fmt);
    vfprintf(stdout, fmt, ap);
    va_end(ap);
    if (strchr(fmt, '{'))
        s->level++;
}
#else
#define bc_read_trace(...)
#endif

static int bc_read_error_end(BCReaderState *s)
{
    if (!s->error_state) {
        JS_ThrowSyntaxError(s->ctx, "read after the end of the buffer");
    }
    return s->error_state = -1;
}

static int bc_get_u8(BCReaderState *s, uint8_t *pval)
{
    if (unlikely(s->buf_end - s->ptr < 1)) {
        *pval = 0; /* avoid warning */
        return bc_read_error_end(s);
    }
    *pval = *s->ptr++;
    return 0;
}

static int bc_get_u16(BCReaderState *s, uint16_t *pval)
{
    uint16_t v;
    if (unlikely(s->buf_end - s->ptr < 2)) {
        *pval = 0; /* avoid warning */
        return bc_read_error_end(s);
    }
    v = get_u16(s->ptr);
    *pval = v;
    s->ptr += 2;
    return 0;
}

static __maybe_unused int bc_get_u32(BCReaderState *s, uint32_t *pval)
{
    uint32_t v;
    if (unlikely(s->buf_end - s->ptr < 4)) {
        *pval = 0; /* avoid warning */
        return bc_read_error_end(s);
    }
    v = get_u32(s->ptr);
    *pval = v;
    s->ptr += 4;
    return 0;
}

static int bc_get_u64(BCReaderState *s, uint64_t *pval)
{
    uint64_t v;
    if (unlikely(s->buf_end - s->ptr < 8)) {
        *pval = 0; /* avoid warning */
        return bc_read_error_end(s);
    }
    v = get_u64(s->ptr);
    *pval = v;
    s->ptr += 8;
    return 0;
}

static int bc_get_leb128(BCReaderState *s, uint32_t *pval)
{
    int ret;
    ret = get_leb128(pval, s->ptr, s->buf_end);
    if (unlikely(ret < 0))
        return bc_read_error_end(s);
    s->ptr += ret;
    return 0;
}

static int bc_get_sleb128(BCReaderState *s, int32_t *pval)
{
    int ret;
    ret = get_sleb128(pval, s->ptr, s->buf_end);
    if (unlikely(ret < 0))
        return bc_read_error_end(s);
    s->ptr += ret;
    return 0;
}

/* XXX: used to read an `int` with a positive value */
static int bc_get_leb128_int(BCReaderState *s, int *pval)
{
    return bc_get_leb128(s, (uint32_t *)pval);
}

static int bc_get_leb128_u16(BCReaderState *s, uint16_t *pval)
{
    uint32_t val;
    if (bc_get_leb128(s, &val)) {
        *pval = 0;
        return -1;
    }
    *pval = val;
    return 0;
}

static int bc_get_buf(BCReaderState *s, void *buf, uint32_t buf_len)
{
    if (buf_len != 0) {
        if (unlikely(!buf || s->buf_end - s->ptr < buf_len))
            return bc_read_error_end(s);
        memcpy(buf, s->ptr, buf_len);
        s->ptr += buf_len;
    }
    return 0;
}

static int JS_ReadObjectAtom(BCReaderState *s, JSAtom *patom);

/// A name of an image, which most often the runtime has already.
static no_inline __attribute__((minsize)) int js_read_image_name(BCReaderState *s, JSAtom *patom, uint32_t idx)
{
    const uint8_t *back = s->ptr, *at = s->image->bytes + s->image->names[idx];
    uint32_t len;
    int ret = 0;

    s->ptr = at + 1;
    *patom = JS_ATOM_NULL;
    if (*at == JS_ATOM_TYPE_STRING && (len = js_next_number(&s->ptr), !(len & 1)))
        *patom = __JS_FindAtom(s->ctx->rt, (const char *)s->ptr, len >> 1, JS_ATOM_TYPE_STRING);
    if (*patom == JS_ATOM_NULL) {
        s->ptr = at;
        ret = JS_ReadObjectAtom(s, patom);
    }
    s->ptr = back;
    return ret;
}

static int bc_idx_to_atom(BCReaderState *s, JSAtom *patom, uint32_t idx)
{
    JSAtom atom;

    if (__JS_AtomIsTaggedInt(idx)) {
        atom = idx;
    } else if (idx < s->first_atom) {
        atom = JS_DupAtom(s->ctx, idx);
    } else {
        idx -= s->first_atom;
        if (idx >= s->idx_to_atom_count) {
            if (s->image && idx < s->image->name_count)
                return js_read_image_name(s, patom, idx);
            JS_ThrowSyntaxError(s->ctx, "invalid atom index (pos=%u)",
                                (unsigned int)(s->ptr - s->buf_start));
            *patom = JS_ATOM_NULL;
            return s->error_state = -1;
        }
        atom = JS_DupAtom(s->ctx, s->idx_to_atom[idx]);
    }
    *patom = atom;
    return 0;
}

static int bc_get_atom(BCReaderState *s, JSAtom *patom)
{
    uint32_t v;
    if (bc_get_leb128(s, &v))
        return -1;
    if (v & 1) {
        *patom = __JS_AtomFromUInt32(v >> 1);
        return 0;
    } else {
        return bc_idx_to_atom(s, patom, v >> 1);
    }
}

static JSString *JS_ReadString(BCReaderState *s)
{
    uint32_t len;
    size_t size;
    bool is_wide_char;
    JSString *p;

    if (bc_get_leb128(s, &len))
        return NULL;
    is_wide_char = len & 1;
    len >>= 1;
    if (len > JS_STRING_LEN_MAX) {
        JS_ThrowInternalError(s->ctx, "string too long");
        return NULL;
    }
    size = (size_t)len << is_wide_char;
    if ((s->buf_end - s->ptr) < size) {
        bc_read_error_end(s);
        return NULL;
    }
    p = js_alloc_string(s->ctx, len, is_wide_char);
    if (!p) {
        s->error_state = -1;
        return NULL;
    }
    memcpy(str8(p), s->ptr, size);
    s->ptr += size;
    if (!is_wide_char)
        str8(p)[size] = '\0'; /* add the trailing zero for 8 bit strings */
#ifdef ENABLE_DUMPS // JS_DUMP_READ_OBJECT
    if (check_dump_flag(s->ctx->rt, JS_DUMP_READ_OBJECT)) {
        bc_read_trace(s, "%s", ""); // hex dump and indentation
        JS_DumpString(s->ctx->rt, p);
        printf("\n");
    }
#endif
    return p;
}

static uint32_t bc_get_flags(uint32_t flags, int *pidx, int n)
{
    uint32_t val;
    /* XXX: this does not work for n == 32 */
    val = (flags >> *pidx) & ((1U << n) - 1);
    *pidx += n;
    return val;
}

static int JS_ReadFunctionBytecode(BCReaderState *s, JSFunctionBytecode *b,
                                   uint8_t *bc_buf, uint32_t bc_len)
{
    int pos, len, op;
    JSAtom atom;
    uint32_t idx;

    if (b->read_only_bytecode) {
        // use the input buffer directly, atoms are not relocated
        if (unlikely(s->buf_end - s->ptr < bc_len))
            return bc_read_error_end(s);
        bc_buf = (uint8_t *)s->ptr;
        s->ptr += bc_len;
    } else {
        if (bc_get_buf(s, bc_buf, bc_len))
            return -1;
    }
    b->byte_code_buf = bc_buf;

    pos = 0;
    while (pos < bc_len) {
        op = bc_buf[pos];
        len = short_opcode_info(op).size;
        switch(short_opcode_info(op).fmt) {
        case OP_FMT_atom:
        case OP_FMT_atom_u8:
        case OP_FMT_atom_u16:
        case OP_FMT_atom_label_u8:
        case OP_FMT_atom_label_u16:
            idx = get_u32(bc_buf + pos + 1);
            if (bc_idx_to_atom(s, &atom, idx)) {
                /* Note: the atoms will be freed up to this position */
                b->byte_code_len = pos;
                return -1;
            }
            // JS_ReadObjectAtoms checked that atoms map onto themselves
            if (b->read_only_bytecode)
                assert(atom == idx);
            else
                put_u32(bc_buf + pos + 1, atom);
            break;
        default:
            break;
        }
#ifdef ENABLE_DUMPS // JS_DUMP_READ_OBJECT
        if (check_dump_flag(s->ctx->rt, JS_DUMP_READ_OBJECT)) {
            const uint8_t *save_ptr = s->ptr;
            s->ptr = s->ptr_last + len;
            s->level -= 4;
            bc_read_trace(s, "%s", "");  // hex dump + indent
            dump_single_byte_code(s->ctx, bc_buf + pos, b,
                                  s->ptr - s->buf_start - len);
            s->level += 4;
            s->ptr = save_ptr;
        }
#endif
        pos += len;
    }
    return 0;
}

static JSValue JS_ReadBigInt(BCReaderState *s)
{
    uint32_t len, i, n, count;
#ifdef LOKMA_CORE
    js_limb_t local[8], *limbs = local;
#else
    js_limb_t *limbs;
#endif
    JSBigInt *p = NULL;
    js_limb_t v;
    uint8_t v8;

    if (bc_get_leb128(s, &len))
        goto fail;
    bc_read_trace(s, "len=%" PRId64 "\n", (int64_t)len);
    if (len == 0) {
        /* zero case */
        bc_read_trace(s, "}\n");
        return __JS_NewShortBigInt(s->ctx, 0);
    }
    if (len > s->buf_end - s->ptr) {
        bc_read_error_end(s);
        goto fail;
    }
    count = (len - 1) / (JS_LIMB_BITS / 8) + 1;
#ifdef LOKMA_CORE
    if (len > JS_BIGINT_MAX_SIZE * sizeof(*limbs) + 1)
        return JS_ThrowRangeError(s->ctx, "BigInt is too large to allocate");
    if (count > countof(local)) {
        limbs = js_malloc(s->ctx, count * sizeof(*limbs));
        if (!limbs)
            return JS_EXCEPTION;
    }
#else
    p = js_bigint_new(s->ctx, count);
    if (!p)
        goto fail;
    limbs = p->tab;
#endif
    for(i = 0; i < len / (JS_LIMB_BITS / 8); i++) {
        if (bc_get_u32(s, &v))
            goto fail;
        limbs[i] = v;
    }
    n = len % (JS_LIMB_BITS / 8);
    if (n != 0) {
        int shift;
        v = 0;
        for(i = 0; i < n; i++) {
            if (bc_get_u8(s, &v8))
                goto fail;
            v |= (js_limb_t)v8 << (i * 8);
        }
        shift = JS_LIMB_BITS - n * 8;
        /* extend the sign */
        if (shift != 0) {
            v = (js_slimb_t)(v << shift) >> shift;
        }
        limbs[count - 1] = v;
    }
    bc_read_trace(s, "}\n");
#ifdef LOKMA_CORE
    p = js_bigint_from_limbs(s->ctx, limbs, count);
 fail:
    if (limbs != local)
        js_free(s->ctx, limbs);
    return p ? JS_CompactBigInt(s->ctx, p) : JS_EXCEPTION;
#else
    return JS_CompactBigInt(s->ctx, p);
 fail:
    js_free(s->ctx, p);
    return JS_EXCEPTION;
#endif
}

static JSValue JS_ReadObjectRec(BCReaderState *s);

static int BC_add_object_ref1(BCReaderState *s, JSObject *p)
{
    if (s->allow_reference) {
        if (js_resize_array(s->ctx, (void *)&s->objects,
                            sizeof(s->objects[0]),
                            &s->objects_size, s->objects_count + 1))
            return -1;
        s->objects[s->objects_count++] = p;
        if (p)
            js_dup(JS_MKPTR(JS_TAG_OBJECT, p));
    }
    return 0;
}

static int BC_add_object_ref(BCReaderState *s, JSValue obj)
{
    return BC_add_object_ref1(s, JS_VALUE_GET_OBJ(obj));
}

static int JS_ReadFunctionSource(BCReaderState *s, JSFunctionBytecode *b)
{
    JSContext *ctx = s->ctx;
    JSSourceText *text;
    int kind, len, offset;
    uint32_t distance;

    if (bc_get_leb128_int(s, &kind))
        return -1;
    if (kind == 0)
        return 0;
    if (kind > 2) {
        len = kind - 2;
        if (bc_get_leb128(s, &distance))
            return -1;
        s->source_pos += (distance >> 1) ^ -(distance & 1);
        if (!s->program)
            return 0;
        if (s->source_pos > js_text_length(s->program) || len > js_text_length(s->program) - s->source_pos)
            return bc_read_error_end(s);
        b->program = s->program;
        JS_REF_COUNT_INC(b->program);
        b->has_place = true;
        b->source_pos = s->source_pos;
        b->source_len = len;
        return 0;
    }
    if (kind == 2) {
        if (bc_get_leb128_int(s, &len))
            return -1;
        bc_read_trace(s, "source: %d bytes\n", len);
        if (len < 0 || len >= s->buf_end - s->ptr || s->ptr[len])
            return bc_read_error_end(s);
        text = js_new_source_text2(ctx, (const char *)s->ptr, len, s->image != NULL);
        if (!text)
            return -1;
        s->ptr += len + 1;
        js_free_source_text(ctx->rt, s->text);
        s->text = text;
        if (s->ptr_last)
            s->ptr_last += len + 1;  // omit source code hex dump
    }
    if (kind < 0 || !s->text)
        return bc_read_error_end(s);
    b->text = s->text;
    b->text->ref_count++;
    if (bc_get_leb128_int(s, &len))
        return -1;
    if (len) {
        if (bc_get_leb128_int(s, &offset))
            return -1;
        if (len < 0 || offset < 0 || offset > b->text->len ||
            len > b->text->len - offset)
            return bc_read_error_end(s);
        b->source = b->text->buf + offset;
        b->source_len = len;
    }
    if (bc_get_leb128_int(s, &len))
        return -1;
    if (len < 0 || len > JS_MOST_RANGES)
        return bc_read_error_end(s);
    b->ranges_len = len;
    return 0;
}

/// The positions and right behind them the places of operands.
static int JS_ReadFunctionTables(BCReaderState *s, JSFunctionBytecode *b)
{
    uint32_t size = js_pc2line_len(b) + b->ranges_len;
    uint8_t *own;

    if (!size)
        return 0;
    bc_read_trace(s, "positions: %d bytes\n", js_pc2line_len(b));
    if (size > s->buf_end - s->ptr)
        return bc_read_error_end(s);
    if (b->in_image) {
        b->pc2line_buf = s->ptr;
        s->ptr += size;
        return 0;
    }
    own = js_malloc(s->ctx, size);
    b->pc2line_buf = own;
    return own ? bc_get_buf(s, own, size) : -1;
}

static no_inline __attribute__((minsize)) int JS_ReadFunctionDebug(BCReaderState *s, JSFunctionBytecode *b)
{
    int i;

    /* read optional debug information */
    bc_read_trace(s, "debug {\n");
    if (bc_get_atom(s, &b->filename))
        return -1;
    if (bc_get_leb128_int(s, &b->line_num))
        return -1;
    if (bc_get_leb128_int(s, &b->col_num))
        return -1;
#ifdef ENABLE_DUMPS // JS_DUMP_READ_OBJECT
    if (check_dump_flag(s->ctx->rt, JS_DUMP_READ_OBJECT)) {
        bc_read_trace(s, "filename: ");
        print_atom(s->ctx, b->filename);
        printf(", line: %d, column: %d\n", b->line_num, b->col_num);
    }
#endif
    if (bc_get_leb128_int(s, &i))
        return -1;
    if (i < 0)
        return bc_read_error_end(s);
    b->pc2line_bytes = i;
    if (JS_ReadFunctionSource(s, b) || JS_ReadFunctionTables(s, b))
        return -1;
    bc_read_trace(s, "}\n");
    return 0;
}

/// What stands for js_writer_goes_into() when the bytes are read.
static inline void js_reader_goes_into(BCReaderState *s, const JSFunctionBytecode *b)
{
    JSSourceText *text = b->has_place ? NULL : b->text;

    if (likely(s->text == text))
        return;
    if (text)
        text->ref_count++;
    js_free_source_text(s->ctx->rt, s->text);
    s->text = text;
}

/// Reads captured variables, variables, constants and instructions into a new block that has room for `head_size` bytes in front of them, and lets `b`
/// point into it. `b` is the caller's own, no other code sees it. NULL if it throws: then nothing is left of the body.
static void *JS_ReadFunctionBody(BCReaderState *s, JSFunctionBytecode *b, int head_size)
{
    JSContext *ctx = s->ctx;
    uint8_t *block = NULL, v8;
    bool was_inside = s->is_inside;
    int idx, i, local_count, size, vardefs_offset, closure_var_offset, byte_code_offset;

    b->byte_code_buf = NULL;
    b->vardefs = NULL;
    b->closure_var = NULL;
    b->cpool = NULL;
    if (bc_get_leb128_int(s, &size))
        return NULL;
    if (bc_get_leb128_int(s, &b->byte_code_len))
        return NULL;
    if (bc_get_leb128_int(s, &local_count))
        return NULL;

    vardefs_offset = head_size + size * sizeof(*b->cpool);
    closure_var_offset = vardefs_offset + local_count * sizeof(*b->vardefs);
    byte_code_offset = closure_var_offset + b->closure_var_count * sizeof(*b->closure_var);
    block = js_mallocz(ctx, byte_code_offset + (b->read_only_bytecode ? 0 : b->byte_code_len));
    if (!block)
        return NULL;
    b->cpool = (void *)(block + head_size);
    b->cpool_count = size;

    bc_read_trace(s, "args=%d vars=%d defargs=%d closures=%d cpool=%d\n",
                  b->arg_count, b->var_count, b->defined_arg_count,
                  b->closure_var_count, b->cpool_count);
    bc_read_trace(s, "stack=%d bclen=%d locals=%d\n",
                  b->stack_size, b->byte_code_len, local_count);

    if (b->closure_var_count != 0) {
        b->closure_var = (void *)(block + closure_var_offset);
        bc_read_trace(s, "closure vars {\n");
        bc_read_trace(s, "off  flags idx  name\n");
        for(i = 0; i < b->closure_var_count; i++) {
            JSClosureVar *cv = &b->closure_var[i];
            int var_idx, flags;
            if (bc_get_atom(s, &cv->var_name))
                goto fail;
            if (bc_get_leb128_int(s, &var_idx))
                goto fail;
            cv->var_idx = var_idx;
            if (bc_get_leb128_int(s, &flags))
                goto fail;
            js_set_variable_kind(cv, flags);
#ifdef ENABLE_DUMPS // JS_DUMP_READ_OBJECT
            if (check_dump_flag(s->ctx->rt, JS_DUMP_READ_OBJECT)) {
                bc_read_trace(s, "%3d  %d:%d%c%c %3d  ",
                              i, cv->var_kind, cv->closure_type,
                              cv->is_const ? 'C' : '.',
                              cv->is_lexical ? 'X' : '.',
                              cv->var_idx);
                print_atom(s->ctx, cv->var_name);
                printf("\n");
            }
#endif
        }
        bc_read_trace(s, "}\n");
    }
    if (local_count != 0) {
        b->vardefs = (void *)(block + vardefs_offset);
        bc_read_trace(s, "vars {\n");
        bc_read_trace(s, "off flags scope name\n");
        for(i = 0; i < local_count; i++) {
            JSVarDef *vd = &b->vardefs[i];
            if (bc_get_atom(s, &vd->var_name))
                goto fail;
            if (bc_get_leb128_int(s, &vd->scope_level))
                goto fail;
            if (bc_get_leb128_int(s, &vd->scope_next))
                goto fail;
            vd->scope_next--;
            if (bc_get_u8(s, &v8))
                goto fail;
            idx = 0;
            vd->var_kind = bc_get_flags(v8, &idx, 4);
            vd->is_const = bc_get_flags(v8, &idx, 1);
            vd->is_lexical = bc_get_flags(v8, &idx, 1);
            vd->is_captured = bc_get_flags(v8, &idx, 1);
            if (vd->is_captured) {
                if (bc_get_leb128_u16(s, &vd->var_ref_idx))
                    goto fail;
            }
#ifdef ENABLE_DUMPS // JS_DUMP_READ_OBJECT
            if (check_dump_flag(s->ctx->rt, JS_DUMP_READ_OBJECT)) {
                bc_read_trace(s, "%3d  %d%c%c%c %4d  ",
                              i, vd->var_kind,
                              vd->is_const ? 'C' : '.',
                              vd->is_lexical ? 'L' : '.',
                              vd->is_captured ? 'X' : '.',
                              vd->scope_level);
                print_atom(s->ctx, vd->var_name);
                printf("\n");
            }
#endif
        }
        bc_read_trace(s, "}\n");
    }
    js_reader_goes_into(s, b);
    if (b->cpool_count != 0) {
        bc_read_trace(s, "cpool {\n");
        s->is_inside = true;
        for(i = 0; i < b->cpool_count; i++) {
            JSValue val;
            val = JS_ReadObjectRec(s);
            if (JS_IsException(val))
                goto fail;
            b->cpool[i] = val;
            js_reader_goes_into(s, b);
        }
        s->is_inside = was_inside;
        bc_read_trace(s, "}\n");
    }
    bc_read_trace(s, "bytecode {\n");
    if (JS_ReadFunctionBytecode(s, b, block + byte_code_offset, b->byte_code_len))
        goto fail;
    bc_read_trace(s, "}\n");
    return block;

 fail:
    js_free_function_body(ctx->rt, b);
    if (!b->in_image)
        js_free(ctx, block);
    return NULL;
}

/// Reads the body of an unread function from where it lies. A second reader inside of the first one is the one who counts.
static no_inline __attribute__((minsize)) int js_read_body2(BCReaderState *s, JSFunctionBytecode *b)
{
    JSFunctionBytecode read = *b;

    s->ptr = b->unread;
    if (!JS_ReadFunctionBody(s, &read, 0))
        return -1;
    if (!js_is_unread(b)) {
        js_free_function_body(s->ctx->rt, &read);
        return 0;
    }
    b->byte_code_len = read.byte_code_len;
    b->vardefs = read.vardefs;
    b->closure_var = read.closure_var;
    b->cpool = read.cpool;
    b->cpool_count = read.cpool_count;
    b->byte_code_buf = read.byte_code_buf;
    b->t2_calls = 0;
    t2_made(s->ctx, b);
    return 0;
}

static JSValue JS_ReadFunctionTag(BCReaderState *s)
{
    JSContext *ctx = s->ctx;
    JSFunctionBytecode bc, *b;
    JSValue obj;
    uint16_t v16;
    uint8_t v8;
    int idx, has_debug_info, says_size;
    uint32_t size = 0;

    memset(&bc, 0, sizeof(bc));
    //bc.gc_header.mark = 0;
    bc.in_image = s->image != NULL;

    if (bc_get_u16(s, &v16))
        goto fail;
    idx = 0;
    bc.has_prototype = bc_get_flags(v16, &idx, 1);
    bc.has_simple_parameter_list = bc_get_flags(v16, &idx, 1);
    bc.is_derived_class_constructor = bc_get_flags(v16, &idx, 1);
    bc.need_home_object = bc_get_flags(v16, &idx, 1);
    bc.func_kind = bc_get_flags(v16, &idx, 2);
    bc.new_target_allowed = bc_get_flags(v16, &idx, 1);
    bc.super_call_allowed = bc_get_flags(v16, &idx, 1);
    bc.super_allowed = bc_get_flags(v16, &idx, 1);
    bc.arguments_allowed = bc_get_flags(v16, &idx, 1);
    bc.backtrace_barrier = bc_get_flags(v16, &idx, 1);
    has_debug_info = bc_get_flags(v16, &idx, 1);
    says_size = bc_get_flags(v16, &idx, 1);
    bc.read_only_bytecode = s->is_rom_data;
    bc.is_builtin = s->is_builtin;
    if (bc_get_u8(s, &v8))
        goto fail;
    bc.is_strict_mode = (v8 > 0);
    if (bc_get_atom(s, &bc.func_name))
        goto fail;
    if (bc_get_leb128_u16(s, &bc.arg_count))
        goto fail;
    if (bc_get_leb128_u16(s, &bc.var_count))
        goto fail;
    if (bc_get_leb128_u16(s, &bc.defined_arg_count))
        goto fail;
    if (bc_get_leb128_u16(s, &bc.stack_size))
        goto fail;
    if (bc_get_leb128_u16(s, &bc.var_ref_count))
        goto fail;
    if (bc_get_leb128_u16(s, &bc.closure_var_count))
        goto fail;
#ifdef ENABLE_DUMPS // JS_DUMP_READ_OBJECT
    if (check_dump_flag(s->ctx->rt, JS_DUMP_READ_OBJECT)) {
        if (bc.func_name) {
            bc_read_trace(s, "name: ");
            print_atom(s->ctx, bc.func_name);
            printf("\n");
        }
    }
#endif
    if (has_debug_info && JS_ReadFunctionDebug(s, &bc))
        goto fail;
    if (says_size && bc_get_u32(s, &size))
        goto fail;
    if (size > s->buf_end - s->ptr) {
        bc_read_error_end(s);
        goto fail;
    }
    if (bc.in_image) {
        bc.byte_code_buf = (uint8_t *)js_unread_listing;
        bc.byte_code_len = sizeof(js_unread_listing);
        bc.unread = s->ptr;
        b = js_malloc(ctx, sizeof(*b));
    } else {
        b = JS_ReadFunctionBody(s, &bc, sizeof(*b));
    }
    if (!b)
        goto fail;
    memcpy(b, &bc, sizeof(*b));
    JS_REF_COUNT(b) = 1;
    b->realm = JS_DupContext(ctx);
    add_gc_object(ctx->rt, &b->header, JS_GC_OBJ_TYPE_FUNCTION_BYTECODE);
    obj = JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b);
    if (!b->in_image) {
        t2_made(ctx, b);
    } else if (says_size && s->is_inside && s->image->names) {
        s->ptr += size;
    } else if (js_read_body2(s, b)) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    return obj;

 fail:
    js_free_function_head(ctx->rt, &bc);
    return JS_EXCEPTION;
}

static JSValue JS_ReadModule(BCReaderState *s)
{
    JSContext *ctx = s->ctx;
    JSValue obj;
    JSModuleDef *m = NULL;
    JSAtom module_name;
    int i;
    uint8_t v8;

    if (bc_get_atom(s, &module_name))
        goto fail;
#ifdef ENABLE_DUMPS // JS_DUMP_READ_OBJECT
    if (check_dump_flag(s->ctx->rt, JS_DUMP_READ_OBJECT)) {
        bc_read_trace(s, "name: ");
        print_atom(s->ctx, module_name);
        printf("\n");
    }
#endif
    m = js_new_module_def(ctx, module_name);
    if (!m)
        goto fail;
    obj = JS_NewModuleValue(ctx, m);
    if (bc_get_leb128_int(s, &m->req_module_entries_count))
        goto fail;
    if (m->req_module_entries_count != 0) {
        m->req_module_entries_size = m->req_module_entries_count;
        m->req_module_entries = js_mallocz(ctx, sizeof(m->req_module_entries[0]) * m->req_module_entries_size);
        if (!m->req_module_entries)
            goto fail;
        for(i = 0; i < m->req_module_entries_count; i++) {
            JSReqModuleEntry *rme = &m->req_module_entries[i];
            JSModuleDef **pm = &rme->module;
            WriteBarrier_initialize(&rme->attributes, JS_UNDEFINED);
            if (bc_get_atom(s, &rme->module_name) || bc_get_u8(s, &v8))
                goto fail;
            rme->phase = v8;
            // Resolves a module either from the cache or by requesting
            // it from the module loader. From cache is not ideal because
            // the module may not be the one it was a time of serialization
            // but directly petitioning the module loader is not correct
            // either because then the same module can get loaded twice.
            // JS_WriteModule() does not serialize modules transitively
            // because that doesn't work for C modules and is also prone
            // to loading the same JS module twice.
            *pm = js_host_resolve_imported_module_atom(s->ctx, m->module_name,
                                                       rme->module_name,
                                                       WriteBarrier_get(&rme->attributes));
            if (!*pm)
                goto fail;
        }
    }

    if (bc_get_leb128_int(s, &m->export_entries_count))
        goto fail;
    if (m->export_entries_count != 0) {
        m->export_entries_size = m->export_entries_count;
        m->export_entries = js_mallocz(ctx, sizeof(m->export_entries[0]) * m->export_entries_size);
        if (!m->export_entries)
            goto fail;
        for(i = 0; i < m->export_entries_count; i++) {
            JSExportEntry *me = &m->export_entries[i];
            if (bc_get_u8(s, &v8))
                goto fail;
            me->export_type = v8;
            if (me->export_type == JS_EXPORT_TYPE_LOCAL) {
                if (bc_get_leb128_int(s, &me->u.local.var_idx))
                    goto fail;
            } else {
                if (bc_get_leb128_int(s, &me->u.req_module_idx))
                    goto fail;
                if (bc_get_atom(s, &me->local_name))
                    goto fail;
            }
            if (bc_get_atom(s, &me->export_name))
                goto fail;
        }
    }

    if (bc_get_leb128_int(s, &m->star_export_entries_count))
        goto fail;
    if (m->star_export_entries_count != 0) {
        m->star_export_entries_size = m->star_export_entries_count;
        m->star_export_entries = js_mallocz(ctx, sizeof(m->star_export_entries[0]) * m->star_export_entries_size);
        if (!m->star_export_entries)
            goto fail;
        for(i = 0; i < m->star_export_entries_count; i++) {
            JSStarExportEntry *se = &m->star_export_entries[i];
            if (bc_get_leb128_int(s, &se->req_module_idx))
                goto fail;
        }
    }

    if (bc_get_leb128_int(s, &m->import_entries_count))
        goto fail;
    if (m->import_entries_count != 0) {
        m->import_entries_size = m->import_entries_count;
        m->import_entries = js_mallocz(ctx, sizeof(m->import_entries[0]) * m->import_entries_size);
        if (!m->import_entries)
            goto fail;
        for(i = 0; i < m->import_entries_count; i++) {
            JSImportEntry *mi = &m->import_entries[i];
            if (bc_get_leb128_int(s, &mi->var_idx))
                goto fail;
            if (bc_get_atom(s, &mi->import_name))
                goto fail;
            if (bc_get_leb128_int(s, &mi->req_module_idx))
                goto fail;
        }
    }

    if (bc_get_u8(s, &v8))
        goto fail;
    m->has_tla = (v8 != 0);

    WriteBarrier_setOwned(ctx->rt, &m->func_obj, m, JS_ReadObjectRec(s));
    if (JS_IsException(WriteBarrier_get(&m->func_obj)))
        goto fail;
    return obj;
 fail:
    if (m) {
        js_free_module_def(ctx, m);
        JS_FreeValue(ctx, obj);
    }
    return JS_EXCEPTION;
}

static JSValue JS_ReadObjectTag(BCReaderState *s)
{
    JSContext *ctx = s->ctx;
    JSValue obj;
    uint32_t prop_count, i;
    JSAtom atom;
    JSValue val;
    int ret;

    obj = JS_NewObject(ctx);
    if (BC_add_object_ref(s, obj))
        goto fail;
    if (bc_get_leb128(s, &prop_count))
        goto fail;
    for(i = 0; i < prop_count; i++) {
        if (bc_get_atom(s, &atom))
            goto fail;
        if (atom == JS_ATOM_NULL) {
            JS_ThrowSyntaxError(ctx, "invalid property name");
            goto fail;
        }
#ifdef ENABLE_DUMPS // JS_DUMP_READ_OBJECT
        if (check_dump_flag(s->ctx->rt, JS_DUMP_READ_OBJECT)) {
            bc_read_trace(s, "propname: ");
            print_atom(s->ctx, atom);
            printf("\n");
        }
#endif
        val = JS_ReadObjectRec(s);
        if (JS_IsException(val)) {
            JS_FreeAtom(ctx, atom);
            goto fail;
        }
        ret = JS_DefinePropertyValue(ctx, obj, atom, val, JS_PROP_C_W_E);
        JS_FreeAtom(ctx, atom);
        if (ret < 0)
            goto fail;
    }
    return obj;
 fail:
    JS_FreeValue(ctx, obj);
    return JS_EXCEPTION;
}

static JSValue JS_ReadArray(BCReaderState *s, int tag)
{
    JSContext *ctx = s->ctx;
    JSValue obj;
    uint32_t len, i;
    JSValue val;
    int ret, prop_flags;
    bool is_template;

    obj = JS_NewArray(ctx);
    if (BC_add_object_ref(s, obj))
        goto fail;
    is_template = (tag == BC_TAG_TEMPLATE_OBJECT);
    if (bc_get_leb128(s, &len))
        goto fail;
    for(i = 0; i < len; i++) {
        val = JS_ReadObjectRec(s);
        if (JS_IsException(val))
            goto fail;
        if (is_template)
            prop_flags = JS_PROP_ENUMERABLE;
        else
            prop_flags = JS_PROP_C_W_E;
        ret = JS_DefinePropertyValueUint32(ctx, obj, i, val,
                                           prop_flags);
        if (ret < 0)
            goto fail;
    }
    if (is_template) {
        val = JS_ReadObjectRec(s);
        if (JS_IsException(val))
            goto fail;
        if (!JS_IsUndefined(val)) {
            ret = JS_DefinePropertyValue(ctx, obj, JS_ATOM_raw, val, 0);
            if (ret < 0)
                goto fail;
        }
        JS_PreventExtensions(ctx, obj);
    }
    return obj;
 fail:
    JS_FreeValue(ctx, obj);
    return JS_EXCEPTION;
}

static JSValue JS_ReadTypedArray(BCReaderState *s)
{
    JSContext *ctx = s->ctx;
    JSValue obj = JS_UNDEFINED, array_buffer = JS_UNDEFINED;
    uint8_t array_tag;
    JSValueConst args[3];
    uint32_t offset, len, idx;

    if (bc_get_u8(s, &array_tag))
        return JS_EXCEPTION;
    if (array_tag >= JS_TYPED_ARRAY_COUNT)
        return JS_ThrowTypeError(ctx, "invalid typed array");
    if (bc_get_leb128(s, &len))
        return JS_EXCEPTION;
    if (bc_get_leb128(s, &offset))
        return JS_EXCEPTION;
    /* XXX: this hack could be avoided if the typed array could be
       created before the array buffer */
    idx = s->objects_count;
    if (BC_add_object_ref1(s, NULL))
        goto fail;
    array_buffer = JS_ReadObjectRec(s);
    if (JS_IsException(array_buffer))
        return JS_EXCEPTION;
    if (!js_get_array_buffer(ctx, array_buffer)) {
        JS_FreeValue(ctx, array_buffer);
        return JS_EXCEPTION;
    }
    args[0] = array_buffer;
    args[1] = js_int64(offset);
    args[2] = js_int64(len);
    obj = js_typed_array_constructor(ctx, JS_UNDEFINED,
                                     3, args,
                                     JS_CLASS_UINT8C_ARRAY + array_tag);
    if (JS_IsException(obj))
        goto fail;
    if (s->allow_reference) {
        s->objects[idx] = JS_VALUE_GET_OBJ(js_dup(obj));
    }
    JS_FreeValue(ctx, array_buffer);
    return obj;
 fail:
    JS_FreeValue(ctx, array_buffer);
    JS_FreeValue(ctx, obj);
    return JS_EXCEPTION;
}

static JSValue JS_ReadArrayBuffer(BCReaderState *s)
{
    JSContext *ctx = s->ctx;
    uint32_t byte_length, max_byte_length;
    uint64_t max_byte_length_u64, *pmax_byte_length = NULL;
    JSValue obj;

    if (bc_get_leb128(s, &byte_length))
        return JS_EXCEPTION;
    if (bc_get_leb128(s, &max_byte_length))
        return JS_EXCEPTION;
    if (max_byte_length < byte_length)
        return JS_ThrowTypeError(ctx, "invalid array buffer");
    if (max_byte_length != UINT32_MAX) {
        max_byte_length_u64 = max_byte_length;
        pmax_byte_length = &max_byte_length_u64;
    }
    if (unlikely(s->buf_end - s->ptr < byte_length)) {
        bc_read_error_end(s);
        return JS_EXCEPTION;
    }
    // makes a copy of the input
    obj = js_array_buffer_constructor3(ctx, JS_UNDEFINED,
                                       byte_length, pmax_byte_length,
                                       JS_CLASS_ARRAY_BUFFER,
                                       (uint8_t*)s->ptr,
                                       js_array_buffer_realloc, NULL,
                                       /*alloc_flag*/true);
    if (JS_IsException(obj))
        goto fail;
    if (BC_add_object_ref(s, obj))
        goto fail;
    s->ptr += byte_length;
    return obj;
 fail:
    JS_FreeValue(ctx, obj);
    return JS_EXCEPTION;
}

static JSValue JS_ReadSharedArrayBuffer(BCReaderState *s)
{
    JSContext *ctx = s->ctx;
    uint32_t byte_length, max_byte_length;
    uint64_t max_byte_length_u64, *pmax_byte_length = NULL;
    uint8_t *data_ptr;
    JSValue obj;
    uint64_t u64;

    if (bc_get_leb128(s, &byte_length))
        return JS_EXCEPTION;
    if (bc_get_leb128(s, &max_byte_length))
        return JS_EXCEPTION;
    if (max_byte_length < byte_length)
        return JS_ThrowTypeError(ctx, "invalid array buffer");
    if (max_byte_length != UINT32_MAX) {
        max_byte_length_u64 = max_byte_length;
        pmax_byte_length = &max_byte_length_u64;
    }
    if (bc_get_u64(s, &u64))
        return JS_EXCEPTION;
    data_ptr = (uint8_t *)(uintptr_t)u64;
    if (js_resize_array(s->ctx, (void **)&s->sab_tab, sizeof(s->sab_tab[0]),
                        &s->sab_tab_size, s->sab_tab_len + 1))
        return JS_EXCEPTION;
    /* keep the SAB pointer so that the user can clone it or free it */
    s->sab_tab[s->sab_tab_len++] = data_ptr;
    /* the SharedArrayBuffer is cloned */
    obj = js_array_buffer_constructor3(ctx, JS_UNDEFINED,
                                       byte_length, pmax_byte_length,
                                       JS_CLASS_SHARED_ARRAY_BUFFER,
                                       data_ptr,
                                       NULL, NULL, false);
    if (JS_IsException(obj))
        goto fail;
    if (BC_add_object_ref(s, obj))
        goto fail;
    return obj;
 fail:
    JS_FreeValue(ctx, obj);
    return JS_EXCEPTION;
}

static JSValue JS_ReadRegExp(BCReaderState *s)
{
    JSContext *ctx = s->ctx;
    JSString *pattern;
    JSString *bc;
    JSValue obj;

    pattern = JS_ReadString(s);
    if (!pattern)
        return JS_EXCEPTION;

    bc = JS_ReadString(s);
    if (!bc) {
        js_free_string(ctx->rt, pattern);
        return JS_EXCEPTION;
    }

    if (js_text_is_wide(bc) ||
        lre_check_bytecode(str8(bc), js_text_length(bc)) != 0) {
        js_free_string(ctx->rt, pattern);
        js_free_string(ctx->rt, bc);
        return JS_ThrowInternalError(ctx, "bad regexp bytecode");
    }

    obj = js_regexp_constructor_internal(ctx, JS_UNDEFINED,
                                         JS_MKPTR(JS_TAG_STRING, pattern),
                                         JS_MKPTR(JS_TAG_STRING, bc));
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    if (BC_add_object_ref(s, obj)) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    return obj;
}

static JSValue JS_ReadDate(BCReaderState *s)
{
    JSContext *ctx = s->ctx;
    JSValue val, obj = JS_UNDEFINED;

    val = JS_ReadObjectRec(s);
    if (JS_IsException(val))
        goto fail;
    if (!JS_IsNumber(val)) {
        JS_ThrowTypeError(ctx, "Number tag expected for date");
        goto fail;
    }
    obj = JS_NewObjectProtoClass(ctx, ctx->class_proto[JS_CLASS_DATE],
                                 JS_CLASS_DATE);
    if (JS_IsException(obj))
        goto fail;
    if (BC_add_object_ref(s, obj))
        goto fail;
    JS_SetObjectData(ctx, obj, val);
    return obj;
 fail:
    JS_FreeValue(ctx, val);
    JS_FreeValue(ctx, obj);
    return JS_EXCEPTION;
}

static JSValue JS_ReadObjectValue(BCReaderState *s)
{
    JSContext *ctx = s->ctx;
    JSValue val, obj = JS_UNDEFINED;

    val = JS_ReadObjectRec(s);
    if (JS_IsException(val))
        goto fail;
    obj = JS_ToObject(ctx, val);
    if (JS_IsException(obj))
        goto fail;
    if (BC_add_object_ref(s, obj))
        goto fail;
    JS_FreeValue(ctx, val);
    return obj;
 fail:
    JS_FreeValue(ctx, val);
    JS_FreeValue(ctx, obj);
    return JS_EXCEPTION;
}

static JSValue JS_ReadMap(BCReaderState *s);
static JSValue JS_ReadSet(BCReaderState *s);

static JSValue JS_ReadObjectRec(BCReaderState *s)
{
    JSContext *ctx = s->ctx;
    uint8_t tag;
    JSValue obj = JS_UNDEFINED;

    if (js_check_stack_overflow(ctx->rt, 0))
        return JS_ThrowStackOverflow(ctx);

    if (!s->allow_bytecode && js_poll_interrupts(ctx))
        return JS_EXCEPTION;

    if (bc_get_u8(s, &tag))
        return JS_EXCEPTION;

    bc_read_trace(s, "%s {\n", bc_tag_name(tag));

    switch(tag) {
    case BC_TAG_NULL:
        obj = JS_NULL;
        break;
    case BC_TAG_UNDEFINED:
        obj = JS_UNDEFINED;
        break;
    case BC_TAG_BOOL_FALSE:
    case BC_TAG_BOOL_TRUE:
        obj = js_bool(tag - BC_TAG_BOOL_FALSE);
        break;
    case BC_TAG_INT32:
        {
            int32_t val;
            if (bc_get_sleb128(s, &val))
                return JS_EXCEPTION;
            bc_read_trace(s, "%d\n", val);
            obj = js_int32(val);
        }
        break;
    case BC_TAG_FLOAT64:
        {
            JSFloat64Union u;
            if (bc_get_u64(s, &u.u64))
                return JS_EXCEPTION;
            bc_read_trace(s, "%g\n", u.d);
            obj = js_float64(u.d);
        }
        break;
    case BC_TAG_STRING:
        {
            JSString *p;
            p = JS_ReadString(s);
            if (!p)
                return JS_EXCEPTION;
            obj = JS_MKPTR(JS_TAG_STRING, p);
        }
        break;
    case BC_TAG_FUNCTION_BYTECODE:
        if (!s->allow_bytecode)
            goto no_allow_bytecode;
        obj = JS_ReadFunctionTag(s);
        break;
    case BC_TAG_MODULE:
        if (!s->allow_bytecode) {
        no_allow_bytecode:
            return JS_ThrowSyntaxError(ctx, "no bytecode allowed");
        }
        obj = JS_ReadModule(s);
        break;
    case BC_TAG_OBJECT:
        obj = JS_ReadObjectTag(s);
        break;
    case BC_TAG_ARRAY:
    case BC_TAG_TEMPLATE_OBJECT:
        obj = JS_ReadArray(s, tag);
        break;
    case BC_TAG_TYPED_ARRAY:
        obj = JS_ReadTypedArray(s);
        break;
    case BC_TAG_ARRAY_BUFFER:
        obj = JS_ReadArrayBuffer(s);
        break;
    case BC_TAG_SHARED_ARRAY_BUFFER:
        if (!s->allow_sab || !ctx->rt->sab_funcs.sab_dup)
            goto invalid_tag;
        obj = JS_ReadSharedArrayBuffer(s);
        break;
    case BC_TAG_REGEXP:
        obj = JS_ReadRegExp(s);
        break;
    case BC_TAG_DATE:
        obj = JS_ReadDate(s);
        break;
    case BC_TAG_OBJECT_VALUE:
        obj = JS_ReadObjectValue(s);
        break;
    case BC_TAG_BIG_INT:
        obj = JS_ReadBigInt(s);
        break;
    case BC_TAG_OBJECT_REFERENCE:
        {
            uint32_t val;
            if (!s->allow_reference)
                return JS_ThrowSyntaxError(ctx, "object references are not allowed");
            if (bc_get_leb128(s, &val))
                return JS_EXCEPTION;
            bc_read_trace(s, "%u\n", val);
            if (val >= s->objects_count || !s->objects[val]) {
                return JS_ThrowSyntaxError(ctx, "invalid object reference (%u >= %u)",
                                           val, s->objects_count);
            }
            obj = js_dup(JS_MKPTR(JS_TAG_OBJECT, s->objects[val]));
        }
        break;
    case BC_TAG_MAP:
        obj = JS_ReadMap(s);
        break;
    case BC_TAG_SET:
        obj = JS_ReadSet(s);
        break;
    case BC_TAG_SYMBOL:
        {
            JSAtom atom;
            if (bc_get_atom(s, &atom))
                return JS_EXCEPTION;
            if (atom == JS_ATOM_NULL || __JS_AtomIsTaggedInt(atom))
                goto invalid_tag;
            JSAtomStruct *p = js_atom_string(s->ctx->rt, atom);
            if (js_text_kind(p) != JS_ATOM_TYPE_GLOBAL_SYMBOL && js_text_kind(p) != JS_ATOM_TYPE_SYMBOL) {
                JS_FreeAtom(ctx, atom);
                goto invalid_tag;
            }
            if (__JS_AtomIsConst(atom))
                obj = JS_AtomToValue(s->ctx, atom);
            else
                obj = JS_NewSymbolFromAtom(s->ctx, atom, js_text_kind(p));
        }
        break;
    case BC_TAG_HOST_OBJECT:
        {
            uint32_t size;
            int place = s->objects_count;
            if (s->allow_bytecode || !ctx->rt->host_objects.read)
                goto invalid_tag;
            if (bc_get_leb128(s, &size))
                return JS_EXCEPTION;
            if (size > (size_t)(s->buf_end - s->ptr)) {
                bc_read_error_end(s);
                return JS_EXCEPTION;
            }
            if (BC_add_object_ref1(s, NULL))
                return JS_EXCEPTION;
            obj = ctx->rt->host_objects.read(ctx, s->ptr, size, ctx->rt->host_objects.opaque);
            s->ptr += size;
            if (!JS_IsException(obj) && !JS_IsObject(obj)) {
                JS_FreeValue(ctx, obj);
                return JS_ThrowTypeError(ctx, "a host object has to be an object");
            }
            if (!JS_IsException(obj) && s->allow_reference)
                s->objects[place] = JS_VALUE_GET_OBJ(js_dup(obj));
        }
        break;
    case BC_TAG_BLOCK_COUNTER:
        {
            uint32_t script;
            if (bc_get_leb128(s, &script))
                return JS_EXCEPTION;
            if (script >= (uint32_t)ctx->rt->counted_count)
                goto invalid_tag;
            obj = JS_NewCFunctionMagic(ctx, js_run_counted_block, "", 1, JS_CFUNC_generic_magic, script);
            if (!JS_IsException(obj) && BC_add_object_ref(s, obj)) {
                JS_FreeValue(ctx, obj);
                return JS_EXCEPTION;
            }
        }
        break;
    default:
    invalid_tag:
        return JS_ThrowSyntaxError(ctx, "invalid tag (tag=%d pos=%u)",
                                   tag, (unsigned int)(s->ptr - s->buf_start));
    }
    bc_read_trace(s, "}\n");
    return obj;
}

static int JS_ReadObjectAtom(BCReaderState *s, JSAtom *patom)
{
    uint8_t type;
    JSString *p;
    JSAtom atom;

    if (bc_get_u8(s, &type)) {
        return -1;
    }
    if (type & 0x80) {
        atom = 0;
        if ((type & 0x40) && bc_get_leb128(s, &atom))
            return -1;
        atom = (atom << 6) | (type & 0x3F);
        if (!__JS_AtomIsConst(atom)) {
            JS_ThrowInternalError(s->ctx, "out of range atom");
            return -1;
        }
    } else {
        if (type < JS_ATOM_TYPE_STRING || type >= JS_ATOM_TYPE_PRIVATE) {
            JS_ThrowInternalError(s->ctx, "invalid symbol type %d", type);
            return -1;
        }
        p = JS_ReadString(s);
        if (!p)
            return -1;
        atom = js_new_atom_of(s->ctx, p, type);
    }
    if (atom == JS_ATOM_NULL)
        return s->error_state = -1;
    *patom = atom;
    return 0;
}

#define JS_MOST_NAMES (1000 * 1000)

static int JS_ReadObjectAtoms(BCReaderState *s)
{
    uint8_t v8;
    uint32_t h;
    int i;
    JSAtom atom;

    if (bc_get_u8(s, &v8))
        return -1;
    if (v8 != BC_VERSION) {
        JS_ThrowSyntaxError(s->ctx, "invalid version (%d expected=%d)",
                            v8, BC_VERSION);
        return -1;
    }
    if (bc_get_u32(s, &h))
        return -1;
    // allow UINT32_MAX as an escape hatch, otherwise updating
    // the test corpus in tests/test_bjson.js gets too tedious
    if (h != UINT32_MAX && h != bc_csum(s->ptr, s->buf_end - s->ptr)) {
        JS_ThrowSyntaxError(s->ctx, "checksum error");
        return -1;
    }
    if (bc_get_leb128(s, &s->idx_to_atom_count))
        return -1;
    if (s->idx_to_atom_count > s->buf_end - s->ptr)
        return bc_read_error_end(s);
    if (s->idx_to_atom_count > JS_MOST_NAMES) {
        JS_ThrowInternalError(s->ctx, "unreasonable atom count: %u",
                              s->idx_to_atom_count);
        return -1;
    }

    bc_read_trace(s, "%u atom indexes {\n", s->idx_to_atom_count);

    if (s->idx_to_atom_count != 0) {
        s->idx_to_atom = js_mallocz(s->ctx, s->idx_to_atom_count *
                                    sizeof(s->idx_to_atom[0]));
        if (!s->idx_to_atom)
            return s->error_state = -1;
    }
    for(i = 0; i < s->idx_to_atom_count; i++) {
        if (JS_ReadObjectAtom(s, &atom))
            return -1;
        s->idx_to_atom[i] = atom;
        if (atom != i + s->first_atom)
            s->is_rom_data = false; // atoms must be relocated
    }
    bc_read_trace(s, "}\n");
    return 0;
}

static no_inline __attribute__((minsize)) void bc_reader_free(BCReaderState *s)
{
    int i;
    if (s->idx_to_atom) {
        for(i = 0; i < s->idx_to_atom_count; i++) {
            JS_FreeAtom(s->ctx, s->idx_to_atom[i]);
        }
        js_free(s->ctx, s->idx_to_atom);
    }
    for(i = 0; i < s->objects_count; i++) {
        if (s->objects[i])
            JS_FreeValue(s->ctx, JS_MKPTR(JS_TAG_OBJECT, s->objects[i]));
    }
    js_free(s->ctx, s->objects);
}

static JSValue js_read_object(JSContext *ctx, const uint8_t *buf,
                              size_t buf_len, int flags, JSSABTab *psab_tab,
                              JSString *program, const JSCodeImage *image)
{
    BCReaderState ss, *s = &ss;
    JSValue obj;

    ctx->binary_object_count += 1;
    ctx->binary_object_size += buf_len;

    memset(s, 0, sizeof(*s));
    s->ctx = ctx;
    s->buf_start = buf;
    s->buf_end = buf + buf_len;
    s->ptr = buf;
    s->program = program;
    s->image = image;
    s->allow_bytecode = ((flags & JS_READ_OBJ_BYTECODE) != 0);
    s->allow_sab = ((flags & JS_READ_OBJ_SAB) != 0);
    s->allow_reference = ((flags & JS_READ_OBJ_REFERENCE) != 0);
    s->is_rom_data = s->allow_bytecode && (flags & JS_READ_OBJ_ROM_DATA);
    s->is_builtin = ((flags & JS_READ_OBJ_BUILTIN) != 0);
    if (s->allow_bytecode)
        s->first_atom = JS_ATOM_END;
    else
        s->first_atom = 1;
    if (image && image->names) {
        s->ptr += image->begin;
        obj = JS_ReadObjectRec(s);
    } else if (JS_ReadObjectAtoms(s)) {
        obj = JS_EXCEPTION;
    } else {
        obj = JS_ReadObjectRec(s);
    }
    js_free_source_text(ctx->rt, s->text);
    if (psab_tab) {
        psab_tab->tab = s->sab_tab;
        psab_tab->len = s->sab_tab_len;
    } else {
        js_free(ctx, s->sab_tab);
    }
    bc_reader_free(s);
    return obj;
}

JSValue JS_ReadObject2(JSContext *ctx, const uint8_t *buf, size_t buf_len,
                       int flags, JSSABTab *psab_tab)
{
    return js_read_object(ctx, buf, buf_len, flags, psab_tab, NULL, NULL);
}

JSValue JS_ReadProgram(JSContext *ctx, const uint8_t *buf, size_t buf_len,
                       int flags, JSValueConst text)
{
    return js_read_object(ctx, buf, buf_len, flags, NULL,
                          JS_VALUE_GET_TAG(text) == JS_TAG_STRING ?
                          JS_VALUE_GET_STRING(text) : NULL, NULL);
}

static no_inline __attribute__((minsize)) int js_read_body(JSFunctionBytecode *b)
{
    JSContext *ctx = b->realm;
    BCReaderState ss, *s = &ss;
    JSCodeImage **image = ctx->rt->images;
    int ret;

    if (!js_is_unread(b))
        return 0;
    while ((uintptr_t)b->unread - (uintptr_t)(*image)->bytes >= (*image)->size)
        image++;
    memset(s, 0, sizeof(*s));
    s->ctx = ctx;
    s->image = *image;
    s->buf_start = s->image->bytes;
    s->buf_end = s->buf_start + s->image->size;
    s->allow_bytecode = true;
    s->is_builtin = b->is_builtin;
    s->first_atom = JS_ATOM_END;
    ret = js_read_body2(s, b);
    js_free_source_text(ctx->rt, s->text);
    bc_reader_free(s);
    return ret;
}

/// Finds the names of an image, for which it has room behind the bytes.
static no_inline __attribute__((minsize)) void js_find_names(JSCodeImage *image, uint32_t *names)
{
    const uint8_t *p = image->bytes + 5, *end = image->bytes + image->size;
    uint32_t h = get_u32(image->bytes + 1), len;
    int size;

    if (image->bytes[0] != BC_VERSION || (h != UINT32_MAX && h != bc_csum(p, end - p)))
        return;
    js_next_number(&p);
    for (uint32_t i = 0; i < image->name_count; i++) {
        if (p >= end)
            return;
        names[i] = p - image->bytes;
        if (*p < 0x80 && *p != JS_ATOM_TYPE_STRING && *p != JS_ATOM_TYPE_GLOBAL_SYMBOL)
            return;
        bool is_number = *p & 0x80, has_more = !is_number || *p & 0x40;
        p++;
        if (!has_more)
            continue;
        size = get_leb128(&len, p, end);
        if (size < 0)
            return;
        p += size;
        if (is_number)
            continue;
        if ((size_t)(len >> 1) << (len & 1) > end - p)
            return;
        p += (size_t)(len >> 1) << (len & 1);
    }
    image->begin = p - image->bytes;
    image->names = names;
}

/// The head of an image has the first pages alone. A multiple of the page of every system.
#define JS_IMAGE_HEAD 0x10000

static size_t js_image_room(size_t size, uint32_t name_count)
{
    return JS_IMAGE_HEAD + ((size + 3) & ~(size_t)3) + name_count * sizeof(uint32_t);
}

JSCodeImage *JS_NewCodeImage(const uint8_t *buf, size_t buf_len)
{
    JSCodeImage *image;
    uint32_t name_count = 0;
    bool has_names;
    size_t size;

    if (buf_len > SIZE_MAX / 8)
        return NULL;
    has_names = buf_len > 5 && buf_len <= UINT32_MAX && get_leb128(&name_count, buf + 5, buf + buf_len) > 0 && name_count <= min_int64(buf_len, JS_MOST_NAMES);
    if (!has_names)
        name_count = 0;
    size = js_image_room(buf_len, name_count);
#ifdef _WIN32
    DWORD before;
    image = VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!image)
        return NULL;
#else
    image = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (image == MAP_FAILED)
        return NULL;
#endif
    image->uses = 1;
    image->size = buf_len;
    image->name_count = name_count;
    image->bytes = memcpy((uint8_t *)image + JS_IMAGE_HEAD, buf, buf_len);
    if (has_names)
        js_find_names(image, (uint32_t *)((uint8_t *)image + size) - name_count);
#ifdef _WIN32
    if (!VirtualProtect((void *)image->bytes, size - JS_IMAGE_HEAD, PAGE_READONLY, &before)) {
#else
    if (mprotect((void *)image->bytes, size - JS_IMAGE_HEAD, PROT_READ)) {
#endif
        JS_FreeCodeImage(image);
        return NULL;
    }
    return image;
}

void JS_FreeCodeImage(JSCodeImage *image)
{
    if (!image || __atomic_sub_fetch(&image->uses, 1, __ATOMIC_ACQ_REL))
        return;
#ifdef _WIN32
    VirtualFree(image, 0, MEM_RELEASE);
#else
    munmap(image, js_image_room(image->size, image->name_count));
#endif
}

JSValue JS_ReadCodeImage(JSContext *ctx, JSCodeImage *image, int flags)
{
    JSRuntime *rt = ctx->rt;
    int i = 0;

    while (i < rt->image_count && rt->images[i] != image)
        i++;
    if (i == rt->image_count) {
        if (js_resize_array(ctx, (void **)&rt->images, sizeof(rt->images[0]), &rt->image_size, i + 1))
            return JS_EXCEPTION;
        __atomic_fetch_add(&image->uses, 1, __ATOMIC_RELAXED);
        rt->images[rt->image_count++] = image;
    }
    flags = (flags & JS_READ_OBJ_BUILTIN) | JS_READ_OBJ_BYTECODE;
    return js_read_object(ctx, image->bytes, image->size, flags, NULL, NULL, image);
}

JSValue JS_ReadObject(JSContext *ctx, const uint8_t *buf, size_t buf_len,
                      int flags)
{
    return JS_ReadObject2(ctx, buf, buf_len, flags, NULL);
}

