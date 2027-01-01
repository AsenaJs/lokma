/// Our own bridge for libregexp.h over Yarr; see LibRegExp.c.
#ifndef LOKMA_YARR_LIB_REGEXP_H
#define LOKMA_YARR_LIB_REGEXP_H
#include "YarrInternal.h"
#include <stdlib.h>
/// What lre_compile() has made, once more for another place: `to` has 7 bytes more than the size that lre_compile() told, and may lie at any address. The functions of libregexp.h take either.
void lre_moveBytecode(const uint8_t *from, uint8_t *to);
#endif
