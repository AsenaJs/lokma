#include "harness.h"
#include "../glue/absent_debugger.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static LkCallFrame nothing;

static void nobody_listens(void)
{
    BunString text = { 0 };
    Debugger__didScheduleAsyncCall(ctx, 1, 2, true);
    Debugger__didCancelAsyncCall(ctx, 1, 2);
    Debugger__willDispatchAsyncCall(ctx, 1, 2);
    Debugger__didDispatchAsyncCall(ctx, 1, 2);
    Bun__TestReporterAgentReportTestFound(NULL, 1, &text, 0, 0);
    Bun__TestReporterAgentReportTestFoundWithLocation(NULL, 1, &text, 0, 0, &text, 1);
    Bun__TestReporterAgentReportTestStart(NULL, 1);
    Bun__TestReporterAgentReportTestEnd(NULL, 1, 0, 1.5);
    Bun__LifecycleAgentReportError(NULL, NULL);
    Bun__HTTPServerAgent__notifyServerStarted(NULL, 1, 0, &text, 0, NULL);
    Bun__HTTPServerAgent__notifyServerStopped(NULL, 1, 0);
    Bun__HTTPServerAgent__notifyServerRoutesUpdated(NULL, 1, 0, NULL, 0);
    InspectorBunFrontendDevServerAgent__notifyClientConnected(NULL, 1, 1);
    InspectorBunFrontendDevServerAgent__notifyClientDisconnected(NULL, 1, 1);
    InspectorBunFrontendDevServerAgent__notifyBundleStart(NULL, 1, &text, 1);
    InspectorBunFrontendDevServerAgent__notifyBundleComplete(NULL, 1, 1.5);
    InspectorBunFrontendDevServerAgent__notifyBundleFailed(NULL, 1, text);
    InspectorBunFrontendDevServerAgent__notifyClientNavigated(NULL, 1, 1, &text, 1);
    InspectorBunFrontendDevServerAgent__notifyConsoleLog(NULL, 1, 0, &text);
    CHECK(!JS_HasException(ctx));
}

static void no_debugger_starts(void)
{
    BunString url = { 0 };
    CHECK(Bun__createJSDebugger(ctx) == 0);
    Bun__ensureDebugger(ctx, true);
    Bun__startJSDebuggerThread(ctx, 0, &url, 0, false, false);
    CHECK(!JS_HasException(ctx));
}

static void inspector_open_throws_what_the_module_prints(void)
{
    CHECK(jsFunction_openNodeInspector(ctx, &nothing) == LK_EMPTY);
    JSValue error = JS_GetException(ctx);
    give("thrown", lk_peek(error));
    JS_FreeValue(ctx, error);
    CHECK(holds("thrown.message === 'Failed to start inspector: Lokma has no debugger, quickjs-ng cannot step through code'"));
}

static void there_is_no_server(void)
{
    CHECK(jsFunction_closeNodeInspector(ctx, &nothing) == LK_UNDEFINED);
    CHECK(jsFunction_waitForNodeInspectorConnection(ctx, &nothing) == LK_UNDEFINED);
    CHECK(jsFunction_postNodeInspectorControl(ctx, &nothing) == LK_FALSE);
}

RUN_TESTS(
    { "nobody listens", nobody_listens },
    { "no debugger starts", no_debugger_starts },
    { "inspector.open() throws what the module prints", inspector_open_throws_what_the_module_prints },
    { "there is no server", there_is_no_server })
