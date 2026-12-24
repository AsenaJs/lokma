import * as util from "node:util";
const decoder = new (util as any)[atob("VGV4dERlY29kZXI=")](atob("c2hpZnRfamlz"));
console.log(decoder.decode(new Uint8Array([0x82, 0xa0])));
