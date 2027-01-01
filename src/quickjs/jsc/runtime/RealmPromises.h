/// What the realm holds for promises and proxies: a field of JSContext. The structures are made at the first question, since each needs a prototype that the library makes first.
#ifndef LOKMA_REALM_PROMISES_H
#define LOKMA_REALM_PROMISES_H
#include "JSPromise.h"
typedef struct RealmPromises {
    Structure *promise, *functionWithFields, *proxy, *callableProxy, *arrayIterator, *stringIterator, *wrapForValidIterator, *asyncFromSyncIterator;
    /// Only if `keepsJobs`: node:vm with microtaskMode.
    MicrotaskQueue heldJobs;
    bool keepsJobs;
} RealmPromises;
RealmPromises *JSGlobalObject_promises(JSGlobalObject *ctx);
void RealmPromises_visit(RealmPromises *of, SlotVisitor *v), RealmPromises_end(RealmPromises *of);
void JSGlobalObject_readyStructuresForCode(JSGlobalObject *ctx);
Structure *JSGlobalObject_arrayIteratorStructure(JSGlobalObject *ctx), *JSGlobalObject_stringIteratorStructure(JSGlobalObject *ctx), *JSGlobalObject_wrapForValidIteratorStructure(JSGlobalObject *ctx),
    *JSGlobalObject_asyncFromSyncIteratorStructure(JSGlobalObject *ctx);
#endif
