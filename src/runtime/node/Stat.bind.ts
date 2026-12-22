import * as b from "../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::node::stat" });

/** A number is converted as `JSValue::to_uint64_no_truncate` does. */
export const Ino = b.union({ number: b.f64, bigint: b.u64.allowBigInt });
export const createStatsForIno = b.fn({
  args: { ino: Ino, big: b.bool.loose },
  returns: b.any,
  capability: "js",
  throws: true,
});

const native = { returns: b.any, capability: "js", throws: true, feature: "FsStats" } as const;
const onThis = { ...native, passThis: true } as const;
const ofArguments = { values: b.any.variadic } as const;

const call = (symbol: string) => b.fn({ export: symbol, args: ofArguments, ...native });
/** `this` of what `new` calls is `new.target`. */
const construct = (symbol: string) => b.fn({ export: symbol, args: ofArguments, ...onThis });
const member = (symbol: string) => b.fn({ export: symbol, ...onThis });

export const statsCall = call("Bun__Stats__call");
export const statsConstruct = construct("Bun__Stats__construct");
export const statsIsBlockDevice = member("Bun__Stats__isBlockDevice");
export const statsIsCharacterDevice = member("Bun__Stats__isCharacterDevice");
export const statsIsDirectory = member("Bun__Stats__isDirectory");
export const statsIsFifo = member("Bun__Stats__isFIFO");
export const statsIsFile = member("Bun__Stats__isFile");
export const statsIsSocket = member("Bun__Stats__isSocket");
export const statsIsSymbolicLink = member("Bun__Stats__isSymbolicLink");

export const bigIntStatsCall = call("Bun__BigIntStats__call");
export const bigIntStatsConstruct = construct("Bun__BigIntStats__construct");
export const bigIntStatsIsBlockDevice = member("Bun__BigIntStats__isBlockDevice");
export const bigIntStatsIsCharacterDevice = member("Bun__BigIntStats__isCharacterDevice");
export const bigIntStatsIsDirectory = member("Bun__BigIntStats__isDirectory");
export const bigIntStatsIsFifo = member("Bun__BigIntStats__isFIFO");
export const bigIntStatsIsFile = member("Bun__BigIntStats__isFile");
export const bigIntStatsIsSocket = member("Bun__BigIntStats__isSocket");
export const bigIntStatsIsSymbolicLink = member("Bun__BigIntStats__isSymbolicLink");
