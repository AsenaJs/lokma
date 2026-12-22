/** The modules of src/js that stand in for C++ on JavaScriptCore: only a build with quickjs-ng has them. */
export const isQuickjsOnly = (module: string) => module.startsWith("internal/webstreams/");
