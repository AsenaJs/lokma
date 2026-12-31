/// The doors of library/proxy.c on the new core, over ProxyObject.c. In the unit of the engine. Texts are those of today's bodies.
#include "ProxyObject.h"
static ProxyObject *proxyOf(JSValueConst v) { return js_is_object(v) && JSValue_asCell(v)->type == ProxyObjectType ? (ProxyObject *)(void *)JSValue_asCell(v) : NULL; }
JSValue JS_NewProxy(JSContext *ctx, JSValueConst target, JSValueConst handler)
{
    ProxyObject *p = ProxyObject_create(ctx, target, handler);
    return p ? js_dup(JSValue_fromCell(p)) : JS_EXCEPTION;
}
static JSValue js_proxy_revoke(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValueConst *func_data)
{
    (void)this_val, (void)argc, (void)argv, (void)magic;
    ProxyObject *p = proxyOf(func_data[0]);
    if (p) {
        ProxyObject_revoke(ctx->rt, p);
        js_own_data_set(ctx, func_data, 0, JS_NULL);
    }
    return JS_UNDEFINED;
}
static int js_proxy_isArray(JSContext *ctx, JSValueConst obj)
{
    ProxyObject *p = proxyOf(obj);
    if (!p)
        return false;
    if (js_check_stack_overflow(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }
    if (ProxyObject_isRevoked(p)) {
        JS_ThrowTypeError(ctx, "Array.isArray cannot be called on a Proxy that has been revoked");
        return -1;
    }
    return js_is_array(ctx, JSValue_fromCell(ProxyObject_target(p)));
}
static ProxyObject *proxyThatLives(JSContext *ctx, JSValueConst proxy)
{
    ProxyObject *p = proxyOf(proxy);
    if (!p)
        JS_ThrowTypeError(ctx, "not a proxy");
    else if (ProxyObject_isRevoked(p)) {
        JS_ThrowTypeErrorRevokedProxy(ctx);
        return NULL;
    }
    return p;
}
JSValue JS_GetProxyTarget(JSContext *ctx, JSValueConst proxy)
{
    ProxyObject *p = proxyThatLives(ctx, proxy);
    return p ? js_dup(JSValue_fromCell(ProxyObject_target(p))) : JS_EXCEPTION;
}
JSValue JS_GetProxyHandler(JSContext *ctx, JSValueConst proxy)
{
    ProxyObject *p = proxyThatLives(ctx, proxy);
    return p ? js_dup(ProxyObject_handler(p)) : JS_EXCEPTION;
}
Structure *JSGlobalObject_objectStructureForObjectConstructor(JSGlobalObject *ctx)
{
    if (!js_ready_structure(ctx, Ready_object)) {
        JSValue sample = JS_NewObjectProtoClass(ctx, ctx->class_proto[JS_CLASS_OBJECT], JS_CLASS_OBJECT);
        js_ready_object_from(ctx, (JSObject *)(void *)JSValue_asCell(sample));
        JS_FreeValue(ctx, sample);
    }
    return js_ready_structure(ctx, Ready_object);
}
