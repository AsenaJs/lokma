/// Lets go of the suspended body of a module that waited at a top-level `await`.
static void js_free_module_body(JSContext *ctx, JSModuleDef *m)
{
    JSAsyncFunctionData *body = m->body;

    m->body = NULL;
    if (body)
        js_async_function_free(ctx->rt, body);
}

static void js_free_module_def(JSContext *ctx, JSModuleDef *m)
{
    int i;

    JS_FreeAtom(ctx, m->module_name);

    for(i = 0; i < m->req_module_entries_count; i++) {
        JSReqModuleEntry *rme = &m->req_module_entries[i];
        JS_FreeAtom(ctx, rme->module_name);
        WriteBarrier_destroy(ctx->rt, &rme->attributes);
    }
    js_free(ctx, m->req_module_entries);

    for(i = 0; i < m->export_entries_count; i++) {
        JSExportEntry *me = &m->export_entries[i];
        if (me->export_type == JS_EXPORT_TYPE_LOCAL)
            free_var_ref(ctx->rt, me->u.local.var_ref);
        JS_FreeAtom(ctx, me->export_name);
        JS_FreeAtom(ctx, me->local_name);
    }
    js_free(ctx, m->export_entries);

    js_free(ctx, m->star_export_entries);

    for(i = 0; i < m->import_entries_count; i++) {
        JSImportEntry *mi = &m->import_entries[i];
        JS_FreeAtom(ctx, mi->import_name);
    }
    js_free(ctx, m->import_entries);
    js_free(ctx, m->async_parent_modules);

    js_free_module_body(ctx, m);
    WriteBarrier_destroy(ctx->rt, &m->module_ns);
    WriteBarrier_destroy(ctx->rt, &m->deferred_ns);
    WriteBarrier_destroy(ctx->rt, &m->func_obj);
    WriteBarrier_destroy(ctx->rt, &m->eval_exception);
    WriteBarrier_destroy(ctx->rt, &m->completion);
    WriteBarrier_destroy(ctx->rt, &m->meta_obj);
    WriteBarrier_destroy(ctx->rt, &m->promise);
    WriteBarrier_destroy(ctx->rt, &m->resolving_funcs[0]);
    WriteBarrier_destroy(ctx->rt, &m->resolving_funcs[1]);
    WriteBarrier_destroy(ctx->rt, &m->private_value);
    WriteBarrier_destroy(ctx->rt, &m->attributes);
    list_del(&m->link);
    // JS_TAG_MODULE values hold references to the definition and can
    // outlive it: the reactions attached to the evaluation promise of a
    // module with a pending top-level await are only freed with the
    // runtime, after the context and its module list. Drop the reference
    // of the list; the memory goes with the last one. Until then leave
    // nothing dangling behind.
    memset(m, 0, sizeof(*m));
    if (JS_REF_COUNT_DEC(m) == 0)
        js_free(ctx, m);
}

#ifndef QJS_DISABLE_PARSER

static int add_req_module_entry(JSContext *ctx, JSModuleDef *m,
                                JSAtom module_name, JSValueConst attributes,
                                JSImportPhase phase)
{
    JSReqModuleEntry *rme;
    int i, eq;

    // skip if already requested with the same attributes and phase
    for(i = 0; i < m->req_module_entries_count; i++) {
        rme = &m->req_module_entries[i];
        if (rme->module_name == module_name && rme->phase == phase) {
            eq = js_module_attributes_equal(ctx, WriteBarrier_get(&rme->attributes), attributes);
            if (eq < 0)
                return -1;
            if (eq)
                return i;
        }
    }

    if (js_resize_array(ctx, (void **)&m->req_module_entries,
                        sizeof(JSReqModuleEntry),
                        &m->req_module_entries_size,
                        m->req_module_entries_count + 1))
        return -1;
    rme = &m->req_module_entries[m->req_module_entries_count++];
    rme->module_name = JS_DupAtom(ctx, module_name);
    rme->module = NULL;
    rme->phase = phase;
    rme->is_eager = false;
    WriteBarrier_initialize(&rme->attributes, attributes);
    Heap_writeBarrierOwner(ctx->rt, m);
    return i;
}

#endif // QJS_DISABLE_PARSER

static JSExportEntry *find_export_entry(JSContext *ctx, const JSModuleDef *m,
                                        JSAtom export_name)
{
    JSExportEntry *me;
    int i;
    for(i = 0; i < m->export_entries_count; i++) {
        me = &m->export_entries[i];
        if (me->export_name == export_name)
            return me;
    }
    return NULL;
}

static JSExportEntry *add_export_entry2(JSContext *ctx,
                                        JSParseState *s, JSModuleDef *m,
                                       JSAtom local_name, JSAtom export_name,
                                       JSExportTypeEnum export_type)
{
    JSExportEntry *me;

    if (find_export_entry(ctx, m, export_name)) {
        char buf1[ATOM_GET_STR_BUF_SIZE];
        if (s) {
            js_parse_error(s, "duplicate exported name '%s'",
                           JS_AtomGetStr(ctx, buf1, sizeof(buf1), export_name));
        } else {
            JS_ThrowSyntaxErrorAtom(ctx, "duplicate exported name '%s'", export_name);
        }
        return NULL;
    }

    if (js_resize_array(ctx, (void **)&m->export_entries,
                        sizeof(JSExportEntry),
                        &m->export_entries_size,
                        m->export_entries_count + 1))
        return NULL;
    me = &m->export_entries[m->export_entries_count++];
    memset(me, 0, sizeof(*me));
    me->local_name = JS_DupAtom(ctx, local_name);
    me->export_name = JS_DupAtom(ctx, export_name);
    me->export_type = export_type;
    return me;
}

#ifndef QJS_DISABLE_PARSER

static JSExportEntry *add_export_entry(JSParseState *s, JSModuleDef *m,
                                       JSAtom local_name, JSAtom export_name,
                                       JSExportTypeEnum export_type)
{
    return add_export_entry2(s->ctx, s, m, local_name, export_name,
                             export_type);
}

static int add_star_export_entry(JSContext *ctx, JSModuleDef *m,
                                 int req_module_idx)
{
    JSStarExportEntry *se;

    if (js_resize_array(ctx, (void **)&m->star_export_entries,
                        sizeof(JSStarExportEntry),
                        &m->star_export_entries_size,
                        m->star_export_entries_count + 1))
        return -1;
    se = &m->star_export_entries[m->star_export_entries_count++];
    se->req_module_idx = req_module_idx;
    return 0;
}

#endif // QJS_DISABLE_PARSER

/* create a C module */
/* `name_str` may be pure ASCII or UTF-8 encoded */
JSModuleDef *JS_NewCModule(JSContext *ctx, const char *name_str,
                           JSModuleInitFunc *func)
{
    JSModuleDef *m;
    JSAtom name;
    name = JS_NewAtom(ctx, name_str);
    if (name == JS_ATOM_NULL)
        return NULL;
    m = js_new_module_def(ctx, name);
    if (!m)
        return NULL;
    m->init_func = func;
    return m;
}

/* `export_name` may be pure ASCII or UTF-8 encoded */
int JS_AddModuleExport(JSContext *ctx, JSModuleDef *m, const char *export_name)
{
    JSExportEntry *me;
    JSAtom name;
    name = JS_NewAtom(ctx, export_name);
    if (name == JS_ATOM_NULL)
        return -1;
    me = add_export_entry2(ctx, NULL, m, JS_ATOM_NULL, name,
                           JS_EXPORT_TYPE_LOCAL);
    JS_FreeAtom(ctx, name);
    if (!me)
        return -1;
    else
        return 0;
}

/* `export_name` may be pure ASCII or UTF-8 encoded */
int JS_SetModuleExport(JSContext *ctx, JSModuleDef *m, const char *export_name,
                       JSValue val)
{
    JSExportEntry *me;
    JSAtom name;
    name = JS_NewAtom(ctx, export_name);
    if (name == JS_ATOM_NULL)
        goto fail;
    me = find_export_entry(ctx, m, name);
    JS_FreeAtom(ctx, name);
    if (!me)
        goto fail;
    set_value(ctx, me->u.local.var_ref->pvalue, val);
    return 0;
 fail:
    JS_FreeValue(ctx, val);
    return -1;
}

void JS_SetModuleLoaderFunc(JSRuntime *rt,
                            JSModuleNormalizeFunc *module_normalize,
                            JSModuleLoaderFunc *module_loader, void *opaque)
{
    rt->module_normalize_has_attr = false;
    rt->normalize_u.module_normalize_func = module_normalize;
    rt->module_loader_has_attr = false;
    rt->u.module_loader_func = module_loader;
    rt->module_check_attrs = NULL;
    rt->module_loader_opaque = opaque;
}

void JS_SetModuleLoaderFunc2(JSRuntime *rt,
                             JSModuleNormalizeFunc *module_normalize,
                             JSModuleLoaderFunc2 *module_loader,
                             JSModuleCheckSupportedImportAttributes *module_check_attrs,
                             void *opaque)
{
    rt->module_normalize_has_attr = false;
    rt->normalize_u.module_normalize_func = module_normalize;
    rt->module_loader_has_attr = true;
    rt->u.module_loader_func2 = module_loader;
    rt->module_check_attrs = module_check_attrs;
    rt->module_loader_opaque = opaque;
}

void JS_SetDynamicImportFunc(JSRuntime *rt, JSDynamicImportFunc *func,
                             void *opaque)
{
    rt->dynamic_import = func;
    rt->dynamic_import_opaque = opaque;
}

void JS_SetImportCallFunc(JSRuntime *rt, JSImportCallFunc *func, void *opaque)
{
    rt->import_call = func;
    rt->import_call_opaque = opaque;
}

void JS_SetImportMetaFunc(JSRuntime *rt, JSImportMetaFunc *func, void *opaque)
{
    rt->import_meta = func;
    rt->import_meta_opaque = opaque;
}

void JS_SetModuleNormalizeFunc2(JSRuntime *rt,
                                JSModuleNormalizeFunc2 *module_normalize)
{
    rt->module_normalize_has_attr = true;
    rt->normalize_u.module_normalize_func2 = module_normalize;
}

int JS_SetModulePrivateValue(JSContext *ctx, JSModuleDef *m, JSValue val)
{
    WriteBarrier_setOwned(ctx->rt, &m->private_value, m, val);
    return 0;
}

JSValue JS_GetModulePrivateValue(JSContext *ctx, JSModuleDef *m)
{
    return js_dup(WriteBarrier_get(&m->private_value));
}

/* default module filename normalizer */
static char *js_default_module_normalize_name(JSContext *ctx,
                                              const char *base_name,
                                              const char *name)
{
    char *filename, *p;
    const char *r;
    int cap;
    int len;

    if (name[0] != '.') {
        /* if no initial dot, the module name is not modified */
        return js_strdup(ctx, name);
    }

    r = strrchr(base_name, '/');
    if (r)
        len = r - base_name;
    else
        len = 0;

    cap = len + strlen(name) + 1 + 1;
    filename = js_malloc(ctx, cap);
    if (!filename)
        return NULL;
    memcpy(filename, base_name, len);
    filename[len] = '\0';

    /* we only normalize the leading '..' or '.' */
    r = name;
    for(;;) {
        if (r[0] == '.' && r[1] == '/') {
            r += 2;
        } else if (r[0] == '.' && r[1] == '.' && r[2] == '/') {
            /* remove the last path element of filename, except if "."
               or ".." */
            if (filename[0] == '\0')
                break;
            p = strrchr(filename, '/');
            if (!p)
                p = filename;
            else
                p++;
            if (!strcmp(p, ".") || !strcmp(p, ".."))
                break;
            if (p > filename)
                p--;
            *p = '\0';
            r += 3;
        } else {
            break;
        }
    }
    if (filename[0] != '\0')
        js__pstrcat(filename, cap, "/");
    js__pstrcat(filename, cap, r);
    //    printf("normalize: %s %s -> %s\n", base_name, name, filename);
    return filename;
}

