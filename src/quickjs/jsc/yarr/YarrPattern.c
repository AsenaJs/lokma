/// Yarr's tree: alternatives with their terms, made from what the parser tells, and the passes that go over it before it is interpreted or compiled. After yarr/YarrPattern.cpp and
/// yarr/YarrPattern.h (BSD, two clauses). Three things are as in Bun's fork, because a program can see them: the order of a class with texts, the direction of a class in a look-behind, and when a
/// reference in a look-behind finds its group: at once if the group stands before it, otherwise when the group ends, and in every copy that a count has made.
#include "YarrInternal.h"

typedef Vector(PatternTerm) PatternTermVector;
/// A reference to a group that comes later. In a look-behind it may turn out to be one to a group that has been matched. `name` 0: by number.
typedef struct UnresolvedForwardReference { PatternAlternative *alternative; uint32_t termIndex, name; } UnresolvedForwardReference;
typedef struct ParenthesisContext { bool isModifier, invert, insideLookbehind; uint8_t matchDirection, flags; } ParenthesisContext;
typedef struct NamedGroup { uint32_t name; CharacterVector parenIndices; } NamedGroup;

struct YarrPatternConstructor {
    YarrPattern *pattern;
    Arena *arena;
    const char *stackLimit;
    PatternAlternative *alternative;
    CharacterClassConstructor baseCharacterClassConstructor;
    Vector(CharacterClassConstructor) characterClassStack;
    bool invertCharacterClass;
    uint8_t flags, initialFlags, error;
    ParenthesisContext context;
    Vector(ParenthesisContext) contextStack;
    Vector(UnresolvedForwardReference) forwardReferencesInLookbehind;
    Vector(PatternDisjunction *) disjunctions;
    /// unicodePropertiesCached: from the class with two bits for `i` and "not" to its CharacterClass.
    HashMap unicodePropertiesCached;
    YarrTextVector names;
    /// By number of the name: the place in `namedGroups` plus one.
    CharacterVector groupOfName;
    Vector(NamedGroup) namedGroups;
    /// By number of the group: the number of its name plus one, 0 for none.
    CharacterVector captureGroupNames;
};
typedef YarrPatternConstructor Constructor;

static bool isSafeToRecurse(const Constructor *c) { return (const char *)__builtin_frame_address(0) > c->stackLimit; }
static YarrCompileMode compileMode(const YarrPattern *p) { return p->flags & YarrFlag_Unicode ? CompileMode_Unicode : p->flags & YarrFlag_UnicodeSets ? CompileMode_UnicodeSets : CompileMode_Legacy; }
static bool eitherUnicode(const YarrPattern *p) { return p->flags & (YarrFlag_Unicode | YarrFlag_UnicodeSets); }
static uint32_t U16_LENGTH(uint32_t ch) { return ch > 0xffff ? 2 : 1; }
static bool isParentheses(const PatternTerm *term) { return term->type == Term_ParenthesesSubpattern || term->type == Term_ParentheticalAssertion; }

static PatternDisjunction *newDisjunction(Constructor *c, PatternAlternative *parent)
{
    PatternDisjunction *disjunction = Arena_allocate(c->arena, sizeof *disjunction);
    disjunction->parent = parent;
    return disjunction;
}

static PatternAlternative *addNewAlternative(Constructor *c, PatternDisjunction *disjunction, uint32_t firstSubpatternId, MatchDirection matchDirection)
{
    PatternAlternative *alternative = Arena_allocate(c->arena, sizeof *alternative);
    alternative->parent = disjunction;
    alternative->firstSubpatternId = firstSubpatternId;
    alternative->direction = (uint8_t)matchDirection;
    Vector_append(c->arena, &disjunction->alternatives, alternative);
    return alternative;
}

static PatternTerm newTerm(const Constructor *c, PatternTermType type)
{
    return (PatternTerm){ .type = (uint8_t)type, .quantityType = Quantifier_FixedCount, .matchDirection = Match_Forward, .currentFlags = c->flags, .quantityMinCount = 1, .quantityMaxCount = 1 };
}
static PatternTerm *append(Constructor *c, PatternTerm term)
{
    Vector_append(c->arena, &c->alternative->terms, term);
    return &Vector_last(&c->alternative->terms);
}
static void appendCharacter(Constructor *c, uint32_t ch)
{
    PatternTerm term = newTerm(c, Term_PatternCharacter);
    term.patternCharacter = ch;
    term.matchDirection = c->context.matchDirection;
    append(c, term);
}
static void appendCharacterClass(Constructor *c, const CharacterClass *characterClass, bool invert)
{
    PatternTerm term = newTerm(c, Term_CharacterClass);
    term.characterClass = characterClass;
    term.invert = invert;
    term.matchDirection = c->context.matchDirection;
    append(c, term);
}

static void quantify(PatternTerm *term, uint32_t minCount, uint32_t maxCount, QuantifierType type)
{
    term->quantityMinCount = minCount;
    term->quantityMaxCount = maxCount;
    term->quantityType = (uint8_t)type;
}

static CharacterClassConstructor *currentCharacterClassConstructor(Constructor *c)
{
    return c->characterClassStack.size ? &Vector_last(&c->characterClassStack) : &c->baseCharacterClassConstructor;
}

static void beginBody(Constructor *c)
{
    c->pattern->body = newDisjunction(c, NULL);
    c->alternative = addNewAlternative(c, c->pattern->body, 1, Match_Forward);
    Vector_append(c->arena, &c->disjunctions, c->pattern->body);
}

YarrErrorCode YarrPatternConstructor_abortErrorCode(const YarrPatternConstructor *c) { return c->error; }

void YarrPatternConstructor_resetForReparsing(YarrPatternConstructor *c)
{
    YarrPattern *p = c->pattern;
    p->numSubpatterns = p->initialStartValueFrameLocation = p->numDuplicateNamedCaptureGroups = p->maxParenContextFrameSize = 0;
    p->containsBackreferences = p->containsBOL = p->containsLookbehinds = p->containsUnsignedLengthPattern = false;
    p->hasCopiedParenSubexpressions = p->hasNamedCaptureGroups = p->saveInitialStartValue = false;
    c->unicodePropertiesCached = (HashMap){ 0 };
    c->disjunctions.size = 0;
    c->captureGroupNames.size = 0;
    c->groupOfName.size = 0;
    c->namedGroups.size = 0;
    CharacterClassConstructor_reset(&c->baseCharacterClassConstructor);
    c->error = YarrError_NoError;
    c->contextStack.size = 0;
    c->context = (ParenthesisContext){ .flags = c->flags };
    c->forwardReferencesInLookbehind.size = 0;
    beginBody(c);
    c->flags = c->initialFlags;
}

static NamedGroup *namedGroupFor(Constructor *c, uint32_t name)
{
    uint32_t place = name < c->groupOfName.size ? c->groupOfName.data[name] : 0;
    return place ? &c->namedGroups.data[place - 1] : NULL;
}

/// addCaptureGroupForName(): a name's first index is for the number of a name that several groups have; until there is a second group it is that of the first.
static void addCaptureGroupForName(Constructor *c, uint32_t name, uint32_t subpatternId)
{
    c->pattern->hasNamedCaptureGroups = true;
    NamedGroup *group = namedGroupFor(c, name);
    while (c->captureGroupNames.size < subpatternId) Vector_append(c->arena, &c->captureGroupNames, 0);
    Vector_append(c->arena, &c->captureGroupNames, name);
    if (!group) {
        if (c->groupOfName.size <= name) Vector_resize(c->arena, &c->groupOfName, name + 1);
        Vector_append(c->arena, &c->namedGroups, (NamedGroup){ .name = name });
        c->groupOfName.data[name] = c->namedGroups.size;
        group = &Vector_last(&c->namedGroups);
        Vector_append(c->arena, &group->parenIndices, subpatternId);
    } else if (group->parenIndices.size == 2) group->parenIndices.data[0] = ++c->pattern->numDuplicateNamedCaptureGroups;
    Vector_append(c->arena, &group->parenIndices, subpatternId);
}

static PatternTerm *termOf(const UnresolvedForwardReference *reference) { return &reference->alternative->terms.data[reference->termIndex]; }

