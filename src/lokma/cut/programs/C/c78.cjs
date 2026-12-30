const load = module.createRequire?.(__filename) ?? require("module").createRequire(__filename);
console.log(typeof load("tls").connect);