// 1 if the attributes have the same keys and values, 0 if not,
// -1 on exception. Undefined is the empty set.
static int js_module_attributes_equal(JSContext *ctx, JSValueConst attr1,
                                      JSValueConst attr2)
{
    JSPropertyEnum *tab = NULL;
    uint32_t len = 0, len2 = 0, i;
    JSValue v1, v2;
    JSAtom a1, a2;
    int res;

    if (JS_IsObject(attr1)) {
        if (JS_GetOwnPropertyNames(ctx, &tab, &len, attr1,
                                   JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0)
            return -1;
    }
    if (JS_IsObject(attr2)) {
        JSPropertyEnum *tab2 = NULL;
        if (JS_GetOwnPropertyNames(ctx, &tab2, &len2, attr2,
                                   JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0) {
            res = -1;
            goto done;
        }
        js_free_prop_enum(ctx, tab2, len2);
    }
    res = 0;
    if (len != len2)
        goto done;
    for (i = 0; i < len; i++) {
        v1 = JS_GetProperty(ctx, attr1, tab[i].atom);
        if (JS_IsException(v1)) {
            res = -1;
            goto done;
        }
        v2 = JS_GetProperty(ctx, attr2, tab[i].atom);
        if (JS_IsException(v2)) {
            JS_FreeValue(ctx, v1);
            res = -1;
            goto done;
        }
        if (JS_IsUndefined(v2)) {
            // undefined means absent
            JS_FreeValue(ctx, v1);
            goto done;
        }
        a1 = JS_ValueToAtom(ctx, v1);
        a2 = JS_ValueToAtom(ctx, v2);
        JS_FreeValue(ctx, v1);
        JS_FreeValue(ctx, v2);
        if (a1 == JS_ATOM_NULL || a2 == JS_ATOM_NULL) {
            JS_FreeAtom(ctx, a1);
            JS_FreeAtom(ctx, a2);
            res = -1;
            goto done;
        }
        res = (a1 == a2);
        JS_FreeAtom(ctx, a1);
        JS_FreeAtom(ctx, a2);
        if (!res)
            goto done;
    }
    res = 1;
done:
    js_free_prop_enum(ctx, tab, len);
    return res;
}

static JSModuleDef *js_find_loaded_module(JSContext *ctx, JSAtom name,
                                          JSValueConst attributes)
{
    struct list_head *el;
    JSModuleDef *m;
    int eq;

    /* first look at the loaded modules */
    list_for_each(el, &ctx->loaded_modules) {
        m = list_entry(el, JSModuleDef, link);
        if (m->module_name == name) {
            eq = js_module_attributes_equal(ctx, WriteBarrier_get(&m->attributes), attributes);
            if (eq < 0)
                return NULL; /* exception */
            if (eq)
                return m;
        }
    }
    return NULL;
}

static JSModuleDef *js_find_loaded_module_by_name(JSContext *ctx, JSAtom name)
{
    struct list_head *el;
    JSModuleDef *m;

    list_for_each(el, &ctx->loaded_modules) {
        m = list_entry(el, JSModuleDef, link);
        if (m->module_name == name)
            return m;
    }
    return NULL;
}

/* return NULL in case of exception (e.g. module could not be loaded) */
/* `base_cname` and `cname1` may be pure ASCII or UTF-8 encoded */
static JSModuleDef *js_host_resolve_imported_module(JSContext *ctx,
                                                    const char *base_cname,
                                                    const char *cname1,
                                                    JSValueConst attributes)
{
    JSRuntime *rt = ctx->rt;
    JSModuleDef *m;
    char *cname;
    JSAtom module_name;

    if (!rt->normalize_u.module_normalize_func && !rt->normalize_u.module_normalize_func2) {
        cname = js_default_module_normalize_name(ctx, base_cname, cname1);
    } else if (rt->module_normalize_has_attr) {
        cname = rt->normalize_u.module_normalize_func2(ctx, base_cname, cname1,
                                                       attributes,
                                                       rt->module_loader_opaque);
    } else {
        cname = rt->normalize_u.module_normalize_func(ctx, base_cname, cname1,
                                                      rt->module_loader_opaque);
    }
    if (!cname)
        return NULL;

    module_name = JS_NewAtom(ctx, cname);
    if (module_name == JS_ATOM_NULL) {
        js_free(ctx, cname);
        return NULL;
    }

    /* first look at the loaded modules */
    m = js_find_loaded_module(ctx, module_name, attributes);
    if (m) {
        js_free(ctx, cname);
        JS_FreeAtom(ctx, module_name);
        return m;
    }
    if (JS_HasException(ctx)) {
        js_free(ctx, cname);
        JS_FreeAtom(ctx, module_name);
        return NULL;
    }

    JS_FreeAtom(ctx, module_name);

    /* load the module */
    if (!rt->u.module_loader_func) {
        /* XXX: use a syntax error ? */
        // XXX: update JS_DetectModule when you change this
        JS_ThrowReferenceError(ctx, "could not load module '%s'",
                               cname);
        js_free(ctx, cname);
        return NULL;
    }

    if (rt->module_loader_has_attr) {
        m = rt->u.module_loader_func2(ctx, cname, rt->module_loader_opaque, attributes);
    } else {
        m = rt->u.module_loader_func(ctx, cname, rt->module_loader_opaque);
    }
    // a text module and a JS module can have the same name, see
    // js_find_loaded_module()
    if (m && JS_IsObject(attributes) && JS_IsUndefined(WriteBarrier_get(&m->attributes)))
        WriteBarrier_set(ctx->rt, &m->attributes, m, attributes);
    js_free(ctx, cname);
    return m;
}

static JSModuleDef *js_host_resolve_imported_module_atom(JSContext *ctx,
                                                         JSAtom base_module_name,
                                                         JSAtom module_name1,
                                                         JSValueConst attributes)
{
    const char *base_cname, *cname;
    JSModuleDef *m;

    base_cname = JS_AtomToCString(ctx, base_module_name);
    if (!base_cname)
        return NULL;
    cname = JS_AtomToCString(ctx, module_name1);
    if (!cname) {
        JS_FreeCString(ctx, base_cname);
        return NULL;
    }
    m = js_host_resolve_imported_module(ctx, base_cname, cname, attributes);
    JS_FreeCString(ctx, base_cname);
    JS_FreeCString(ctx, cname);
    return m;
}

typedef struct JSResolveEntry {
    JSModuleDef *module;
    JSAtom name;
} JSResolveEntry;

typedef struct JSResolveState {
    JSResolveEntry *array;
    int size;
    int count;
} JSResolveState;

static int find_resolve_entry(JSResolveState *s,
                              JSModuleDef *m, JSAtom name)
{
    int i;
    for(i = 0; i < s->count; i++) {
        JSResolveEntry *re = &s->array[i];
        if (re->module == m && re->name == name)
            return i;
    }
    return -1;
}

static int add_resolve_entry(JSContext *ctx, JSResolveState *s,
                             JSModuleDef *m, JSAtom name)
{
    JSResolveEntry *re;

    if (js_resize_array(ctx, (void **)&s->array,
                        sizeof(JSResolveEntry),
                        &s->size, s->count + 1))
        return -1;
    re = &s->array[s->count++];
    re->module = m;
    re->name = JS_DupAtom(ctx, name);
    return 0;
}

typedef enum JSResolveResultEnum {
    JS_RESOLVE_RES_EXCEPTION = -1, /* memory alloc error */
    JS_RESOLVE_RES_FOUND = 0,
    JS_RESOLVE_RES_NOT_FOUND,
    JS_RESOLVE_RES_CIRCULAR,
    JS_RESOLVE_RES_AMBIGUOUS,
} JSResolveResultEnum;

/// The request behind an export that is the namespace of another module: `export * as a from 'b'`, or `import * as a from 'b'; export { a }`.
static JSReqModuleEntry *js_exported_namespace(JSModuleDef *m, JSExportEntry *me)
{
    int i;

    if (me->local_name == JS_ATOM__star_)
        return &m->req_module_entries[me->u.req_module_idx];
    for(i = 0; i < m->import_entries_count; i++) {
        JSImportEntry *mi = &m->import_entries[i];
        if (mi->import_name == JS_ATOM__star_ && mi->var_idx == me->u.local.var_idx)
            return &m->req_module_entries[mi->req_module_idx];
    }
    return NULL;
}

/// Whether two modules export the same binding. A namespace is the same whoever exports it.
static bool js_is_same_export(JSModuleDef *m1, JSExportEntry *me1,
                              JSModuleDef *m2, JSExportEntry *me2)
{
    JSReqModuleEntry *rme1 = js_exported_namespace(m1, me1);
    JSReqModuleEntry *rme2 = js_exported_namespace(m2, me2);

    if (rme1 && rme2)
        return rme1->module == rme2->module && rme1->phase == rme2->phase;
    return me1 == me2 || (!rme1 && !rme2 && m1 == m2 && !m1->init_func &&
                          me1->u.local.var_idx >= 0 && me1->u.local.var_idx == me2->u.local.var_idx);
}

static JSResolveResultEnum js_resolve_export1(JSContext *ctx,
                                              JSModuleDef **pmodule,
                                              JSExportEntry **pme,
                                              JSModuleDef *m,
                                              JSAtom export_name,
                                              JSResolveState *s)
{
    JSExportEntry *me;

    *pmodule = NULL;
    *pme = NULL;
    if (find_resolve_entry(s, m, export_name) >= 0)
        return JS_RESOLVE_RES_CIRCULAR;
    if (js_check_native_recursion(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return JS_RESOLVE_RES_EXCEPTION;
    }
    if (add_resolve_entry(ctx, s, m, export_name) < 0)
        return JS_RESOLVE_RES_EXCEPTION;
    me = find_export_entry(ctx, m, export_name);
    if (me) {
        if (me->export_type == JS_EXPORT_TYPE_LOCAL) {
            /* local export */
            *pmodule = m;
            *pme = me;
            return JS_RESOLVE_RES_FOUND;
        } else {
            /* indirect export */
            JSModuleDef *m1;
            m1 = m->req_module_entries[me->u.req_module_idx].module;
            if (me->local_name == JS_ATOM__star_) {
                /* export ns from */
                *pmodule = m;
                *pme = me;
                return JS_RESOLVE_RES_FOUND;
            } else {
                return js_resolve_export1(ctx, pmodule, pme, m1,
                                          me->local_name, s);
            }
        }
    } else {
        if (export_name != JS_ATOM_default) {
            /* not found in direct or indirect exports: try star exports */
            int i;

            for(i = 0; i < m->star_export_entries_count; i++) {
                JSStarExportEntry *se = &m->star_export_entries[i];
                JSModuleDef *m1, *res_m;
                JSExportEntry *res_me;
                JSResolveResultEnum ret;

                m1 = m->req_module_entries[se->req_module_idx].module;
                ret = js_resolve_export1(ctx, &res_m, &res_me, m1,
                                         export_name, s);
                if (ret == JS_RESOLVE_RES_AMBIGUOUS ||
                    ret == JS_RESOLVE_RES_EXCEPTION) {
                    return ret;
                } else if (ret == JS_RESOLVE_RES_FOUND) {
                    if (*pme != NULL) {
                        if (!js_is_same_export(*pmodule, *pme, res_m, res_me)) {
                            *pmodule = NULL;
                            *pme = NULL;
                            return JS_RESOLVE_RES_AMBIGUOUS;
                        }
                    } else {
                        *pmodule = res_m;
                        *pme = res_me;
                    }
                }
            }
            if (*pme != NULL)
                return JS_RESOLVE_RES_FOUND;
        }
        return JS_RESOLVE_RES_NOT_FOUND;
    }
}

/* If the return value is JS_RESOLVE_RES_FOUND, return the module
  (*pmodule) and the corresponding local export entry
  (*pme). Otherwise return (NULL, NULL) */
static JSResolveResultEnum js_resolve_export(JSContext *ctx,
                                             JSModuleDef **pmodule,
                                             JSExportEntry **pme,
                                             JSModuleDef *m,
                                             JSAtom export_name)
{
    JSResolveState ss, *s = &ss;
    int i;
    JSResolveResultEnum ret;

    s->array = NULL;
    s->size = 0;
    s->count = 0;

    ret = js_resolve_export1(ctx, pmodule, pme, m, export_name, s);

    for(i = 0; i < s->count; i++)
        JS_FreeAtom(ctx, s->array[i].name);
    js_free(ctx, s->array);

    return ret;
}

static JSVarRef *js_get_local_export_var_ref1(JSContext *ctx, JSModuleDef *m,
                                              JSExportEntry *me,
                                              JSResolveState *s)
{
    JSVarRef *var_ref = me->u.local.var_ref;
    int i;

    if (!var_ref) {
        JSObject *p = JS_VALUE_GET_OBJ(WriteBarrier_get(&m->func_obj));
        var_ref = p->u.func.var_refs[me->u.local.var_idx];
    }
    if (var_ref)
        return var_ref;
    // re-exported import that isn't linked yet; follow the import alias
    for(i = 0; i < m->import_entries_count; i++) {
        JSImportEntry *mi = &m->import_entries[i];
        JSModuleDef *m1, *res_m;
        JSExportEntry *res_me;

        if (mi->var_idx != me->u.local.var_idx)
            continue;
        if (find_resolve_entry(s, m, mi->import_name) >= 0)
            return NULL;
        if (add_resolve_entry(ctx, s, m, mi->import_name) < 0)
            return NULL;
        m1 = m->req_module_entries[mi->req_module_idx].module;
        if (js_resolve_export1(ctx, &res_m, &res_me, m1, mi->import_name, s) ==
                JS_RESOLVE_RES_FOUND &&
            res_me->local_name != JS_ATOM__star_) {
            if (js_check_native_recursion(ctx->rt, 0)) {
                JS_ThrowStackOverflow(ctx);
                return NULL;
            }
            return js_get_local_export_var_ref1(ctx, res_m, res_me, s);
        }
        break;
    }
    return NULL;
}

// follows the import alias if the export isn't linked yet; NULL if
// unresolvable, e.g. a re-export cycle
static JSVarRef *js_get_local_export_var_ref(JSContext *ctx, JSModuleDef *m,
                                             JSExportEntry *me)
{
    JSResolveState ss, *s = &ss;
    JSVarRef *var_ref;
    int i;

    s->array = NULL;
    s->size = 0;
    s->count = 0;
    var_ref = js_get_local_export_var_ref1(ctx, m, me, s);
    for(i = 0; i < s->count; i++)
        JS_FreeAtom(ctx, s->array[i].name);
    js_free(ctx, s->array);
    return var_ref;
}

static void js_resolve_export_throw_error(JSContext *ctx,
                                          JSResolveResultEnum res,
                                          JSModuleDef *m, JSAtom export_name)
{
    char buf1[ATOM_GET_STR_BUF_SIZE];
    char buf2[ATOM_GET_STR_BUF_SIZE];
    switch(res) {
    case JS_RESOLVE_RES_EXCEPTION:
        break;
    default:
    case JS_RESOLVE_RES_NOT_FOUND:
        JS_ThrowSyntaxError(ctx, "Could not find export '%s' in module '%s'",
                            JS_AtomGetStr(ctx, buf1, sizeof(buf1), export_name),
                            JS_AtomGetStr(ctx, buf2, sizeof(buf2), m->module_name));
        break;
    case JS_RESOLVE_RES_CIRCULAR:
        JS_ThrowSyntaxError(ctx, "circular reference when looking for export '%s' in module '%s'",
                            JS_AtomGetStr(ctx, buf1, sizeof(buf1), export_name),
                            JS_AtomGetStr(ctx, buf2, sizeof(buf2), m->module_name));
        break;
    case JS_RESOLVE_RES_AMBIGUOUS:
        JS_ThrowSyntaxError(ctx, "export '%s' in module '%s' is ambiguous",
                            JS_AtomGetStr(ctx, buf1, sizeof(buf1), export_name),
                            JS_AtomGetStr(ctx, buf2, sizeof(buf2), m->module_name));
        break;
    }
}


typedef enum {
    EXPORTED_NAME_AMBIGUOUS,
    EXPORTED_NAME_NORMAL,
    EXPORTED_NAME_NS,
    EXPORTED_NAME_UNREAD,
} ExportedNameEntryEnum;

typedef struct ExportedNameEntry {
    JSAtom export_name;
    ExportedNameEntryEnum export_type;
    union {
        JSExportEntry *me; /* using when the list is built */
        JSVarRef *var_ref; /* EXPORTED_NAME_NORMAL */
        JSModuleDef *module; /* for EXPORTED_NAME_NS and EXPORTED_NAME_UNREAD */
    } u;
} ExportedNameEntry;

typedef struct GetExportNamesState {
    JSModuleDef **modules;
    int modules_size;
    int modules_count;

    ExportedNameEntry *exported_names;
    int exported_names_size;
    int exported_names_count;
} GetExportNamesState;

static int find_exported_name(GetExportNamesState *s, JSAtom name)
{
    int i;
    for(i = 0; i < s->exported_names_count; i++) {
        if (s->exported_names[i].export_name == name)
            return i;
    }
    return -1;
}

static __exception int get_exported_names(JSContext *ctx,
                                          GetExportNamesState *s,
                                          JSModuleDef *m, bool from_star)
{
    ExportedNameEntry *en;
    int i, j;

    /* check circular reference */
    for(i = 0; i < s->modules_count; i++) {
        if (s->modules[i] == m)
            return 0;
    }
    if (js_check_native_recursion(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }
    if (js_resize_array(ctx, (void **)&s->modules, sizeof(s->modules[0]),
                        &s->modules_size, s->modules_count + 1))
        return -1;
    s->modules[s->modules_count++] = m;

    for(i = 0; i < m->export_entries_count; i++) {
        JSExportEntry *me = &m->export_entries[i];
        if (from_star && me->export_name == JS_ATOM_default)
            continue;
        j = find_exported_name(s, me->export_name);
        if (j < 0) {
            if (js_resize_array(ctx, (void **)&s->exported_names, sizeof(s->exported_names[0]),
                                &s->exported_names_size,
                                s->exported_names_count + 1))
                return -1;
            en = &s->exported_names[s->exported_names_count++];
            en->export_name = me->export_name;
            /* avoid a second lookup for simple module exports */
            if (from_star || me->export_type != JS_EXPORT_TYPE_LOCAL)
                en->u.me = NULL;
            else
                en->u.me = me;
        } else {
            en = &s->exported_names[j];
            en->u.me = NULL;
        }
    }
    for(i = 0; i < m->star_export_entries_count; i++) {
        JSStarExportEntry *se = &m->star_export_entries[i];
        JSModuleDef *m1;
        m1 = m->req_module_entries[se->req_module_idx].module;
        if (get_exported_names(ctx, s, m1, true))
            return -1;
    }
    return 0;
}

/* Unfortunately, the spec gives a different behavior from GetOwnProperty ! */
static int js_module_ns_has(JSContext *ctx, JSValueConst obj, JSAtom atom)
{
    return (find_own_property1(JS_VALUE_GET_OBJ(obj), atom) != NULL) || js_is_es_module_atom(ctx->rt, atom);
}

/// What a namespace has no export for: `__esModule` is true once a script or `require()` has set it, as in Bun.
static JSValue js_module_ns_get(JSContext *ctx, JSValueConst obj, JSAtom atom, JSValueConst receiver)
{
    if (js_fields(JS_VALUE_GET_OBJ(obj), opaque) && js_is_es_module_atom(ctx->rt, atom))
        return JS_TRUE;
    return JS_UNDEFINED;
}

static const JSClassExoticMethods js_module_ns_exotic_methods = {
    .has_property = js_module_ns_has,
    .get_property = js_module_ns_get,
};

static int exported_names_cmp(const void *p1, const void *p2, void *opaque)
{
    JSContext *ctx = opaque;
    const ExportedNameEntry *me1 = p1;
    const ExportedNameEntry *me2 = p2;
    JSValue str1, str2;
    int ret;

    /* XXX: should avoid allocation memory in atom comparison */
    str1 = JS_AtomToString(ctx, me1->export_name);
    str2 = JS_AtomToString(ctx, me2->export_name);
    if (JS_IsException(str1) || JS_IsException(str2)) {
        /* XXX: raise an error ? */
        ret = 0;
    } else {
        ret = js_string_compare(JS_VALUE_GET_STRING(str1),
                                JS_VALUE_GET_STRING(str2));
    }
    JS_FreeValue(ctx, str1);
    JS_FreeValue(ctx, str2);
    return ret;
}

static JSValue js_throw_no_module_source(JSContext *ctx, JSAtom module_name)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    return JS_ThrowSyntaxError(ctx, "Source phase import object is not defined for module '%s'",
                               JS_AtomGetStr(ctx, buf, sizeof(buf), module_name));
}

static JSValue js_module_ns_autoinit(JSContext *ctx, JSObject *p, JSAtom atom,
                                     void *opaque)
{
    JSModuleDef *m = opaque;
    return JS_GetModuleNamespace(ctx, m);
}

static JSValue js_build_module_ns(JSContext *ctx, JSModuleDef *m)
{
    JSValue obj;
    JSObject *p;
    GetExportNamesState s_s, *s = &s_s;
    int i, ret;
    JSProperty *pr;

    obj = JS_NewObjectClass(ctx, JS_CLASS_MODULE_NS);
    if (JS_IsException(obj))
        return obj;
    p = JS_VALUE_GET_OBJ(obj);

    memset(s, 0, sizeof(*s));
    ret = get_exported_names(ctx, s, m, false);
    js_free(ctx, s->modules);
    if (ret)
        goto fail;

    /* Resolve the exported names. The ambiguous exports are removed */
    for(i = 0; i < s->exported_names_count; i++) {
        ExportedNameEntry *en = &s->exported_names[i];
        JSResolveResultEnum res;
        JSExportEntry *res_me;
        JSModuleDef *res_m;

        if (en->u.me) {
            res_me = en->u.me; /* fast case: no resolution needed */
            res_m = m;
            res = JS_RESOLVE_RES_FOUND;
        } else {
            res = js_resolve_export(ctx, &res_m, &res_me, m,
                                    en->export_name);
        }
        if (res != JS_RESOLVE_RES_FOUND) {
            if (res != JS_RESOLVE_RES_AMBIGUOUS) {
                // the binding is missing from the target module
                JSExportEntry *me = find_export_entry(ctx, m, en->export_name);
                if (me && me->export_type == JS_EXPORT_TYPE_INDIRECT &&
                    me->local_name != JS_ATOM__star_) {
                    JSModuleDef *m1 =
                        m->req_module_entries[me->u.req_module_idx].module;
                    js_resolve_export_throw_error(ctx, res, m1, me->local_name);
                } else {
                    js_resolve_export_throw_error(ctx, res, m, en->export_name);
                }
                goto fail;
            }
            en->export_type = EXPORTED_NAME_AMBIGUOUS;
        } else {
            if (res_me->local_name == JS_ATOM__star_) {
                en->export_type = EXPORTED_NAME_NS;
                en->u.module = res_m->req_module_entries[res_me->u.req_module_idx].module;
            } else {
                en->export_type = EXPORTED_NAME_NORMAL;
                // NULL slot means cyclic re-export of an import
                en->u.var_ref = js_get_local_export_var_ref(ctx, res_m, res_me);
                if (!en->u.var_ref && JS_HasException(ctx))
                    goto fail;
                if (res_m->read_export && en->u.var_ref && JS_IsUninitialized(*en->u.var_ref->pvalue)) {
                    en->export_type = EXPORTED_NAME_UNREAD;
                    en->u.module = res_m;
                }
            }
        }
    }

    /* sort the exported names */
    rqsort(s->exported_names, s->exported_names_count,
           sizeof(s->exported_names[0]), exported_names_cmp, ctx);

    for(i = 0; i < s->exported_names_count; i++) {
        ExportedNameEntry *en = &s->exported_names[i];
        switch(en->export_type) {
        case EXPORTED_NAME_NORMAL:
            {
                JSVarRef *var_ref = en->u.var_ref;
                if (!var_ref) {
                    js_resolve_export_throw_error(ctx, JS_RESOLVE_RES_CIRCULAR,
                                                  m, en->export_name);
                    goto fail;
                }
                pr = add_property(ctx, p, en->export_name,
                                  JS_PROP_ENUMERABLE | JS_PROP_WRITABLE |
                                  JS_PROP_VARREF);
                if (!pr)
                    goto fail;
                JS_REF_COUNT_INC(var_ref);
                pr->u.var_ref = var_ref;
            }
            break;
        case EXPORTED_NAME_UNREAD:
            if (JS_DefineAutoInitProperty(ctx, obj, en->export_name, JS_AUTOINIT_ID_HOST,
                                          (void *)en->u.module->read_export,
                                          JS_PROP_ENUMERABLE | JS_PROP_WRITABLE) < 0)
                goto fail;
            break;
        case EXPORTED_NAME_NS:
            /* the exported namespace must be created on demand */
            if (JS_DefineAutoInitProperty(ctx, obj,
                                          en->export_name,
                                          JS_AUTOINIT_ID_MODULE_NS,
                                          en->u.module, JS_PROP_ENUMERABLE | JS_PROP_WRITABLE) < 0)
                goto fail;
            break;
        default:
            break;
        }
    }

    if (JS_DefinePropertyValue(ctx, obj, JS_ATOM_Symbol_toStringTag,
                               JS_AtomToString(ctx, JS_ATOM_Module),
                               0) < 0)
        goto fail;
    js_free(ctx, s->exported_names);

    js_set_flag(p, JSObjectFlag_extensible, false);
    return obj;
 fail:
    js_free(ctx, s->exported_names);
    JS_FreeValue(ctx, obj);
    return JS_EXCEPTION;
}

JSValue JS_GetModuleNamespace(JSContext *ctx, JSModuleDef *m)
{
    if (JS_IsUndefined(WriteBarrier_get(&m->module_ns))) {
        JSValue val;
        val = js_build_module_ns(ctx, m);
        if (JS_IsException(val))
            return JS_EXCEPTION;
        WriteBarrier_setOwned(ctx->rt, &m->module_ns, m, val);
    }
    return js_dup(WriteBarrier_get(&m->module_ns));
}

static __exception int js_evaluate_deferred_module(JSContext *ctx, JSModuleDef *m);
static JSValue JS_NewModuleValue(JSContext *ctx, JSModuleDef *m);

static void js_deferred_module_ns_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSModuleDef *m = js_fields(JS_VALUE_GET_OBJ(val), opaque);
    if (m)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_MODULE, m));
}

