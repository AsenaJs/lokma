import http2 from "node:http2";
import { certificate, withServer } from "./lib.ts";

const { cert, key } = certificate();
await withServer({ ONE: cert, TWO: key }, port => {
  const { promise, resolve } = Promise.withResolvers<void>();
  const session = http2.connect(`https://localhost:${port}`, { rejectUnauthorized: false });
  session.on("error", (error: any) => (console.log(error.code), resolve()));
  const stream = session.request({ ":path": "/", ":method": "POST" });
  stream.setEncoding("utf8");
  stream.on("response", headers => console.log(headers[":status"]));
  stream.on("data", text => console.log(text));
  stream.on("error", (error: any) => (console.log(error.code), resolve()));
  stream.on("end", () => (session.close(), resolve()));
  stream.end("body");
  setTimeout(resolve, 3000);
  return promise;
});
