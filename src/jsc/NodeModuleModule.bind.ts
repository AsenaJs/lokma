import * as b from "../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::node_module_module" });

export const _stat = b.fn({
  args: {
    str: b.string.loose.utf8,
  },
  returns: b.i32,
  rustPath: "crate::node_module_module::stat",
});

const js = { capability: "js", throws: true } as const;

export const isBuiltin = b.fn({
  args: { name: b.string.utf8.otherAsNull },
  returns: b.bool,
  export: "jsFunctionIsBuiltinModule",
});

export const wrap = b.fn({
  args: { script: b.any },
  returns: b.any,
  export: "jsFunctionWrap",
  ...js,
});

export const createRequire = b.fn({
  args: { filename: b.any.orAbsent },
  returns: b.any,
  passThis: true,
  export: "jsFunctionNodeModuleCreateRequire",
  ...js,
});

export const _resolveFilename = b.fn({
  args: { request: b.any.orAbsent, parent: b.any.orAbsent, isMain: b.any.orAbsent, options: b.any.orAbsent },
  returns: b.any,
  rustPath: "crate::node_module_module::resolve_filename",
  export: "jsFunctionResolveFileName",
  ...js,
});

export const _resolveLookupPaths = b.fn({
  args: { request: b.any, parent: b.any },
  returns: b.any,
  rustPath: "crate::node_module_module::resolve_lookup_paths",
  export: "jsFunctionResolveLookupPaths",
  ...js,
});

export const _findPath = b.fn({
  args: { request: b.any, paths: b.any },
  returns: b.any,
  rustPath: "crate::node_module_module::find_path",
  export: "jsFunctionFindPath",
  ...js,
});

export const enableCompileCache = b.fn({
  args: { options: b.any.orAbsent },
  returns: b.any,
  export: "jsFunctionEnableCompileCache",
  ...js,
});

export const getCompileCacheDir = b.fn({
  args: {},
  returns: b.string.utf8.optional,
  export: "jsFunctionGetCompileCacheDir",
});

export const flushCompileCache = b.fn({
  args: {},
  export: "jsFunctionFlushCompileCache",
});
