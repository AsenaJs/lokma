await Bun.connect({
  hostname: "127.0.0.1",
  port: Number(process.env.ECHO_PORT),
  socket: {
    open: socket => void socket.write("echo"),
    data(socket, data) {
      console.log(String(data));
      socket.end();
    },
  },
});