/// A copy of an alternative has the references that wait in the original at the same places, and they wait as well.
static void registerCopiedForwardReferences(Constructor *c, const PatternAlternative *source, PatternAlternative *copy)
{
    for (uint32_t i = 0, count = c->forwardReferencesInLookbehind.size; i < count; i++) {
        const UnresolvedForwardReference reference = c->forwardReferencesInLookbehind.data[i];
        if (reference.alternative == source) Vector_append(c->arena, &c->forwardReferencesInLookbehind, (UnresolvedForwardReference){ copy, reference.termIndex, reference.name });
    }
}

/// Group `subpatternId` ends inside of a look-behind. Not only at the end of the look-behind: a count around the group would copy a reference that still waits.
static void resolveForwardReferencesInLookbehindTo(Constructor *c, uint32_t subpatternId)
{
    uint32_t kept = 0;
    Vector_for(&c->forwardReferencesInLookbehind, i) {
        const UnresolvedForwardReference reference = c->forwardReferencesInLookbehind.data[i];
        PatternTerm *term = termOf(&reference);
        const NamedGroup *group = reference.name ? namedGroupFor(c, reference.name) : NULL;
        bool isThis = !reference.name && term->backReferenceSubpatternId == subpatternId;
        for (uint32_t k = 1; group && k < group->parenIndices.size; k++) isThis |= group->parenIndices.data[k] == subpatternId;
        if (!isThis) {
            c->forwardReferencesInLookbehind.data[kept++] = reference;
            continue;
        }
        term->backReferenceSubpatternId = subpatternId;
        term->type = reference.name ? Term_NamedBackReference : Term_NumberedBackReference;
        c->pattern->containsBackreferences = true;
    }
    c->forwardReferencesInLookbehind.size = kept;
}

static void tryConvertingForwardReferencesToBackreferences(Constructor *c)
{
    Vector_for(&c->forwardReferencesInLookbehind, i) {
        const UnresolvedForwardReference *reference = &c->forwardReferencesInLookbehind.data[i];
        PatternTerm *term = termOf(reference);
        if (reference->name) {
            const NamedGroup *group = namedGroupFor(c, reference->name);
            if (!group) continue;
            term->backReferenceSubpatternId = Vector_last(&group->parenIndices);
            term->type = Term_NamedBackReference;
            c->pattern->containsBackreferences = true;
        } else if (term->backReferenceSubpatternId && term->backReferenceSubpatternId <= c->pattern->numSubpatterns) {
            term->type = Term_NumberedBackReference;
            c->pattern->containsBackreferences = true;
        }
    }
    c->forwardReferencesInLookbehind.size = 0;
}

static void beginningAssertion(Constructor *c, PatternTermType type)
{
    if (!c->alternative->terms.size && !c->context.invert && c->context.matchDirection == Match_Forward) {
        c->alternative->startsWithBOL = true;
        c->alternative->containsBOL = true;
        c->pattern->containsBOL = true;
    }
    append(c, newTerm(c, type))->matchDirection = c->context.matchDirection;
}
void YarrPatternConstructor_assertionBOL(YarrPatternConstructor *c) { beginningAssertion(c, Term_AssertionBOL); }
void YarrPatternConstructor_assertionBOI(YarrPatternConstructor *c) { beginningAssertion(c, Term_AssertionBOI); }
void YarrPatternConstructor_assertionEOL(YarrPatternConstructor *c) { append(c, newTerm(c, Term_AssertionEOL)); }
void YarrPatternConstructor_assertionEOI(YarrPatternConstructor *c, bool withOptionalLineTerminator)
{
    append(c, newTerm(c, Term_AssertionEOI))->withOptionalLineTerminator = withOptionalLineTerminator;
}
void YarrPatternConstructor_assertionWordBoundary(YarrPatternConstructor *c, bool invert) { append(c, newTerm(c, Term_AssertionWordBoundary))->invert = invert; }

void YarrPatternConstructor_atomPatternCharacter(YarrPatternConstructor *c, uint32_t ch)
{
    bool isUnicode = eitherUnicode(c->pattern);
    if (!(c->flags & YarrFlag_IgnoreCase) || (ch < 0x80 && !isUnicode)) {
        appendCharacter(c, ch);
        return;
    }
    const CanonicalizationRange *info = isUnicode ? Yarr_unicodeCanonicalRangeInfoFor(ch) : Yarr_ucs2CanonicalRangeInfoFor(ch);
    if (info->type == CanonicalizeUnique) {
        appendCharacter(c, ch);
        return;
    }
    CharacterClassConstructor *constructor = currentCharacterClassConstructor(c);
    if (isUnicode) CharacterClassConstructor_putUnicodeIgnoreCase(constructor, ch, info);
    else CharacterClassConstructor_putUCS2IgnoreCase(constructor, ch, info);
    appendCharacterClass(c, CharacterClassConstructor_charClass(constructor), false);
}

static const CharacterClass *unicodeCharacterClassFor(Constructor *c, uint32_t classID, bool ignoreCase, bool invert)
{
    YarrCompileMode mode = compileMode(c->pattern);
    ignoreCase = ignoreCase && eitherUnicode(c->pattern);
    invert = invert && ignoreCase && mode != CompileMode_UnicodeSets;
    uint64_t key = (uint64_t)classID << 2 | (uint64_t)ignoreCase << 1 | invert;
    const uint64_t *found = HashMap_find(&c->unicodePropertiesCached, key);
    if (found) return (const CharacterClass *)(uintptr_t)*found;
    CharacterClass *characterClass = Yarr_createUnicodeCharacterClassFor(c->arena, classID);
    if (ignoreCase) {
        if (invert) characterClass = Yarr_invertedCharacterClass(c->arena, characterClass, mode);
        CharacterClassConstructor constructor;
        CharacterClassConstructor_init(&constructor, c->arena, true, mode);
        CharacterClassConstructor_putUnicodeIgnoreCaseClass(&constructor, characterClass);
        characterClass = CharacterClassConstructor_charClass(&constructor);
        if (invert) characterClass = Yarr_invertedCharacterClass(c->arena, characterClass, mode);
    }
    HashMap_add(c->arena, &c->unicodePropertiesCached, key, (uintptr_t)characterClass, NULL);
    return characterClass;
}

/// A class that has texts: a group with one alternative for each, the longest first, then one for its letters, and the empty text last, as in Bun's fork: WebKit has the letters behind it, so that
/// [\q{ab|}c] finds nothing where it should find "c".
static void appendStringsAndCharacters(Constructor *c, const CharacterClass *characterClass)
{
    YarrPatternConstructor_atomParenthesesSubpatternBegin(c, false, 0);
    bool hasEmptyText = false, isFirst = true;
    Vector_for(&characterClass->strings, i) {
        const struct YarrText *text = &characterClass->strings.data[i];
        if (!text->length) {
            hasEmptyText = true;
            continue;
        }
        if (!isFirst) YarrPatternConstructor_disjunction(c, true);
        isFirst = false;
        for (uint32_t j = 0; j < text->length; j++) YarrPatternConstructor_atomPatternCharacter(c, text->letters[j]);
    }
    if (CharacterClass_hasSingleCharacters(characterClass)) {
        if (!isFirst) YarrPatternConstructor_disjunction(c, true);
        isFirst = false;
        appendCharacterClass(c, characterClass, false);
    }
    if (hasEmptyText && !isFirst) YarrPatternConstructor_disjunction(c, true);
    YarrPatternConstructor_atomParenthesesEnd(c);
}

void YarrPatternConstructor_atomBuiltInCharacterClass(YarrPatternConstructor *c, uint32_t classID, bool invert)
{
    const CharacterClass *characterClass;
    switch (classID) {
    case DigitClassID: characterClass = Yarr_sharedCharacterClass(SharedCharacterClass_digits); break;
    case SpaceClassID: characterClass = Yarr_sharedCharacterClass(SharedCharacterClass_spaces); break;
    case WordClassID:
        characterClass = Yarr_sharedCharacterClass(eitherUnicode(c->pattern) && c->flags & YarrFlag_IgnoreCase ? SharedCharacterClass_wordUnicodeIgnoreCaseChar : SharedCharacterClass_wordchar);
        break;
    case DotClassID:
        invert = !(c->flags & YarrFlag_DotAll);
        characterClass = Yarr_sharedCharacterClass(invert ? SharedCharacterClass_newline : SharedCharacterClass_any);
        break;
    default:
        characterClass = unicodeCharacterClassFor(c, classID, c->flags & YarrFlag_IgnoreCase, invert);
        if (characterClass->strings.size) {
            appendStringsAndCharacters(c, characterClass);
            return;
        }
        break;
    }
    appendCharacterClass(c, characterClass, invert);
}

