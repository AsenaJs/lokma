const read = (name: string) => JSON.parse(process.env[name]!);
const show = async (name: string, start: () => unknown) => {
  try {
    await start();
    console.log(name, "done");
  } catch (error: any) {
    console.log(name, error.code, error.message);
  }
};
const socket = { data() {}, open: (it: any) => void it.end(), error() {}, connectError() {} };
await show(process.env.WAY!, () => (process.env.WAY === "listen" ? Bun.listen({ ...read("DATA"), port: 0, hostname: "127.0.0.1", socket }).stop(true) : Bun.connect({ ...read("DATA"), port: Number(process.env.ECHO_PORT), hostname: "127.0.0.1", socket })));
process.exit(0);
