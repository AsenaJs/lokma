const socket = await Bun.udpSocket({
  socket: {
    data(socket, data) {
      console.log(String(data));
      socket.close();
    },
  },
});
socket.send("datagram", socket.port, "127.0.0.1");