void YarrPatternConstructor_atomCharacterClassBegin(YarrPatternConstructor *c, bool invert)
{
    c->invertCharacterClass = invert;
    currentCharacterClassConstructor(c)->isCaseInsensitive = c->flags & YarrFlag_IgnoreCase;
}
void YarrPatternConstructor_atomCharacterClassAtom(YarrPatternConstructor *c, uint32_t ch) { CharacterClassConstructor_putChar(currentCharacterClassConstructor(c), ch); }
void YarrPatternConstructor_atomCharacterClassRange(YarrPatternConstructor *c, uint32_t begin, uint32_t end)
{
    CharacterClassConstructor_putRange(currentCharacterClassConstructor(c), begin, end);
}
void YarrPatternConstructor_atomCharacterClassBuiltIn(YarrPatternConstructor *c, uint32_t classID, bool invert)
{
    SharedCharacterClass which;
    switch (classID) {
    case DigitClassID: which = invert ? SharedCharacterClass_nondigits : SharedCharacterClass_digits; break;
    case SpaceClassID: which = invert ? SharedCharacterClass_nonspaces : SharedCharacterClass_spaces; break;
    case WordClassID:
        if (eitherUnicode(c->pattern) && c->flags & YarrFlag_IgnoreCase) which = invert ? SharedCharacterClass_nonwordUnicodeIgnoreCaseChar : SharedCharacterClass_wordUnicodeIgnoreCaseChar;
        else which = invert ? SharedCharacterClass_nonwordchar : SharedCharacterClass_wordchar;
        break;
    default: {
        const CharacterClass *characterClass = unicodeCharacterClassFor(c, classID, c->flags & YarrFlag_IgnoreCase, invert);
        if (invert) CharacterClassConstructor_appendInverted(currentCharacterClassConstructor(c), characterClass);
        else CharacterClassConstructor_append(currentCharacterClassConstructor(c), characterClass);
        return;
    }
    }
    CharacterClassConstructor_append(currentCharacterClassConstructor(c), Yarr_sharedCharacterClass(which));
}
void YarrPatternConstructor_atomClassStringDisjunction(YarrPatternConstructor *c, YarrTextVector *strings)
{
    CharacterClassConstructor_atomClassStringDisjunction(currentCharacterClassConstructor(c), strings);
}
void YarrPatternConstructor_atomCharacterClassSetOp(YarrPatternConstructor *c, CharacterClassSetOp setOp) { currentCharacterClassConstructor(c)->setOp = (uint8_t)setOp; }
void YarrPatternConstructor_atomCharacterClassPushNested(YarrPatternConstructor *c, bool invert)
{
    CharacterClassConstructor constructor;
    CharacterClassConstructor_init(&constructor, c->arena, c->flags & YarrFlag_IgnoreCase, compileMode(c->pattern));
    Vector_append(c->arena, &c->characterClassStack, constructor);
    c->invertCharacterClass = invert;
}
void YarrPatternConstructor_atomCharacterClassPopNested(YarrPatternConstructor *c, bool invert)
{
    if (!c->characterClassStack.size) return;
    CharacterClassConstructor constructor = Vector_takeLast(&c->characterClassStack);
    if (c->invertCharacterClass) CharacterClassConstructor_invertMatches(&constructor);
    CharacterClassConstructor_performSetOpWith(currentCharacterClassConstructor(c), &constructor);
    c->invertCharacterClass = invert;
}
void YarrPatternConstructor_atomCharacterClassEnd(YarrPatternConstructor *c)
{
    CharacterClassConstructor *constructor = currentCharacterClassConstructor(c);
    if (constructor->invertedStrings) {
        c->error = YarrError_NegatedClassSetMayContainStrings;
        return;
    }
    const CharacterClass *characterClass = CharacterClassConstructor_charClass(constructor);
    CharacterClassConstructor_reset(constructor);
    bool invert = c->invertCharacterClass;
    if (characterClass->strings.size) {
        if (invert) c->error = YarrError_NegatedClassSetMayContainStrings;
        else appendStringsAndCharacters(c, characterClass);
        return;
    }
    if (!invert && characterClass->anyCharacter) characterClass = Yarr_sharedCharacterClass(SharedCharacterClass_any);
    appendCharacterClass(c, characterClass, invert);
}

static void pushParenthesisContext(Constructor *c)
{
    Vector_append(c->arena, &c->contextStack, c->context);
    c->context.isModifier = false;
}

static void beginParentheses(Constructor *c, PatternTerm term, MatchDirection matchDirection)
{
    PatternDisjunction *disjunction = newDisjunction(c, c->alternative);
    term.parentheses.disjunction = disjunction;
    term.matchDirection = (uint8_t)matchDirection;
    append(c, term);
    c->alternative = addNewAlternative(c, disjunction, c->pattern->numSubpatterns, matchDirection);
    pushParenthesisContext(c);
    Vector_append(c->arena, &c->disjunctions, disjunction);
}

void YarrPatternConstructor_atomParenthesesSubpatternBegin(YarrPatternConstructor *c, bool capture, uint32_t name)
{
    PatternTerm term = newTerm(c, Term_ParenthesesSubpattern);
    term.parentheses.subpatternId = c->pattern->numSubpatterns + 1;
    term.capture = capture;
    if (capture) {
        c->pattern->numSubpatterns++;
        if (name) addCaptureGroupForName(c, name, term.parentheses.subpatternId);
    }
    beginParentheses(c, term, c->context.matchDirection);
}

void YarrPatternConstructor_atomParentheticalAssertionBegin(YarrPatternConstructor *c, bool invert, MatchDirection matchDirection)
{
    PatternTerm term = newTerm(c, Term_ParentheticalAssertion);
    term.parentheses.subpatternId = c->pattern->numSubpatterns + 1;
    term.invert = invert;
    beginParentheses(c, term, matchDirection);
    c->context.invert = invert;
    c->context.matchDirection = (uint8_t)matchDirection;
    if (matchDirection == Match_Backward) c->pattern->containsLookbehinds = c->context.insideLookbehind = true;
}

void YarrPatternConstructor_atomParentheticalModifierBegin(YarrPatternConstructor *c, uint8_t set, uint8_t unset)
{
    PatternTerm term = newTerm(c, Term_ParenthesesSubpattern);
    term.parentheses.subpatternId = c->pattern->numSubpatterns + 1;
    beginParentheses(c, term, c->context.matchDirection);
    c->context.isModifier = true;
    c->context.flags = c->flags;
    c->flags = (uint8_t)((c->flags | set) & ~unset);
    c->pattern->containsModifiers = true;
}

static void putTermsInMatchOrder(Constructor *c, PatternDisjunction *disjunction)
{
    if (!isSafeToRecurse(c)) {
        c->error = YarrError_TooManyDisjunctions;
        return;
    }
    Vector_for(&disjunction->alternatives, i) {
        PatternAlternative *alternative = disjunction->alternatives.data[i];
        for (uint32_t j = 0, k = alternative->terms.size; j + 1 < k; j++) {
            PatternTerm term = alternative->terms.data[j];
            alternative->terms.data[j] = alternative->terms.data[--k];
            alternative->terms.data[k] = term;
        }
        Vector_for(&alternative->terms, j) {
            PatternTerm *term = &alternative->terms.data[j];
            if (isParentheses(term) && term->matchDirection == Match_Backward) putTermsInMatchOrder(c, term->parentheses.disjunction);
        }
    }
}

void YarrPatternConstructor_atomParenthesesEnd(YarrPatternConstructor *c)
{
    PatternDisjunction *disjunction = c->alternative->parent;
    c->alternative = disjunction->parent;
    PatternTerm *lastTerm = &Vector_last(&c->alternative->terms);
    uint32_t numBOLAnchoredAlts = 0;
    Vector_for(&disjunction->alternatives, i) numBOLAnchoredAlts += disjunction->alternatives.data[i]->startsWithBOL;
    Vector_last(&disjunction->alternatives)->isLastAlternative = true;
    if (numBOLAnchoredAlts) {
        c->alternative->containsBOL = true;
        if (numBOLAnchoredAlts == disjunction->alternatives.size) c->alternative->startsWithBOL = true;
    }
    lastTerm->parentheses.lastSubpatternId = c->pattern->numSubpatterns;
    if (lastTerm->type == Term_ParenthesesSubpattern && lastTerm->capture && c->context.insideLookbehind) resolveForwardReferencesInLookbehindTo(c, lastTerm->parentheses.subpatternId);
    bool shouldTryConverting = lastTerm->type == Term_ParentheticalAssertion && c->forwardReferencesInLookbehind.size && c->context.matchDirection == Match_Backward;
    if (c->context.isModifier) c->flags = c->context.flags;
    c->context = Vector_takeLast(&c->contextStack);
    if (c->context.matchDirection != Match_Forward) return;
    if (shouldTryConverting) tryConvertingForwardReferencesToBackreferences(c);
    if (lastTerm->matchDirection == Match_Backward) putTermsInMatchOrder(c, disjunction);
}

