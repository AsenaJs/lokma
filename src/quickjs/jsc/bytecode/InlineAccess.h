/// The first bytes of a place of FTL, written anew for its first case. From the behaviour of bytecode/InlineAccess.h of JavaScriptCore (two-clause BSD). Every `generate` says false for a place of Baseline
/// and DFG, and when the code does not fit: then the case becomes a handler or a stub.
#ifndef LOKMA_INLINE_ACCESS_H
#define LOKMA_INLINE_ACCESS_H
#include "InlineCacheInternals.h"
bool InlineAccess_generateSelfPropertyAccess(PropertyInlineCache *cache, Structure *structure, PropertyOffset offset);
bool InlineAccess_canGenerateSelfPropertyReplace(const PropertyInlineCache *cache, PropertyOffset offset);
bool InlineAccess_generateSelfPropertyReplace(PropertyInlineCache *cache, Structure *structure, PropertyOffset offset);
bool InlineAccess_isCacheableArrayLength(const PropertyInlineCache *cache, const JSObject *array), InlineAccess_generateArrayLength(PropertyInlineCache *cache, const JSObject *array);
bool InlineAccess_isCacheableStringLength(const PropertyInlineCache *cache), InlineAccess_generateStringLength(PropertyInlineCache *cache);
bool InlineAccess_generateSelfInAccess(PropertyInlineCache *cache, Structure *structure);
#endif
