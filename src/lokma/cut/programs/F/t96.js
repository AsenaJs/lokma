const hear = (...all) => process.on(...all);
hear("message", (told, server) => {
  server.on("connection", socket => socket.end("from the child"));
  process.send({ serves: true });
});
