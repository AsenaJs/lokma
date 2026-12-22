/// An addon of the experimental version of Node-API: its finalizers run as soon as the engine tells that an object
/// is gone, and it has the functions that are not in a numbered version yet.
#define NAPI_EXPERIMENTAL
#include <node_api.h>

#include <stdio.h>
#include <string.h>

static int finalized;
static int posted;
static char ended[8];

static void post(napi_env env, void *data, void *hint)
{
    posted++;
}

static void finalize(node_api_basic_env env, void *data, void *hint)
{
    finalized++;
    node_api_post_finalizer(env, post, NULL, NULL);
}

static napi_value external(napi_env env, napi_callback_info info)
{
    napi_value result;
    napi_create_external(env, NULL, finalize, NULL, &result);
    return result;
}

static napi_value counts(napi_env env, napi_callback_info info)
{
    napi_value result, first, second;
    napi_create_object(env, &result);
    napi_create_int32(env, finalized, &first);
    napi_create_int32(env, posted, &second);
    napi_set_named_property(env, result, "finalized", first);
    napi_set_named_property(env, result, "posted", second);
    return result;
}

/// An object with a prototype and properties, made in one call, and its prototype replaced.
static napi_value made(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2], names[1], values[1], result;
    napi_get_cb_info(env, info, &argc, argv, NULL, NULL);
    napi_create_string_utf8(env, "one", NAPI_AUTO_LENGTH, &names[0]);
    napi_create_int32(env, 1, &values[0]);
    node_api_create_object_with_properties(env, argv[0], names, values, 1, &result);
    if (argc > 1)
        node_api_set_prototype(env, result, argv[1]);
    return result;
}

static void release(void *data, void *hint)
{
    (*(int *)hint)++;
}

static char bytes[4] = { 1, 2, 3, 4 };

static napi_value shared(napi_env env, napi_callback_info info)
{
    static int released;
    napi_value outside, inside, result, count;
    void *data = NULL;
    bool is_shared = false;
    node_api_create_external_sharedarraybuffer(env, bytes, sizeof(bytes), release, &released, &outside);
    node_api_create_sharedarraybuffer(env, 2, &data, &inside);
    node_api_is_sharedarraybuffer(env, inside, &is_shared);
    napi_create_array(env, &result);
    napi_create_int32(env, released + (is_shared ? 10 : 0) + (data ? 100 : 0), &count);
    napi_set_element(env, result, 0, outside);
    napi_set_element(env, result, 1, inside);
    napi_set_element(env, result, 2, count);
    return result;
}

static void end(napi_env env, void *data, void *hint)
{
    strcat(ended, data);
}

__attribute__((visibility("default"))) const char *napi_test_experimental_end(void)
{
    return ended;
}

#define FUNCTION(name) { #name, NULL, name, NULL, NULL, NULL, napi_default_method, NULL }

NAPI_MODULE_INIT()
{
    napi_property_descriptor functions[] = { FUNCTION(external), FUNCTION(counts), FUNCTION(made), FUNCTION(shared) };
    napi_define_properties(env, exports, sizeof(functions) / sizeof(functions[0]), functions);
    napi_set_instance_data(env, "i", end, NULL);
    return NULL;
}
