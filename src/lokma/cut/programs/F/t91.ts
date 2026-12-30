const start = (...all: any[]) => (Bun.serve as any)(...all);
const server = start({ port: 0, fetch: () => new Response("served") });
const text = await new Promise<string>((resolve, reject) => {
  let got = "";
  Bun.connect({
    hostname: "127.0.0.1",
    port: server.port,
    socket: {
      open: socket => void socket.write("GET / HTTP/1.1\r\nHost: a\r\nConnection: close\r\n\r\n"),
      data: (_, data) => void (got += String(data)),
      close: () => resolve(got),
      error: (_, error) => reject(error),
    },
  });
});
console.log(text.split("\r\n")[0], text.endsWith("served"));
await server.stop(true);
