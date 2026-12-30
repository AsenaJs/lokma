import { certificate, withServer } from "./lib.ts";

export async function ask(scheme: "http" | "https") {
  const { cert, key } = certificate();
  const tls = { rejectUnauthorized: false };
  await withServer({ ONE: cert, TWO: key }, async port => {
    const at = `${scheme}://localhost:${port}`;
    const get = (path: string, options = {}) => fetch(at + path, { tls, ...options } as any);
    for (const path of ["/", "/fixed", "/file", "/stream", "/empty", "/away", "/none"]) {
      const response = await get(path, { redirect: "manual" });
      console.log(path, response.status, (await response.text()).length, response.headers.get("x-one"));
    }
    const part = await get("/file", { headers: { range: "bytes=1-3" } });
    console.log("range", part.status, (await part.text()).length);
    console.log("head", (await get("/fixed", { method: "HEAD" })).headers.get("content-length"));
    console.log("small", await (await get("/echo", { method: "POST", body: "abc" })).text());
    console.log("large", (await (await get("/echo", { method: "POST", body: new Uint8Array(3_000_000) })).text()).length);
    const stop = new AbortController();
    const slow = await get("/slow", { signal: stop.signal });
    const reader = slow.body!.getReader();
    await reader.read();
    stop.abort();
    console.log("abort", await reader.read().then(() => "read", error => error.name));
    await new Promise<void>(done => {
      const socket = new WebSocket(at.replace("http", "ws") + "/ws", { tls } as any);
      socket.onopen = () => socket.send("ping");
      socket.onmessage = event => (console.log("ws", event.data), socket.terminate(), done());
      socket.onerror = () => console.log("ws error");
      socket.onclose = () => done();
    });
    console.log("after", (await get("/")).status);
  });
}
