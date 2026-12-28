const one = JSON.parse(process.env.DATA!);
one.port = Number(process.env.PORT);
one.hostname = "127.0.0.1";
one.socket = {
  data(socket: any) {
    socket.end("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\nsafe");
  },
};
(Bun.listen as any)(...[one]);
