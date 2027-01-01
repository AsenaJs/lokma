/// Yarr's parser: reads the text of a regular expression and tells its delegate, YarrPatternConstructor, about each term; without a delegate it only looks for errors. After yarr/YarrParser.h,
/// yarr/YarrSyntaxChecker.cpp and yarr/YarrErrorCode.cpp (BSD, two clauses). Where the YarrParser.h of Bun's fork accepts something else, it is followed: escaped letters and texts in the classes
/// of `v`, letters of a group's name, and patterns that are long because of their classes.
#include "YarrInternal.h"

static const uint32_t errorCodePoint = 0xffffffff;
static const uint64_t quantifyInfinite64 = UINT64_MAX;
enum { tokensBetweenPolls = 4096, maxPatternSizeWithCharacterClasses = 4 * maxPatternSize };
bool Yarr_useRegExpBufferBoundaries = false;

typedef enum ParseEscapeMode { ParseEscape_Normal, ParseEscape_CharacterClass, ParseEscape_ClassSet, ParseEscape_ClassStringDisjunction } ParseEscapeMode;
typedef enum TokenType { Token_NotAtom, Token_Atom, Token_Lookbehind, Token_SetDisjunction, Token_SetDisjunctionMayContainStrings } TokenType;
typedef enum ParenthesesType { Parentheses_Subpattern, Parentheses_Assertion, Parentheses_LookbehindAssertion } ParenthesesType;

/// ClassSetConstructionState; CharacterClassConstructionState is its first five.
typedef enum ClassState {
    ClassState_Empty, ClassState_CachedCharacter, ClassState_CachedCharacterHyphen, ClassState_AfterCharacterClass, ClassState_AfterCharacterClassHyphen, ClassState_AfterSetRange,
    ClassState_AfterSetOperand, ClassState_AfterSetOperator
} ClassState;
typedef struct NestingState { uint8_t setOp; bool mayContainStrings, inverted; } NestingState;

/// CharacterClassParserDelegate and ClassSetParserDelegate.
typedef struct ClassParser {
    uint8_t state, setOp;
    bool mayContainStrings, inverted;
    uint32_t character;
    Vector(NestingState) nestedParseState;
} ClassParser;

/// ClassStringDisjunctionParserDelegate.
typedef struct StringParser { bool mayContainStrings; CharacterVector inProgress; YarrTextVector strings; } StringParser;

/// A list of names: the numbers of its first and last cell plus one, 0 for none.
typedef struct NameCell { uint32_t name, next; } NameCell;
typedef struct NameList { uint32_t first, last; } NameList;
typedef struct ParenthesesLevel { NameList active, prior; uint8_t type; } ParenthesesLevel;

typedef struct Parser {
    YarrPatternConstructor *delegate;
    Arena *arena;
    JSGlobalObject *ctx;
    const uint8_t *data8;
    const uint16_t *data16;
    uint32_t size, index;
    uint8_t compileMode, errorCode;
    bool isNamedForwardReferenceAllowed, allowRegExpBufferBoundaries, kIdentityEscapeSeen;
    uint32_t backReferenceLimit, numSubpatterns, maxSeenBackReference, numCaptures, tokensUntilPoll;
    /// The parentheses that are open; the first is the whole pattern.
    Vector(ParenthesesLevel) levels;
    YarrTextVector *names;
    /// From the hash of a name to its number plus one; `nextOfHash` leads to the next with the same.
    HashMap nameNumbers;
    CharacterVector nextOfHash;
    Vector(NameCell) nameCells;
    /// By number of the name: has a group; has one that excludes another here; was used before its group.
    Vector(uint8_t) nameStates;
    bool hasNamedGroups;
    CharacterVector forwardReferenceNames;
} Parser;
enum { Name_IsGroup = 1, Name_IsActive = 2, Name_IsForwardReference = 4 };

#define TELL(p, name, ...) do { if ((p)->delegate) YarrPatternConstructor_##name((p)->delegate, ##__VA_ARGS__); } while (0)

static bool isASCIIDigit(uint32_t ch) { return ch - '0' < 10; }
static bool isASCIIAlpha(uint32_t ch) { return (ch | 0x20) - 'a' < 26; }
static bool isASCIIHexDigit(uint32_t ch) { return isASCIIDigit(ch) || (ch | 0x20) - 'a' < 6; }
static uint32_t toASCIIHexValue(uint32_t ch) { return ch < 'A' ? ch - '0' : (ch - 'A' + 10) & 0xf; }
static bool isLead(uint32_t ch) { return (ch & 0xfffffc00) == 0xd800; }
static bool isTrail(uint32_t ch) { return (ch & 0xfffffc00) == 0xdc00; }
static uint32_t supplementary(uint32_t lead, uint32_t trail) { return ((lead & 0x3ff) << 10) + (trail & 0x3ff) + 0x10000; }

static bool hasError(const Parser *p) { return p->errorCode != YarrError_NoError; }
static bool isLegacy(const Parser *p) { return p->compileMode == CompileMode_Legacy; }
static bool atEnd(const Parser *p) { return p->index == p->size; }
static uint32_t peek(const Parser *p) { return p->data8 ? p->data8[p->index] : p->data16[p->index]; }
static uint32_t consume(Parser *p) { uint32_t ch = peek(p); p->index++; return ch; }
static bool peekIsDigit(const Parser *p) { return !atEnd(p) && isASCIIDigit(peek(p)); }
static bool tryConsume(Parser *p, uint32_t ch)
{
    if (atEnd(p) || peek(p) != ch) return false;
    p->index++;
    return true;
}

static uint32_t consumeNumber(Parser *p)
{
    uint64_t n = 0;
    while (peekIsDigit(p)) {
        n = n * 10 + (consume(p) - '0');
        if (n > UINT32_MAX) n = (uint64_t)UINT32_MAX + 1;
    }
    return n > UINT32_MAX ? quantifyInfinite : (uint32_t)n;
}

static uint64_t consumeNumber64(Parser *p)
{
    uint64_t n = 0;
    bool overflowed = false;
    while (peekIsDigit(p)) {
        overflowed |= __builtin_mul_overflow(n, 10, &n);
        overflowed |= __builtin_add_overflow(n, (uint64_t)(consume(p) - '0'), &n);
    }
    return overflowed ? quantifyInfinite64 : n;
}

static uint32_t consumeOctal(Parser *p, uint32_t count)
{
    uint32_t octal = 0;
    while (count-- && octal < 32 && !atEnd(p) && peek(p) - '0' < 8) octal = octal * 8 + (consume(p) - '0');
    return octal;
}

static uint32_t tryConsumeHex(Parser *p, uint32_t count)
{
    uint32_t state = p->index, n = 0;
    while (count--) {
        if (atEnd(p) || !isASCIIHexDigit(peek(p))) {
            p->index = state;
            return errorCodePoint;
        }
        n = n << 4 | toASCIIHexValue(consume(p));
    }
    return n;
}

