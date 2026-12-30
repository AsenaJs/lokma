import tls from "node:tls";
for (const options of [{ pfx: Buffer.from("no pfx"), passphrase: "x" }, { cert: "x", key: "y" }, { ca: "x" }, { ciphers: "none" }, { minVersion: "TLSv9" }] as any[]) {
  try {
    console.log(Object.keys(options)[0], typeof tls.createSecureContext(options));
  } catch (error: any) {
    console.log(Object.keys(options)[0], error.code, error.message);
  }
}
