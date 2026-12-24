import { run } from "./lib.ts";

const echo = Bun.listen({ hostname: "127.0.0.1", port: 0, socket: { data() {} } });
await run({ WAY: "connect", ECHO_PORT: String(echo.port), DATA: JSON.stringify({ ["t" + "ls"]: true }) });
