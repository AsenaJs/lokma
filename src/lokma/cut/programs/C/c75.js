process.on("message", (message, socket) => {
  if (!socket) return;
  socket.end("from the child");
  socket.on("close", () => process.disconnect());
});
