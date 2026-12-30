const tell = (...all) => process.send(...all);
const [name] = [["mes", "sage"].join("")];
process.on(name, (told, server) => {
  server.on("connection", socket => socket.end("from the child"));
  tell({ serves: true });
});
