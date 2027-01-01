/// RegExp, its table and what lies around it, beside yarr.h. RegExpCache.h, RegExpCachedResult.h and RegExpGlobalData.h of JavaScriptCore (two-clause BSD) were read; RegExp.*, RegExpObject.*,
/// RegExpPrototype.* and RegExpMatchesArray.h (LGPL) were not read: those parts are written from our own description, the text of ECMAScript and what the stock bun shows.
#ifndef LOKMA_REGEXP_INTERNALS_H
#define LOKMA_REGEXP_INTERNALS_H
#include "JSGlobalObject.h"
#include "yarr.h"

JSString *jsEmptyString(VM *vm);

static inline bool RegExp_globalOrSticky(const RegExp *r) { return r->flags & (YarrFlag_Global | YarrFlag_Sticky); }
static inline bool RegExp_eitherUnicode(const RegExp *r) { return r->flags & (YarrFlag_Unicode | YarrFlag_UnicodeSets); }
void RegExp_visitChildren(JSCell *cell, SlotVisitor *v), RegExp_destroy(VM *vm, JSCell *cell);
/// Back to "not compiled": little room, or old age.
void RegExp_deleteCode(VM *vm, RegExp *r);

/// A match on letters that no JSString holds, as of a host; they stay where they are until it is over. `ovector` NULL: only the place.
MatchResult RegExp_matchLetters(JSGlobalObject *ctx, RegExp *r, const void *letters, YarrCharSize size, uint32_t length, uint32_t start, int32_t *ovector);
/// The interpreter alone, on the thread of the runtime. After JSRegExpResult_ErrorInternal the exception of the stop is set, after another error none.
JSRegExpResult RegExp_interpret(JSGlobalObject *ctx, const BytecodePattern *bytecode, const void *letters, YarrCharSize size, uint32_t length, uint32_t start, int32_t *ovector, MatchResult *result);

/// RegExp_matchConcurrently with letters of the graph, and with groups if `ovector` is given. False: not decided, on a compiler thread no code is made.
bool RegExp_matchLettersConcurrently(VM *vm, RegExp *r, const StringImpl *text, uint32_t start, int32_t *ovector, MatchResult *result);
/// Yarr::parseFlags. -1: a letter that is none, one twice, or `u` with `v`.
int RegExp_parseFlags(const StringImpl *letters);

/// RegExpCache: `VM.regExpCache`, NULL until the first expression.
typedef struct RegExpCache RegExpCache;
RegExp *RegExpCache_lookup(VM *vm, StringImpl *pattern, uint8_t flags);
Structure *JSGlobalObject_regExpStructure(JSGlobalObject *ctx);
RegExp *RegExpCache_ensureEmptyRegExp(JSGlobalObject *ctx);
void RegExpCache_visit(VM *vm, SlotVisitor *v), RegExpCache_deleteAllCode(VM *vm), RegExpCache_end(VM *vm);
uint32_t RegExpCache_count(VM *vm);

/// RegExpGlobalData::performMatch, recordMatch.
void RegExpCachedResult_record(JSGlobalObject *ctx, RegExp *r, JSString *input, MatchResult result, bool oneCharacterMatch);
void RegExpCachedResult_visit(RegExpCachedResult *c, SlotVisitor *v);
/// Group `number` of the last match, `lastParen` for number UINT32_MAX. ValueException after an exception; not protected, like all below.
JSValue RegExpCachedResult_group(JSGlobalObject *ctx, uint32_t number), RegExpCachedResult_leftContext(JSGlobalObject *ctx), RegExpCachedResult_rightContext(JSGlobalObject *ctx),
    RegExpCachedResult_input(JSGlobalObject *ctx);
bool RegExpCachedResult_setInput(JSGlobalObject *ctx, JSString *input);

/// RegExpMatchesArray. `ovector`: what a match has written, it is read before anything can run. NULL: an exception.
JSObject *createRegExpMatchesArray(JSGlobalObject *ctx, JSString *input, RegExp *r, MatchResult result, const int32_t *ovector);
JSObject *createEmptyRegExpMatchesArray(JSGlobalObject *ctx, JSString *input, RegExp *r);
/// The object with a value for each name; `values` has one for each group.
JSObject *RegExp_createGroups(JSGlobalObject *ctx, RegExp *r, const JSValue *values, const int32_t *ovector);

/// What `exec` and the others do when nobody has put another `exec` in the way. ValueException after an exception.
JSObject *RegExpObject_create(VM *vm, Structure *structure, RegExp *r, bool areLegacyFeaturesEnabled);
JSValue RegExpObject_exec(JSGlobalObject *ctx, RegExpObject *o, JSString *text);
/// The match that `exec` and `test` make, with what it does to `lastIndex` and RegExp.$1. False: an exception. `result->start` JSRegExpNoMatch: none.
bool RegExpObject_match(JSGlobalObject *ctx, RegExpObject *o, JSString *text, int32_t **ovector, MatchResult *result);
/// -1 if there is no match, -2 after an exception. Does not touch `lastIndex`.
int64_t RegExpObject_search(JSGlobalObject *ctx, RegExpObject *o, JSString *text);
/// All matches from the first letter on, for the compiler, which has set `lastIndex` to 0 itself. `null` for no match.
JSValue RegExp_collectMatches(JSGlobalObject *ctx, RegExp *r, JSString *text);
/// One step of what matchAll() gives: the match, owned by the caller, or `*isDone`.
JSValue RegExpStringIterator_next(JSGlobalObject *ctx, JSValue iterator, int *isDone);
/// With `g`, when nobody can see how it is done (js_is_untouched). `null` for no match.
JSValue RegExpObject_matchGlobal(JSGlobalObject *ctx, RegExpObject *o, JSString *text);
/// Without `y`, the same.
JSValue RegExpObject_splitFast(JSGlobalObject *ctx, RegExpObject *o, JSString *text, uint32_t limit);
/// False: an exception, also when it is read-only.
bool RegExpObject_setLastIndex(JSGlobalObject *ctx, RegExpObject *o, uint32_t lastIndex);
/// The next place after a match of nothing.
uint32_t RegExp_advance(const RegExp *r, const StringImpl *text, uint32_t index);

/// Doors to the engine, in jsc/doors/regexp.c. Both true after an exception: the program is wanted to stop.
bool RegExp_askHost(JSGlobalObject *ctx), RegExp_pollInLoop(JSGlobalObject *ctx, uint32_t letters);
#endif
