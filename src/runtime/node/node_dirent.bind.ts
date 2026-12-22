import * as b from "../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::node::node_dirent" });

const feature = "FsStats";

export const direntCall = b.fn({
  export: "Bun__Dirent__call",
  capability: "heap",
  throws: true,
  feature,
});

/** `this` of what `new` calls is `new.target`. */
export const direntConstruct = b.fn({
  export: "Bun__Dirent__construct",
  args: { name: b.any, kind: b.any, path: b.any },
  returns: b.any,
  capability: "js",
  throws: true,
  passThis: true,
  feature,
});

const test = (symbol: string) =>
  b.fn({ export: symbol, returns: b.bool, capability: "js", throws: true, passThis: true, feature });

export const direntIsBlockDevice = test("Bun__Dirent__isBlockDevice");
export const direntIsCharacterDevice = test("Bun__Dirent__isCharacterDevice");
export const direntIsDirectory = test("Bun__Dirent__isDirectory");
export const direntIsFifo = test("Bun__Dirent__isFIFO");
export const direntIsFile = test("Bun__Dirent__isFile");
export const direntIsSocket = test("Bun__Dirent__isSocket");
export const direntIsSymbolicLink = test("Bun__Dirent__isSymbolicLink");
