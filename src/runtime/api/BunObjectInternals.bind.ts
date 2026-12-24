import * as b from "../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::api::bun_object" });

/** Called by the entry point the bundler generates for a macro. */
export const registerMacro = b.fn({
  removable: "Macros",
  args: { id: b.f64, callback: b.any },
  capability: "heap",
  throws: true,
});
