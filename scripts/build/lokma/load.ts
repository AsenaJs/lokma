/**
 * What a release is recorded with: `<lokma> load.ts <phase>`. One phase is one process, `profile.ts` gives each its share
 * of the profile. It runs without network and without a database, in an empty folder of its own.
 */
import { createCipheriv, createDecipheriv, createHash, createHmac, randomBytes, randomUUID } from "node:crypto";
import { EventEmitter, once } from "node:events";
import { mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, statSync, writeFileSync } from "node:fs";
import { readFile, writeFile } from "node:fs/promises";
import http from "node:http";
import { tmpdir } from "node:os";
import { basename, extname, join, resolve } from "node:path";
import { Readable, Transform, Writable } from "node:stream";
import { pipeline } from "node:stream/promises";
import { format, inspect, promisify } from "node:util";
import { gunzip, gzip } from "node:zlib";
import { postgres } from "./postgres.ts";

async function together(count: number, width: number, one: (at: number) => Promise<unknown>) {
  let next = 0;
  await Promise.all(
    Array.from({ length: width }, async () => {
      while (next < count) await one(next++);
    }),
  );
}

function check(truth: unknown, what: string) {
  if (!truth) throw new Error(`the load is wrong: ${what}`);
}

class HttpException extends Error {
  constructor(
    readonly status: number,
    message: string,
  ) {
    super(message);
  }
}

interface Context {
  request: Bun.BunRequest;
  url: URL;
  state: Map<string, unknown>;
  headers: Headers;
}

type Handler = (context: Context) => Response | Promise<Response>;
type Middleware = (context: Context, next: () => Promise<Response>) => Promise<Response>;

const requestId: Middleware = async (context, next) => {
  const id = context.request.headers.get("x-request-id") ?? randomUUID();
  context.state.set("requestId", id);
  const response = await next();
  response.headers.set("x-request-id", id);
  return response;
};

const timing: Middleware = async (context, next) => {
  const before = performance.now();
  const response = await next();
  response.headers.set("server-timing", `app;dur=${(performance.now() - before).toFixed(2)}`);
  return response;
};

const guard: Middleware = async (context, next) => {
  const token = context.request.headers.get("authorization");
  if (token && !token.startsWith("Bearer ")) throw new HttpException(401, "bad token");
  return next();
};

function route(middlewares: Middleware[], handler: Handler) {
  return async (request: Bun.BunRequest) => {
    const context: Context = { request, url: new URL(request.url), state: new Map(), headers: new Headers() };
    const run = (at: number): Promise<Response> =>
      at === middlewares.length ? Promise.resolve(handler(context)) : middlewares[at]!(context, () => run(at + 1));
    try {
      return await run(0);
    } catch (error) {
      const status = error instanceof HttpException ? error.status : 500;
      return Response.json({ error: (error as Error).message, status }, { status });
    }
  };
}

type Rule = (value: any) => string | undefined;

const rules: Record<string, Rule> = {
  name: value => (typeof value === "string" && value.length > 1 ? undefined : "name is too short"),
  email: value => (/^[^@\s]+@[^@\s]+\.[a-z]+$/i.test(value) ? undefined : "email is not one"),
  age: value => (Number.isInteger(value) && value >= 18 ? undefined : "age is too small"),
  tags: value =>
    Array.isArray(value) && value.length > 0 && value.every(tag => typeof tag === "string") ? undefined : "no tags",
};

function validate(body: Record<string, unknown>) {
  const issues = Object.entries(rules).flatMap(([path, rule]) => {
    const message = rule(body?.[path]);
    return message ? [{ path: [path], message }] : [];
  });
  if (issues.length)
    throw new HttpException(400, issues.map(issue => `${issue.path.join(".")}: ${issue.message}`).join(", "));
  return body as { name: string; email: string; age: number; tags: string[] };
}

interface Line {
  sku: string;
  qty: number;
  priceCents: number;
}

function order(lines: Line[]) {
  const totals = lines.map(({ sku, qty, priceCents }) => ({ sku, qty, lineTotalCents: qty * priceCents }));
  const subtotalCents = totals.reduce((sum, line) => sum + line.lineTotalCents, 0);
  return { itemCount: totals.length, subtotalCents, taxCents: Math.round(subtotalCents * 0.08), lines: totals };
}

