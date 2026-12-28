const util = require("util");
console.log(new util["TextDecoder"]("windows-1254").decode(new Uint8Array([0xdd, 0x41])));
