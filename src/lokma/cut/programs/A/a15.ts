const { WebSocket: Socket } = globalThis;
const socket = new Socket(process.env.WS_AT!);
socket.onmessage = event => {
  console.log(event.data);
  socket.close();
};
