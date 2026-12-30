const listeners = {
  message(told, server) {
    server.on("connection", socket => socket.end("from the child"));
    process.send({ serves: true });
  },
  exit() {},
};
for (const name in listeners) process.on(name, listeners[name]);