/// IsSymbolLikeNamespaceKey of the specification.
static bool js_deferred_ns_is_symbol_like(JSContext *ctx, JSAtom prop)
{
    return prop == JS_ATOM_then || JS_AtomGetKind(ctx, prop) != JS_ATOM_KIND_STRING;
}

/// The namespace with the exports. The module has run then.
static JSValue js_deferred_ns_evaluate(JSContext *ctx, JSValueConst obj)
{
    JSModuleDef *m = js_fields(JS_VALUE_GET_OBJ(obj), opaque);
    if (js_evaluate_deferred_module(ctx, m))
        return JS_EXCEPTION;
    return JS_GetModuleNamespace(ctx, m);
}

static int js_deferred_ns_get_own_property(JSContext *ctx, JSPropertyDescriptor *desc,
                                           JSValueConst obj, JSAtom prop)
{
    JSValue ns;
    int ret;

    if (js_deferred_ns_is_symbol_like(ctx, prop))
        return false;
    ns = js_deferred_ns_evaluate(ctx, obj);
    if (JS_IsException(ns))
        return -1;
    ret = JS_GetOwnPropertyInternal(ctx, desc, JS_VALUE_GET_OBJ(ns), prop);
    JS_FreeValue(ctx, ns);
    return ret;
}

static int js_deferred_ns_get_own_property_names(JSContext *ctx, JSPropertyEnum **ptab,
                                                 uint32_t *plen, JSValueConst obj)
{
    JSValue ns;
    int ret;

    ns = js_deferred_ns_evaluate(ctx, obj);
    if (JS_IsException(ns))
        return -1;
    ret = JS_GetOwnPropertyNamesInternal(ctx, ptab, plen, JS_VALUE_GET_OBJ(ns),
                                         JS_GPN_STRING_MASK);
    JS_FreeValue(ctx, ns);
    return ret;
}

static int js_deferred_ns_delete_property(JSContext *ctx, JSValueConst obj, JSAtom prop)
{
    int ret = js_deferred_ns_get_own_property(ctx, NULL, obj, prop);
    return ret < 0 ? ret : !ret;
}

static int js_deferred_ns_define_own_property(JSContext *ctx, JSValueConst obj,
                                              JSAtom prop, JSValueConst val,
                                              JSValueConst getter, JSValueConst setter,
                                              int flags)
{
    JSValue ns;
    int ret;

    if (js_deferred_ns_is_symbol_like(ctx, prop))
        return JS_ThrowTypeErrorOrFalse(ctx, flags, "Attempting to define property on object that is not extensible.");
    ns = js_deferred_ns_evaluate(ctx, obj);
    if (JS_IsException(ns))
        return -1;
    ret = JS_DefineProperty(ctx, ns, prop, val, getter, setter, flags);
    JS_FreeValue(ctx, ns);
    return ret;
}

static int js_deferred_ns_has_property(JSContext *ctx, JSValueConst obj, JSAtom prop)
{
    if (js_deferred_ns_is_symbol_like(ctx, prop))
        return find_own_property1(JS_VALUE_GET_OBJ(obj), prop) != NULL;
    return js_deferred_ns_get_own_property(ctx, NULL, obj, prop);
}

