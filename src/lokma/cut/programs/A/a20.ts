import { connect } from "node:tls";
const socket = connect({ port: Number(process.env.SAFE_PORT), host: "localhost" }, () => {
  console.log(socket.encrypted);
  socket.end();
});
