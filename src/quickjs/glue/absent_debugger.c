/// quickjs-ng has no debugger: nothing can stop at a breakpoint or step through code. Bun's code reports to inspector agents, and the answer to it
/// is that nobody listens: no agent is ever made, and `--inspect` makes no debugger (src/runtime/lokma_absent.rs). They stand where
/// src/jsc/bindings/BunDebugger.cpp and the Inspector*Agent.cpp files stood.

#include "../builtins.h"

uint8_t Bun__codeGenerationFromStrings(void);
LkValue Bun__createCodeGenerationFromStringsError(JSContext *ctx);

void Debugger__didScheduleAsyncCall(JSContext *ctx, uint8_t call, uint64_t id, bool single_shot)
{
}

void Debugger__didCancelAsyncCall(JSContext *ctx, uint8_t call, uint64_t id)
{
}

void Debugger__willDispatchAsyncCall(JSContext *ctx, uint8_t call, uint64_t id)
{
}

void Debugger__didDispatchAsyncCall(JSContext *ctx, uint8_t call, uint64_t id)
{
}

/// No context of a debugger: 0.
uint32_t Bun__createJSDebugger(JSContext *ctx)
{
    return 0;
}

void Bun__ensureDebugger(JSContext *ctx, bool wait)
{
}

void Bun__startJSDebuggerThread(JSContext *ctx, uint32_t context_id, const BunString *url, int from_environment, bool is_connect,
    bool is_node_inspector)
{
}

void Bun__TestReporterAgentReportTestFound(void *agent, int test_id, const BunString *name, uint8_t item_type, int parent_id)
{
}

void Bun__TestReporterAgentReportTestFoundWithLocation(void *agent, int test_id, const BunString *name, uint8_t item_type, int parent_id,
    const BunString *source_url, int line)
{
}

void Bun__TestReporterAgentReportTestStart(void *agent, int test_id)
{
}

void Bun__TestReporterAgentReportTestEnd(void *agent, int test_id, uint8_t status, double elapsed)
{
}

void Bun__LifecycleAgentReportError(void *agent, void *exception)
{
}

void Bun__HTTPServerAgent__notifyServerStarted(void *agent, int server_id, int hot_reload_id, const BunString *address, double start_time,
    void *server)
{
}

void Bun__HTTPServerAgent__notifyServerStopped(void *agent, int server_id, double timestamp)
{
}

void Bun__HTTPServerAgent__notifyServerRoutesUpdated(void *agent, int server_id, int hot_reload_id, void *routes, size_t routes_length)
{
}

void InspectorBunFrontendDevServerAgent__notifyClientConnected(void *agent, int32_t dev_server_id, int32_t connection_id)
{
}

void InspectorBunFrontendDevServerAgent__notifyClientDisconnected(void *agent, int32_t dev_server_id, int32_t connection_id)
{
}

void InspectorBunFrontendDevServerAgent__notifyBundleStart(void *agent, int32_t dev_server_id, BunString *trigger_files, size_t trigger_files_length)
{
}

void InspectorBunFrontendDevServerAgent__notifyBundleComplete(void *agent, int32_t dev_server_id, double duration_ms)
{
}

void InspectorBunFrontendDevServerAgent__notifyBundleFailed(void *agent, int32_t dev_server_id, BunString build_errors_payload_base64)
{
}

void InspectorBunFrontendDevServerAgent__notifyClientNavigated(void *agent, int32_t dev_server_id, int32_t connection_id, const BunString *url,
    int32_t route_bundle_id)
{
}

void InspectorBunFrontendDevServerAgent__notifyConsoleLog(void *agent, int32_t dev_server_id, uint8_t kind, const BunString *data)
{
}

/// `inspector.open()`. With `--disallow-code-generation-from-strings=strict` it gives the error that the module throws. Else src/js/node/inspector.ts writes "Starting inspector on <host>:<port> failed: " and the rest of this message, as for a port
/// that is in use, and goes on: `inspector.url()` stays undefined.
LkValue jsFunction_openNodeInspector(JSContext *ctx, LkCallFrame *frame)
{
    if (Bun__codeGenerationFromStrings() == 2)
        return Bun__createCodeGenerationFromStringsError(ctx);
    JS_ThrowPlainError(ctx, "Failed to start inspector: Lokma has no debugger, quickjs-ng cannot step through code");
    return LK_EMPTY;
}

/// No server was started, so there is none to close, to wait for or to tell something.
LkValue jsFunction_closeNodeInspector(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

LkValue jsFunction_waitForNodeInspectorConnection(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

LkValue jsFunction_postNodeInspectorControl(JSContext *ctx, LkCallFrame *frame)
{
    return LK_FALSE;
}
