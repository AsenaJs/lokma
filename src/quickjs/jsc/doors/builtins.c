/// Functions of the library that are written in JavaScript (Array.fromAsync, Iterator.zip, Iterator.zipKeyed). In the unit of the engine.
/// Called before the function runs for the first time, so no CodeBlock has read the marks yet. A builtin shows no text of its own.
void js_code_become_builtin(JSCode *code)
{
    UnlinkedFunctionExecutable *u = code->unlinkedExecutable;
    RELEASE_ASSERT(u);
    u->isBuiltinFunction = true;
    if (u->unlinkedCodeBlockForCall)
        u->unlinkedCodeBlockForCall->isBuiltinFunction = true;
    if (u->unlinkedCodeBlockForConstruct)
        u->unlinkedCodeBlockForConstruct->isBuiltinFunction = true;
}