async function serve() {
  writeFileSync("index.html", "<!doctype html><title>load</title><p>hello</p>\n".repeat(20));
  writeFileSync("app.js", "export const value = 1;\n".repeat(2000));
  const database = postgres();
  const sql = new Bun.SQL({ url: `postgres://load@127.0.0.1:${database.port}/load`, max: 4 });
  const columns = "id, name, email, age, city";
  const chain = [requestId, timing, guard];
  const server: Bun.Server<undefined> = Bun.serve({
    hostname: "127.0.0.1",
    port: 0,
    routes: {
      "/": new Response("hello"),
      "/text": route([], () => new Response("Hello World")),
      "/json": route(chain, () => Response.json({ message: "Hello, World!", at: new Date().toISOString(), ok: true })),
      "/users/:id": route(chain, async ({ request }) => {
        const [user] =
          await sql`select id, name, email, age, city from users where id = ${Number(request.params.id)} limit 1`;
        if (!user) throw new HttpException(404, "no such user");
        return Response.json(user);
      }),
      "/users": route(chain, async ({ url }) => {
        const limit = Number(url.searchParams.get("limit") ?? 20);
        const offset = Number(url.searchParams.get("offset") ?? 0);
        const found = await sql
          .unsafe(`select ${columns} from users order by id limit $1 offset $2`, [limit, offset])
          .values();
        const items = found.map(([id, name, email, age, city]: any[]) => ({ id, name, email, age, city }));
        return Response.json({ count: items.length, items });
      }),
      "/search": route(chain, ({ url }) => {
        const query = Object.fromEntries(url.searchParams);
        return Response.json({
          query,
          tags: url.searchParams.getAll("tag"),
          path: url.pathname.split("/").filter(Boolean),
        });
      }),
      "/headers": route(chain, ({ request }) => {
        const seen = [...request.headers].map(([name, value]) => `${name}: ${value}`);
        request.cookies.set("visits", String(Number(request.cookies.get("visits") ?? 0) + 1), { httpOnly: true });
        return new Response(seen.join("\n"), {
          headers: {
            "content-type": "text/plain; charset=utf-8",
            "cache-control": "no-store",
            "x-count": String(seen.length),
          },
        });
      }),
      "/validate": {
        POST: route(chain, async ({ request }) => {
          const user = validate(await request.json());
          return Response.json({ ok: true, ...user, tagCount: user.tags.length }, { status: 201 });
        }),
      },
      "/order": {
        POST: route(chain, async ({ request }) => {
          const body = (await request.json()) as { customer: { id: number; name: string }; items: Line[] };
          return Response.json({ orderId: 1001, customer: body.customer, ...order(body.items) });
        }),
      },
      "/form": {
        POST: route(chain, async ({ request }) => {
          const form = await request.formData();
          return new Response(String(new URLSearchParams([...form] as [string, string][])));
        }),
      },
      "/text-body": { POST: route(chain, async ({ request }) => new Response((await request.text()).toUpperCase())) },
      "/bytes": { POST: route(chain, async ({ request }) => new Response(await request.arrayBuffer())) },
      "/file/:name": route(chain, async ({ request }) => {
        const name = basename(String(request.params.name));
        const file = Bun.file(name);
        if (!(await file.exists())) throw new HttpException(404, "not found");
        return new Response(file, { headers: { "x-extension": extname(name) } });
      }),
      "/stream": route(chain, () => {
        let at = 0;
        const body = new ReadableStream({
          pull(controller) {
            controller.enqueue(new TextEncoder().encode(`line ${at}\n`));
            if (++at === 8) controller.close();
          },
        });
        return new Response(body);
      }),
      "/boom": route(chain, () => {
        throw new TypeError("boom");
      }),
      "/socket": (request): Response | undefined =>
        server.upgrade(request) ? undefined : new Response("no", { status: 400 }),
    },
    fetch: () => new Response("Not Found", { status: 404 }),
    websocket: {
      open: socket => void socket.subscribe("room"),
      message(socket, data) {
        const event = JSON.parse(String(data));
        socket.send(JSON.stringify({ echo: event }));
      },
    },
  });
  const base = String(server.url).replace(/\/$/, "");
  const post = (body: unknown) => ({
    method: "POST",
    headers: { "content-type": "application/json", authorization: "Bearer load" },
    body: JSON.stringify(body),
  });
  const person = { name: "Ada Lovelace", email: "ada@example.com", age: 36, tags: ["math", "engineering"] };
  const items = [
    { sku: "SKU-1", qty: 2, priceCents: 1999 },
    { sku: "SKU-2", qty: 1, priceCents: 550 },
    { sku: "SKU-3", qty: 4, priceCents: 225 },
  ];
  const form = () => {
    const data = new FormData();
    data.set("name", "Ada");
    data.set("city", "London");
    return ["/form", { method: "POST", body: data }] as [string, RequestInit];
  };
  const requests: [number, (at: number) => [string, RequestInit?], number][] = [
    [6000, () => ["/"], 200],
    [6000, () => ["/text"], 200],
    [6000, () => ["/json"], 200],
    [6000, at => [`/users/${1 + (at % 5000)}`], 200],
    [3000, at => [`/users?limit=20&offset=${at % 100}`], 200],
    [5000, at => [`/search?q=lokma&page=${at % 9}&tag=a&tag=b%20c`], 200],
    [4000, () => ["/headers", { headers: { "x-client": "load", cookie: "visits=2; theme=dark" } }], 200],
    [5000, () => ["/validate", post(person)], 201],
    [1000, () => ["/validate", post({ ...person, email: "no", age: 3 })], 400],
    [5000, () => ["/order", post({ customer: { id: 77, name: "Ada" }, items })], 200],
    [1000, form, 200],
    [1000, () => ["/text-body", { method: "POST", body: "text ".repeat(200) }], 200],
    [1000, () => ["/bytes", { method: "POST", body: new Uint8Array(4096) }], 200],
    [3000, () => ["/file/index.html"], 200],
    [2000, () => ["/file/app.js"], 200],
    [500, () => ["/file/none"], 404],
    [1000, () => ["/stream"], 200],
    [500, () => ["/boom"], 500],
    [1000, () => ["/nowhere"], 404],
  ];
  for (const [count, make, status] of requests) {
    await together(count, 64, async at => {
      const [path, init] = make(at);
      const response = await fetch(base + path, init);
      await response.bytes();
      check(response.status === status, `${path} answered ${response.status}`);
    });
  }
  const socket = new WebSocket(base.replace("http", "ws") + "/socket");
  await new Promise<void>((done, failed) => {
    let left = 3000;
    socket.onerror = () => failed(new Error("the load is wrong: the WebSocket failed"));
    socket.onclose = () => failed(new Error("the load is wrong: the WebSocket closed too early"));
    socket.onmessage = () => (--left ? socket.send(JSON.stringify({ event: "ping", left })) : done());
    socket.onopen = () => socket.send(JSON.stringify({ event: "ping", left }));
  });
  socket.close();
  await sql.close();
  server.stop(true);
  database.stop(true);
}

