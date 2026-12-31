/// The engine on the core of JavaScriptCore: with LOKMA_CORE `core.c` includes this file in place of `engine/quickjs.c`. It will hold the parts of `engine/cut.tsv` that both cores share,
/// behind the doors of `jsc/doors/`, and the functions that the shared half asks of a core. Part 1.N23.1 writes it.
#ifndef LOKMA_CORE
#error "jsc/engine.c is only for LOKMA_CORE"
#endif
#error "The core of JavaScriptCore does not run a program yet: jsc/engine.c waits for part 1.N23.1"
