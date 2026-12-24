const { ECHO_PORT, DATA } = process.env as Record<string, string>;
await Bun.connect({
  port: Number(ECHO_PORT), hostname: "127.0.0.1",
  socket: {
    data() {},
    open(socket: any) {
      try {
        const pair = socket.upgradeTLS({ data: undefined, socket: { data() {}, error() {} }, ...JSON.parse(DATA!) });
        console.log(pair.length);
      } catch (error: any) {
        console.log(error.code, error.message);
      }
      process.exit(0);
    },
  },
});
