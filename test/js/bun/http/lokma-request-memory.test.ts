import { expect, test } from "bun:test";
import { bunEnv, bunExe } from "harness";

test("the memory of a request is external until it is answered, aborted or upgraded", async () => {
  await using proc = Bun.spawn({
    cmd: [
      bunExe(),
      "-e",
      `
        const waiting = [];
        let opened = 0;
        const server = Bun.serve({
          port: 0,
          fetch(request, server) {
            const path = new URL(request.url).pathname;
            if (path === "/upgrade" && server.upgrade(request)) return;
            if (path !== "/wait") return new Response("ok");
            opened++;
            return new Promise(resolve => waiting.push(() => resolve(new Response("late"))));
          },
          websocket: { message() {} },
        });
        const external = () => process.memoryUsage().external;
        const until = async condition => { while (!condition()) await Bun.sleep(1); };
        const ask = (path, init) => fetch(server.url + path, init).then(response => response.text());
        const many = async (rounds, one) => { for (let i = 0; i < rounds; i++) await Promise.all(Array.from({ length: 50 }, one)); };
        const socket = () => new Promise((resolve, reject) => {
          const ws = new WebSocket(server.url.href.replace("http", "ws") + "upgrade");
          ws.onopen = () => ws.close();
          ws.onclose = resolve;
          ws.onerror = reject;
        });
        const quiet = async () => { await until(() => server.pendingRequests === 0 && server.pendingWebSockets === 0); Bun.gc(true); await Bun.sleep(1); Bun.gc(true); };

        await many(2, () => ask(""));
        await quiet();
        const grown = {};

        let before = external();
        await many(60, () => ask(""));
        grown.answered = external() - before;

        await quiet();
        before = external();
        const held = Array.from({ length: 100 }, () => ask("wait"));
        await until(() => opened === 100);
        grown.open = external() - before;
        Bun.gc(true);
        grown.openAfterACollection = external() - before;
        waiting.splice(0).forEach(answer => answer());
        await Promise.all(held);

        await quiet();
        before = external();
        for (let i = 0; i < 20; i++) {
          const stop = new AbortController(), from = opened;
          const broken = Array.from({ length: 50 }, () => ask("wait", { signal: stop.signal }).catch(() => {}));
          await until(() => opened === from + 50);
          stop.abort();
          await Promise.all(broken);
          await until(() => server.pendingRequests === 0);
          waiting.length = 0;
        }
        grown.aborted = external() - before;

        await quiet();
        before = external();
        await many(10, socket);
        await until(() => server.pendingWebSockets === 0);
        grown.upgraded = external() - before;

        console.log(JSON.stringify(grown));
        server.stop(true);
      `,
    ],
    env: { ...bunEnv, BUN_GC_TIMER_DISABLE: "1" },
    stderr: "pipe",
  });
  const [stdout, stderr, exitCode] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  expect(stderr).toBe("");
  const grown = JSON.parse(stdout);
  expect(grown.answered).toBeLessThan(400_000);
  expect(grown.open).toBeGreaterThan(20_000);
  expect(grown.openAfterACollection).toBeGreaterThan(20_000);
  expect(grown.aborted).toBeLessThan(150_000);
  expect(grown.upgraded).toBeLessThan(150_000);
  expect(exitCode).toBe(0);
});
