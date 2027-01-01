/// JSBinding: the place of a variable of a module, on both cores the pair of an environment and a slot in it. It is what shared code and `glue/` hold instead of a JSVarRef
/// (AbstractModuleRecord_resolveExport and JSModuleEnvironment_lookup of layout.h).
///
/// On today's core `environment` is the JSVarRef of the variable and `scopeOffset` is 0. On the new core it is the JSModuleEnvironment of the module that declares the name and
/// the ScopeOffset that its SymbolTable has for it.
///
/// A binding is borrowed from its module and counts nothing. Whoever keeps one in memory that nobody visits keeps the module alive by other means, and on the new core has a row
/// in the table "Roots" for the environment.
#ifndef LOKMA_BINDINGS_H
#define LOKMA_BINDINGS_H
typedef struct JSBinding { void *environment; uint32_t scopeOffset; } JSBinding;
static inline bool js_binding_is_none(JSBinding binding) { return !binding.environment; }
#endif
