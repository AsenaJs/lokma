const { SAFE_PORT, CERT } = process.env as Record<string, string>;
const socket = new WebSocket(`wss://localhost:${SAFE_PORT}/ws`, { tls: { ca: CERT } } as any);
socket.onmessage = event => {
  console.log(event.data);
  if (event.data === "welcome") return void socket.send("back".repeat(20000));
  socket.close(1000);
};
socket.onclose = event => (console.log(event.code), process.exit(0));
