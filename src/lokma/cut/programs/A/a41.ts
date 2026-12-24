const text = Buffer.from("abc".repeat(1000));
console.log(Bun.gunzipSync(Bun.gzipSync(text)).length, Bun.inflateSync(Bun.deflateSync(text)).length);