static JSValue js_deferred_ns_get_property(JSContext *ctx, JSValueConst obj, JSAtom prop,
                                           JSValueConst receiver)
{
    JSValue ns, val;

    if (js_deferred_ns_is_symbol_like(ctx, prop))
        return JS_UNDEFINED;
    ns = js_deferred_ns_evaluate(ctx, obj);
    if (JS_IsException(ns))
        return ns;
    val = JS_GetProperty(ctx, ns, prop);
    JS_FreeValue(ctx, ns);
    return val;
}

static int js_deferred_ns_set_property(JSContext *ctx, JSValueConst obj, JSAtom prop,
                                       JSValueConst value, JSValueConst receiver, int flags)
{
    return JS_ThrowTypeErrorReadOnly(ctx, flags, prop);
}

static const JSClassExoticMethods js_deferred_module_ns_exotic_methods = {
    .get_own_property = js_deferred_ns_get_own_property,
    .get_own_property_names = js_deferred_ns_get_own_property_names,
    .delete_property = js_deferred_ns_delete_property,
    .define_own_property = js_deferred_ns_define_own_property,
    .has_property = js_deferred_ns_has_property,
    .get_property = js_deferred_ns_get_property,
    .set_property = js_deferred_ns_set_property,
};

JSValue JS_GetModuleNamespaceOfPhase(JSContext *ctx, JSModuleDef *m, JSImportPhase phase)
{
    JSValue obj;

    if (phase == JS_IMPORT_PHASE_SOURCE)
        return js_throw_no_module_source(ctx, m->module_name);
    if (phase != JS_IMPORT_PHASE_DEFER)
        return JS_GetModuleNamespace(ctx, m);
    if (JS_IsUndefined(WriteBarrier_get(&m->deferred_ns))) {
        obj = JS_NewObjectClass(ctx, JS_CLASS_DEFERRED_MODULE_NS);
        if (JS_IsException(obj))
            return obj;
        js_fields(JS_VALUE_GET_OBJ(obj), opaque) = JS_VALUE_GET_PTR(JS_NewModuleValue(ctx, m));
        if (JS_DefinePropertyValue(ctx, obj, JS_ATOM_Symbol_toStringTag,
                                   JS_NewString(ctx, "Deferred Module"),
                                   JS_PROP_NO_EXOTIC) < 0) {
            JS_FreeValue(ctx, obj);
            return JS_EXCEPTION;
        }
        js_set_flag(JS_VALUE_GET_OBJ(obj), JSObjectFlag_extensible, false);
        WriteBarrier_setOwned(ctx->rt, &m->deferred_ns, m, obj);
    }
    return js_dup(WriteBarrier_get(&m->deferred_ns));
}

#ifdef ENABLE_DUMPS // JS_DUMP_MODULE_RESOLVE
#define module_trace(ctx, ...) \
   do { \
     if (check_dump_flag(ctx->rt, JS_DUMP_MODULE_RESOLVE)) \
       printf(__VA_ARGS__); \
   } while (0)
#else
#define module_trace(...)
#endif