/// Whether the current place is inside of group `subpatternId`.
static bool isInsideOfGroup(const Constructor *c, uint32_t subpatternId)
{
    for (const PatternAlternative *a = c->alternative->parent->parent; a; a = a->parent->parent) {
        const PatternTerm *term = &Vector_last(&a->terms);
        if (term->type == Term_ParenthesesSubpattern && term->capture && term->parentheses.subpatternId == subpatternId) return true;
    }
    return false;
}

/// The first group that the outermost look-behind around the current place has or would have.
static uint32_t firstSubpatternIdOfLookbehind(const Constructor *c)
{
    uint32_t first = c->pattern->numSubpatterns + 1;
    for (const PatternAlternative *a = c->alternative->parent->parent; a; a = a->parent->parent) {
        const PatternTerm *term = &Vector_last(&a->terms);
        if (term->type == Term_ParentheticalAssertion && term->matchDirection == Match_Backward) first = term->parentheses.subpatternId;
    }
    return first;
}

static void appendForwardReference(Constructor *c, PatternTermType type, uint32_t subpatternId, uint32_t name)
{
    PatternTerm *term = append(c, newTerm(c, type));
    if (c->context.matchDirection != Match_Backward) return;
    term->backReferenceSubpatternId = subpatternId;
    term->matchDirection = Match_Backward;
    Vector_append(c->arena, &c->forwardReferencesInLookbehind, (UnresolvedForwardReference){ c->alternative, c->alternative->terms.size - 1, name });
}

void YarrPatternConstructor_atomBackReference(YarrPatternConstructor *c, uint32_t subpatternId)
{
    if (subpatternId > c->pattern->numSubpatterns) {
        appendForwardReference(c, Term_NumberedForwardReference, subpatternId, 0);
        return;
    }
    if (isInsideOfGroup(c, subpatternId)) {
        append(c, newTerm(c, Term_NumberedForwardReference));
        return;
    }
    PatternTerm *term = append(c, newTerm(c, Term_NumberedBackReference));
    term->backReferenceSubpatternId = subpatternId;
    term->matchDirection = c->context.matchDirection;
    c->pattern->containsBackreferences = true;
}

void YarrPatternConstructor_atomNamedBackReference(YarrPatternConstructor *c, uint32_t name)
{
    const NamedGroup *group = namedGroupFor(c, name);
    uint32_t subpatternId = Vector_last(&group->parenIndices);
    if (group->parenIndices.size == 2 && isInsideOfGroup(c, subpatternId)) {
        append(c, newTerm(c, Term_NamedForwardReference));
        return;
    }
    if (c->context.matchDirection == Match_Backward && subpatternId >= firstSubpatternIdOfLookbehind(c)) {
        appendForwardReference(c, Term_NamedForwardReference, 0, name);
        return;
    }
    PatternTerm *term = append(c, newTerm(c, Term_NamedBackReference));
    term->backReferenceSubpatternId = subpatternId;
    term->matchDirection = c->context.matchDirection;
    c->pattern->containsBackreferences = true;
}

void YarrPatternConstructor_atomNamedForwardReference(YarrPatternConstructor *c, uint32_t name) { appendForwardReference(c, Term_NamedForwardReference, 0, name); }

static bool copyTerm(Constructor *c, const PatternTerm *term, bool filterStartsWithBOL, PatternTerm *copy);

/// parenthesesMustMatch(): neither may be left out nor holds when its content does not match.
static bool parenthesesMustMatch(const PatternTerm *term) { return term->quantityMinCount && !term->invert; }

/// copyDisjunction(): NULL if nothing is left, or with an error. With `filterStartsWithBOL` without the alternatives that can only match at the beginning.
static PatternDisjunction *copyDisjunction(Constructor *c, const PatternDisjunction *disjunction, bool filterStartsWithBOL)
{
    if (!isSafeToRecurse(c)) {
        c->error = YarrError_TooManyDisjunctions;
        return NULL;
    }
    PatternDisjunction *copy = NULL;
    Vector_for(&disjunction->alternatives, i) {
        const PatternAlternative *alternative = disjunction->alternatives.data[i];
        if (filterStartsWithBOL && alternative->startsWithBOL) continue;
        PatternTermVector terms = { 0 };
        Vector_reserve(c->arena, &terms, alternative->terms.size);
        bool canMatch = true;
        for (uint32_t j = 0; canMatch && j < alternative->terms.size; j++) {
            PatternTerm term;
            if (copyTerm(c, &alternative->terms.data[j], filterStartsWithBOL, &term)) Vector_append(c->arena, &terms, term);
            else canMatch = !parenthesesMustMatch(&alternative->terms.data[j]);
        }
        if (!canMatch) continue;
        if (!copy) copy = newDisjunction(c, disjunction->parent);
        PatternAlternative *newAlternative = addNewAlternative(c, copy, alternative->firstSubpatternId, alternative->direction);
        newAlternative->lastSubpatternId = alternative->lastSubpatternId;
        newAlternative->terms.data = terms.data;
        newAlternative->terms.size = terms.size;
        newAlternative->terms.capacity = terms.capacity;
        if (!filterStartsWithBOL) registerCopiedForwardReferences(c, alternative, newAlternative);
    }
    if (c->error || !copy) return NULL;
    Vector_append(c->arena, &c->disjunctions, copy);
    return copy;
}

static bool copyTerm(Constructor *c, const PatternTerm *term, bool filterStartsWithBOL, PatternTerm *copy)
{
    *copy = *term;
    if (!isSafeToRecurse(c)) {
        c->error = YarrError_TooManyDisjunctions;
        return true;
    }
    if (!isParentheses(term)) return true;
    PatternDisjunction *disjunction = copyDisjunction(c, term->parentheses.disjunction, filterStartsWithBOL && !term->invert && term->matchDirection == Match_Forward);
    if (!disjunction) return false;
    copy->parentheses.disjunction = disjunction;
    c->pattern->hasCopiedParenSubexpressions = true;
    return true;
}

void YarrPatternConstructor_quantifyAtom(YarrPatternConstructor *c, uint32_t min, uint32_t max, bool greedy)
{
    uint32_t lastTermIndex = c->alternative->terms.size - 1;
    if (!max) {
        if (c->context.matchDirection == Match_Backward && c->forwardReferencesInLookbehind.size) {
            const UnresolvedForwardReference *last = &Vector_last(&c->forwardReferencesInLookbehind);
            if (last->alternative == c->alternative && last->termIndex == lastTermIndex) Vector_removeLast(&c->forwardReferencesInLookbehind);
        }
        Vector_removeLast(&c->alternative->terms);
        return;
    }
    PatternTerm *term = &c->alternative->terms.data[lastTermIndex];
    QuantifierType type = greedy ? Quantifier_Greedy : Quantifier_NonGreedy;
    if (term->type == Term_ParentheticalAssertion) {
        if (!min) Vector_removeLast(&c->alternative->terms);
        return;
    }
    if (min == max) {
        quantify(term, min, max, Quantifier_FixedCount);
        return;
    }
    if (!min || (term->type == Term_ParenthesesSubpattern && (c->pattern->hasCopiedParenSubexpressions || term->matchDirection == Match_Forward))) {
        quantify(term, min, max, type);
        return;
    }
    bool isParenthesesTerm = term->type == Term_ParenthesesSubpattern, isForward = term->matchDirection == Match_Forward;
    uint32_t rest = max == quantifyInfinite ? max : max - min;
    if (isForward) quantify(term, min, min, Quantifier_FixedCount);
    else {
        quantify(term, 0, rest, type);
        if (isParenthesesTerm) term->parentheses.isCopy = true;
    }
    PatternTerm copy;
    if (!copyTerm(c, term, false, &copy)) return;
    if (isForward) quantify(&copy, 0, rest, type);
    else quantify(&copy, min, min, Quantifier_FixedCount);
    if (isParenthesesTerm) copy.parentheses.isCopy = isForward;
    append(c, copy);
    const UnresolvedForwardReference *last = c->forwardReferencesInLookbehind.size ? &Vector_last(&c->forwardReferencesInLookbehind) : NULL;
    if (!isForward && last && last->alternative == c->alternative && last->termIndex == lastTermIndex)
        Vector_append(c->arena, &c->forwardReferencesInLookbehind, (UnresolvedForwardReference){ c->alternative, lastTermIndex + 1, last->name });
}

