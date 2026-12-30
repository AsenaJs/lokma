const socket = new WebSocket(process.env.SAFE_AT!.replace("https", "wss") + "/ws"); socket.onmessage = event => (console.log(event.data), process.exit(0)); socket.onerror = () => console.log("no");