/* Load all the required modules for module 'm' */
static int js_resolve_module(JSContext *ctx, JSModuleDef *m)
{
    int i;
    JSModuleDef *m1;

    if (m->resolved)
        return 0;
    if (js_check_native_recursion(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }
#ifdef ENABLE_DUMPS // JS_DUMP_MODULE_RESOLVE
    if (check_dump_flag(ctx->rt, JS_DUMP_MODULE_RESOLVE)) {
        char buf1[ATOM_GET_STR_BUF_SIZE];
        printf("resolving module '%s':\n", JS_AtomGetStr(ctx, buf1, sizeof(buf1), m->module_name));
    }
#endif
    m->resolved = true;
    /* resolve each requested module */
    for(i = 0; i < m->req_module_entries_count; i++) {
        JSReqModuleEntry *rme = &m->req_module_entries[i];
        m1 = js_host_resolve_imported_module_atom(ctx, m->module_name,
                                                  rme->module_name,
                                                  WriteBarrier_get(&rme->attributes));
        if (!m1)
            goto fail;
        rme->module = m1;
        /* already done in js_host_resolve_imported_module() except if
           the module was loaded with JS_EvalBinary() */
        if (js_resolve_module(ctx, m1) < 0)
            goto fail;
    }
    return 0;
 fail:
    // the flag was set early to stop at import cycles
    m->resolved = false;
    return -1;
}

// Modules are marked as resolved before their requested modules are, so
// that import cycles terminate. When resolution then fails, a module in
// such a cycle is left marked as resolved although it requests, directly
// or not, a module that is not: reset those.
//
// 'failed', if not NULL, is a module about to be freed: also remove the
// pointers that other modules recorded to it. They are resolved again
// when they are next needed.
static void js_unresolve_modules(JSContext *ctx, JSModuleDef *failed)
{
    struct list_head *el;
    bool changed;
    int i;

    if (failed)
        failed->resolved = false;
    do {
        changed = false;
        list_for_each(el, &ctx->loaded_modules) {
            JSModuleDef *m = list_entry(el, JSModuleDef, link);
            if (!m->resolved)
                continue;
            for(i = 0; i < m->req_module_entries_count; i++) {
                JSModuleDef *m1 = m->req_module_entries[i].module;
                if (m1 && !m1->resolved) {
                    m->resolved = false;
                    changed = true;
                    break;
                }
            }
        }
    } while (changed);
    if (failed) {
        list_for_each(el, &ctx->loaded_modules) {
            JSModuleDef *m = list_entry(el, JSModuleDef, link);
            for(i = 0; i < m->req_module_entries_count; i++) {
                if (m->req_module_entries[i].module == failed)
                    m->req_module_entries[i].module = NULL;
            }
        }
    }
}

static JSVarRef *js_create_module_var(JSContext *ctx, bool is_lexical)
{
    JSVarRef *var_ref;
    var_ref = js_malloc(ctx, sizeof(JSVarRef));
    if (!var_ref)
        return NULL;
    JS_REF_COUNT(var_ref) = 1;
    if (is_lexical)
        var_ref->value = JS_UNINITIALIZED;
    else
        var_ref->value = JS_UNDEFINED;
    var_ref->pvalue = &var_ref->value;
    var_ref->is_detached = true;
    var_ref->is_coro = false;
    add_gc_object(ctx->rt, &var_ref->header, JS_GC_OBJ_TYPE_VAR_REF);
    return var_ref;
}

/* Create the <eval> function associated with the module */
static int js_create_module_bytecode_function(JSContext *ctx, JSModuleDef *m)
{
    JSFunctionBytecode *b;
    int i;
    JSVarRef **var_refs;
    JSValue func_obj, bfunc;
    JSObject *p;

    bfunc = WriteBarrier_get(&m->func_obj);
    func_obj = JS_NewObjectProtoClass(ctx, ctx->function_proto,
                                      JS_CLASS_BYTECODE_FUNCTION);

    if (JS_IsException(func_obj))
        return -1;
    b = JS_VALUE_GET_PTR(bfunc);

    p = JS_VALUE_GET_OBJ(func_obj);
    p->u.func.function_bytecode = b;
    JS_REF_COUNT_INC(b);
    p->u.func.home_object = NULL;
    p->u.func.var_refs = NULL;
    if (js_code_captured_count(b)) {
        var_refs = js_mallocz(ctx, sizeof(var_refs[0]) * js_code_captured_count(b));
        if (!var_refs)
            goto fail;
        p->u.func.var_refs = var_refs;

        /* create the global variables. The other variables are
           imported from other modules */
        for(i = 0; i < js_code_captured_count(b); i++) {
            const JSClosureVar *cv = js_listing_captured(b, i);
            JSVarRef *var_ref;
            if (cv->closure_type == JS_CLOSURE_MODULE_DECL) {
                var_ref = js_create_module_var(ctx, cv->is_lexical);
                if (!var_ref)
                    goto fail;

                module_trace(ctx, "local %d: %p\n", i, (void *)var_ref);

                var_refs[i] = var_ref;
            }
        }
    }
    WriteBarrier_setOwned(ctx->rt, &m->func_obj, m, func_obj);
    return 0;
 fail:
    JS_FreeValue(ctx, func_obj);
    return -1;
}

/// A module that is marked as created has everything that it imports created too, also when memory ran out on the way: then the marks of this
/// walk are taken back, and the next one goes over the same modules again and makes what is missing.
/* must be done before js_link_module() because of cyclic references */
static int js_create_module_function(JSContext *ctx, JSModuleDef *m)
{
    JSModuleDef **waiting = NULL;
    int count = 0, size = 0, at, i, res = -1;
    JSVarRef *var_ref;

    if (js_resize_array(ctx, (void **)&waiting, sizeof(*waiting), &size, 1))
        return -1;
    waiting[count++] = m;
    for (at = 0; at < count; at++) {
        m = waiting[at];
        if (m->func_created) {
            waiting[at] = NULL;
            continue;
        }
        if (js_resize_array(ctx, (void **)&waiting, sizeof(*waiting), &size, count + m->req_module_entries_count))
            goto done;

        if (m->init_func != NULL) {
            /* initialize the exported variables */
            for(i = 0; i < m->export_entries_count; i++) {
                JSExportEntry *me = &m->export_entries[i];
                if (me->export_type == JS_EXPORT_TYPE_LOCAL && !me->u.local.var_ref) {
                    var_ref = js_create_module_var(ctx, false);
                    if (!var_ref)
                        goto done;
                    me->u.local.var_ref = var_ref;
                }
            }
        } else if (JS_VALUE_GET_TAG(WriteBarrier_get(&m->func_obj)) == JS_TAG_FUNCTION_BYTECODE) {
            if (js_create_module_bytecode_function(ctx, m))
                goto done;
        }
        m->func_created = true;

        /* do it on the dependencies */

        for(i = 0; i < m->req_module_entries_count; i++) {
            JSReqModuleEntry *rme = &m->req_module_entries[i];
            if (rme->phase != JS_IMPORT_PHASE_SOURCE)
                waiting[count++] = rme->module;
        }
    }
    res = 0;
done:
    for(i = 0; res < 0 && i < at; i++)
        if (waiting[i])
            waiting[i]->func_created = false;
    js_free(ctx, waiting);
    return res;
}


static void js_replace_var_ref(JSContext *ctx, JSVarRef **slot, JSVarRef *var_ref)
{
    JSVarRef *old = *slot;

    *slot = var_ref;
    if (old)
        free_var_ref(ctx->rt, old);
}

/* Prepare a module to be executed by resolving all the imported
   variables. */
static int js_inner_module_linking(JSContext *ctx, JSModuleDef *m,
                                   JSModuleDef **pstack_top, int index)
{
    int i;
    JSImportEntry *mi;
    JSModuleDef *m1;
    JSVarRef **var_refs, *var_ref;
    JSObject *p;
    bool is_c_module;
    JSValue ret_val;

    if (js_check_stack_overflow(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }

#ifdef ENABLE_DUMPS // JS_DUMP_MODULE_RESOLVE
    if (check_dump_flag(ctx->rt, JS_DUMP_MODULE_RESOLVE)) {
        char buf1[ATOM_GET_STR_BUF_SIZE];
        printf("js_inner_module_linking '%s':\n", JS_AtomGetStr(ctx, buf1, sizeof(buf1), m->module_name));
    }
#endif

    if (m->status == JS_MODULE_STATUS_LINKING ||
        m->status == JS_MODULE_STATUS_LINKED ||
        m->status == JS_MODULE_STATUS_EVALUATING_ASYNC ||
        m->status == JS_MODULE_STATUS_EVALUATED)
        return index;

    assert(m->status == JS_MODULE_STATUS_UNLINKED);
    m->status = JS_MODULE_STATUS_LINKING;
    m->dfs_index = index;
    m->dfs_ancestor_index = index;
    index++;
    /* push 'm' on stack */
    m->stack_prev = *pstack_top;
    *pstack_top = m;

    for(i = 0; i < m->req_module_entries_count; i++) {
        JSReqModuleEntry *rme = &m->req_module_entries[i];
        m1 = rme->module;
        if (rme->phase == JS_IMPORT_PHASE_SOURCE) {
            js_throw_no_module_source(ctx, m1 ? m1->module_name : rme->module_name);
            goto fail;
        }
        index = js_inner_module_linking(ctx, m1, pstack_top, index);
        if (index < 0)
            goto fail;
        assert(m1->status == JS_MODULE_STATUS_LINKING ||
               m1->status == JS_MODULE_STATUS_LINKED ||
               m1->status == JS_MODULE_STATUS_EVALUATING_ASYNC ||
               m1->status == JS_MODULE_STATUS_EVALUATED);
        if (m1->status == JS_MODULE_STATUS_LINKING) {
            m->dfs_ancestor_index = min_int(m->dfs_ancestor_index,
                                            m1->dfs_ancestor_index);
        }
    }

#ifdef ENABLE_DUMPS // JS_DUMP_MODULE_RESOLVE
    if (check_dump_flag(ctx->rt, JS_DUMP_MODULE_RESOLVE)) {
        char buf1[ATOM_GET_STR_BUF_SIZE];
        printf("instantiating module '%s':\n", JS_AtomGetStr(ctx, buf1, sizeof(buf1), m->module_name));
    }
#endif
    /* check the indirect exports */
    for(i = 0; i < m->export_entries_count; i++) {
        JSExportEntry *me = &m->export_entries[i];
        if (me->export_type == JS_EXPORT_TYPE_INDIRECT &&
            me->local_name != JS_ATOM__star_) {
            JSResolveResultEnum ret;
            JSExportEntry *res_me;
            JSModuleDef *res_m, *m1;
            m1 = m->req_module_entries[me->u.req_module_idx].module;
            ret = js_resolve_export(ctx, &res_m, &res_me, m1, me->local_name);
            if (ret != JS_RESOLVE_RES_FOUND) {
                // the binding is missing from m1, report that one
                js_resolve_export_throw_error(ctx, ret, m1, me->local_name);
                goto fail;
            }
        }
    }

#ifdef ENABLE_DUMPS // JS_DUMP_MODULE_RESOLVE
    if (check_dump_flag(ctx->rt, JS_DUMP_MODULE_RESOLVE)) {
        printf("exported bindings:\n");
        for(i = 0; i < m->export_entries_count; i++) {
            JSExportEntry *me = &m->export_entries[i];
            printf(" name="); print_atom(ctx, me->export_name);
            printf(" local="); print_atom(ctx, me->local_name);
            printf(" type=%d idx=%d\n", me->export_type, me->u.local.var_idx);
        }
    }
#endif

    is_c_module = (m->init_func != NULL);

    if (!is_c_module) {
        p = JS_VALUE_GET_OBJ(WriteBarrier_get(&m->func_obj));
        var_refs = p->u.func.var_refs;

        int stops = 0;
        for(i = 0; i < m->import_entries_count; i++) {
            mi = &m->import_entries[i];
#ifdef ENABLE_DUMPS // JS_DUMP_MODULE_RESOLVE
            if (check_dump_flag(ctx->rt, JS_DUMP_MODULE_RESOLVE)) {
                printf("import var_idx=%d name=", mi->var_idx);
                print_atom(ctx, mi->import_name);
                printf(": ");
            }
#endif
            m1 = m->req_module_entries[mi->req_module_idx].module;
            if (mi->import_name == JS_ATOM__star_) {
                JSValue val;
                /* name space import */
                val = JS_GetModuleNamespaceOfPhase(ctx, m1,
                    m->req_module_entries[mi->req_module_idx].phase);
                if (JS_IsException(val))
                    goto fail;
                set_value(ctx, &var_refs[mi->var_idx]->value, val);

                module_trace(ctx, "namespace\n");

            } else {
                JSResolveResultEnum ret;
                JSExportEntry *res_me;
                JSModuleDef *res_m;

                ret = js_resolve_export(ctx, &res_m,
                                        &res_me, m1, mi->import_name);
                if (ret != JS_RESOLVE_RES_FOUND) {
                    js_resolve_export_throw_error(ctx, ret, m1, mi->import_name);
                    goto fail;
                }
                if (res_me->local_name == JS_ATOM__star_) {
                    JSValue val;
                    JSModuleDef *m2;
                    /* name space import from */
                    m2 = res_m->req_module_entries[res_me->u.req_module_idx].module;
                    val = JS_GetModuleNamespace(ctx, m2);
                    if (JS_IsException(val))
                        goto fail;
                    var_ref = js_create_module_var(ctx, true);
                    if (!var_ref) {
                        JS_FreeValue(ctx, val);
                        goto fail;
                    }
                    set_value(ctx, &var_ref->value, val);
                    js_replace_var_ref(ctx, &var_refs[mi->var_idx], var_ref);

                    module_trace(ctx, "namespace from\n");

                } else {
                    // NULL slot means cyclic re-export of an import
                    var_ref = js_get_local_export_var_ref(ctx, res_m, res_me);
                    if (!var_ref) {
                        if (JS_HasException(ctx))
                            goto fail;
                        char buf2[ATOM_GET_STR_BUF_SIZE];
                        char buf3[ATOM_GET_STR_BUF_SIZE];
                        JS_ThrowSyntaxError(ctx,
                            "circular import: binding '%s' is not resolvable in module '%s'",
                            JS_AtomGetStr(ctx, buf2, sizeof(buf2), mi->import_name),
                            JS_AtomGetStr(ctx, buf3, sizeof(buf3), res_m->module_name));
                        goto fail;
                    }
                    if (res_m->read_import && JS_IsUninitialized(*var_ref->pvalue)) {
                        int told = res_m->read_import(ctx, res_m, (int)(res_me - res_m->export_entries), m);
                        if (told < 0)
                            goto fail;
                        stops |= told > 0;
                    }
                    JS_REF_COUNT_INC(var_ref);
                    js_replace_var_ref(ctx, &var_refs[mi->var_idx], var_ref);

                    module_trace(ctx, "local export (var_ref=%p)\n", (void *)var_ref);
                }
            }
        }

        if (stops) {
            JS_ThrowInternalError(ctx, "exports have to be read before the linking");
            goto fail;
        }

        /* keep the exported variables in the module export entries (they
           are used when the eval function is deleted and cannot be
           initialized before in case imports are exported) */
        for(i = 0; i < m->export_entries_count; i++) {
            JSExportEntry *me = &m->export_entries[i];
            if (me->export_type == JS_EXPORT_TYPE_LOCAL && me->u.local.var_idx >= 0) {
                var_ref = var_refs[me->u.local.var_idx];
                JS_REF_COUNT_INC(var_ref);
                js_replace_var_ref(ctx, &me->u.local.var_ref, var_ref);
            }
        }

        /* initialize the global variables */
        ret_val = JS_Call(ctx, WriteBarrier_get(&m->func_obj), JS_TRUE, 0, NULL);
        if (JS_IsException(ret_val))
            goto fail;
        JS_FreeValue(ctx, ret_val);
    }

    assert(m->dfs_ancestor_index <= m->dfs_index);
    if (m->dfs_index == m->dfs_ancestor_index) {
        for(;;) {
            /* pop m1 from stack */
            m1 = *pstack_top;
            *pstack_top = m1->stack_prev;
            m1->status = JS_MODULE_STATUS_LINKED;
            if (m1 == m)
                break;
        }
    }

#ifdef ENABLE_DUMPS // JS_DUMP_MODULE_RESOLVE
    if (check_dump_flag(ctx->rt, JS_DUMP_MODULE_RESOLVE)) {
        printf("js_inner_module_linking done\n");
    }
#endif
    return index;
 fail:
    return -1;
}

/* Prepare a module to be executed by resolving all the imported
   variables. */
static int js_link_module(JSContext *ctx, JSModuleDef *m)
{
    JSModuleDef *stack_top, *m1;

#ifdef ENABLE_DUMPS // JS_DUMP_MODULE_RESOLVE
    if (check_dump_flag(ctx->rt, JS_DUMP_MODULE_RESOLVE)) {
        char buf1[ATOM_GET_STR_BUF_SIZE];
        printf("js_link_module '%s':\n", JS_AtomGetStr(ctx, buf1, sizeof(buf1), m->module_name));
    }
#endif
    assert(m->status == JS_MODULE_STATUS_UNLINKED ||
           m->status == JS_MODULE_STATUS_LINKED ||
           m->status == JS_MODULE_STATUS_EVALUATING_ASYNC ||
           m->status == JS_MODULE_STATUS_EVALUATED);
    stack_top = NULL;
    if (js_inner_module_linking(ctx, m, &stack_top, 0) < 0) {
        while (stack_top != NULL) {
            m1 = stack_top;
            assert(m1->status == JS_MODULE_STATUS_LINKING);
            m1->status = JS_MODULE_STATUS_UNLINKED;
            stack_top = m1->stack_prev;
        }
        return -1;
    }
    assert(stack_top == NULL);
    assert(m->status == JS_MODULE_STATUS_LINKED ||
           m->status == JS_MODULE_STATUS_EVALUATING_ASYNC ||
           m->status == JS_MODULE_STATUS_EVALUATED);
    return 0;
}

/* return JS_ATOM_NULL if the name cannot be found. Only works with
   not striped bytecode functions. */
/// The script or module that a function belongs to. The code of `eval` and `new Function` belongs to the one that made it.
static JSAtom js_script_of(const JSCode *b)
{
    return js_code_script(b);
}

/// The script or module whose code runs. JS_ATOM_NULL if there is none: a timer calls `eval` itself, or code of the host does. Only a function that has called another one can
/// have left.
static inline JSAtom js_running_script(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;

    bool has_called = false;
    for (JSWalk walk = js_walk_begin(rt); walk.frame; js_walk_next(&walk), has_called = true) {
        if (!walk.code)
            continue;
        int role = rt->role_of_frame ? rt->role_of_frame(&walk) : js_code_is(walk.code, JSCodeFlag_builtin) ? JS_FRAME_OF_HOST : JS_FRAME_OF_SCRIPT;
        if (role == JS_FRAME_HAS_LEFT && has_called)
            continue;
        return role == JS_FRAME_OF_HOST ? JS_ATOM_NULL : JS_DupAtom(ctx, js_script_of(walk.code));
    }
    return JS_ATOM_NULL;
}

JSAtom JS_GetScriptOrModuleName(JSContext *ctx, int n_stack_levels)
{
    JSWalk walk = js_walk_begin(ctx->rt);
    while (walk.frame && n_stack_levels-- > 0)
        js_walk_next(&walk);
    return walk.code ? JS_DupAtom(ctx, js_script_of(walk.code)) : JS_ATOM_NULL;
}

JSAtom JS_GetModuleName(JSContext *ctx, JSModuleDef *m)
{
    return JS_DupAtom(ctx, m->module_name);
}

JSValue JS_GetImportMeta(JSContext *ctx, JSModuleDef *m)
{
    JSValue obj;
    /* allocate meta_obj only if requested to save memory */
    obj = WriteBarrier_get(&m->meta_obj);
    if (JS_IsUndefined(obj)) {
        obj = JS_NewObjectProto(ctx, JS_NULL);
        if (JS_IsException(obj))
            return JS_EXCEPTION;
        WriteBarrier_setOwned(ctx->rt, &m->meta_obj, m, obj);
    }
    return js_dup(obj);
}

static JSValue js_import_meta(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    JSAtom filename;
    JSModuleDef *m;
    JSValue meta;

    if (rt->import_meta) {
        meta = rt->import_meta(ctx, js_walk_begin(rt).function,
                               false, rt->import_meta_opaque);
        if (!JS_IsUndefined(meta))
            return meta;
    }

    filename = JS_GetScriptOrModuleName(ctx, 0);
    if (filename == JS_ATOM_NULL)
        goto fail;

    /* XXX: inefficient, need to add a module or script pointer in
       JSFunctionBytecode */
    m = js_find_loaded_module_by_name(ctx, filename);
    JS_FreeAtom(ctx, filename);
    if (!m) {
    fail:
        JS_ThrowTypeError(ctx, "import.meta not supported in this context");
        return JS_EXCEPTION;
    }
    return JS_GetImportMeta(ctx, m);
}

static JSValue JS_NewModuleValue(JSContext *ctx, JSModuleDef *m)
{
    return js_dup(JS_MKPTR(JS_TAG_MODULE, m));
}

static JSValue js_load_module_rejected(JSContext *ctx, JSValueConst this_val,
                                       int argc, JSValueConst *argv, int magic,
                                       JSValueConst *func_data)
{
    JSValueConst *resolving_funcs = func_data;
    JSValueConst error;
    JSValue ret;

    /* XXX: check if the test is necessary */
    if (argc >= 1)
        error = argv[0];
    else
        error = JS_UNDEFINED;
    ret = JS_Call(ctx, resolving_funcs[1], JS_UNDEFINED, 1, &error);
    if (JS_IsException(ret))
        return JS_EXCEPTION;
    JS_FreeValue(ctx, ret);
    return JS_UNDEFINED;
}

static JSValue js_load_module_fulfilled(JSContext *ctx, JSValueConst this_val,
                                        int argc, JSValueConst *argv, int magic,
                                        JSValueConst *func_data)
{
    JSValueConst *resolving_funcs = func_data;
    JSModuleDef *m = JS_VALUE_GET_PTR(func_data[2]);
    JSValue ret, ns;

    /* return the module namespace */
    ns = JS_GetModuleNamespaceOfPhase(ctx, m, magic);
    if (JS_IsException(ns)) {
        JSValue err = JS_GetException(ctx);
        ret = js_load_module_rejected(ctx, JS_UNDEFINED, 1, vc(&err), 0, func_data);
        JS_FreeValue(ctx, err);
        return ret;
    }
    ret = JS_Call(ctx, resolving_funcs[0], JS_UNDEFINED, 1, vc(&ns));
    JS_FreeValue(ctx, ns);
    if (JS_IsException(ret))
        return JS_EXCEPTION;
    JS_FreeValue(ctx, ret);
    return JS_UNDEFINED;
}

/// A stop is no reason to reject the promise with: it stays pending, and the caller passes it on.
static void JS_LoadModuleInternal(JSContext *ctx, const char *basename,
                                  const char *filename,
                                  JSValueConst *resolving_funcs,
                                  JSValueConst attributes,
                                  JSImportPhase phase)
{
    JSValue evaluate_promise;
    JSModuleDef *m;
    JSValue ret, err, func_obj, evaluate_resolving_funcs[2];
    JSValueConst func_data[3];

    m = js_host_resolve_imported_module(ctx, basename, filename, attributes);
    if (!m)
        goto fail;

    if (js_resolve_module(ctx, m) < 0) {
        js_free_modules(ctx, JS_FREE_MODULE_NOT_RESOLVED);
        goto fail;
    }

    /* Evaluate the module code */
    if (phase == JS_IMPORT_PHASE_EVALUATION) {
        func_obj = JS_NewModuleValue(ctx, m);
        evaluate_promise = JS_EvalFunction(ctx, func_obj);
    } else {
        if (phase == JS_IMPORT_PHASE_DEFER &&
            (js_create_module_function(ctx, m) < 0 || js_link_module(ctx, m) < 0))
            goto fail;
        evaluate_promise = JS_EvaluateModuleOfPhase(ctx, m, phase);
    }
    if (JS_IsException(evaluate_promise)) {
    fail:
        if (js_is_stopped(ctx))
            return;
        err = JS_GetException(ctx);
        ret = JS_Call(ctx, resolving_funcs[1], JS_UNDEFINED, 1, vc(&err));
        JS_FreeValue(ctx, ret);
        JS_FreeValue(ctx, err);
        return;
    }

    func_obj = JS_NewModuleValue(ctx, m);
    func_data[0] = resolving_funcs[0];
    func_data[1] = resolving_funcs[1];
    func_data[2] = func_obj;
    if (JS_IsUndefined(evaluate_promise)) {
        ret = js_load_module_fulfilled(ctx, JS_UNDEFINED, 0, NULL, phase, func_data);
        JS_FreeValue(ctx, ret);
        JS_FreeValue(ctx, func_obj);
        return;
    }
    evaluate_resolving_funcs[0] = JS_NewCFunctionData(ctx, js_load_module_fulfilled, 0, phase, 3, func_data);
    evaluate_resolving_funcs[1] = JS_IsException(evaluate_resolving_funcs[0]) ? JS_EXCEPTION :
        JS_NewCFunctionData(ctx, js_load_module_rejected, 0, 0, 3, func_data);
    JS_FreeValue(ctx, func_obj);
    bool waits = !JS_IsException(evaluate_resolving_funcs[1]) &&
        js_promise_wait_for(ctx, evaluate_promise, vc(evaluate_resolving_funcs)) == 0;
    JS_FreeValue(ctx, evaluate_resolving_funcs[0]);
    JS_FreeValue(ctx, evaluate_resolving_funcs[1]);
    JS_FreeValue(ctx, evaluate_promise);
    if (!waits)
        goto fail;
}

/* Return a promise or an exception in case of memory error. */
JSValue JS_LoadModule(JSContext *ctx, const char *basename,
                      const char *filename, JSValueConst attributes)
{
    JSValue promise, resolving_funcs[2];

    promise = JS_NewPromiseCapability(ctx, resolving_funcs);
    if (JS_IsException(promise))
        return JS_EXCEPTION;
    JS_LoadModuleInternal(ctx, basename, filename, vc(resolving_funcs),
                          attributes, JS_IMPORT_PHASE_EVALUATION);
    JS_FreeValue(ctx, resolving_funcs[0]);
    JS_FreeValue(ctx, resolving_funcs[1]);
    if (js_is_stopped(ctx)) {
        JS_FreeValue(ctx, promise);
        return JS_EXCEPTION;
    }
    return promise;
}

static JSValue js_dynamic_import_job(JSContext *ctx,
                                     int argc, JSValueConst *argv)
{
    JSRuntime *rt = ctx->rt;
    JSValueConst *resolving_funcs = argv;
    JSValueConst basename_val = argv[2];
    JSValueConst specifier = argv[3];
    JSValueConst attributes = argv[4];
    JSImportPhase phase = JS_VALUE_GET_INT(argv[5]);
    JSValue ret, err, token = JS_UNDEFINED;
    const char *basename = NULL, *filename = NULL;

    if (!JS_IsString(basename_val)) {
        JS_ThrowTypeError(ctx, "no function filename for import()");
        goto exception;
    }
    basename = JS_ToCString(ctx, basename_val);
    if (!basename)
        goto exception;
    filename = JS_ToCString(ctx, specifier);
    if (!filename)
        goto exception;
    if (rt->dynamic_import && phase == JS_IMPORT_PHASE_EVALUATION) {
        token = JS_NewObjectProto(ctx, JS_NULL);
        if (JS_IsException(token))
            goto exception;
        if (JS_SetProperty(ctx, token, JS_ATOM_resolve,
                           js_dup(resolving_funcs[0])) < 0) {
            goto exception;
        }
        if (JS_SetProperty(ctx, token, JS_ATOM_reject,
                           js_dup(resolving_funcs[1])) < 0) {
            goto exception;
        }
        rt->dynamic_import(ctx, basename, filename, token, attributes,
                           rt->dynamic_import_opaque);
    } else {
        // fallback for legacy code
        JS_LoadModuleInternal(ctx, basename, filename, resolving_funcs,
                              attributes, phase);
    }
    JS_FreeCString(ctx, filename);
    JS_FreeCString(ctx, basename);
    return js_is_stopped(ctx) ? JS_EXCEPTION : JS_UNDEFINED;
 exception:
    if (js_is_stopped(ctx)) {
        JS_FreeValue(ctx, token);
        JS_FreeCString(ctx, basename);
        JS_FreeCString(ctx, filename);
        return JS_EXCEPTION;
    }
    err = JS_GetException(ctx);
    ret = JS_Call(ctx, resolving_funcs[1], JS_UNDEFINED, 1, vc(&err));
    JS_FreeValue(ctx, err);
    JS_FreeValue(ctx, token);
    JS_FreeCString(ctx, basename);
    JS_FreeCString(ctx, filename);
    if (JS_IsException(ret))
        return JS_EXCEPTION;
    JS_FreeValue(ctx, ret);
    return JS_UNDEFINED;
}

static JSValue js_dynamic_import(JSContext *ctx, JSValueConst specifier,
                                 JSValueConst options, JSImportPhase phase)
{
    JSAtom basename;
    JSValue promise, resolving_funcs[2], basename_val, err, ret;
    JSValue specifier_str = JS_UNDEFINED, attributes = JS_UNDEFINED;
    JSValue attributes_obj = JS_UNDEFINED;
    JSValue args[6];

    basename = JS_GetScriptOrModuleName(ctx, 0);
    if (basename == JS_ATOM_NULL)
        basename_val = JS_NULL;
    else
        basename_val = JS_AtomToValue(ctx, basename);
    JS_FreeAtom(ctx, basename);
    if (JS_IsException(basename_val))
        return basename_val;

    promise = JS_NewPromiseCapability(ctx, resolving_funcs);
    if (JS_IsException(promise)) {
        JS_FreeValue(ctx, basename_val);
        return promise;
    }

    /* the string conversion must occur here */
    specifier_str = JS_ToString(ctx, specifier);
    if (JS_IsException(specifier_str))
        goto exception;

    if (!JS_IsUndefined(options)) {
        if (!JS_IsObject(options)) {
            JS_ThrowTypeError(ctx, "options must be an object");
            goto exception;
        }
        attributes_obj = JS_GetProperty(ctx, options, JS_ATOM_with);
        if (JS_IsException(attributes_obj))
            goto exception;
        if (!JS_IsUndefined(attributes_obj)) {
            JSPropertyEnum *atoms;
            uint32_t atoms_len, i;
            JSValue val;

            if (!JS_IsObject(attributes_obj)) {
                JS_ThrowTypeError(ctx, "options.with must be an object");
                goto exception;
            }
            attributes = JS_NewObjectProto(ctx, JS_NULL);
            if (JS_IsException(attributes))
                goto exception;
            if (JS_GetOwnPropertyNamesInternal(ctx, &atoms, &atoms_len, JS_VALUE_GET_OBJ(attributes_obj),
                                               JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY)) {
                goto exception;
            }
            for(i = 0; i < atoms_len; i++) {
                val = JS_GetProperty(ctx, attributes_obj, atoms[i].atom);
                if (JS_IsException(val))
                    goto exception1;
                if (!JS_IsString(val)) {
                    JS_FreeValue(ctx, val);
                    JS_ThrowTypeError(ctx, "module attribute values must be strings");
                    goto exception1;
                }
                if (JS_DefinePropertyValue(ctx, attributes, atoms[i].atom, val,
                                           JS_PROP_C_W_E) < 0) {
                exception1:
                    JS_FreePropertyEnum(ctx, atoms, atoms_len);
                    goto exception;
                }
            }
            JS_FreePropertyEnum(ctx, atoms, atoms_len);
            if (ctx->rt->module_check_attrs &&
                ctx->rt->module_check_attrs(ctx, ctx->rt->module_loader_opaque, attributes) < 0) {
                goto exception;
            }
            JS_FreeValue(ctx, attributes_obj);
            attributes_obj = JS_UNDEFINED;
        }
    }

    args[0] = resolving_funcs[0];
    args[1] = resolving_funcs[1];
    args[2] = basename_val;
    args[3] = specifier_str;
    args[4] = attributes;
    args[5] = js_int32(phase);

    if (ctx->rt->import_call) {
        if (ctx->rt->import_call(ctx, js_walk_begin(ctx->rt).function,
                                 basename_val, specifier_str, attributes, phase,
                                 vc(resolving_funcs),
                                 ctx->rt->import_call_opaque) < 0)
            goto exception;
        goto done;
    }

    /* cannot run JS_LoadModuleInternal synchronously because it would
       cause an unexpected recursion in js_evaluate_module() */
    if (JS_EnqueueJob(ctx, js_dynamic_import_job, 6, vc(args)))
        goto exception;
done:
    JS_FreeValue(ctx, basename_val);
    JS_FreeValue(ctx, resolving_funcs[0]);
    JS_FreeValue(ctx, resolving_funcs[1]);
    JS_FreeValue(ctx, specifier_str);
    JS_FreeValue(ctx, attributes);
    return promise;
 exception:
    JS_FreeValue(ctx, attributes_obj);
    if (JS_IsUncatchableError(js_exception_get(ctx->rt))) {
        JS_FreeValue(ctx, promise);
        promise = JS_EXCEPTION;
        goto done;
    }
    err = JS_GetException(ctx);
    ret = JS_Call(ctx, resolving_funcs[1], JS_UNDEFINED, 1, vc(&err));
    JS_FreeValue(ctx, err);
    if (JS_IsException(ret)) {
        JS_FreeValue(ctx, promise);
        promise = JS_EXCEPTION;
        goto done;
    }
    JS_FreeValue(ctx, ret);
    goto done;
}

static JSValue js_finish_dynamic_import_job(JSContext *ctx,
                                            int argc, JSValueConst *argv)
{
    JSValueConst token = argv[0];
    JSValueConst promise = argv[1];
    JSValueConst exception = argv[2];
    JSValue ret, resolve, reject;

    resolve = JS_GetProperty(ctx, token, JS_ATOM_resolve);
    reject = JS_GetProperty(ctx, token, JS_ATOM_reject);
    if (JS_IsException(promise)) {
        ret = JS_Call(ctx, reject, JS_UNDEFINED, 1, &exception);
    } else {
        ret = JS_PromiseThen(ctx, promise, resolve, reject);
    }
    JS_FreeValue(ctx, resolve);
    JS_FreeValue(ctx, reject);
    return ret;
}

int JS_FinishDynamicImport(JSContext *ctx, JSValue token, JSValue promise,
                           JSValue exception)
{
    JSValue args[3];
    int ret;

    args[0] = token;
    args[1] = promise;
    args[2] = exception;
    ret = JS_EnqueueJob(ctx, js_finish_dynamic_import_job, countof(args),
                        vc(args));
    JS_FreeValue(ctx, token);
    JS_FreeValue(ctx, promise);
    JS_FreeValue(ctx, exception);
    return ret;
}

static void js_set_module_evaluated(JSContext *ctx, JSModuleDef *m)
{
    m->status = JS_MODULE_STATUS_EVALUATED;
    if (!JS_IsUndefined(WriteBarrier_get(&m->promise))) {
        JSValue ret_val;
        assert(m->cycle_root == m);
        JSValueConst value = JS_UNDEFINED;
        ret_val = JS_Call(ctx, WriteBarrier_get(&m->resolving_funcs[0]), JS_UNDEFINED, 1, &value);
        JS_FreeValue(ctx, ret_val);
    }
}

typedef struct {
    JSModuleDef **tab;
    int count;
    int size;
} ExecModuleList;

static __exception int js_exec_module_list_add(JSContext *ctx, ExecModuleList *list,
                                               JSModuleDef *m)
{
    if (js_resize_array(ctx, (void **)&list->tab, sizeof(list->tab[0]),
                        &list->size, list->count + 1))
        return -1;
    list->tab[list->count++] = m;
    return 0;
}

/* XXX: slow. Could use a linked list instead of ExecModuleList */
static bool find_in_exec_module_list(ExecModuleList *exec_list, JSModuleDef *m)
{
    int i;
    for(i = 0; i < exec_list->count; i++) {
        if (exec_list->tab[i] == m)
            return true;
    }
    return false;
}

/// IsModuleSCCEvaluated of the specification.
static bool js_is_module_cycle_evaluated(JSModuleDef *m)
{
    JSModuleDef *root = m->cycle_root ? m->cycle_root : m;
    return root->status == JS_MODULE_STATUS_EVALUATED;
}

/// GatherAsynchronousTransitiveDependencies of the specification.
static __exception int js_gather_async_dependencies(JSContext *ctx, JSModuleDef *m,
                                                    ExecModuleList *list,
                                                    ExecModuleList *seen)
{
    int i;

    if (js_check_stack_overflow(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }
    if (find_in_exec_module_list(seen, m))
        return 0;
    if (js_exec_module_list_add(ctx, seen, m))
        return -1;
    if (m->init_func || m->status == JS_MODULE_STATUS_EVALUATING ||
        js_is_module_cycle_evaluated(m))
        return 0;
    if (m->has_tla) {
        if (find_in_exec_module_list(list, m))
            return 0;
        return js_exec_module_list_add(ctx, list, m);
    }
    for(i = 0; i < m->req_module_entries_count; i++) {
        JSReqModuleEntry *rme = &m->req_module_entries[i];
        if (rme->phase != JS_IMPORT_PHASE_SOURCE &&
            js_gather_async_dependencies(ctx, rme->module, list, seen))
            return -1;
    }
    return 0;
}

/// The modules that have to run before `m` does, in order.
static __exception int js_get_evaluation_list(JSContext *ctx, JSModuleDef *m,
                                              ExecModuleList *list)
{
    bool has_gathered = false;
    int i, ret;

    memset(list, 0, sizeof(*list));
    for(i = 0; i < m->req_module_entries_count; i++) {
        JSReqModuleEntry *rme = &m->req_module_entries[i];
        ret = 0;
        if (rme->phase == JS_IMPORT_PHASE_DEFER && !rme->is_eager) {
            ExecModuleList seen = { 0 };
            has_gathered = true;
            ret = js_gather_async_dependencies(ctx, rme->module, list, &seen);
            js_free(ctx, seen.tab);
        } else if (rme->phase != JS_IMPORT_PHASE_SOURCE &&
                   !(has_gathered && find_in_exec_module_list(list, rme->module))) {
            ret = js_exec_module_list_add(ctx, list, rme->module);
        }
        if (ret) {
            js_free(ctx, list->tab);
            return -1;
        }
    }
    return 0;
}

/// ReadyForSyncExecution of the specification. Returns -1, false or true.
static int js_is_ready_for_sync_execution(JSContext *ctx, JSModuleDef *m,
                                          ExecModuleList *seen)
{
    int i, ret;

    if (js_check_stack_overflow(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }
    if (find_in_exec_module_list(seen, m))
        return true;
    if (js_exec_module_list_add(ctx, seen, m))
        return -1;
    if (js_is_module_cycle_evaluated(m))
        return true;
    if (m->status != JS_MODULE_STATUS_LINKED || m->has_tla)
        return false;
    for(i = 0; i < m->req_module_entries_count; i++) {
        JSReqModuleEntry *rme = &m->req_module_entries[i];
        if (rme->phase == JS_IMPORT_PHASE_SOURCE)
            continue;
        ret = js_is_ready_for_sync_execution(ctx, rme->module, seen);
        if (ret <= 0)
            return ret;
    }
    return true;
}

static int gather_available_ancestors_from(JSContext *ctx, JSModuleDef *module,
                                           int first, ExecModuleList *exec_list)
{
    int i;

    if (js_check_stack_overflow(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }
    for(i = first; i < module->async_parent_modules_count; i++) {
        JSModuleDef *m = module->async_parent_modules[i];
        if (!find_in_exec_module_list(exec_list, m) &&
            !m->cycle_root->eval_has_exception) {
            assert(m->status == JS_MODULE_STATUS_EVALUATING_ASYNC);
            assert(!m->eval_has_exception);
            assert(m->async_evaluation);
            assert(m->pending_async_dependencies > 0);
            m->pending_async_dependencies--;
            if (m->pending_async_dependencies == 0) {
                if (js_resize_array(ctx, (void **)&exec_list->tab, sizeof(exec_list->tab[0]), &exec_list->size, exec_list->count + 1)) {
                    return -1;
                }
                exec_list->tab[exec_list->count++] = m;
                if (!m->has_tla) {
                    if (gather_available_ancestors_from(ctx, m, 0, exec_list))
                        return -1;
                }
            }
        }
    }
    return 0;
}

static int gather_available_ancestors(JSContext *ctx, JSModuleDef *module,
                                      ExecModuleList *exec_list)
{
    return gather_available_ancestors_from(ctx, module, 0, exec_list);
}

static int exec_module_list_cmp(const void *p1, const void *p2, void *opaque)
{
    JSModuleDef *m1 = *(JSModuleDef **)p1;
    JSModuleDef *m2 = *(JSModuleDef **)p2;
    return (m1->async_evaluation_timestamp > m2->async_evaluation_timestamp) -
        (m1->async_evaluation_timestamp < m2->async_evaluation_timestamp);
}

static int js_execute_async_module(JSContext *ctx, JSModuleDef *m);
static int js_execute_sync_module(JSContext *ctx, JSModuleDef *m,
                                  JSValue *pvalue);
static void js_promise_set_handled(JSContext *ctx, JSValueConst promise);

static JSValue js_async_module_execution_rejected(JSContext *ctx, JSValueConst this_val,
                                                  int argc, JSValueConst *argv, int magic,
                                                  JSValueConst *func_data)
{
    JSModuleDef *module = JS_VALUE_GET_PTR(func_data[0]);
    JSValueConst error = argv[0];
    bool is_told = true;
    int i;

    js_free_module_body(ctx, module);
    if (js_check_stack_overflow(ctx->rt, 0))
        return JS_ThrowStackOverflow(ctx);

    if (module->status == JS_MODULE_STATUS_EVALUATED) {
        assert(module->eval_has_exception);
        return JS_UNDEFINED;
    }

    assert(module->status == JS_MODULE_STATUS_EVALUATING_ASYNC);
    assert(!module->eval_has_exception);
    assert(module->async_evaluation);

    module->eval_has_exception = true;
    WriteBarrier_set(ctx->rt, &module->eval_exception, module, error);
    module->status = JS_MODULE_STATUS_EVALUATED;
    module->async_evaluation = false;

    if (!JS_IsUndefined(WriteBarrier_get(&module->promise))) {
        JSValue ret_val;
        assert(module->cycle_root == module);
        ret_val = JS_Call(ctx, WriteBarrier_get(&module->resolving_funcs[1]), JS_UNDEFINED,
                          1, &error);
        is_told = !JS_IsException(ret_val);
        JS_FreeValue(ctx, ret_val);
    }

    for(i = 0; i < module->async_parent_modules_count; i++) {
        JSModuleDef *m = module->async_parent_modules[i];
        JSValue m_obj = JS_NewModuleValue(ctx, m);
        if (JS_IsException(js_async_module_execution_rejected(ctx, JS_UNDEFINED, 1, &error, 0,
                                                              vc(&m_obj))))
            is_told = false;
        JS_FreeValue(ctx, m_obj);
    }
    return is_told ? JS_UNDEFINED : JS_EXCEPTION;
}

static void js_set_module_completion(JSContext *ctx, JSModuleDef *m,
                                     JSValueConst result)
{
    if (JS_IsObject(result)) {
        WriteBarrier_setOwned(ctx->rt, &m->completion, m, JS_GetProperty(ctx, result, JS_ATOM_value));
    }
}

/// The turn of the modules that wait for `module` could not be prepared. They hear of the error that is pending, those from `first` on in its list
/// of parents and those that were ready, from `next` on in `exec_list`. Nobody would come back to them, and they would wait for ever. So it is with a
/// stop while one of them ran: none of the others begins.
static void js_reject_waiting_modules(JSContext *ctx, JSModuleDef *module, int first, ExecModuleList *exec_list, int next)
{
    JSValue error = JS_GetException(ctx);
    int i;

    for(i = first; i < module->async_parent_modules_count + exec_list->count - next; i++) {
        JSModuleDef *m = i < module->async_parent_modules_count ? module->async_parent_modules[i] :
            exec_list->tab[next + i - module->async_parent_modules_count];
        JSValue m_obj = JS_NewModuleValue(ctx, m);
        js_async_module_execution_rejected(ctx, JS_UNDEFINED, 1, vc(&error), 0, vc(&m_obj));
        JS_FreeValue(ctx, m_obj);
    }
    JS_FreeValue(ctx, error);
}

static JSValue js_async_module_execution_fulfilled(JSContext *ctx, JSValueConst this_val,
                                                   int argc, JSValueConst *argv, int magic,
                                                   JSValueConst *func_data)
{
    JSModuleDef *module = JS_VALUE_GET_PTR(func_data[0]);
    ExecModuleList exec_list_s, *exec_list = &exec_list_s;
    bool is_told = true;
    int i;

    js_free_module_body(ctx, module);
    if (module->status == JS_MODULE_STATUS_EVALUATED) {
        assert(module->eval_has_exception);
        return JS_UNDEFINED;
    }
    assert(module->status == JS_MODULE_STATUS_EVALUATING_ASYNC);
    assert(!module->eval_has_exception);
    assert(module->async_evaluation);
    module->async_evaluation = false;
    js_set_module_completion(ctx, module, argc > 0 ? argv[0] : JS_UNDEFINED);
    js_set_module_evaluated(ctx, module);

    exec_list->tab = NULL;
    exec_list->count = 0;
    exec_list->size = 0;

    if (gather_available_ancestors(ctx, module, exec_list) < 0) {
        js_reject_waiting_modules(ctx, module, 0, exec_list, 0);
        js_free(ctx, exec_list->tab);
        return JS_HasException(ctx) ? JS_EXCEPTION : JS_UNDEFINED;
    }

    /* sort by increasing async_evaluation timestamp */
    rqsort(exec_list->tab, exec_list->count, sizeof(exec_list->tab[0]),
           exec_module_list_cmp, NULL);

    for(i = 0; i < exec_list->count; i++) {
        JSModuleDef *m = exec_list->tab[i];
        if (m->status == JS_MODULE_STATUS_EVALUATED) {
            assert(m->eval_has_exception);
        } else if (m->has_tla && js_execute_async_module(ctx, m) == 0) {
            continue;
        } else {
            JSValue error;
            int parents = m->async_parent_modules_count;
            if (m->has_tla)
                error = JS_GetException(ctx);
            if (m->has_tla || js_execute_sync_module(ctx, m, &error) < 0) {
                JSValue m_obj = JS_NewModuleValue(ctx, m);
                JSValue ret = js_async_module_execution_rejected(ctx, JS_UNDEFINED,
                                                                 1, vc(&error),
                                                                 0, vc(&m_obj));
                JS_FreeValue(ctx, m_obj);
                is_told &= !JS_IsException(ret);
                if (JS_IsUncatchableError(error)) {
                    JS_Throw(ctx, js_dup(error));
                    js_reject_waiting_modules(ctx, m, m->async_parent_modules_count, exec_list, i + 1);
                    JS_Throw(ctx, error);
                    break;
                }
                JS_FreeValue(ctx, error);
            } else {
                m->async_evaluation = false;
                js_set_module_evaluated(ctx, m);
                if (m->async_parent_modules_count > parents) {
                    if (gather_available_ancestors_from(ctx, m, parents, exec_list) < 0) {
                        js_reject_waiting_modules(ctx, m, parents, exec_list, i + 1);
                        break;
                    }
                    rqsort(exec_list->tab + i + 1, exec_list->count - i - 1, sizeof(exec_list->tab[0]),
                           exec_module_list_cmp, NULL);
                }
            }
        }
    }
    js_free(ctx, exec_list->tab);
    return is_told && !JS_HasException(ctx) ? JS_UNDEFINED : JS_EXCEPTION;
}

static __exception int js_make_import_meta(JSContext *ctx, JSModuleDef *m)
{
    JSRuntime *rt = ctx->rt;
    JSValue meta;

    if (!rt->import_meta || !m->has_import_meta)
        return 0;
    meta = rt->import_meta(ctx, WriteBarrier_get(&m->func_obj), true, rt->import_meta_opaque);
    if (JS_IsException(meta))
        return -1;
    JS_FreeValue(ctx, meta);
    return 0;
}

static int js_wait_for_async_module(JSContext *ctx, JSModuleDef *m, JSValue promise)
{
    JSValue m_obj;
    int ret = -1;
    JSValue resolve_funcs[2];
    m_obj = JS_NewModuleValue(ctx, m);
    resolve_funcs[0] = JS_NewCFunctionData(ctx, js_async_module_execution_fulfilled, 0, 0, 1, vc(&m_obj));
    resolve_funcs[1] = JS_IsException(resolve_funcs[0]) ? JS_EXCEPTION :
        JS_NewCFunctionData(ctx, js_async_module_execution_rejected, 1, 0, 1, vc(&m_obj));
    if (!JS_IsException(resolve_funcs[1]))
        ret = js_promise_wait_for(ctx, promise, vc(resolve_funcs));
    JS_FreeValue(ctx, m_obj);
    JS_FreeValue(ctx, resolve_funcs[0]);
    JS_FreeValue(ctx, resolve_funcs[1]);
    JS_FreeValue(ctx, promise);
    return ret;
}

static int js_execute_async_module(JSContext *ctx, JSModuleDef *m)
{
    JSValue promise = js_async_function_call1(ctx, WriteBarrier_get(&m->func_obj), JS_UNDEFINED, 0, NULL,
                                              &m->body);
    if (JS_IsException(promise))
        return -1;
    return js_wait_for_async_module(ctx, m, promise);
}

/// A module with a top-level `await` under `require`: done at once when no `await` suspended it.
static int js_execute_required_module(JSContext *ctx, JSModuleDef *m, JSValue *pvalue)
{
    JSValue promise = js_async_function_call1(ctx, WriteBarrier_get(&m->func_obj), JS_UNDEFINED, 0, NULL,
                                              &m->body);
    if (JS_IsException(promise)) {
        *pvalue = JS_GetException(ctx);
        return -1;
    }
    JSPromiseStateEnum state = JS_PromiseState(ctx, promise);
    if (state == JS_PROMISE_PENDING) {
        m->async_evaluation = true;
        m->async_evaluation_timestamp = ctx->rt->module_async_evaluation_next_timestamp++;
        if (js_wait_for_async_module(ctx, m, promise)) {
            m->async_evaluation = false;
            *pvalue = JS_GetException(ctx);
            return -1;
        }
        return 0;
    }
    JSValue result = JS_PromiseResult(ctx, promise);
    js_promise_set_handled(ctx, promise);
    JS_FreeValue(ctx, promise);
    js_free_module_body(ctx, m);
    if (state == JS_PROMISE_REJECTED) {
        *pvalue = result;
        return -1;
    }
    js_set_module_completion(ctx, m, result);
    JS_FreeValue(ctx, result);
    return 0;
}

/* return < 0 in case of exception. *pvalue contains the exception. */
static int js_execute_sync_module(JSContext *ctx, JSModuleDef *m,
                                  JSValue *pvalue)
{
    if (m->init_func) {
        /* C module init : no asynchronous execution */
        if (m->init_func(ctx, m) < 0)
            goto fail;
    } else {
        JSValue promise;
        JSPromiseStateEnum state;

        promise = js_async_function_call(ctx, WriteBarrier_get(&m->func_obj), JS_UNDEFINED, 0, NULL, 0);
        if (JS_IsException(promise))
            goto fail;
        state = JS_PromiseState(ctx, promise);
        if (state == JS_PROMISE_FULFILLED) {
            JSValue result = JS_PromiseResult(ctx, promise);
            js_set_module_completion(ctx, m, result);
            JS_FreeValue(ctx, result);
            JS_FreeValue(ctx, promise);
        } else if (state == JS_PROMISE_REJECTED) {
            *pvalue = JS_PromiseResult(ctx, promise);
            // rejection is propagated to module's evaluation promise; mark this internal
            // promise as handled so it's not also surfaced as an unhandled rejection
            js_promise_set_handled(ctx, promise);
            JS_FreeValue(ctx, promise);
            return -1;
        } else {
            JS_FreeValue(ctx, promise);
            JS_ThrowTypeError(ctx, "promise is pending");
        fail:
            *pvalue = JS_GetException(ctx);
            return -1;
        }
    }
    *pvalue = JS_UNDEFINED;
    return 0;
}

/// Whether `m` is the module whose `import()` asked for this evaluation and its own body has begun. That body may
/// wait for the answer, so what imports it does not wait for it.
static bool js_is_running_importer(JSContext *ctx, const JSModuleDef *m)
{
    const JSModuleDef *importer = ctx->rt->importing_module;

    return importer && importer->status == JS_MODULE_STATUS_EVALUATING_ASYNC && importer->cycle_root == m
        && m->has_tla && !m->pending_async_dependencies;
}

/* spec: InnerModuleEvaluation. Return (index, JS_UNDEFINED) or (-1,
   exception) */
static int js_inner_module_evaluation(JSContext *ctx, JSModuleDef *m,
                                      int index, JSModuleDef **pstack_top,
                                      JSValue *pvalue)
{
    JSModuleDef *m1;
    ExecModuleList list;
    int i;

    if (js_check_stack_overflow(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        *pvalue = JS_GetException(ctx);
        return -1;
    }

#ifdef ENABLE_DUMPS // JS_DUMP_MODULE_RESOLVE
    if (check_dump_flag(ctx->rt, JS_DUMP_MODULE_RESOLVE)) {
        char buf1[ATOM_GET_STR_BUF_SIZE];
        printf("js_inner_module_evaluation '%s':\n", JS_AtomGetStr(ctx, buf1, sizeof(buf1), m->module_name));
    }
#endif

    if (m->status == JS_MODULE_STATUS_EVALUATING_ASYNC ||
        m->status == JS_MODULE_STATUS_EVALUATED) {
        if (m->eval_has_exception) {
            *pvalue = js_dup(WriteBarrier_get(&m->eval_exception));
            return -1;
        } else {
            *pvalue = JS_UNDEFINED;
            return index;
        }
    }
    if (m->status == JS_MODULE_STATUS_EVALUATING) {
        *pvalue = JS_UNDEFINED;
        return index;
    }
    assert(m->status == JS_MODULE_STATUS_LINKED);

    m->status = JS_MODULE_STATUS_EVALUATING;
    m->dfs_index = index;
    m->dfs_ancestor_index = index;
    m->pending_async_dependencies = 0;
    index++;
    /* push 'm' on stack */
    m->stack_prev = *pstack_top;
    *pstack_top = m;

    if (js_get_evaluation_list(ctx, m, &list)) {
        *pvalue = JS_GetException(ctx);
        return -1;
    }
    for(i = 0; i < list.count; i++) {
        m1 = list.tab[i];
        index = js_inner_module_evaluation(ctx, m1, index, pstack_top, pvalue);
        if (index < 0)
            goto fail;
        assert(m1->status == JS_MODULE_STATUS_EVALUATING ||
               m1->status == JS_MODULE_STATUS_EVALUATING_ASYNC ||
               m1->status == JS_MODULE_STATUS_EVALUATED);
        if (m1->status == JS_MODULE_STATUS_EVALUATING) {
            m->dfs_ancestor_index = min_int(m->dfs_ancestor_index,
                                            m1->dfs_ancestor_index);
        } else {
            m1 = m1->cycle_root;
            assert(m1->status == JS_MODULE_STATUS_EVALUATING_ASYNC ||
                   m1->status == JS_MODULE_STATUS_EVALUATED);
            if (m1->eval_has_exception) {
                *pvalue = js_dup(WriteBarrier_get(&m1->eval_exception));
                goto fail;
            }
        }
        if (m1->async_evaluation && !js_is_running_importer(ctx, m1)) {
            m->pending_async_dependencies++;
            if (js_resize_array(ctx, (void **)&m1->async_parent_modules, sizeof(m1->async_parent_modules[0]), &m1->async_parent_modules_size, m1->async_parent_modules_count + 1)) {
                *pvalue = JS_GetException(ctx);
                goto fail;
            }
            m1->async_parent_modules[m1->async_parent_modules_count++] = m;
        }
    }
    js_free(ctx, list.tab);

    if (js_make_import_meta(ctx, m)) {
        *pvalue = JS_GetException(ctx);
        return -1;
    }

    if (m->pending_async_dependencies > 0) {
        assert(!m->async_evaluation);
        m->async_evaluation = true;
        m->async_evaluation_timestamp =
            ctx->rt->module_async_evaluation_next_timestamp++;
    } else if (m->has_tla && ctx->evaluates_required) {
        assert(!m->async_evaluation);
        if (js_execute_required_module(ctx, m, pvalue) < 0)
            return -1;
    } else if (m->has_tla) {
        assert(!m->async_evaluation);
        m->async_evaluation = true;
        m->async_evaluation_timestamp =
            ctx->rt->module_async_evaluation_next_timestamp++;
        if (js_execute_async_module(ctx, m) < 0) {
            m->async_evaluation = false;
            *pvalue = JS_GetException(ctx);
            return -1;
        }
    } else {
        if (js_execute_sync_module(ctx, m, pvalue) < 0)
            return -1;
    }

    assert(m->dfs_ancestor_index <= m->dfs_index);
    if (m->dfs_index == m->dfs_ancestor_index) {
        for(;;) {
            /* pop m1 from stack */
            m1 = *pstack_top;
            *pstack_top = m1->stack_prev;
            if (!m1->async_evaluation) {
                m1->status = JS_MODULE_STATUS_EVALUATED;
            } else {
                m1->status = JS_MODULE_STATUS_EVALUATING_ASYNC;
            }
            /* spec bug: cycle_root must be assigned before the test */
            m1->cycle_root = m;
            if (m1 == m)
                break;
        }
    }
    *pvalue = JS_UNDEFINED;
    return index;
 fail:
    js_free(ctx, list.tab);
    return -1;
}

/* Run the <eval> function of the module and of all its requested
   modules. Return a promise or an exception. */
static JSValue js_evaluate_module1(JSContext *ctx, JSModuleDef *m, bool is_handled)
{
    JSModuleDef *m1, *stack_top = NULL;
    JSValue ret_val, result, promise, resolving_funcs[2];

    assert(m->status == JS_MODULE_STATUS_LINKED ||
           m->status == JS_MODULE_STATUS_EVALUATING_ASYNC ||
           m->status == JS_MODULE_STATUS_EVALUATED);
    if (m->status == JS_MODULE_STATUS_EVALUATING_ASYNC ||
        m->status == JS_MODULE_STATUS_EVALUATED) {
        m = m->cycle_root;
    }
    /* a promise may be created only on the cycle_root of a cycle */
    if (!JS_IsUndefined(WriteBarrier_get(&m->promise)))
        return js_dup(WriteBarrier_get(&m->promise));
    promise = JS_NewPromiseCapability(ctx, resolving_funcs);
    if (JS_IsException(promise))
        return JS_EXCEPTION;
    WriteBarrier_setOwned(ctx->rt, &m->promise, m, promise);
    WriteBarrier_setOwned(ctx->rt, &m->resolving_funcs[0], m, resolving_funcs[0]);
    WriteBarrier_setOwned(ctx->rt, &m->resolving_funcs[1], m, resolving_funcs[1]);
    if (is_handled)
        js_promise_set_handled(ctx, WriteBarrier_get(&m->promise));

    if (js_inner_module_evaluation(ctx, m, 0, &stack_top, &result) < 0) {
        while (stack_top != NULL) {
            m1 = stack_top;
            assert(m1->status == JS_MODULE_STATUS_EVALUATING);
            m1->status = JS_MODULE_STATUS_EVALUATED;
            m1->eval_has_exception = true;
            WriteBarrier_set(ctx->rt, &m1->eval_exception, m1, result);
            m1->cycle_root = m; /* spec bug: should be present */
            stack_top = m1->stack_prev;
        }
        JS_FreeValue(ctx, result);
        assert(m->status == JS_MODULE_STATUS_EVALUATED);
        assert(m->eval_has_exception);
        ret_val = JS_Call(ctx, WriteBarrier_get(&m->resolving_funcs[1]), JS_UNDEFINED,
                          1, vc(WriteBarrier_values(&m->eval_exception)));
        if (JS_IsException(ret_val))
            return JS_EXCEPTION;
        JS_FreeValue(ctx, ret_val);
        if (JS_IsUncatchableError(WriteBarrier_get(&m->eval_exception)))
            return JS_Throw(ctx, js_dup(WriteBarrier_get(&m->eval_exception)));
    } else {
        assert(m->status == JS_MODULE_STATUS_EVALUATING_ASYNC ||
               m->status == JS_MODULE_STATUS_EVALUATED);
        assert(!m->eval_has_exception);
        if (!m->async_evaluation) {
            assert(m->status == JS_MODULE_STATUS_EVALUATED);
            JSValueConst value = JS_UNDEFINED;
            ret_val = JS_Call(ctx, WriteBarrier_get(&m->resolving_funcs[0]), JS_UNDEFINED,
                              1, &value);
            if (JS_IsException(ret_val))
                return JS_EXCEPTION;
            JS_FreeValue(ctx, ret_val);
        }
        assert(stack_top == NULL);
    }
    return js_dup(WriteBarrier_get(&m->promise));
}

static JSValue js_evaluate_module(JSContext *ctx, JSModuleDef *m)
{
    return js_evaluate_module1(ctx, m, false);
}

/// EvaluateModuleSync of the specification, for an access to a deferred namespace.
static __exception int js_evaluate_deferred_module(JSContext *ctx, JSModuleDef *m)
{
    ExecModuleList seen = { 0 };
    JSPromiseStateEnum state;
    JSValue promise;
    int ret;

    if (js_is_module_cycle_evaluated(m)) {
        JSModuleDef *root = m->cycle_root ? m->cycle_root : m;
        if (!root->eval_has_exception)
            return 0;
        JS_Throw(ctx, js_dup(WriteBarrier_get(&root->eval_exception)));
        return -1;
    }
    ret = js_is_ready_for_sync_execution(ctx, m, &seen);
    js_free(ctx, seen.tab);
    if (ret < 0)
        return -1;
    if (!ret)
        goto not_ready;
    ctx->rt->deferred_evaluations++;
    promise = js_evaluate_module1(ctx, m, true);
    ctx->rt->deferred_evaluations--;
    if (JS_IsException(promise))
        return -1;
    state = JS_PromiseState(ctx, promise);
    if (state == JS_PROMISE_REJECTED)
        JS_Throw(ctx, JS_PromiseResult(ctx, promise));
    JS_FreeValue(ctx, promise);
    if (state == JS_PROMISE_FULFILLED)
        return 0;
    if (state == JS_PROMISE_REJECTED)
        return -1;
 not_ready:
    JS_ThrowTypeError(ctx, "Unable to synchronously evaluate deferred module");
    return -1;
}

static JSValue js_deferred_dependency_evaluated(JSContext *ctx, JSValueConst this_val,
                                                int argc, JSValueConst *argv, int magic,
                                                JSValueConst *func_data)
{
    JSObject *counter = JS_VALUE_GET_OBJ(func_data[1]);
    int left = JS_VALUE_GET_INT(WriteBarrier_get(&js_fields(counter, object_data))) - 1;

    WriteBarrier_setOwned(ctx->rt, &js_fields(counter, object_data), counter, js_int32(left));
    if (left)
        return JS_UNDEFINED;
    return JS_Call(ctx, func_data[0], JS_UNDEFINED, 0, NULL);
}

JSValue JS_EvaluateModuleOfPhase(JSContext *ctx, JSModuleDef *m, JSImportPhase phase)
{
    ExecModuleList list = { 0 }, seen = { 0 };
    JSValue promise, functions[2], left, evaluated;
    JSValueConst data[2], handlers[2];
    JSValueConst nowhere[2] = { JS_UNDEFINED, JS_UNDEFINED };
    int i, ret;

    if (phase == JS_IMPORT_PHASE_SOURCE)
        return js_throw_no_module_source(ctx, m->module_name);
    if (phase != JS_IMPORT_PHASE_DEFER)
        return js_evaluate_module(ctx, m);
    ret = js_gather_async_dependencies(ctx, m, &list, &seen);
    js_free(ctx, seen.tab);
    if (ret || !list.count) {
        js_free(ctx, list.tab);
        return ret ? JS_EXCEPTION : JS_UNDEFINED;
    }
    promise = JS_NewPromiseCapability(ctx, functions);
    if (JS_IsException(promise)) {
        js_free(ctx, list.tab);
        return promise;
    }
    left = JS_NewObjectClass(ctx, JS_CLASS_NUMBER);
    evaluated = JS_UNDEFINED;
    if (JS_IsException(left))
        goto fail;
    WriteBarrier_initialize(&js_fields(JS_VALUE_GET_OBJ(left), object_data), js_int32(list.count));
    data[0] = functions[0];
    data[1] = left;
    evaluated = JS_NewCFunctionData(ctx, js_deferred_dependency_evaluated, 1, 0, 2, data);
    if (JS_IsException(evaluated))
        goto fail;
    handlers[0] = evaluated;
    handlers[1] = functions[1];
    for(i = 0; i < list.count; i++) {
        JSValue dependency = js_evaluate_module(ctx, list.tab[i]);
        ret = JS_IsException(dependency) ? -1 :
            perform_promise_then(ctx, dependency, handlers, nowhere);
        JS_FreeValue(ctx, dependency);
        if (ret)
            goto fail;
    }
 done:
    js_free(ctx, list.tab);
    JS_FreeValue(ctx, functions[0]);
    JS_FreeValue(ctx, functions[1]);
    JS_FreeValue(ctx, left);
    JS_FreeValue(ctx, evaluated);
    return promise;
 fail:
    JS_FreeValue(ctx, promise);
    promise = JS_EXCEPTION;
    goto done;
}

#ifndef LOKMA_CORE
#include "../bindings_today.h"
#endif