void YarrPatternConstructor_disjunction(YarrPatternConstructor *c, bool forNextAlternative)
{
    if (forNextAlternative && !c->alternative->parent->parent) c->alternative->lastSubpatternId = c->pattern->numSubpatterns;
    c->alternative = addNewAlternative(c, c->alternative->parent, c->pattern->numSubpatterns, c->context.matchDirection);
}

/// recomputeStartsWithBOL(): true if each alternative can only match at the beginning.
static bool recomputeStartsWithBOL(Constructor *c, PatternDisjunction *disjunction)
{
    if (!isSafeToRecurse(c)) {
        c->error = YarrError_TooManyDisjunctions;
        return false;
    }
    bool allAlternativesStartWithBOL = true;
    Vector_for(&disjunction->alternatives, i) {
        PatternAlternative *alternative = disjunction->alternatives.data[i];
        bool startsWithBOL = false;
        Vector_for(&alternative->terms, j) {
            PatternTerm *term = &alternative->terms.data[j];
            bool termStartsWithBOL = false;
            if (term->type == Term_AssertionBOL || term->type == Term_AssertionBOI) termStartsWithBOL = term->matchDirection == Match_Forward;
            else if (isParentheses(term)) termStartsWithBOL = recomputeStartsWithBOL(c, term->parentheses.disjunction) && term->matchDirection == Match_Forward && parenthesesMustMatch(term);
            if (!j) startsWithBOL = termStartsWithBOL;
        }
        alternative->startsWithBOL = startsWithBOL;
        if (!startsWithBOL) allAlternativesStartWithBOL = false;
    }
    return allAlternativesStartWithBOL;
}

static bool isPureCharacterSequence(const PatternAlternative *alternative)
{
    Vector_for(&alternative->terms, i) {
        const PatternTerm *term = &alternative->terms.data[i];
        if (term->type != Term_PatternCharacter || term->quantityType != Quantifier_FixedCount || term->quantityMaxCount != 1) return false;
    }
    return true;
}

/// unwrapSingleGroup(): the alternative in a group that is everything here and holds a plain word, or NULL.
static const PatternAlternative *unwrapSingleGroup(const PatternAlternative *alternative)
{
    if (alternative->terms.size != 1) return NULL;
    const PatternTerm *only = &alternative->terms.data[0];
    if (only->type != Term_ParenthesesSubpattern || only->quantityType != Quantifier_FixedCount || only->quantityMinCount != 1 || only->quantityMaxCount != 1 || only->parentheses.isCopy) return NULL;
    const PatternDisjunction *inner = only->parentheses.disjunction;
    if (inner->alternatives.size != 1 || !inner->alternatives.data[0]->terms.size || !isPureCharacterSequence(inner->alternatives.data[0])) return NULL;
    return inner->alternatives.data[0];
}

/// The first half of checkForTerminalParentheses(): ^(?:foo|bar) and ^(?:foo|bar)$. True if it is such a list of words.
static bool checkForStringList(Constructor *c, bool ignoreCaptures)
{
    const PatternAlternative *only = c->pattern->body->alternatives.data[0];
    if (c->pattern->body->alternatives.size != 1 || !only->startsWithBOL) return false;
    uint32_t size = only->terms.size;
    PatternTerm *terms = only->terms.data;
    if (size < 2 || size > 3 || terms[0].type != Term_AssertionBOL || terms[1].type != Term_ParenthesesSubpattern || terms[1].quantityType != Quantifier_FixedCount
        || terms[1].quantityMaxCount != 1 || terms[1].parentheses.isCopy) return false;
    bool isEOLStringList = size == 3;
    if (isEOLStringList && (terms[2].type != Term_AssertionEOL || c->pattern->flags & YarrFlag_Multiline)) return false;

    PatternDisjunction *nested = terms[1].parentheses.disjunction;
    uint32_t firstEmptyAlternative = UINT32_MAX;
    bool isStringList = true;
    for (uint32_t i = 0; isStringList && i < nested->alternatives.size; i++) {
        const PatternAlternative *alternative = nested->alternatives.data[i];
        if (!alternative->terms.size && firstEmptyAlternative == UINT32_MAX) firstEmptyAlternative = i;
        isStringList = isPureCharacterSequence(alternative) || (ignoreCaptures && unwrapSingleGroup(alternative));
    }
    if (isStringList && ignoreCaptures) {
        Vector_for(&nested->alternatives, i) {
            PatternAlternative *alternative = nested->alternatives.data[i];
            const PatternAlternative *inner = unwrapSingleGroup(alternative);
            if (inner) alternative->terms = inner->terms;
        }
    }
    terms[1].parentheses.isStringList = isStringList;
    terms[1].parentheses.isEOLStringList = isEOLStringList;
    if (isStringList && !isEOLStringList && firstEmptyAlternative != UINT32_MAX && firstEmptyAlternative + 1 < nested->alternatives.size) {
        nested->alternatives.size = firstEmptyAlternative + 1;
        Vector_last(&nested->alternatives)->isLastAlternative = true;
    }
    return isStringList;
}

static void checkForTerminalParentheses(Constructor *c)
{
    YarrPattern *p = c->pattern;
    bool ignoreCaptures = p->executionMode != IncludeSubpatterns && !p->containsBackreferences && !p->hasNamedCaptureGroups && !p->numDuplicateNamedCaptureGroups && !p->containsLookbehinds;
    if (!p->numSubpatterns || ignoreCaptures) {
        Vector_last(&p->body->alternatives)->isLastAlternative = true;
        if (checkForStringList(c, ignoreCaptures)) return;
    }
    Vector_for(&p->body->alternatives, i) {
        PatternAlternative *alternative = p->body->alternatives.data[i];
        if (!alternative->terms.size) continue;
        PatternTerm *term = &Vector_last(&alternative->terms);
        if (term->type != Term_ParenthesesSubpattern || term->quantityType != Quantifier_Greedy || term->quantityMinCount > 1 || term->quantityMaxCount != quantifyInfinite || term->capture) continue;
        bool containsAnyCaptures = term->parentheses.lastSubpatternId && term->parentheses.lastSubpatternId >= term->parentheses.subpatternId;
        if (!containsAnyCaptures) term->parentheses.isTerminal = true;
    }
}

static bool containsCapturingTerms(Constructor *c, const PatternAlternative *alternative, uint32_t firstTermIndex, uint32_t endIndex)
{
    if (!isSafeToRecurse(c)) {
        c->error = YarrError_TooManyDisjunctions;
        return true;
    }
    for (uint32_t i = firstTermIndex; i < endIndex; i++) {
        const PatternTerm *term = &alternative->terms.data[i];
        if (term->capture) return true;
        if (!isParentheses(term)) continue;
        const PatternDisjunction *nested = term->parentheses.disjunction;
        Vector_for(&nested->alternatives, j) if (containsCapturingTerms(c, nested->alternatives.data[j], 0, nested->alternatives.data[j]->terms.size)) return true;
    }
    return false;
}