static bool pollWantsStop(Parser *p)
{
    if (--p->tokensUntilPoll) return false;
    p->tokensUntilPoll = tokensBetweenPolls;
    if (!p->ctx || !Yarr_isInterrupted(p->ctx)) return false;
    p->errorCode = YarrError_Interrupted;
    return true;
}

static uint32_t consumePossibleSurrogatePair(Parser *p, bool isGroupName)
{
    uint32_t ch = consume(p);
    if (isLead(ch) && (!isLegacy(p) || isGroupName) && !atEnd(p) && isTrail(peek(p))) ch = supplementary(ch, consume(p));
    return ch;
}

static uint32_t tryConsumeUnicodeEscape(Parser *p, bool isGroupName)
{
    bool unicodePatternOrGroupName = !isLegacy(p) || isGroupName;
    if (!tryConsume(p, 'u') || atEnd(p)) {
        if (unicodePatternOrGroupName) p->errorCode = YarrError_InvalidUnicodeEscape;
        return errorCodePoint;
    }
    if (unicodePatternOrGroupName && tryConsume(p, '{')) {
        uint32_t codePoint = 0;
        do {
            if (atEnd(p) || !isASCIIHexDigit(peek(p)) || (codePoint = codePoint << 4 | toASCIIHexValue(consume(p))) > UCHAR_MAX_VALUE) {
                p->errorCode = YarrError_InvalidUnicodeCodePointEscape;
                return errorCodePoint;
            }
        } while (!atEnd(p) && peek(p) != '}');
        if (!tryConsume(p, '}')) {
            p->errorCode = YarrError_InvalidUnicodeCodePointEscape;
            return errorCodePoint;
        }
        return codePoint;
    }
    uint32_t codeUnit = tryConsumeHex(p, 4);
    if (codeUnit == errorCodePoint) {
        if (unicodePatternOrGroupName) p->errorCode = YarrError_InvalidUnicodeEscape;
        return errorCodePoint;
    }
    if (isLead(codeUnit) && unicodePatternOrGroupName && p->size - p->index >= 6 && peek(p) == '\\') {
        uint32_t state = p->index;
        consume(p);
        if (tryConsume(p, 'u')) {
            uint32_t surrogate2 = tryConsumeHex(p, 4);
            if (isTrail(surrogate2)) return supplementary(codeUnit, surrogate2);
        }
        p->index = state;
    }
    return codeUnit;
}

static uint32_t tryConsumeIdentifierCharacter(Parser *p)
{
    if (tryConsume(p, '\\')) return tryConsumeUnicodeEscape(p, true);
    return consumePossibleSurrogatePair(p, true);
}

static bool isIdentifierStart(uint32_t ch)
{
    if (ch < 0x80) return isASCIIAlpha(ch) || ch == '_' || ch == '$';
    return ch != errorCodePoint && Yarr_hasBinaryProperty(ch, "ID_Start");
}
static bool isIdentifierPart(uint32_t ch)
{
    if (ch < 0x80) return isIdentifierStart(ch) || isASCIIDigit(ch);
    return ch != errorCodePoint && (Yarr_hasBinaryProperty(ch, "ID_Continue") || ch == 0x200c || ch == 0x200d);
}

/// The number of a name plus one, given at its first use.
static uint32_t nameNumber(Parser *p, const CharacterVector *letters)
{
    uint64_t hash = 0xcbf29ce484222325;
    Vector_for(letters, i) hash = (hash ^ letters->data[i]) * 0x100000001b3;
    bool isNew;
    uint32_t number = p->names->size + 1;
    uint32_t first = (uint32_t)*HashMap_add(p->arena, &p->nameNumbers, hash, number, &isNew);
    for (uint32_t i = isNew ? 0 : first; i; i = p->nextOfHash.data[i - 1]) {
        const struct YarrText *text = &p->names->data[i - 1];
        if (text->length == letters->size && !memcmp(text->letters, letters->data, letters->size * sizeof(uint32_t))) return i;
    }
    Vector_append(p->arena, p->names, (struct YarrText){ letters->data, letters->size });
    Vector_append(p->arena, &p->nextOfHash, isNew ? 0 : p->nextOfHash.data[first - 1]);
    if (!isNew) p->nextOfHash.data[first - 1] = number;
    Vector_append(p->arena, &p->nameStates, 0);
    return number;
}

/// tryConsumeGroupName(): 0 if there is none; an escape that is wrong is an error.
static uint32_t tryConsumeGroupName(Parser *p)
{
    if (atEnd(p)) return 0;
    uint32_t state = p->index, ch = tryConsumeIdentifierCharacter(p);
    if (isIdentifierStart(ch)) {
        CharacterVector letters = { 0 };
        Vector_append(p->arena, &letters, ch);
        while (!atEnd(p)) {
            ch = tryConsumeIdentifierCharacter(p);
            if (ch == '>') return nameNumber(p, &letters);
            if (!isIdentifierPart(ch)) break;
            Vector_append(p->arena, &letters, ch);
        }
    }
    p->index = state;
    return 0;
}

static void NameList_append(Parser *p, NameList *list, NameList from)
{
    if (!from.first) return;
    if (list->first) p->nameCells.data[list->last - 1].next = from.first;
    else list->first = from.first;
    list->last = from.last;
}
static void NameList_add(Parser *p, NameList *list, uint32_t name)
{
    Vector_append(p->arena, &p->nameCells, (NameCell){ name, 0 });
    NameList_append(p, list, (NameList){ p->nameCells.size, p->nameCells.size });
}

/// NamedCaptureGroups. A name may come again only in another alternative. JavaScriptCore copies the set of active names at each opening parenthesis; here a name is marked as active, and each open
/// parenthesis has the list of those that its current alternative added and of those of its earlier ones.
static bool NamedCaptureGroups_add(Parser *p, uint32_t name)
{
    uint8_t *state = &p->nameStates.data[name - 1];
    *state |= Name_IsGroup;
    p->hasNamedGroups = true;
    if (*state & Name_IsActive) return false;
    *state |= Name_IsActive;
    NameList_add(p, &Vector_last(&p->levels).active, name);
    return true;
}
static void NamedCaptureGroups_nextAlternative(Parser *p)
{
    ParenthesesLevel *level = &Vector_last(&p->levels);
    for (uint32_t i = level->active.first; i; i = p->nameCells.data[i - 1].next) p->nameStates.data[p->nameCells.data[i - 1].name - 1] &= (uint8_t)~Name_IsActive;
    NameList_append(p, &level->prior, level->active);
    level->active = (NameList){ 0 };
}
static void NamedCaptureGroups_popParenthesis(Parser *p)
{
    ParenthesesLevel level = Vector_takeLast(&p->levels);
    NameList *active = &Vector_last(&p->levels).active;
    NameList_append(p, active, level.active);
    for (uint32_t i = level.prior.first, next; i; i = next) {
        next = p->nameCells.data[i - 1].next;
        uint8_t *state = &p->nameStates.data[p->nameCells.data[i - 1].name - 1];
        if (*state & Name_IsActive) continue;
        *state |= Name_IsActive;
        p->nameCells.data[i - 1].next = 0;
        NameList_append(p, active, (NameList){ i, i });
    }
}

