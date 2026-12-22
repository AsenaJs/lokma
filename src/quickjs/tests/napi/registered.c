/// An addon that registers itself from a static constructor, as `NAPI_MODULE` did before Node 8.
#include <node_api.h>

static napi_value init(napi_env env, napi_value exports)
{
    napi_value result, answer;
    bool has_exports = false;
    napi_create_object(env, &result);
    napi_has_named_property(env, exports, "exports", &has_exports);
    napi_get_boolean(env, has_exports, &answer);
    napi_set_named_property(env, result, "isGivenTheModule", answer);
    return result;
}

static napi_module registration = { NAPI_MODULE_VERSION, 0, __FILE__, init, "registered", NULL, { NULL } };

__attribute__((constructor)) static void enter(void)
{
    napi_module_register(&registration);
}
