const algorithm = { name: "HMAC", hash: "SHA-256" };
console.log(await crypto.subtle.generateKey(algorithm, true, ["sign"]));