static bool isLineTerminator(uint32_t ch) { return ch == 0x0a || ch == 0x0d || ch == 0x2028 || ch == 0x2029; }
static bool characterClassMayMatchNewline(const CharacterClass *class, bool invert)
{
    static const uint32_t lineTerminators[] = { 0x0a, 0x0d, 0x2028, 0x2029 };
    if (class->strings.size) return true;
    for (int k = 0; k < 4; k++) {
        const uint32_t ch = lineTerminators[k];
        const CharacterVector *matches = ch < 0x80 ? &class->matches8 : &class->matches32;
        const CharacterRangeVector *ranges = ch < 0x80 ? &class->ranges8 : &class->ranges32;
        bool contains = class->anyCharacter;
        Vector_for(matches, i) contains |= matches->data[i] == ch;
        Vector_for(ranges, i) contains |= ch >= ranges->data[i].begin && ch <= ranges->data[i].end;
        if (contains != invert) return true;
    }
    return false;
}
/// Whether a term from firstTermIndex to endIndex can take a line terminator. What it does not know says yes.
static bool termsMayMatchNewline(const Constructor *c, const PatternAlternative *alternative, uint32_t firstTermIndex, uint32_t endIndex)
{
    if (!isSafeToRecurse(c)) return true;
    for (uint32_t i = firstTermIndex; i < endIndex; i++) {
        const PatternTerm *term = &alternative->terms.data[i];
        switch ((PatternTermType)term->type) {
        case Term_AssertionBOL: case Term_AssertionEOL: case Term_AssertionWordBoundary: case Term_ParentheticalAssertion:
            break;
        case Term_PatternCharacter:
            if (term->quantityMaxCount && isLineTerminator(term->patternCharacter)) return true;
            break;
        case Term_CharacterClass:
            if (term->quantityMaxCount && characterClassMayMatchNewline(term->characterClass, term->invert)) return true;
            break;
        case Term_ParenthesesSubpattern: {
            const PatternDisjunction *nested = term->parentheses.disjunction;
            Vector_for(&nested->alternatives, j) if (termsMayMatchNewline(c, nested->alternatives.data[j], 0, nested->alternatives.data[j]->terms.size)) return true;
            break;
        }
        case Term_AssertionBOI: case Term_AssertionEOI: case Term_NumberedBackReference: case Term_NamedBackReference: case Term_NumberedForwardReference: case Term_NamedForwardReference:
        case Term_DotStarEnclosure:
            return true;
        }
    }
    return false;
}

/// ^.*x.*$ without groups becomes x and a DotStarEnclosure. Not without `s` if x can take a line terminator (as in Bun, WebKit has no such question): the enclosure grows from the first x, a greedy `.*`
/// goes to the last one. With `$` and without `m` both end in the same place.
static void optimizeDotStarWrappedExpressions(Constructor *c)
{
    YarrPattern *p = c->pattern;
    if (p->body->alternatives.size != 1 || p->flags & YarrFlag_Sticky) return;
    const CharacterClass *dotCharacterClass = Yarr_sharedCharacterClass(c->flags & YarrFlag_DotAll ? SharedCharacterClass_any : SharedCharacterClass_newline);
    PatternAlternative *alternative = p->body->alternatives.data[0];
    if (alternative->terms.size < 3) return;
    const PatternTerm *terms = alternative->terms.data;
    bool startsWithBOL = terms[0].type == Term_AssertionBOL;
    if (startsWithBOL && c->flags & YarrFlag_DotAll && c->flags & YarrFlag_Multiline) return;
    const PatternTerm *first = &terms[startsWithBOL];
    if (first->type != Term_CharacterClass || first->characterClass != dotCharacterClass || first->quantityMinCount || first->quantityMaxCount != quantifyInfinite) return;
    uint32_t firstExpressionTerm = startsWithBOL + 1u, endIndex = alternative->terms.size - 1;
    bool endsWithEOL = terms[endIndex].type == Term_AssertionEOL;
    if (endsWithEOL) endIndex--;
    const PatternTerm *last = &terms[endIndex];
    if (last->type != Term_CharacterClass || last->characterClass != dotCharacterClass || last->quantityType != Quantifier_Greedy || last->quantityMinCount || last->quantityMaxCount != quantifyInfinite) return;
    if (firstExpressionTerm < endIndex && !(c->flags & YarrFlag_DotAll) && !(endsWithEOL && !(c->flags & YarrFlag_Multiline)) && termsMayMatchNewline(c, alternative, firstExpressionTerm, endIndex)) return;
    if (firstExpressionTerm >= endIndex || containsCapturingTerms(c, alternative, firstExpressionTerm, endIndex)) return;
    alternative->terms.size = endIndex - firstExpressionTerm;
    memmove(alternative->terms.data, alternative->terms.data + firstExpressionTerm, alternative->terms.size * sizeof(PatternTerm));
    PatternTerm enclosure = newTerm(c, Term_DotStarEnclosure);
    enclosure.anchors.bolAnchor = startsWithBOL;
    enclosure.anchors.eolAnchor = endsWithEOL;
    Vector_append(c->arena, &alternative->terms, enclosure);
    alternative->startsWithBOL = false;
    p->containsBOL = false;
}

/// ^a|^b|c is tried once, and behind it only c from place to place.
static void optimizeBOL(Constructor *c)
{
    YarrPattern *p = c->pattern;
    if (p->containsModifiers || !p->containsBOL || p->flags & YarrFlag_Multiline) return;
    PatternDisjunction *loopDisjunction = copyDisjunction(c, p->body, true);
    Vector_for(&p->body->alternatives, i) p->body->alternatives.data[i]->onceThrough = true;
    if (!loopDisjunction) return;
    Vector_for(&loopDisjunction->alternatives, i) Vector_append(c->arena, &p->body->alternatives, loopDisjunction->alternatives.data[i]);
    loopDisjunction->alternatives.size = 0;
}

static TriState rawClassContains(const CharacterClass *characterClass, uint32_t ch)
{
    if (characterClass->anyCharacter) return TriState_True;
    if (!CharacterClass_hasSingleCharacters(characterClass)) return characterClass->table ? TriState_Indeterminate : TriState_False;
    const CharacterVector *matches = ch <= 0xff ? &characterClass->matches8 : &characterClass->matches32;
    const CharacterRangeVector *ranges = ch <= 0xff ? &characterClass->ranges8 : &characterClass->ranges32;
    Vector_for(matches, i) if (matches->data[i] == ch) return TriState_True;
    Vector_for(ranges, i) if (ch >= ranges->data[i].begin && ch <= ranges->data[i].end) return TriState_True;
    return TriState_False;
}

static bool isASCIIAlpha(uint32_t ch) { return (ch | 0x20) - 'a' < 26; }
static uint32_t toASCIIUpper(uint32_t ch) { return isASCIIAlpha(ch) ? ch & ~0x20u : ch; }
static uint32_t toASCIILower(uint32_t ch) { return isASCIIAlpha(ch) ? ch | 0x20 : ch; }

static TriState termMatchesCharacter(const PatternTerm *term, uint32_t ch)
{
    if (term->type == Term_PatternCharacter) {
        uint32_t own = term->patternCharacter;
        if (own == ch) return TriState_True;
        if (!(term->currentFlags & YarrFlag_IgnoreCase)) return TriState_False;
        if (own >= 0x80 || ch >= 0x80) return TriState_Indeterminate;
        return toASCIIUpper(own) == toASCIIUpper(ch) ? TriState_True : TriState_False;
    }
    TriState raw = rawClassContains(term->characterClass, ch);
    if (raw == TriState_Indeterminate || !term->invert) return raw;
    return raw == TriState_True ? TriState_False : TriState_True;
}

/// Whether `next` has to come and can never begin with a letter that `greedy` takes.
static bool followerForcesPossessive(const PatternTerm *greedy, const PatternTerm *next)
{
    if (next->type != Term_PatternCharacter || next->quantityType != Quantifier_FixedCount || next->quantityMinCount < 1) return false;
    uint32_t first = next->patternCharacter;
    if (termMatchesCharacter(greedy, first) != TriState_False) return false;
    if (!(next->currentFlags & YarrFlag_IgnoreCase)) return true;
    return first < 0x80 && termMatchesCharacter(greedy, toASCIIUpper(first)) == TriState_False && termMatchesCharacter(greedy, toASCIILower(first)) == TriState_False;
}

static void optimizePossessiveQuantifiers(Constructor *c)
{
    Vector_for(&c->disjunctions, d) {
        const PatternDisjunction *disjunction = c->disjunctions.data[d];
        Vector_for(&disjunction->alternatives, i) {
            const PatternAlternative *alternative = disjunction->alternatives.data[i];
            if (alternative->direction != Match_Forward) continue;
            for (uint32_t j = 1; j < alternative->terms.size; j++) {
                PatternTerm *current = &alternative->terms.data[j - 1];
                bool isPossessifiable = current->quantityType == Quantifier_Greedy && (current->type == Term_PatternCharacter || current->type == Term_CharacterClass);
                if (isPossessifiable && followerForcesPossessive(current, &alternative->terms.data[j])) current->possessive = true;
            }
        }
    }
}

