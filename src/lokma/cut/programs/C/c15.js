const socket = new WebSocket("ws://127.0.0.1:1");
socket.onerror = async () => {
  throw new Error("in the handler");
};
