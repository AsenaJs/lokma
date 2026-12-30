import { createServer, connect } from "node:net";
const server = createServer(socket => {
  socket.on("error", () => {});
  socket.once("data", data => {
    const path = String(data).split(" ")[1];
    if (path === "/cut") return socket.end("HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\nhalf");
    if (path === "/chunks") return socket.end("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n");
    if (path === "/none") return socket.destroy();
    if (path === "/odd") return socket.end("not http\r\n\r\n");
    socket.end("HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nContent-Length: 3\r\n\r\nabc");
  });
});
await new Promise(resolve => server.listen(0, "127.0.0.1", resolve));
const { port } = server.address();
for (const path of ["cut", "chunks", "none", "odd", "packed"]) {
  try {
    const answer = await fetch(`http://127.0.0.1:${port}/${path}`, { keepalive: false });
    console.log(path, answer.status, await answer.text());
  } catch (error) {
    console.log(path, error.name, error.code);
  }
}
server.close();
await fetch(`http://127.0.0.1:${port}/`).catch(error => console.log("closed", error.name, error.code));
connect(port, "127.0.0.1").on("error", error => console.log("socket", error.code));
const stop = AbortSignal.abort();
await fetch(`http://127.0.0.1:${port}/`, { signal: stop }).catch(error => console.log("stopped", error.name));