static void CharacterClassParser_atomPatternCharacter(Parser *p, ClassParser *c, uint32_t ch, bool hyphenIsRange)
{
    switch ((ClassState)c->state) {
    case ClassState_AfterCharacterClass:
        if (hyphenIsRange && ch == '-') {
            TELL(p, atomCharacterClassAtom, '-');
            c->state = ClassState_AfterCharacterClassHyphen;
            return;
        }
        __attribute__((fallthrough));
    case ClassState_Empty:
        c->character = ch;
        c->state = ClassState_CachedCharacter;
        return;
    case ClassState_CachedCharacter:
        if (hyphenIsRange && ch == '-') c->state = ClassState_CachedCharacterHyphen;
        else {
            TELL(p, atomCharacterClassAtom, c->character);
            c->character = ch;
        }
        return;
    case ClassState_CachedCharacterHyphen:
        if (ch < c->character) {
            p->errorCode = YarrError_CharacterClassRangeOutOfOrder;
            return;
        }
        TELL(p, atomCharacterClassRange, c->character, ch);
        c->state = ClassState_Empty;
        return;
    case ClassState_AfterCharacterClassHyphen:
        if (p->compileMode == CompileMode_Unicode) {
            p->errorCode = YarrError_CharacterClassRangeInvalid;
            return;
        }
        TELL(p, atomCharacterClassAtom, ch);
        c->state = ClassState_Empty;
        return;
    case ClassState_AfterSetRange:
    case ClassState_AfterSetOperand:
    case ClassState_AfterSetOperator: __builtin_unreachable();
    }
}

static void CharacterClassParser_atomBuiltInCharacterClass(Parser *p, ClassParser *c, uint32_t classID, bool invert)
{
    switch ((ClassState)c->state) {
    case ClassState_CachedCharacter:
        TELL(p, atomCharacterClassAtom, c->character);
        __attribute__((fallthrough));
    case ClassState_Empty:
    case ClassState_AfterCharacterClass:
        TELL(p, atomCharacterClassBuiltIn, classID, invert);
        c->state = ClassState_AfterCharacterClass;
        return;
    case ClassState_CachedCharacterHyphen:
        TELL(p, atomCharacterClassAtom, c->character);
        TELL(p, atomCharacterClassAtom, '-');
        __attribute__((fallthrough));
    case ClassState_AfterCharacterClassHyphen:
        if (p->compileMode == CompileMode_Unicode) {
            p->errorCode = YarrError_CharacterClassRangeInvalid;
            return;
        }
        TELL(p, atomCharacterClassBuiltIn, classID, invert);
        c->state = ClassState_Empty;
        return;
    case ClassState_AfterSetRange:
    case ClassState_AfterSetOperand:
    case ClassState_AfterSetOperator: __builtin_unreachable();
    }
}

static void CharacterClassParser_end(Parser *p, ClassParser *c)
{
    if (c->state == ClassState_CachedCharacter || c->state == ClassState_CachedCharacterHyphen) TELL(p, atomCharacterClassAtom, c->character);
    if (c->state == ClassState_CachedCharacterHyphen) TELL(p, atomCharacterClassAtom, '-');
    TELL(p, atomCharacterClassEnd);
}

static bool isUnionOpActive(const ClassParser *c) { return c->setOp == SetOp_Default || c->setOp == SetOp_Union; }

static void flushCachedCharacterIfNeeded(Parser *p, ClassParser *c)
{
    if (c->state == ClassState_CachedCharacter) {
        TELL(p, atomCharacterClassAtom, c->character);
        c->state = ClassState_Empty;
    } else if (c->state == ClassState_CachedCharacterHyphen || c->state == ClassState_AfterCharacterClassHyphen) p->errorCode = YarrError_InvalidClassSetCharacter;
}

static void computeMayContainStrings(ClassParser *c, bool rhsMayContainStrings)
{
    switch ((CharacterClassSetOp)c->setOp) {
    case SetOp_Default:
    case SetOp_Union: c->mayContainStrings |= rhsMayContainStrings; break;
    case SetOp_Intersection: c->mayContainStrings &= rhsMayContainStrings; break;
    case SetOp_Subtraction: break;
    }
}

static void nestedClassBegin(Parser *p, ClassParser *c, bool invert)
{
    flushCachedCharacterIfNeeded(p, c);
    TELL(p, atomCharacterClassPushNested, invert);
    Vector_append(p->arena, &c->nestedParseState, (NestingState){ c->setOp, c->mayContainStrings, c->inverted });
    c->setOp = SetOp_Default;
    c->mayContainStrings = false;
    c->inverted = invert;
}

static void ClassSetParser_end(Parser *p, ClassParser *c)
{
    if (c->state == ClassState_CachedCharacter) TELL(p, atomCharacterClassAtom, c->character);
    else if (c->state == ClassState_CachedCharacterHyphen || c->state == ClassState_AfterCharacterClassHyphen || c->state == ClassState_AfterSetOperator)
        p->errorCode = YarrError_InvalidClassSetCharacter;
    if (c->inverted && c->mayContainStrings) p->errorCode = YarrError_NegatedClassSetMayContainStrings;
    TELL(p, atomCharacterClassEnd);
}

/// True at the end of the outermost class.
static bool nestedClassEnd(Parser *p, ClassParser *c)
{
    flushCachedCharacterIfNeeded(p, c);
    if (c->inverted && c->mayContainStrings) p->errorCode = YarrError_NegatedClassSetMayContainStrings;
    if (!c->nestedParseState.size) {
        ClassSetParser_end(p, c);
        return true;
    }
    bool rhsMayContainStrings = c->mayContainStrings;
    NestingState last = Vector_takeLast(&c->nestedParseState);
    c->setOp = last.setOp;
    c->inverted = last.inverted;
    c->mayContainStrings = last.mayContainStrings;
    TELL(p, atomCharacterClassPopNested, c->inverted);
    c->state = ClassState_AfterSetOperand;
    computeMayContainStrings(c, rhsMayContainStrings);
    return false;
}

static void switchFromDefaultOpToUnionOpIfNeeded(Parser *p, ClassParser *c)
{
    if (c->setOp != SetOp_Default) return;
    c->setOp = SetOp_Union;
    TELL(p, atomCharacterClassSetOp, SetOp_Union);
}

/// setSubtractOp(), setIntersectionOp().
static void setOperator(Parser *p, ClassParser *c, CharacterClassSetOp setOp)
{
    if (c->state == ClassState_Empty || (c->setOp != SetOp_Default && c->setOp != setOp)) {
        p->errorCode = YarrError_InvalidClassSetOperation;
        return;
    }
    flushCachedCharacterIfNeeded(p, c);
    c->setOp = (uint8_t)setOp;
    TELL(p, atomCharacterClassSetOp, setOp);
    c->state = ClassState_AfterSetOperator;
}

