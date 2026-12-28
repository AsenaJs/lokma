const one = JSON.parse(process.env.MORE!);
one.socket = {
  open(socket: any) {
    socket.write("GET /it HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n");
  },
  data(socket: any, bytes: any) {
    console.log(String(bytes).split("\r\n")[0]);
    socket.end();
  },
  error(_: any, error: any) {
    console.log(error.name, error.message);
  },
};
(Bun.connect as any)(...[one]);
