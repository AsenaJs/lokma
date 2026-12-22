#include "../lokma.h"

bool WebCore__JSCryptoKey__isInstance(LkValue value);
bool Bun__JSKeyObject__isInstance(LkValue value);
bool Bun__JSX509Certificate__isInstance(LkValue value);

/// Nothing makes a key or a certificate yet.
bool WebCore__JSCryptoKey__isInstance(LkValue value)
{
    return false;
}

bool Bun__JSKeyObject__isInstance(LkValue value)
{
    return false;
}

bool Bun__JSX509Certificate__isInstance(LkValue value)
{
    return false;
}