static bool canTakeSetOperand(Parser *p, ClassParser *c)
{
    switch ((ClassState)c->state) {
    case ClassState_Empty:
    case ClassState_AfterSetOperator: return true;
    case ClassState_CachedCharacter:
        if (!isUnionOpActive(c)) return false;
        flushCachedCharacterIfNeeded(p, c);
        return true;
    case ClassState_CachedCharacterHyphen:
    case ClassState_AfterCharacterClassHyphen:
    case ClassState_AfterCharacterClass:
    case ClassState_AfterSetRange:
    case ClassState_AfterSetOperand: return isUnionOpActive(c);
    }
    __builtin_unreachable();
}

static void ClassSetParser_atomPatternCharacter(Parser *p, ClassParser *c, uint32_t ch, bool hyphenIsRange)
{
    switch ((ClassState)c->state) {
    case ClassState_AfterCharacterClass:
        if (hyphenIsRange && isUnionOpActive(c) && ch == '-') {
            TELL(p, atomCharacterClassAtom, '-');
            c->state = ClassState_AfterCharacterClassHyphen;
            return;
        }
        __attribute__((fallthrough));
    case ClassState_AfterSetRange:
        switchFromDefaultOpToUnionOpIfNeeded(p, c);
        __attribute__((fallthrough));
    case ClassState_Empty:
    case ClassState_AfterSetOperator:
        if (hyphenIsRange && ch == '-') {
            p->errorCode = YarrError_InvalidClassSetCharacter;
            return;
        }
        break;
    case ClassState_CachedCharacter:
        if (!isUnionOpActive(c)) {
            p->errorCode = YarrError_InvalidClassSetOperation;
            return;
        }
        if (ch == '-') {
            c->state = ClassState_CachedCharacterHyphen;
            return;
        }
        TELL(p, atomCharacterClassAtom, c->character);
        switchFromDefaultOpToUnionOpIfNeeded(p, c);
        break;
    case ClassState_CachedCharacterHyphen:
        if (ch < c->character) {
            p->errorCode = YarrError_CharacterClassRangeOutOfOrder;
            return;
        }
        TELL(p, atomCharacterClassRange, c->character, ch);
        switchFromDefaultOpToUnionOpIfNeeded(p, c);
        c->state = ClassState_AfterSetRange;
        return;
    case ClassState_AfterCharacterClassHyphen:
        p->errorCode = YarrError_CharacterClassRangeInvalid;
        return;
    case ClassState_AfterSetOperand:
        if (!isUnionOpActive(c) || (hyphenIsRange && ch == '-')) {
            p->errorCode = YarrError_InvalidClassSetOperation;
            return;
        }
        switchFromDefaultOpToUnionOpIfNeeded(p, c);
        break;
    }
    c->character = ch;
    c->state = ClassState_CachedCharacter;
}

static void ClassSetParser_atomBuiltInCharacterClass(Parser *p, ClassParser *c, uint32_t classID, bool invert)
{
    switch ((ClassState)c->state) {
    case ClassState_CachedCharacter:
        if (!isUnionOpActive(c)) {
            p->errorCode = YarrError_InvalidClassSetOperation;
            return;
        }
        TELL(p, atomCharacterClassAtom, c->character);
        __attribute__((fallthrough));
    case ClassState_AfterSetRange:
        switchFromDefaultOpToUnionOpIfNeeded(p, c);
        __attribute__((fallthrough));
    case ClassState_Empty:
    case ClassState_AfterCharacterClass:
    case ClassState_AfterSetOperator: break;
    case ClassState_CachedCharacterHyphen:
        TELL(p, atomCharacterClassAtom, c->character);
        TELL(p, atomCharacterClassAtom, '-');
        __attribute__((fallthrough));
    case ClassState_AfterCharacterClassHyphen:
        p->errorCode = YarrError_CharacterClassRangeInvalid;
        return;
    case ClassState_AfterSetOperand:
        if (!isUnionOpActive(c)) p->errorCode = YarrError_InvalidClassSetOperation;
        break;
    }
    computeMayContainStrings(c, Yarr_characterClassMayContainStrings(classID));
    TELL(p, atomCharacterClassBuiltIn, classID, invert);
    c->state = ClassState_AfterCharacterClass;
}

static void StringParser_newAlternative(Parser *p, StringParser *s)
{
    if (s->inProgress.size != 1) s->mayContainStrings = true;
    Vector_append(p->arena, &s->strings, (struct YarrText){ s->inProgress.data, s->inProgress.size });
    s->inProgress = (CharacterVector){ 0 };
}

/// What parseEscape() reports to: the pattern, or the class or \q{} that it stands in.
typedef struct EscapeDelegate { ParseEscapeMode mode; ClassParser *classParser; StringParser *stringParser; } EscapeDelegate;

static void escapedCharacter(Parser *p, const EscapeDelegate *d, uint32_t ch)
{
    switch (d->mode) {
    case ParseEscape_Normal: TELL(p, atomPatternCharacter, ch); break;
    case ParseEscape_CharacterClass: CharacterClassParser_atomPatternCharacter(p, d->classParser, ch, false); break;
    case ParseEscape_ClassSet: ClassSetParser_atomPatternCharacter(p, d->classParser, ch, false); break;
    case ParseEscape_ClassStringDisjunction:
        Vector_append(p->arena, &d->stringParser->inProgress, ch);
        break;
    }
}

/// `letter` stands for the class, but in \q{} for itself.
static void escapedClass(Parser *p, const EscapeDelegate *d, uint32_t classID, bool invert, uint32_t letter)
{
    switch (d->mode) {
    case ParseEscape_Normal: TELL(p, atomBuiltInCharacterClass, classID, invert); break;
    case ParseEscape_CharacterClass: CharacterClassParser_atomBuiltInCharacterClass(p, d->classParser, classID, invert); break;
    case ParseEscape_ClassSet: ClassSetParser_atomBuiltInCharacterClass(p, d->classParser, classID, invert); break;
    case ParseEscape_ClassStringDisjunction: escapedCharacter(p, d, letter); break;
    }
}

static bool isIdentityEscapeAnError(Parser *p, ParseEscapeMode mode, uint32_t ch)
{
    if (isLegacy(p) || ch >= 0x80) return false;
    bool isInSet = mode == ParseEscape_ClassSet || mode == ParseEscape_ClassStringDisjunction;
    if (ch && strchr(isInSet ? "^$\\.*+?()[]{}|/&-!#%,:;<=>@`~" : "^$\\.*+?()[]{}|/", (int)ch)) return false;
    p->errorCode = YarrError_InvalidIdentityEscape;
    return true;
}

static uint32_t consumeAndCheckIfValidClassSetCharacter(Parser *p)
{
    uint32_t ch = consumePossibleSurrogatePair(p, false);
    if (!ch || (ch < 0x80 && strchr("()[]{}/|", (int)ch))) {
        p->errorCode = YarrError_InvalidClassSetCharacter;
        return errorCodePoint;
    }
    if (ch < 0x80 && !atEnd(p) && ch == peek(p) && strchr("&!#$%*+,.:;<=>?@^`~", (int)ch)) {
        p->errorCode = YarrError_InvalidClassSetOperation;
        return errorCodePoint;
    }
    return ch;
}

