class Listeners {
  message = (told, server) => {
    server.on("connection", socket => socket.end("from the child"));
    process.send({ serves: true });
  };
}
for (const [name, listener] of Object.entries(new Listeners())) process.on(name, listener);
