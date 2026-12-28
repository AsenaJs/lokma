const algorithm = { name: "ECDSA", namedCurve: "P-256" };
const pair = await crypto.subtle.generateKey(algorithm, true, ["sign", "verify"]);
const bytes = await crypto.subtle.exportKey("pkcs8", pair.privateKey);
const key = await crypto.subtle.importKey("pkcs8", bytes, algorithm, false, ["sign"]);
console.log(key.type);
