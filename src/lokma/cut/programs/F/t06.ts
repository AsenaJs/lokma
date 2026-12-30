const { ONE: cert, TWO: key } = process.env as Record<string, string>;
const log = (...values: unknown[]) => console.log(...values);
const options = { cert, key };
const safe = Bun.listen({
  hostname: "127.0.0.1", port: 0, tls: options,
  socket: { open() {}, handshake: (socket, ok) => void socket.write("hello " + ok), data: (socket, data) => void socket.end(data) },
});
await new Promise<void>(async done => {
  let text = "";
  await Bun.connect({
    hostname: "127.0.0.1", port: safe.port, tls: { ca: cert, serverName: "localhost" },
    socket: {
      open() {},
      handshake(socket: any, ok, error) {
        log(ok, error, socket.authorized, socket.getPeerCertificate().subject.CN, socket.getCipher().name, socket.getTLSVersion(), socket.getServername(), socket.alpnProtocol);
        socket.write("z".repeat(100000));
        socket.flush();
      },
      data: (_, data) => void (text += data),
      close: () => (log(text.length > 10), done()),
    },
  });
});
const plain = Bun.listen({
  hostname: "127.0.0.1", port: 0,
  socket: {
    open() {},
    data(socket, data) {
      if (String(data) === "start") {
        socket.write("go");
        socket.upgradeTLS({ data: undefined, tls: options, socket: { data: (raw: any, data: any) => void raw.end("safe " + data) } } as any);
      }
    },
  },
});
await new Promise<void>(async done => {
  await Bun.connect({
    hostname: "127.0.0.1", port: plain.port,
    socket: {
      open: socket => void socket.write("start"),
      data(socket, data) {
        if (String(data) !== "go") return;
        const [, secure] = socket.upgradeTLS({ data: undefined, tls: { rejectUnauthorized: false }, socket: { handshake: (it: any) => void it.write("x"), data: (_: any, data: any) => log(String(data)), close: () => done() } } as any) as any;
        secure.ref();
      },
    },
  });
});
process.exit(0);