async function node() {
  const server = http.createServer(async (request, response) => {
    const url = new URL(request.url!, "http://local");
    const chunks: Buffer[] = [];
    for await (const chunk of request) chunks.push(chunk);
    const body = Buffer.concat(chunks).toString();
    response.setHeader("content-type", "application/json");
    response.setHeader("x-method", request.method!);
    response.writeHead(url.pathname === "/none" ? 404 : 200);
    response.write(
      JSON.stringify({
        path: url.pathname,
        query: Object.fromEntries(url.searchParams),
        agent: request.headers["user-agent"],
      }),
    );
    response.end(body);
  });
  await once(server.listen(0, "127.0.0.1"), "listening");
  const port = (server.address() as { port: number }).port;
  await together(6000, 32, async at => {
    const response = await fetch(
      `http://127.0.0.1:${port}/item/${at}?n=${at}`,
      at % 3 ? undefined : { method: "POST", body: "payload" },
    );
    await response.text();
  });
  const agent = new http.Agent({ keepAlive: true, maxSockets: 16 });
  await together(
    3000,
    16,
    at =>
      new Promise((done, failed) => {
        http
          .get({ port, path: `/item/${at}`, agent }, response => {
            response.setEncoding("utf8");
            response.on("data", () => {});
            response.on("end", done);
          })
          .on("error", failed);
      }),
  );
  agent.destroy();
  server.close();

  mkdirSync("files", { recursive: true });
  for (let at = 0; at < 300; at++) {
    const path = join("files", `${at}.json`);
    writeFileSync(path, JSON.stringify({ at, list: Array.from({ length: 50 }, (_, i) => ({ i, name: `n${i}` })) }));
    check(JSON.parse(readFileSync(path, "utf8")).at === at, "a file");
    await writeFile(path, await readFile(path));
  }
  for (let round = 0; round < 100; round++) {
    for (const name of readdirSync("files")) statSync(resolve("files", name));
  }
  rmSync("files", { recursive: true });

  const emitter = new EventEmitter();
  let heard = 0;
  emitter.on("value", value => (heard += value));
  emitter.once("value", value => (heard += value));
  for (let at = 0; at < 2e5; at++) emitter.emit("value", 1);
  check(heard === 2e5 + 1, "events");

  for (let round = 0; round < 20; round++) {
    let size = 0;
    await pipeline(
      Readable.from(Array.from({ length: 500 }, (_, i) => Buffer.from(`row ${i},value\n`))),
      new Transform({
        transform(chunk, encoding, done) {
          done(null, Buffer.from(chunk.toString().toUpperCase()));
        },
      }),
      new Writable({
        write(chunk, encoding, done) {
          size += chunk.length;
          done();
        },
      }),
    );
    check(size > 0, "streams");
  }

  const data = Buffer.from("the quick brown fox jumps over the lazy dog ".repeat(400));
  for (let at = 0; at < 2000; at++) {
    createHash("sha256").update(data).digest("hex");
    createHmac("sha1", "key").update("message").digest("base64url");
    const key = randomBytes(32);
    const iv = randomBytes(12);
    const cipher = createCipheriv("aes-256-gcm", key, iv);
    const sealed = Buffer.concat([cipher.update("secret"), cipher.final()]);
    const decipher = createDecipheriv("aes-256-gcm", key, iv).setAuthTag(cipher.getAuthTag());
    check(Buffer.concat([decipher.update(sealed), decipher.final()]).toString() === "secret", "cipher");
  }
  const jwtKey = await crypto.subtle.importKey("raw", randomBytes(32), { name: "HMAC", hash: "SHA-256" }, false, [
    "sign",
    "verify",
  ]);
  for (let at = 0; at < 2000; at++) {
    const payload = new TextEncoder().encode(Buffer.from(JSON.stringify({ sub: at })).toString("base64url"));
    check(
      await crypto.subtle.verify("HMAC", jwtKey, await crypto.subtle.sign("HMAC", jwtKey, payload), payload),
      "hmac",
    );
  }
  for (let at = 0; at < 200; at++) {
    const packed = await promisify(gzip)(data);
    check((await promisify(gunzip)(packed)).length === data.length, "zlib");
  }
  for (let at = 0; at < 5000; at++) {
    format("%s %d %o", "a", at, { at });
    inspect({ at, map: new Map([[1, "a"]]), set: new Set([at]), nested: { list: [1, 2, 3], when: new Date(0) } });
    const text = Buffer.alloc(64);
    text.writeUInt32LE(at, 0);
    text.write("héllo wörld", 4);
    text.toString("base64");
    text.toString("hex");
  }
  for (let at = 0; at < 20; at++) {
    const child = Bun.spawn([process.execPath, "-e", "process.stdout.write('child')"], { stdout: "pipe" });
    check((await new Response(child.stdout).text()) === "child", "spawn");
  }
}