static YarrErrorCode setupDisjunctionOffsets(Constructor *c, PatternDisjunction *disjunction, uint64_t initialCallFrameSize, uint32_t initialInputPosition, uint64_t *callFrameSize);

#define TAKE_FRAME(words) do { frame += (words); if (frame > UINT32_MAX) return YarrError_FrameTooLarge; } while (0)

static YarrErrorCode setupAlternativeOffsets(Constructor *c, PatternAlternative *alternative, uint64_t frame, uint32_t initialInputPosition, uint64_t *newCallFrameSize)
{
    if (!isSafeToRecurse(c)) return YarrError_TooManyDisjunctions;
    YarrPattern *p = c->pattern;
    YarrErrorCode error;
    alternative->hasFixedSize = true;
    uint64_t position = initialInputPosition;
    Vector_for(&alternative->terms, i) {
        PatternTerm *term = &alternative->terms.data[i];
        switch ((PatternTermType)term->type) {
        case Term_AssertionBOL:
        case Term_AssertionEOL:
        case Term_AssertionBOI:
        case Term_AssertionEOI:
        case Term_AssertionWordBoundary: term->inputPosition = (uint32_t)position; break;

        case Term_NumberedBackReference:
        case Term_NamedBackReference:
            term->inputPosition = (uint32_t)position;
            term->frameLocation = (uint32_t)frame;
            TAKE_FRAME(YarrStackSpaceForBackTrackInfoBackReference);
            alternative->hasFixedSize = false;
            break;

        case Term_NumberedForwardReference:
        case Term_NamedForwardReference: break;

        case Term_PatternCharacter:
            term->inputPosition = (uint32_t)position;
            if (term->quantityType != Quantifier_FixedCount) {
                term->frameLocation = (uint32_t)frame;
                TAKE_FRAME(YarrStackSpaceForBackTrackInfoPatternCharacter);
                alternative->hasFixedSize = false;
            } else position += (uint64_t)term->quantityMaxCount * (eitherUnicode(p) ? U16_LENGTH(term->patternCharacter) : 1);
            break;

        case Term_CharacterClass:
            term->inputPosition = (uint32_t)position;
            if (term->quantityType != Quantifier_FixedCount || eitherUnicode(p)) {
                term->frameLocation = (uint32_t)frame;
                TAKE_FRAME(YarrStackSpaceForBackTrackInfoCharacterClass);
            }
            if (term->quantityType != Quantifier_FixedCount) alternative->hasFixedSize = false;
            else if (!eitherUnicode(p)) position += term->quantityMaxCount;
            else if (CharacterClass_hasOneCharacterSize(term->characterClass) && !term->invert)
                position += (uint64_t)term->quantityMaxCount * (CharacterClass_hasNonBMPCharacters(term->characterClass) ? 2 : 1);
            else {
                position += term->quantityMaxCount;
                alternative->hasFixedSize = false;
            }
            break;

        case Term_ParenthesesSubpattern: {
            PatternDisjunction *disjunction = term->parentheses.disjunction;
            bool isOnce = term->quantityMaxCount == 1 && !term->parentheses.isCopy;
            term->frameLocation = (uint32_t)frame;
            term->inputPosition = (uint32_t)position;
            TAKE_FRAME(isOnce ? YarrStackSpaceForBackTrackInfoParenthesesOnce
                : term->parentheses.isTerminal ? YarrStackSpaceForBackTrackInfoParenthesesTerminal : YarrStackSpaceForBackTrackInfoParentheses);
            error = setupDisjunctionOffsets(c, disjunction, frame, (uint32_t)position, &frame);
            if (error) return error;
            if (isOnce) {
                if (term->quantityType == Quantifier_FixedCount) position += disjunction->minimumSize;
                term->inputPosition = (uint32_t)position;
            } else if (!term->parentheses.isTerminal) {
                uint32_t inner = disjunction->callFrameSize - (term->frameLocation + YarrStackSpaceForBackTrackInfoParentheses);
                if (inner > p->maxParenContextFrameSize) p->maxParenContextFrameSize = inner;
            }
            alternative->hasFixedSize = false;
            break;
        }

        case Term_ParentheticalAssertion:
            term->inputPosition = (uint32_t)position;
            term->frameLocation = (uint32_t)frame;
            TAKE_FRAME(YarrStackSpaceForBackTrackInfoParentheticalAssertion);
            error = setupDisjunctionOffsets(c, term->parentheses.disjunction, frame,
                term->matchDirection == Match_Forward && alternative->direction == Match_Forward ? (uint32_t)position : 0, &frame);
            if (error) return error;
            break;

        case Term_DotStarEnclosure:
            alternative->hasFixedSize = false;
            term->inputPosition = initialInputPosition;
            p->initialStartValueFrameLocation = (uint32_t)frame;
            TAKE_FRAME(YarrStackSpaceForDotStarEnclosure);
            p->saveInitialStartValue = true;
            break;
        }
        if (position > UINT32_MAX) return YarrError_OffsetTooLarge;
    }
    alternative->minimumSize = (uint32_t)position - initialInputPosition;
    *newCallFrameSize = frame;
    return YarrError_NoError;
}

static YarrErrorCode setupDisjunctionOffsets(Constructor *c, PatternDisjunction *disjunction, uint64_t frame, uint32_t initialInputPosition, uint64_t *callFrameSize)
{
    if (!isSafeToRecurse(c)) return YarrError_TooManyDisjunctions;
    bool isBody = disjunction == c->pattern->body;
    if (!isBody && disjunction->alternatives.size > 1) TAKE_FRAME(YarrStackSpaceForBackTrackInfoAlternative);
    uint32_t minimumInputSize = UINT32_MAX;
    uint64_t maximumCallFrameSize = 0;
    bool hasFixedSize = true;
    Vector_for(&disjunction->alternatives, i) {
        PatternAlternative *alternative = disjunction->alternatives.data[i];
        uint64_t alternativeFrame = 0;
        YarrErrorCode error = setupAlternativeOffsets(c, alternative, frame, initialInputPosition, &alternativeFrame);
        if (error) return error;
        if (alternative->minimumSize < minimumInputSize) minimumInputSize = alternative->minimumSize;
        if (alternativeFrame > maximumCallFrameSize) maximumCallFrameSize = alternativeFrame;
        hasFixedSize &= alternative->hasFixedSize;
        if (alternative->minimumSize > INT32_MAX) c->pattern->containsUnsignedLengthPattern = true;
        if (!isBody) frame = alternativeFrame;
    }
    disjunction->hasFixedSize = hasFixedSize;
    disjunction->minimumSize = minimumInputSize;
    disjunction->callFrameSize = (uint32_t)maximumCallFrameSize;
    *callFrameSize = maximumCallFrameSize;
    return YarrError_NoError;
}

static void computeEndAnchoredFixedSize(Constructor *c)
{
    YarrPattern *p = c->pattern;
    if (p->flags & YarrFlag_Sticky || p->containsModifiers || p->containsBOL || p->containsUnsignedLengthPattern || !p->body->hasFixedSize || p->saveInitialStartValue) return;
    uint32_t maximumSize = 0;
    Vector_for(&p->body->alternatives, i) {
        const PatternAlternative *alternative = p->body->alternatives.data[i];
        if (!alternative->hasFixedSize || !alternative->terms.size) return;
        const PatternTerm *last = &Vector_last(&alternative->terms);
        bool isAtEnd = (last->type == Term_AssertionEOL && !(last->currentFlags & YarrFlag_Multiline)) || (last->type == Term_AssertionEOI && !last->withOptionalLineTerminator);
        if (!isAtEnd) return;
        if (alternative->minimumSize > maximumSize) maximumSize = alternative->minimumSize;
    }
    p->endAnchoredFixedSize = maximumSize;
}