/// tryConsumeUnicodePropertyExpression(): behind the opening brace.
static uint32_t tryConsumeUnicodePropertyExpression(Parser *p)
{
    enum { longestName = 63 };
    char texts[2][longestName + 1];
    uint32_t lengths[2] = { 0, 0 }, part = 0;
    bool isWrong = false;
    for (bool isFirst = true; !atEnd(p); isFirst = false) {
        uint32_t ch = consume(p);
        if (!isFirst && ch == '}') {
            uint32_t classID = NoCharacterClassID;
            if (!isWrong) {
                texts[0][lengths[0]] = 0;
                texts[1][lengths[1]] = 0;
                classID = part ? Yarr_unicodeMatchPropertyValue(texts[0], texts[1]) : Yarr_unicodeMatchProperty(texts[0], p->compileMode);
            }
            if (classID == NoCharacterClassID) p->errorCode = YarrError_InvalidUnicodePropertyExpression;
            return classID;
        }
        if (!isFirst && ch == '=') {
            if (part) isWrong = true;
            part = 1;
            continue;
        }
        bool isNameCharacter = isASCIIAlpha(ch) || isASCIIDigit(ch) || ch == '_' || ch == '=';
        if (isFirst && !isNameCharacter) break;
        if (!isNameCharacter || lengths[part] == longestName) isWrong = true;
        else texts[part][lengths[part]++] = (char)ch;
    }
    p->errorCode = YarrError_InvalidUnicodePropertyExpression;
    return NoCharacterClassID;
}

static bool parseClassStringDisjunction(Parser *p);

static TokenType parseEscape(Parser *p, const EscapeDelegate *d)
{
    bool isUnicode = !isLegacy(p);
    consume(p);
    if (atEnd(p)) {
        p->errorCode = YarrError_EscapeUnterminated;
        return Token_NotAtom;
    }
    uint32_t letter = peek(p);
    if (p->allowRegExpBufferBoundaries && isUnicode && (letter == 'A' || letter == 'z' || letter == 'Z')) {
        consume(p);
        if (d->mode != ParseEscape_Normal) {
            p->errorCode = YarrError_InvalidIdentityEscape;
            return Token_Atom;
        }
        if (letter == 'A') TELL(p, assertionBOI);
        else TELL(p, assertionEOI, letter == 'Z');
        return Token_NotAtom;
    }

    switch (letter) {
    case 'b':
    case 'B':
        consume(p);
        if (d->mode == ParseEscape_Normal) {
            TELL(p, assertionWordBoundary, letter == 'B');
            return Token_NotAtom;
        }
        if (letter == 'b') escapedCharacter(p, d, '\b');
        else if (!isIdentityEscapeAnError(p, d->mode, 'B')) escapedCharacter(p, d, 'B');
        break;
    case 'd':
    case 'D':
        consume(p);
        escapedClass(p, d, DigitClassID, letter == 'D', letter);
        break;
    case 's':
    case 'S':
        consume(p);
        escapedClass(p, d, SpaceClassID, letter == 'S', letter);
        break;
    case 'w':
    case 'W':
        consume(p);
        escapedClass(p, d, WordClassID, letter == 'W', letter);
        break;

    case '0':
        consume(p);
        if (!peekIsDigit(p)) escapedCharacter(p, d, 0);
        else if (isUnicode) p->errorCode = YarrError_InvalidOctalEscape;
        else escapedCharacter(p, d, consumeOctal(p, 2));
        break;
    case '1': case '2': case '3': case '4': case '5': case '6': case '7': case '8': case '9':
        if (d->mode == ParseEscape_Normal) {
            uint32_t state = p->index, backReference = consumeNumber(p);
            if (backReference <= p->backReferenceLimit) {
                if (backReference > p->maxSeenBackReference) p->maxSeenBackReference = backReference;
                TELL(p, atomBackReference, backReference);
                break;
            }
            p->index = state;
            if (isUnicode) {
                p->errorCode = YarrError_InvalidBackreference;
                break;
            }
        }
        if (isUnicode) {
            p->errorCode = YarrError_InvalidOctalEscape;
            break;
        }
        escapedCharacter(p, d, letter < '8' ? consumeOctal(p, 3) : consume(p));
        break;

    case 'f': consume(p); escapedCharacter(p, d, '\f'); break;
    case 'n': consume(p); escapedCharacter(p, d, '\n'); break;
    case 'r': consume(p); escapedCharacter(p, d, '\r'); break;
    case 't': consume(p); escapedCharacter(p, d, '\t'); break;
    case 'v': consume(p); escapedCharacter(p, d, '\v'); break;

    case 'c': {
        uint32_t state = p->index;
        consume(p);
        if (!atEnd(p)) {
            uint32_t control = consume(p);
            if (isASCIIAlpha(control) || (!isUnicode && d->mode != ParseEscape_Normal && (isASCIIDigit(control) || control == '_'))) {
                escapedCharacter(p, d, control & 0x1f);
                break;
            }
            if (isUnicode) {
                p->errorCode = YarrError_InvalidControlLetterEscape;
                break;
            }
        }
        if (isUnicode) {
            p->errorCode = YarrError_InvalidIdentityEscape;
            break;
        }
        p->index = state;
        escapedCharacter(p, d, '\\');
        break;
    }

    case 'x': {
        consume(p);
        uint32_t x = tryConsumeHex(p, 2);
        if (x != errorCodePoint) escapedCharacter(p, d, x);
        else if (!isIdentityEscapeAnError(p, d->mode, 'x')) escapedCharacter(p, d, 'x');
        break;
    }

    case 'k': {
        consume(p);
        uint32_t state = p->index;
        if (d->mode == ParseEscape_Normal && tryConsume(p, '<')) {
            uint32_t name = tryConsumeGroupName(p);
            if (hasError(p)) break;
            if (name && p->nameStates.data[name - 1] & Name_IsGroup) {
                TELL(p, atomNamedBackReference, name);
                break;
            }
            if (name && p->isNamedForwardReferenceAllowed) {
                if (!(p->nameStates.data[name - 1] & Name_IsForwardReference)) Vector_append(p->arena, &p->forwardReferenceNames, name);
                p->nameStates.data[name - 1] |= Name_IsForwardReference;
                TELL(p, atomNamedForwardReference, name);
                break;
            }
        }
        p->index = state;
        if (!isIdentityEscapeAnError(p, d->mode, 'k')) {
            escapedCharacter(p, d, 'k');
            p->kIdentityEscapeSeen = true;
        }
        break;
    }

    case 'p':
    case 'P':
        consume(p);
        if (!isUnicode || d->mode == ParseEscape_ClassStringDisjunction) {
            if (!isIdentityEscapeAnError(p, d->mode, letter)) escapedCharacter(p, d, letter);
            break;
        }
        if (tryConsume(p, '{')) {
            uint32_t classID = tryConsumeUnicodePropertyExpression(p);
            if (classID == NoCharacterClassID) break;
            if (letter == 'P' && Yarr_characterClassMayContainStrings(classID)) p->errorCode = YarrError_NegatedClassSetMayContainStrings;
            else escapedClass(p, d, classID, letter == 'P', letter);
        } else p->errorCode = YarrError_InvalidUnicodePropertyExpression;
        break;

    case 'q':
        consume(p);
        if (d->mode == ParseEscape_ClassSet) {
            if (!atEnd(p) && peek(p) == '{') return parseClassStringDisjunction(p) ? Token_SetDisjunctionMayContainStrings : Token_SetDisjunction;
            p->errorCode = YarrError_InvalidUnicodePropertyExpression;
        }
        if (!isIdentityEscapeAnError(p, d->mode, 'q')) escapedCharacter(p, d, 'q');
        break;

    case 'u': {
        uint32_t codePoint = tryConsumeUnicodeEscape(p, false);
        if (!hasError(p)) escapedCharacter(p, d, codePoint == errorCodePoint ? 'u' : codePoint);
        break;
    }

    default:
        if ((letter == '-' && isUnicode && d->mode != ParseEscape_Normal) || !isIdentityEscapeAnError(p, d->mode, letter)) escapedCharacter(p, d, consume(p));
        break;
    }
    return Token_Atom;
}

