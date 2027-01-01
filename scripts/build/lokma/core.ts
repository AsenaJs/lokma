/**
 * Which core the engine has: `today`, the one of quickjs-ng with our repairs, or `jsc`, the port of JavaScriptCore's in `src/quickjs/jsc`.
 * Parser, operators, image and library are the same files for both.
 */
export type Core = "today" | "jsc";

/** What a build has without `--core=`. */
export const defaultCore: Core = "today";

/** The folder of a build with the other core has its own name: the objects of two cores do not mix. */
export function folderSuffixOf(core: Core): string {
  return core === defaultCore ? "" : `-core-${core}`;
}

export function isCore(name: string): name is Core {
  return name === "today" || name === "jsc";
}