/// setupNamedCaptures(), and the atoms of the names. False: no memory for them, an exception is set.
static bool setupNamedCaptures(Constructor *c, JSGlobalObject *ctx)
{
    YarrPattern *p = c->pattern;
    if (!p->hasNamedCaptureGroups) return true;
    p->captureGroupNames = Arena_allocate(c->arena, (p->numSubpatterns + 1) * sizeof(JSAtom));
    p->namedGroupToParenIndices = Arena_allocate(c->arena, c->namedGroups.size * sizeof *p->namedGroupToParenIndices);
    if (p->numDuplicateNamedCaptureGroups) p->duplicateNamedGroupForSubpatternId = Arena_allocate(c->arena, (p->numSubpatterns + 1) * sizeof(uint32_t));
    Vector_for(&c->namedGroups, i) {
        const NamedGroup *group = &c->namedGroups.data[i];
        struct YarrNamedGroup *out = &p->namedGroupToParenIndices[i];
        out->parenIndices = group->parenIndices.data;
        out->count = group->parenIndices.size == 2 ? 1 : group->parenIndices.size;
        for (uint32_t j = 1; group->parenIndices.size > 2 && j < group->parenIndices.size; j++) p->duplicateNamedGroupForSubpatternId[group->parenIndices.data[j]] = group->parenIndices.data[0];
        if (ctx) {
            const struct YarrText *text = &c->names.data[group->name - 1];
            out->name = Yarr_newAtom(ctx, text->letters, text->length);
            if (!out->name) return false;
        }
        p->numberOfNames = i + 1;
    }
    Vector_for(&c->captureGroupNames, i) if (c->captureGroupNames.data[i]) p->captureGroupNames[i] = p->namedGroupToParenIndices[c->groupOfName.data[c->captureGroupNames.data[i]] - 1].name;
    return true;
}

static bool isCharacter(const PatternTerm *term, uint32_t ch, QuantifierType type, uint32_t min)
{
    return term->type == Term_PatternCharacter && term->patternCharacter == ch && term->quantityType == type && term->quantityMinCount == min && term->quantityMaxCount == 1;
}

static bool tryExtractAtom(Constructor *c)
{
    YarrPattern *p = c->pattern;
    if (p->containsBOL || !p->body->minimumSize || p->body->alternatives.size != 1) return false;
    const PatternAlternative *alternative = p->body->alternatives.data[0];
    Vector_for(&alternative->terms, i) {
        const PatternTerm *term = &alternative->terms.data[i];
        if (term->type != Term_PatternCharacter || term->quantityType != Quantifier_FixedCount || term->quantityMaxCount != 1 || term->inputPosition != i || term->patternCharacter > 0xffff
            || (eitherUnicode(p) && (term->patternCharacter & 0xfffff800) == 0xd800) || term->matchDirection != Match_Forward) return false;
    }
    p->atom.length = alternative->terms.size;
    p->atom.letters = Arena_allocate(c->arena, p->atom.length * sizeof(uint32_t));
    Vector_for(&alternative->terms, i) p->atom.letters[i] = alternative->terms.data[i].patternCharacter;
    p->specificPattern = Specific_Atom;
    return true;
}

static SpecificPattern spacesPatternOf(const PatternAlternative *alternative)
{
    const PatternTerm *terms = alternative->terms.data;
    uint32_t size = alternative->terms.size;
    if (size != 2 && size != 3) return Specific_None;
    bool isLeading = !terms[0].invert && terms[0].type == Term_AssertionBOL;
    if (!isLeading && (terms[size - 1].invert || terms[size - 1].type != Term_AssertionEOL)) return Specific_None;
    const CharacterClass *spaces = Yarr_sharedCharacterClass(SharedCharacterClass_spaces);
    for (uint32_t i = 0; i < size - 1; i++) {
        const PatternTerm *term = &terms[i + isLeading];
        bool isLast = i == size - 2;
        if (term->invert || term->type != Term_CharacterClass || term->characterClass != spaces || term->inputPosition != i || term->quantityType != (isLast ? Quantifier_Greedy : Quantifier_FixedCount)
            || term->quantityMinCount != !isLast || term->quantityMaxCount != (isLast ? quantifyInfinite : 1)) return Specific_None;
    }
    if (isLeading) return size == 2 ? Specific_LeadingSpacesStar : Specific_LeadingSpacesPlus;
    return size == 2 ? Specific_TrailingSpacesStar : Specific_TrailingSpacesPlus;
}

static SpecificPattern spacesPattern(const YarrPattern *p)
{
    PatternAlternative *const *alternatives = p->body->alternatives.data;
    if (p->body->alternatives.size == 1) return spacesPatternOf(alternatives[0]);
    if (p->body->alternatives.size != 3) return Specific_None;
    SpecificPattern leading = spacesPatternOf(alternatives[0]), trailing = spacesPatternOf(alternatives[1]);
    if (spacesPatternOf(alternatives[2]) != trailing) return Specific_None;
    if (leading == Specific_LeadingSpacesStar && trailing == Specific_TrailingSpacesStar) return Specific_LeadingOrTrailingSpacesStar;
    if (leading == Specific_LeadingSpacesPlus && trailing == Specific_TrailingSpacesPlus) return Specific_LeadingOrTrailingSpacesPlus;
    return Specific_None;
}

static bool isCROptionalLF(const PatternAlternative *a)
{
    return a->terms.size == 2 && isCharacter(&a->terms.data[0], '\r', Quantifier_FixedCount, 1) && isCharacter(&a->terms.data[1], '\n', Quantifier_Greedy, 0);
}
static bool isLF(const PatternAlternative *a) { return a->terms.size == 1 && isCharacter(&a->terms.data[0], '\n', Quantifier_FixedCount, 1); }

/// extractSpecificPattern(): patterns that need no matcher.
static void extractSpecificPattern(Constructor *c)
{
    YarrPattern *p = c->pattern;
    if (p->containsBackreferences || p->containsLookbehinds || p->containsUnsignedLengthPattern || p->containsModifiers || p->hasCopiedParenSubexpressions || p->hasNamedCaptureGroups
        || p->saveInitialStartValue || p->numSubpatterns || p->flags & (YarrFlag_Multiline | YarrFlag_Sticky | YarrFlag_IgnoreCase)) return;
    if (tryExtractAtom(c) || eitherUnicode(p)) return;
    p->specificPattern = (uint8_t)spacesPattern(p);
    if (p->specificPattern) return;
    PatternAlternative *const *alternatives = p->body->alternatives.data;
    if (p->body->alternatives.size == 2) {
        if ((isCROptionalLF(alternatives[0]) && isLF(alternatives[1])) || (isLF(alternatives[0]) && isCROptionalLF(alternatives[1]))) p->specificPattern = Specific_Newlines;
    } else if (p->body->alternatives.size == 1) {
        const PatternAlternative *only = alternatives[0];
        if (only->terms.size == 2 && isCharacter(&only->terms.data[0], '\r', Quantifier_Greedy, 0) && isCharacter(&only->terms.data[1], '\n', Quantifier_FixedCount, 1))
            p->specificPattern = Specific_OptionalCRThenLF;
    }
}

YarrErrorCode YarrPattern_new(JSGlobalObject *ctx, YarrPattern *out, Arena *arena, const void *pattern, uint32_t length, YarrCharSize size, uint8_t flags, YarrExecutionMode mode,
    const void *stackLimit)
{
    *out = (YarrPattern){ .arena = arena, .flags = flags, .executionMode = (uint8_t)mode, .endAnchoredFixedSize = endAnchoredFixedSizeNotSet };
    Constructor c = { .pattern = out, .arena = arena, .stackLimit = stackLimit, .flags = flags, .initialFlags = flags, .context = { .flags = flags } };
    CharacterClassConstructor_init(&c.baseCharacterClassConstructor, arena, flags & YarrFlag_IgnoreCase, compileMode(out));
    beginBody(&c);
    YarrErrorCode error = Yarr_parse(&c, arena, pattern, length, size, compileMode(out), Yarr_useRegExpBufferBoundaries, &c.names, ctx);
    if (c.error) return c.error;
    if (error) return error;

    if (out->containsBOL) recomputeStartsWithBOL(&c, out->body);
    checkForTerminalParentheses(&c);
    optimizeDotStarWrappedExpressions(&c);
    optimizeBOL(&c);
    optimizePossessiveQuantifiers(&c);
    if (c.error) return c.error;

    uint64_t callFrameSize;
    error = setupDisjunctionOffsets(&c, out->body, 0, 0, &callFrameSize);
    if (error) return error;
    computeEndAnchoredFixedSize(&c);
    if (!setupNamedCaptures(&c, ctx)) {
        YarrPattern_end(ctx, out);
        return YarrError_Interrupted;
    }
    extractSpecificPattern(&c);
    return YarrError_NoError;
}

void YarrPattern_end(JSGlobalObject *ctx, YarrPattern *pattern)
{
    for (uint32_t i = 0; ctx && i < pattern->numberOfNames; i++) Yarr_freeAtom(ctx, pattern->namedGroupToParenIndices[i].name);
    pattern->numberOfNames = 0;
}