/// At the brace behind \q. True if one of its texts is longer than a letter.
static bool parseClassStringDisjunction(Parser *p)
{
    consume(p);
    StringParser strings = { 0 };
    EscapeDelegate delegate = { .mode = ParseEscape_ClassStringDisjunction, .stringParser = &strings };
    while (!atEnd(p)) {
        if (pollWantsStop(p)) return false;
        switch (peek(p)) {
        case '}':
            consume(p);
            StringParser_newAlternative(p, &strings);
            TELL(p, atomClassStringDisjunction, &strings.strings);
            return strings.mayContainStrings;
        case '\\': parseEscape(p, &delegate); break;
        case '|':
            consume(p);
            StringParser_newAlternative(p, &strings);
            break;
        case '-':
            consume(p);
            p->errorCode = YarrError_InvalidClassSetCharacter;
            return false;
        default: {
            uint32_t ch = consumeAndCheckIfValidClassSetCharacter(p);
            if (ch != errorCodePoint) escapedCharacter(p, &delegate, ch);
            break;
        }
        }
        if (hasError(p)) return false;
    }
    p->errorCode = YarrError_ClassStringDisjunctionUnmatched;
    return false;
}

static void parseCharacterClass(Parser *p)
{
    consume(p);
    ClassParser constructor = { 0 };
    EscapeDelegate delegate = { .mode = ParseEscape_CharacterClass, .classParser = &constructor };
    bool invert = tryConsume(p, '^');
    TELL(p, atomCharacterClassBegin, invert);
    while (!atEnd(p)) {
        if (pollWantsStop(p)) return;
        switch (peek(p)) {
        case ']':
            consume(p);
            CharacterClassParser_end(p, &constructor);
            return;
        case '\\': parseEscape(p, &delegate); break;
        default: CharacterClassParser_atomPatternCharacter(p, &constructor, consumePossibleSurrogatePair(p, false), true); break;
        }
        if (hasError(p)) return;
    }
    p->errorCode = YarrError_CharacterClassUnmatched;
}

static void parseClassSet(Parser *p)
{
    consume(p);
    ClassParser constructor = { 0 };
    EscapeDelegate delegate = { .mode = ParseEscape_ClassSet, .classParser = &constructor };
    constructor.inverted = tryConsume(p, '^');
    TELL(p, atomCharacterClassBegin, constructor.inverted);
    while (!atEnd(p)) {
        if (pollWantsStop(p)) return;
        uint32_t ch = peek(p);
        switch (ch) {
        case ']':
            consume(p);
            if (nestedClassEnd(p, &constructor)) return;
            break;
        case '[':
            consume(p);
            nestedClassBegin(p, &constructor, tryConsume(p, '^'));
            break;
        case '\\': {
            if (!canTakeSetOperand(p, &constructor)) {
                p->errorCode = YarrError_InvalidClassSetOperation;
                return;
            }
            TokenType tokenType = parseEscape(p, &delegate);
            if (tokenType == Token_SetDisjunction || tokenType == Token_SetDisjunctionMayContainStrings) {
                flushCachedCharacterIfNeeded(p, &constructor);
                constructor.state = ClassState_AfterSetOperand;
            }
            if (constructor.state != ClassState_AfterCharacterClass) computeMayContainStrings(&constructor, tokenType == Token_SetDisjunctionMayContainStrings);
            break;
        }
        case '-':
        case '&': {
            uint32_t state = p->index;
            consume(p);
            if (atEnd(p)) {
                p->errorCode = YarrError_CharacterClassUnmatched;
                return;
            }
            if (tryConsume(p, ch)) {
                if (atEnd(p) || peek(p) == ch) {
                    p->errorCode = YarrError_InvalidClassSetCharacter;
                    return;
                }
                setOperator(p, &constructor, ch == '-' ? SetOp_Subtraction : SetOp_Intersection);
                break;
            }
            p->index = state;
        }
            __attribute__((fallthrough));
        default:
            ch = consumeAndCheckIfValidClassSetCharacter(p);
            if (ch != errorCodePoint) ClassSetParser_atomPatternCharacter(p, &constructor, ch, true);
            computeMayContainStrings(&constructor, false);
            break;
        }
        if (hasError(p)) return;
    }
    p->errorCode = YarrError_CharacterClassUnmatched;
}

static void countCaptures(Parser *p)
{
    if (++p->numCaptures > maxCapturesCount) p->errorCode = YarrError_TooManyCaptures;
}

/// (?ims-ims:
static void parseModifiers(Parser *p)
{
    uint8_t flags[2] = { 0, 0 };
    bool hasHitNegation = false;
    uint32_t c;
    while (!atEnd(p) && (c = consume(p)) != ':') {
        uint8_t flag = 0;
        switch (c) {
        case '-':
            if (hasHitNegation) p->errorCode = YarrError_InvalidRegularExpressionModifier;
            hasHitNegation = true;
            continue;
        case 'i': flag = YarrFlag_IgnoreCase; break;
        case 'm': flag = YarrFlag_Multiline; break;
        case 's': flag = YarrFlag_DotAll; break;
        default: p->errorCode = YarrError_ParenthesesTypeInvalid; continue;
        }
        if (flags[hasHitNegation] & flag) p->errorCode = YarrError_InvalidRegularExpressionModifier;
        flags[hasHitNegation] |= flag;
    }
    if (hasError(p)) return;
    if (flags[0] & flags[1] || !(flags[0] | flags[1])) p->errorCode = YarrError_InvalidRegularExpressionModifier;
    TELL(p, atomParentheticalModifierBegin, flags[0], flags[1]);
}

