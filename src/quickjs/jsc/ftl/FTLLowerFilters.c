/// The statuses that a place leaves in the graph for the abstract interpreter make no code: compileFilterICStatus() of ftl/FTLLowerDFGToB3.cpp of JavaScriptCore (two-clause BSD).
/// For the gate of the FTL until the lowering of objects has them: then this file goes.
#include "ftl.h"
#include "dfg_abstract.h"

#define FILTER(name) FTL_NODE(name) { DFGAbstractInterpreter_filterICStatus(&l->state, node); }
FILTER(FilterCallLinkStatus)
FILTER(FilterGetByStatus)
FILTER(FilterInByStatus)
FILTER(FilterPutByStatus)
FILTER(FilterDeleteByStatus)
FILTER(FilterCheckPrivateBrandStatus)
FILTER(FilterSetPrivateBrandStatus)
