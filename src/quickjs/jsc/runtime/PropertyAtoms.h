#ifndef LOKMA_PROPERTY_ATOMS_H
#define LOKMA_PROPERTY_ATOMS_H
enum {
    PropertyAtom_nullEntry,
#define DEF(name, str) PropertyAtom_##name,
#include "quickjs-atom.h"
#undef DEF
    PropertyAtom_END
};
#endif
