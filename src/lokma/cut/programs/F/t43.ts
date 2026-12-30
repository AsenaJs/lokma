const socket = new WebSocket(process.env.WS_AT!);
socket.binaryType = "blob";
socket.onopen = () => socket.send(new Uint8Array([1, 2, 3]));
socket.onmessage = async event => {
  if (typeof event.data === "string") return;
  for await (const part of event.data.stream()) console.log(part.length);
  process.exit(0);
};