static void parseParenthesesBegin(Parser *p)
{
    consume(p);
    ParenthesesType type = Parentheses_Subpattern;
    bool isNonCapturingGroup = false;
    if (tryConsume(p, '?')) {
        if (atEnd(p)) {
            p->errorCode = YarrError_ParenthesesTypeInvalid;
            return;
        }
        uint32_t letter = peek(p);
        switch (letter) {
        case ':':
            consume(p);
            TELL(p, atomParenthesesSubpatternBegin, false, 0);
            isNonCapturingGroup = true;
            break;
        case '=':
        case '!':
            consume(p);
            TELL(p, atomParentheticalAssertionBegin, letter == '!', Match_Forward);
            type = Parentheses_Assertion;
            break;
        case '<': {
            consume(p);
            uint32_t name = tryConsumeGroupName(p);
            if (hasError(p)) break;
            if (name) {
                if (p->kIdentityEscapeSeen) p->errorCode = YarrError_InvalidNamedBackReference;
                else if (NamedCaptureGroups_add(p, name)) {
                    TELL(p, atomParenthesesSubpatternBegin, true, name);
                    countCaptures(p);
                } else p->errorCode = YarrError_DuplicateGroupName;
                break;
            }
            letter = atEnd(p) ? 0 : peek(p);
            if (letter == '=' || letter == '!') {
                consume(p);
                TELL(p, atomParentheticalAssertionBegin, letter == '!', Match_Backward);
                type = Parentheses_LookbehindAssertion;
            } else p->errorCode = YarrError_InvalidGroupName;
            break;
        }
        case '-':
        case 'i':
        case 'm':
        case 's':
            isNonCapturingGroup = true;
            parseModifiers(p);
            break;
        default: p->errorCode = YarrError_ParenthesesTypeInvalid; break;
        }
    } else {
        TELL(p, atomParenthesesSubpatternBegin, true, 0);
        countCaptures(p);
    }
    if (type == Parentheses_Subpattern && !isNonCapturingGroup) p->numSubpatterns++;
    Vector_append(p->arena, &p->levels, (ParenthesesLevel){ .type = (uint8_t)type });
}

static TokenType parseParenthesesEnd(Parser *p)
{
    consume(p);
    if (p->levels.size == 1) {
        p->errorCode = YarrError_ParenthesesUnmatched;
        return Token_NotAtom;
    }
    TELL(p, atomParenthesesEnd);
    ParenthesesType type = Vector_last(&p->levels).type;
    NamedCaptureGroups_popParenthesis(p);
    if (type == Parentheses_LookbehindAssertion) return Token_Lookbehind;
    return type == Parentheses_Subpattern || isLegacy(p) ? Token_Atom : Token_NotAtom;
}

static void parseQuantifier(Parser *p, TokenType lastTokenType, uint32_t min, uint32_t max)
{
    if (lastTokenType == Token_Atom) {
        bool greedy = !tryConsume(p, '?');
        TELL(p, quantifyAtom, min, max, greedy);
    } else p->errorCode = lastTokenType == Token_Lookbehind ? YarrError_CantQuantifyAtom : YarrError_QuantifierWithoutAtom;
}

/// {n}, {n,} or {n,m}. False, with the place unchanged, if it is none.
static bool parseCountedQuantifier(Parser *p, TokenType lastTokenType)
{
    uint32_t state = p->index;
    consume(p);
    if (peekIsDigit(p)) {
        uint64_t min = consumeNumber64(p), max = min;
        if (tryConsume(p, ',')) max = peekIsDigit(p) ? consumeNumber64(p) : quantifyInfinite64;
        if (tryConsume(p, '}')) {
            if (min == quantifyInfinite64) p->errorCode = YarrError_QuantifierTooLarge;
            else if (min > max) p->errorCode = YarrError_QuantifierOutOfOrder;
            else parseQuantifier(p, lastTokenType, min < quantifyInfinite ? (uint32_t)min : quantifyInfinite, max < quantifyInfinite ? (uint32_t)max : quantifyInfinite);
            return true;
        }
    }
    p->index = state;
    return false;
}

static void parseTokens(Parser *p)
{
    TokenType lastTokenType = Token_NotAtom;
    EscapeDelegate delegate = { .mode = ParseEscape_Normal };
    while (!atEnd(p)) {
        if (pollWantsStop(p)) return;
        TokenType tokenType = Token_NotAtom;
        uint32_t letter = peek(p);
        switch (letter) {
        case '|':
            consume(p);
            TELL(p, disjunction, true);
            NamedCaptureGroups_nextAlternative(p);
            break;
        case '(': parseParenthesesBegin(p); break;
        case ')': tokenType = parseParenthesesEnd(p); break;
        case '^':
            consume(p);
            TELL(p, assertionBOL);
            break;
        case '$':
            consume(p);
            TELL(p, assertionEOL);
            break;
        case '.':
            consume(p);
            TELL(p, atomBuiltInCharacterClass, DotClassID, false);
            tokenType = Token_Atom;
            break;
        case '[':
            if (p->compileMode == CompileMode_UnicodeSets) parseClassSet(p);
            else parseCharacterClass(p);
            tokenType = Token_Atom;
            break;
        case ']':
        case '}':
            if (!isLegacy(p)) {
                p->errorCode = YarrError_BracketUnmatched;
                break;
            }
            consume(p);
            TELL(p, atomPatternCharacter, letter);
            tokenType = Token_Atom;
            break;
        case '\\': tokenType = parseEscape(p, &delegate); break;
        case '*':
        case '+':
        case '?':
            consume(p);
            parseQuantifier(p, lastTokenType, letter == '+', letter == '?' ? 1 : quantifyInfinite);
            break;
        case '{':
            if (parseCountedQuantifier(p, lastTokenType)) break;
            if (!isLegacy(p)) {
                p->errorCode = YarrError_QuantifierIncomplete;
                break;
            }
            __attribute__((fallthrough));
        default: {
            uint32_t ch = consumePossibleSurrogatePair(p, false);
            TELL(p, atomPatternCharacter, ch);
            tokenType = Token_Atom;
            break;
        }
        }
        lastTokenType = tokenType;
        if (hasError(p)) return;
        if (p->delegate && (p->errorCode = (uint8_t)YarrPatternConstructor_abortErrorCode(p->delegate))) return;
    }
    if (p->levels.size > 1) p->errorCode = YarrError_MissingParentheses;
}

static bool containsIllegalNamedForwardReference(const Parser *p)
{
    Vector_for(&p->forwardReferenceNames, i) if (!(p->nameStates.data[p->forwardReferenceNames.data[i] - 1] & Name_IsGroup)) return true;
    return false;
}

static void resetForReparsing(Parser *p)
{
    TELL(p, resetForReparsing);
    p->index = 0;
    p->numSubpatterns = 0;
    p->maxSeenBackReference = 0;
    p->kIdentityEscapeSeen = false;
    p->hasNamedGroups = false;
    p->levels.size = 1;
    p->levels.data[0] = (ParenthesesLevel){ 0 };
    p->nameCells.size = 0;
    p->forwardReferenceNames.size = 0;
    if (p->nameStates.size) memset(p->nameStates.data, 0, p->nameStates.size);
}

