import * as b from "../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::test_runner::mock", removable: "Test" });

/** What a mock function keeps. JavaScript never sees it. */
export const MockState = b.class({
  rustPath: "crate::test_runner::mock::state::MockState",
  internalFields: [
    "function",
    "name",
    "calls",
    "contexts",
    "instances",
    "results",
    "invocationCallOrder",
    "state",
    "implementation",
    "tail",
    "fallback",
    "mockName",
    "initialImplementation",
    "ownPrototype",
    "ownPrototypeParent",
    "prototypeMock",
    "spyTarget",
    "spyKey",
    "spyOriginal",
    "spyGetter",
  ],
});

/** One entry of the queue of what a mock does next. */
export const MockImplementation = b.class({
  rustPath: "crate::test_runner::mock::state::MockImplementation",
  internalFields: ["value", "shorthand", "next"],
});

/** What `bun:test`'s mocks share in one global object. */
export const MockRealm = b.class({
  rustPath: "crate::test_runner::mock::realm::MockRealm",
  internalFields: [
    "statePrototype",
    "stubbedEnvs",
    "stubbedGlobals",
    "envsOfPreload",
    "globalsOfPreload",
    "importsByPromise",
    "imports",
  ],
});

const js = { capability: "js", throws: true, returns: b.any } as const;
const method = { ...js, passThis: true } as const;
const value = { value: b.any } as const;
const rest = { args: b.any.variadic } as const;

export const jsMockFn = b.fn({ export: "JSMock__jsMockFn", args: value, ...js });
export const jestFn = b.fn({ export: "Bun__Mock__jestFn", args: value, ...js });
export const vitestFn = b.fn({ export: "Bun__Mock__vitestFn", args: value, ...js });
export const jsSpyOn = b.fn({ export: "JSMock__jsSpyOn", args: rest, ...js });
export const jestSpyOn = b.fn({ export: "Bun__Mock__jestSpyOn", args: rest, ...js });
export const vitestSpyOn = b.fn({ export: "Bun__Mock__vitestSpyOn", args: rest, ...js });
export const jsRestoreAllMocks = b.fn({ export: "JSMock__jsRestoreAllMocks", ...method });
export const jsClearAllMocks = b.fn({ export: "JSMock__jsClearAllMocks", ...method });
export const jsResetAllMocks = b.fn({ export: "JSMock__jsResetAllMocks", ...method });
export const jsNow = b.fn({ export: "JSMock__jsNow", ...js });
export const jsSetSystemTime = b.fn({ export: "JSMock__jsSetSystemTime", args: value, ...method });
export const isMockFunction = b.fn({ export: "Bun__Mock__isMockFunction", args: value, ...js });
export const mocked = b.fn({ export: "Bun__Mock__mocked", args: value, ...js });
export const jsMockObject = b.fn({ export: "Bun__Mock__jsMockObject", args: { value: b.any, options: b.any }, ...js });

export const mockGetter = b.fn({ export: "Bun__Mock__mockGetter", ...method });
export const protoImplGetter = b.fn({ export: "Bun__Mock__protoImplGetter", ...method });
export const getMockImplementation = b.fn({ export: "Bun__Mock__getMockImplementation", ...method });
export const getMockName = b.fn({ export: "Bun__Mock__getMockName", ...method });
export const mockClear = b.fn({ export: "Bun__Mock__mockClear", ...method });
export const mockReset = b.fn({ export: "Bun__Mock__mockReset", ...method });
export const mockRestore = b.fn({ export: "Bun__Mock__mockRestore", ...method });
export const mockImplementation = b.fn({ export: "Bun__Mock__mockImplementation", args: value, ...method });
export const mockImplementationOnce = b.fn({ export: "Bun__Mock__mockImplementationOnce", args: value, ...method });
export const withImplementation = b.fn({
  export: "Bun__Mock__withImplementation",
  args: { implementation: b.any, callback: b.any },
  ...method,
});
export const mockName = b.fn({ export: "Bun__Mock__mockName", args: value, ...method });
export const mockReturnThis = b.fn({ export: "Bun__Mock__mockReturnThis", ...method });
export const mockReturnValue = b.fn({ export: "Bun__Mock__mockReturnValue", args: value, ...method });
export const mockReturnValueOnce = b.fn({ export: "Bun__Mock__mockReturnValueOnce", args: value, ...method });
export const mockResolvedValue = b.fn({ export: "Bun__Mock__mockResolvedValue", args: value, ...method });
export const mockResolvedValueOnce = b.fn({ export: "Bun__Mock__mockResolvedValueOnce", args: value, ...method });
export const mockRejectedValue = b.fn({ export: "Bun__Mock__mockRejectedValue", args: value, ...method });
export const mockRejectedValueOnce = b.fn({ export: "Bun__Mock__mockRejectedValueOnce", args: value, ...method });
export const mockThrow = b.fn({ export: "Bun__Mock__mockThrow", args: value, ...method });
export const mockThrowOnce = b.fn({ export: "Bun__Mock__mockThrowOnce", args: value, ...method });

export const lastCallGetter = b.fn({ export: "Bun__Mock__lastCallGetter", ...method });
export const settledResultsGetter = b.fn({ export: "Bun__Mock__settledResultsGetter", ...method });

export const withImplementationCleanup = b.fn({
  export: "Bun__Mock__withImplementationCleanup",
  args: { settled: b.any, context: b.any },
  ...js,
});
export const returnThis = b.fn({ export: "Bun__Mock__returnThis", ...method });
export const returnBoundThis = b.fn({ export: "Bun__Mock__returnBoundThis", ...method });
export const rejectWithThis = b.fn({ export: "Bun__Mock__rejectWithThis", ...method });
export const throwThis = b.fn({ export: "Bun__Mock__throwThis", ...method });

export const stubEnv = b.fn({ export: "Bun__ViUtils__stubEnv", args: { name: b.any, value: b.any }, ...method });
export const jsUnstubAllEnvs = b.fn({ export: "Bun__ViUtils__jsUnstubAllEnvs", ...method });
export const stubGlobal = b.fn({ export: "Bun__ViUtils__stubGlobal", args: { name: b.any, value: b.any }, ...method });
export const jsUnstubAllGlobals = b.fn({ export: "Bun__ViUtils__jsUnstubAllGlobals", ...method });
export const dynamicImportSettled = b.fn({ export: "Bun__ViUtils__dynamicImportSettled", ...js });
export const fulfillUnlessImporting = b.fn({
  export: "Bun__ViUtils__fulfillUnlessImporting",
  args: { promise: b.any },
  ...js,
});
export const dynamicImportDidSettle = b.fn({
  export: "Bun__ViUtils__dynamicImportDidSettle",
  args: { settled: b.any, promise: b.any },
  ...js,
});
