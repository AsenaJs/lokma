import * as b from "../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::diagnostics_channel" });

/** Hands native code the function to publish through under `name`. Anything but an object takes it back. */
export const setHook = b.fn({ args: { name: b.string.utf8, hook: b.any }, capability: "heap" });
