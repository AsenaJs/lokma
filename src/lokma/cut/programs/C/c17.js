process.on("message", (message, server) => {
  server.on("connection", socket => socket.end("from the child"));
  process.send({ serves: true });
});
