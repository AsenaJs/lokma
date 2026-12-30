import { connect, createServer } from "node:net";
const server = createServer({ allowHalfOpen: true, pauseOnConnect: true }, socket => {
  socket.setNoDelay(true).setKeepAlive(true, 1000).setTimeout(5000).resume();
  socket.on("error", () => {});
  let size = 0;
  socket.on("data", data => {
    size += data.length;
    socket.pause();
    setTimeout(() => socket.resume(), 1);
  });
  socket.on("end", () => {
    socket.cork();
    socket.write("got ");
    socket.write(String(size));
    socket.uncork();
    socket.end();
  });
});
server.listen(0, "127.0.0.1", async () => {
  const { port } = server.address() as any;
  for (const text of ["small", "l".repeat(2_000_000)]) {
    await new Promise<void>(done => {
      const socket: any = connect({ port, host: "127.0.0.1", noDelay: true, keepAlive: true });
      let answer = "";
      socket.on("connect", () => console.log(socket.encrypted, socket.getPeerCertificate, socket.remoteFamily, socket.ref() === socket, socket.unref() === socket));
      socket.ref();
      socket.on("data", (data: any) => (answer += data));
      socket.on("close", (failed: boolean) => (console.log(answer, failed, socket.bytesWritten), done()));
      socket.end(text);
    });
  }
  const short = connect(port, "127.0.0.1", () => short.setTimeout(20));
  short.on("timeout", () => (console.log("timeout"), short.destroy()));
  short.on("close", () => {
    const reset = connect(port, "127.0.0.1", () => reset.resetAndDestroy());
    reset.on("close", () => (server.close(() => console.log("closed")), setTimeout(() => process.exit(0), 100)));
  });
});
