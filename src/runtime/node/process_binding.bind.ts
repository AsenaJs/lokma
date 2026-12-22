import * as b from "../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::node::process_binding" });

const native = { returns: b.any, capability: "js", throws: true } as const;

export const uvErrname = b.fn({ export: "Bun__ProcessBindingUv__errname", args: { code: b.any }, ...native });
export const uvGetErrorMap = b.fn({ export: "Bun__ProcessBindingUv__getErrorMap", ...native });

const stub = (symbol: string) => b.fn({ export: symbol, passCallee: true, feature: "ProcessBinding", ...native });

export const bufferStub = stub("Bun__ProcessBindingBuffer__stub");
export const fsStub = stub("Bun__ProcessBindingFs__stub");
