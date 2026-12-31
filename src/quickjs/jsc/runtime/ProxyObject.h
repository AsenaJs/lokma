/// Proxies: birth, revocation, the 13 traps with their invariants, the call and `new`. After runtime/ProxyObject.h of JavaScriptCore in Bun's version (two-clause BSD). The struct is that of borders/layout.h.
#ifndef LOKMA_PROXY_OBJECT_H
#define LOKMA_PROXY_OBJECT_H
#include "PropertyMethods.h"

static inline JSObject *ProxyObject_target(const ProxyObject *p) { return (JSObject *)(void *)JSValue_asCell(p->internalFields[ProxyObject_Target]); }
static inline JSValue ProxyObject_handler(const ProxyObject *p) { return p->internalFields[ProxyObject_Handler]; }
/// The target stays when a proxy is revoked, the handler becomes null.
static inline bool ProxyObject_isRevoked(const ProxyObject *p) { return ProxyObject_handler(p) == ValueNull; }
static inline bool ProxyObject_isCallableProxy(const ProxyObject *p) { return p->object.cell.flags & ImplementsDefaultHasInstance; }
static inline bool ProxyObject_isConstructibleProxy(const ProxyObject *p) { return p->object.cell.flags & TypeInfoPerCellBit; }
/// NULL: it threw, target or handler is no object.
ProxyObject *ProxyObject_create(JSGlobalObject *ctx, JSValue target, JSValue handler);
void ProxyObject_revoke(VM *vm, ProxyObject *p);
/// The form of JSClassCall: with JS_CALL_FLAG_CONSTRUCTOR `thisValue` is new.target. Only for a proxy that is callable. The result is protected.
JSValue ProxyObject_call(JSGlobalObject *ctx, JSValue proxy, JSValue thisValue, int argc, JSValue *args, int flags);
/// Decided without a script: the handler is known to have none of these traps.
bool ProxyObject_forwardsGetOwnPropertyNamesToTarget(const ProxyObject *p, bool withDontEnum), ProxyObject_forwardsOwnPropertyDefinitionToTarget(const ProxyObject *p);
/// The target, when a call of the proxy is exactly a call of it; or NULL.
JSObject *ProxyObject_callTargetIfKnownToHaveNoApplyTrap(const ProxyObject *p);
void ProxyObject_visitChildren(JSCell *cell, SlotVisitor *v);

/// ToPropertyDescriptor. False: it threw. What `d` holds lies on the stack and is not protected.
bool toPropertyDescriptor(JSGlobalObject *ctx, JSValue in, PropertyDescriptor *d);
/// FromPropertyDescriptor: only the fields that are present.
JSObject *constructObjectFromPropertyDescriptor(JSGlobalObject *ctx, const PropertyDescriptor *d);

/// Asked of the driver: the two structures of the realm, both with a prototype of null; the callable one has ImplementsDefaultHasInstance and OverridesGetCallData.
Structure *JSGlobalObject_proxyObjectStructure(JSGlobalObject *ctx), *JSGlobalObject_callableProxyObjectStructure(JSGlobalObject *ctx);
JSObject *JSGlobalObject_objectPrototype(JSGlobalObject *ctx);
/// The structure of `{}`.
Structure *JSGlobalObject_objectStructureForObjectConstructor(JSGlobalObject *ctx);
/// The frames, the exceptions.
JSValue JSC_call(JSGlobalObject *ctx, JSValue function, JSValue thisValue, uint32_t argc, const JSValue *args), JSC_construct(JSGlobalObject *ctx, JSValue constructor, uint32_t argc, const JSValue *args, JSValue newTarget);
void throwStackOverflowError(JSGlobalObject *ctx);
#endif
