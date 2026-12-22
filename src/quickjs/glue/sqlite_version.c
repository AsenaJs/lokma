#include "../../jsc/bindings/sqlite/sqlite3_local.h"

const char *Bun__sqlite3_version(void);

/// For `process.versions`.
const char *Bun__sqlite3_version(void)
{
    return SQLITE_VERSION;
}
