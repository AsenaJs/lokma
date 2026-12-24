import Socket from "ws";
const socket = new Socket(process.env.WS_AT!);
socket.on("message", data => {
  console.log(String(data));
  socket.close();
});