/// A number behind \ that no group has, and \k<name> without such a name, mean something else without u and v: then the pattern is read once more.
static void handleIllegalReferences(Parser *p)
{
    bool shouldReparse = false;
    if (p->maxSeenBackReference > p->numSubpatterns) {
        if (!isLegacy(p)) {
            p->errorCode = YarrError_InvalidBackreference;
            return;
        }
        p->backReferenceLimit = p->numSubpatterns;
        shouldReparse = true;
    }
    if (p->kIdentityEscapeSeen && p->hasNamedGroups) {
        p->errorCode = YarrError_InvalidNamedBackReference;
        return;
    }
    if (containsIllegalNamedForwardReference(p)) {
        if (!isLegacy(p) || p->hasNamedGroups) {
            p->errorCode = YarrError_InvalidNamedBackReference;
            return;
        }
        p->isNamedForwardReferenceAllowed = false;
        shouldReparse = true;
    }
    if (!shouldReparse) return;
    resetForReparsing(p);
    parseTokens(p);
}

/// The length of the pattern if each class that has only letters and ranges counted as one letter; the others count in full, because one name in them can stand for hundreds of ranges.
static uint32_t sizeWithoutPlainCharacterClasses(const Parser *p)
{
    uint32_t size = 0, classDepth = 0, classStart = 0;
    bool isPlain = true;
#define UNIT(i) (p->data8 ? p->data8[i] : p->data16[i])
    for (uint32_t i = 0; i < p->size; i++) {
        uint32_t ch = UNIT(i);
        size += !classDepth;
        if (ch == '\\') {
            if (++i == p->size) break;
            uint32_t escaped = UNIT(i);
            if (!classDepth) size++;
            else if (escaped && escaped < 0x80 && strchr("dDsSwWpPq", (int)escaped)) isPlain = false;
            continue;
        }
        if (!classDepth) {
            if (ch == '[') {
                classDepth = 1;
                classStart = i;
                isPlain = true;
            }
            continue;
        }
        if (ch == ']') {
            if (!--classDepth && !isPlain) size += i - classStart;
            continue;
        }
        if (p->compileMode != CompileMode_UnicodeSets) continue;
        if (ch == '[') {
            classDepth++;
            isPlain = false;
        } else if ((ch == '-' || ch == '&') && i + 1 < p->size && UNIT(i + 1) == ch) isPlain = false;
    }
#undef UNIT
    if (classDepth && !isPlain) size += p->size - 1 - classStart;
    return size;
}

YarrErrorCode Yarr_parse(YarrPatternConstructor *delegate, Arena *arena, const void *pattern, uint32_t length, YarrCharSize size, YarrCompileMode mode, bool allowRegExpBufferBoundaries,
    YarrTextVector *names, JSGlobalObject *ctx)
{
    Parser p = { .delegate = delegate, .arena = arena, .ctx = ctx, .size = length, .compileMode = (uint8_t)mode, .isNamedForwardReferenceAllowed = true,
        .allowRegExpBufferBoundaries = allowRegExpBufferBoundaries, .backReferenceLimit = quantifyInfinite, .tokensUntilPoll = tokensBetweenPolls, .names = names };
    if (size == Char8) p.data8 = pattern;
    else p.data16 = pattern;
    if (length > maxPatternSize && (length > maxPatternSizeWithCharacterClasses || sizeWithoutPlainCharacterClasses(&p) > maxPatternSize)) return YarrError_PatternTooLarge;
    Vector_append(arena, &p.levels, (ParenthesesLevel){ 0 });
    parseTokens(&p);
    if (!hasError(&p)) handleIllegalReferences(&p);
    return p.errorCode;
}

YarrErrorCode Yarr_checkSyntax(JSGlobalObject *ctx, const void *pattern, uint32_t length, YarrCharSize size, uint8_t flags)
{
    Arena arena;
    Arena_begin(&arena);
    YarrTextVector names = { 0 };
    YarrCompileMode mode = flags & YarrFlag_Unicode ? CompileMode_Unicode : flags & YarrFlag_UnicodeSets ? CompileMode_UnicodeSets : CompileMode_Legacy;
    YarrErrorCode error = Yarr_parse(NULL, &arena, pattern, length, size, mode, Yarr_useRegExpBufferBoundaries, &names, ctx);
    Arena_end(&arena);
    return error;
}

__attribute__((weak)) bool Yarr_isInterrupted(JSGlobalObject *ctx)
{
    (void)ctx;
    return false;
}

const char *Yarr_errorMessage(YarrErrorCode e)
{
    switch (e) {
    case YarrError_NoError: return NULL;
    case YarrError_PatternTooLarge: return "regular expression too large";
    case YarrError_QuantifierOutOfOrder: return "numbers out of order in {} quantifier";
    case YarrError_QuantifierWithoutAtom: return "nothing to repeat";
    case YarrError_QuantifierTooLarge: return "number too large in {} quantifier";
    case YarrError_QuantifierIncomplete: return "incomplete {} quantifier for Unicode pattern";
    case YarrError_CantQuantifyAtom: return "invalid quantifier";
    case YarrError_MissingParentheses: return "missing )";
    case YarrError_BracketUnmatched: return "unmatched ] or } bracket for Unicode pattern";
    case YarrError_ParenthesesUnmatched: return "unmatched parentheses";
    case YarrError_ParenthesesTypeInvalid: return "unrecognized character after (?";
    case YarrError_InvalidGroupName: return "invalid group specifier name";
    case YarrError_DuplicateGroupName: return "duplicate group specifier name";
    case YarrError_CharacterClassUnmatched: return "missing terminating ] for character class";
    case YarrError_CharacterClassRangeOutOfOrder: return "range out of order in character class";
    case YarrError_CharacterClassRangeInvalid: return "invalid range in character class for Unicode pattern";
    case YarrError_ClassStringDisjunctionUnmatched: return "missing terminating } for class string disjunction";
    case YarrError_EscapeUnterminated: return "\\ at end of pattern";
    case YarrError_InvalidUnicodeEscape: return "invalid Unicode \\u escape";
    case YarrError_InvalidUnicodeCodePointEscape: return "invalid Unicode code point \\u{} escape";
    case YarrError_InvalidBackreference: return "invalid backreference for Unicode pattern";
    case YarrError_InvalidNamedBackReference: return "invalid \\k<> named backreference";
    case YarrError_InvalidIdentityEscape: return "invalid escaped character for Unicode pattern";
    case YarrError_InvalidOctalEscape: return "invalid octal escape for Unicode pattern";
    case YarrError_InvalidControlLetterEscape: return "invalid \\c escape for Unicode pattern";
    case YarrError_InvalidUnicodePropertyExpression: return "invalid property expression";
    case YarrError_OffsetTooLarge: return "pattern exceeds string length limits";
    case YarrError_InvalidRegularExpressionFlags: return "invalid flags";
    case YarrError_InvalidClassSetOperation: return "invalid operation in class set";
    case YarrError_NegatedClassSetMayContainStrings: return "negated class set may contain strings";
    case YarrError_InvalidClassSetCharacter: return "invalid class set character";
    case YarrError_InvalidRegularExpressionModifier: return "invalid regular expression modifier";
    case YarrError_TooManyCaptures: return "too many captures";
    case YarrError_FrameTooLarge: return "too many frame slots for state";
    case YarrError_TooManyDisjunctions: return "too many nested disjunctions";
    case YarrError_Interrupted: return NULL;
    }
    return NULL;
}
