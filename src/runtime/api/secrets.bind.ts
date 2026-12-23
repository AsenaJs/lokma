import * as b from "../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::api::secrets" });

const operation = (length: number) =>
  ({ args: { values: b.any.variadic }, returns: b.any, capability: "js", throws: true, length }) as const;

export const secrets = b.namespace(
  {
    get: operation(1),
    set: operation(2),
    delete: operation(1),
  },
  { readOnly: true },
);
