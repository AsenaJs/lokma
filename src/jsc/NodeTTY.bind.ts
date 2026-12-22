import * as b from "../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::node_tty" });

export const isatty = b.fn({ args: { fd: b.i32.wrap.ifPassed }, returns: b.bool, export: "jsFunctionTty_isatty" });
