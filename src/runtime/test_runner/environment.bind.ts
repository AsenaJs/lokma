import * as b from "../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::test_runner::environment", removable: "Test" });

export const isInPreload = b.fn({ returns: b.bool });