const fib = (n: number): number => (n < 2 ? n : fib(n - 1) + fib(n - 2));

class Counter {
  n = 0;
  add(value: number) {
    this.n += value;
    return this;
  }
}

class Heir extends Counter {
  #private = 1;
  twice(value: number) {
    return this.add(value).add(value * this.#private);
  }
}

function* numbers(count: number) {
  for (let at = 0; at < count; at++) yield at;
}

async function engine() {
  const kernels: (() => unknown)[] = [
    () => fib(24),
    () => {
      let s = 0;
      for (let i = 0; i < 3e5; i++) s = (s + i * 7) % 1000003;
      return s;
    },
    () => {
      let x = 0.5;
      let y = 0.25;
      for (let i = 0; i < 1e5; i++) {
        const t = x * x - y * y + 0.3;
        y = 2 * x * y - 0.1;
        x = t;
        if (x * x + y * y > 4) [x, y] = [0.5, 0.25];
      }
      return x;
    },
    () => {
      const p = { a: 1, b: 2, c: 3 };
      let s = 0;
      for (let i = 0; i < 1e5; i++) {
        s += p.a + p.b;
        p.c = i;
      }
      return s;
    },
    () => {
      const c = new Heir();
      for (let i = 0; i < 4e4; i++) c.twice(i & 3);
      return c.n;
    },
    () => Array.from({ length: 2e4 }, (_, id) => ({ id, name: "n", size: 3, next: null })).length,
    () => {
      let s = 0;
      for (let i = 0; i < 3e4; i++) {
        const f = (v: number) => v + i;
        s += f(1) - i;
      }
      return s;
    },
    () =>
      Array.from({ length: 2e4 }, (_, i) => i)
        .map(v => v * 2)
        .filter(v => v % 3 === 0)
        .reduce((x, y) => x + y, 0),
    () => {
      let s = 0;
      for (const v of numbers(3e4)) s += v;
      for (const [key, value] of Object.entries({ a: 1, b: 2, c: 3 })) s += key.length + value;
      return s;
    },
    () => {
      let s = 0;
      const o = { a: 1, b: { c: 2 }, d: [3, 4] };
      for (let i = 0; i < 2e4; i++) {
        const {
          a,
          b: { c },
          d: [e, f = 5],
        } = o;
        const p = { ...o, d: i };
        s += a + c + e! + f + p.a;
      }
      return s;
    },
    () => {
      let s = "";
      for (let i = 0; i < 3e4; i++) s += i & 1 ? "ab" : `c${i % 10}`;
      return (
        s.split("c").join("-").replace(/ab+/g, "x").toUpperCase().indexOf("X") +
        s.slice(5, 500).padStart(600).trim().length
      );
    },
    () => {
      let s = 0;
      const pattern = /(\d{4})-(\d\d)-(?<day>\d\d)/;
      for (let i = 0; i < 1e4; i++) {
        const found = pattern.exec(`date: 2026-12-${10 + (i % 20)} end`);
        s += Number(found!.groups!.day);
        if (/^[\w.+-]+@[\w-]+\.\w+$/.test("ada.lovelace@example.com")) s++;
      }
      return s;
    },
    () => {
      let seed = 1;
      const a = Array.from({ length: 2e4 }, () => (seed = (seed * 48271) % 2147483647));
      a.sort((x, y) => x - y);
      return (
        a.toSorted().length +
        a.findIndex(v => v > 1e9) +
        a
          .includes(5 as number)
          .valueOf()
          .toString().length
      );
    },
    () => {
      const map = new Map<string, number>();
      const set = new Set<number>();
      for (let i = 0; i < 2e4; i++) {
        map.set(`k${i % 500}`, (map.get(`k${i % 500}`) ?? 0) + 1);
        set.add(i % 100);
      }
      return map.size + set.size + [...map.keys()].length;
    },
    () => {
      let s = 0;
      const list = {
        items: Array.from({ length: 100 }, (_, id) => ({ id, name: `item ${id}`, price: id * 1.5, tags: ["a"] })),
      };
      for (let i = 0; i < 100; i++) s += JSON.parse(JSON.stringify(list)).items.length;
      return s;
    },
    () => {
      let s = 0;
      for (let i = 0; i < 2000; i++) {
        try {
          if (i & 1) throw new RangeError(`bad ${i}`);
          s++;
        } catch (error) {
          s += (error as Error).message.length + Number(!!(error as Error).stack);
        }
      }
      return s;
    },
    () => {
      const typed = new Float64Array(1000).fill(1.5);
      let s = 0;
      for (let r = 0; r < 100; r++) for (let i = 0; i < typed.length; i++) s += typed[i]!;
      return s;
    },
    () => {
      let s = 0;
      for (let i = 0; i < 1e5; i++) {
        switch (i % 5) {
          case 0:
            s += Math.floor(i / 3);
            break;
          case 1:
            s += Math.max(i, 2);
            break;
          default:
            s += new Date(i).getUTCFullYear() + parseInt("12", 10) + Number("3.5");
        }
      }
      return s;
    },
    async () => {
      let s = 0;
      const step = async (v: number) => v + 1;
      for (let i = 0; i < 2e4; i++) s += await step(i);
      await Promise.all(Array.from({ length: 2000 }, (_, i) => new Promise(done => queueMicrotask(() => done(i)))));
      await Promise.allSettled([Promise.reject(1), Promise.resolve(2)]);
      for (let i = 0; i < 200; i++) await new Promise(done => setImmediate(done));
      return s;
    },
  ];
  for (let round = 0; round < 8; round++) for (const kernel of kernels) await kernel();
}

const project: Record<string, string> = {
  "tsconfig.json": JSON.stringify({ compilerOptions: { experimentalDecorators: true, emitDecoratorMetadata: true } }),
  "package.json": JSON.stringify({ name: "small", type: "module" }),
  "data.json": JSON.stringify({ greeting: "hello", list: [1, 2, 3] }),
  "note.txt": "a note\n",
  "math.cjs": "module.exports.add = (a, b) => a + b;\n",
  "model.ts": `
export enum Color { Red, Green = "g" }
export interface Shape<T extends object = {}> { readonly name: string; area(): number; extra?: T }
export abstract class Base implements Shape { constructor(public readonly name: string) {} abstract area(): number; }
export class Square extends Base { #side; static count = 0; static { this.count = 1; }
  constructor(side: number) { super("square"); this.#side = side; }
  area() { return this.#side ** 2; } get side() { return this.#side; } }
export const describe = <T extends Base>(shape: T): string => \`\${shape.name}: \${shape.area()?.toFixed(1) ?? "none"}\`;
`,
  "container.ts": `
const registry = new Map<string, any>();
export function Service(name: string) { return (target: any) => { registry.set(name, new target()); }; }
export function Inject(name: string) {
  return (target: any, key: string) => { Object.defineProperty(target, key, { get: () => registry.get(name), configurable: true }); };
}
export const get = <T>(name: string) => registry.get(name) as T;
`,
  "main.ts": `
import data from "./data.json";
import note from "./note.txt";
import { add } from "./math.cjs";
import { Color, Square, describe } from "./model.ts";
import { Inject, Service, get } from "./container.ts";
import { join } from "node:path";
import { EventEmitter } from "node:events";

@Service("Greeter")
class Greeter { greet(name: string) { return data.greeting + " " + name; } }

@Service("App")
class App { @Inject("Greeter") greeter!: Greeter; run() { return this.greeter.greet("lokma"); } }

const lazy = await import("./model.ts");
const events = new EventEmitter();
events.on("done", value => console.log(value));
events.emit("done", [get<App>("App").run(), describe(new Square(3)), Color.Green, add(1, 2), note.trim(), join("a", "b"), lazy.Color.Red].join(" | "));
`,
};

async function tools() {
  for (const [name, text] of Object.entries(project)) writeFileSync(name, text);
  const run = async (...words: string[]) => {
    const child = Bun.spawn(words, { stdout: "pipe", stderr: "pipe" });
    const [out, errors, code] = await Promise.all([
      new Response(child.stdout).text(),
      new Response(child.stderr).text(),
      child.exited,
    ]);
    check(code === 0, `${words.slice(1).join(" ")}: ${errors}`);
    return out;
  };
  for (let round = 0; round < 3; round++) {
    await run(process.execPath, "build", "--compile", "main.ts", "--outfile", "app");
    check((await run(resolve("app"))).includes("hello lokma"), "the compiled program");
    await run(
      process.execPath,
      "build",
      "--compile",
      "--minify",
      "--bytecode",
      "--format=esm",
      "main.ts",
      "--outfile",
      "app",
    );
    check((await run(resolve("app"))).includes("hello lokma"), "the compiled program with bytecode");
    await run(
      process.execPath,
      "build",
      "--minify",
      "--sourcemap=linked",
      "--target=bun",
      "main.ts",
      "--outdir",
      "out",
    );
    await run(process.execPath, "out/main.js");
    for (let again = 0; again < 5; again++) await run(process.execPath, "main.ts");
    const transpiler = new Bun.Transpiler({ loader: "ts" });
    for (let at = 0; at < 200; at++) {
      transpiler.transformSync(project["main.ts"]!);
      transpiler.scan(project["model.ts"]!);
    }
  }
}

const phases: Record<string, () => Promise<void>> = { serve, node, engine, tools };
const phase = phases[process.argv[2] ?? ""];
if (!phase) throw new Error(`usage: load.ts ${Object.keys(phases).join("|")}`);
const folder = mkdtempSync(join(tmpdir(), "lokma-load-"));
const before = process.cwd();
process.chdir(folder);
try {
  await phase();
} finally {
  process.chdir(before);
  rmSync(folder, { recursive: true, force: true });
}
process.exit(0);
