/** In which order the promises of the streams settle and the callbacks of a program run. The stock bun gives the expected lines. */
"use strict";

globalThis.print ??= console.log;
(async () => {
  const log = [];
  const note = (name, p) =>
    p.then(
      v => log.push(`${name} ok ${JSON.stringify(v)}`),
      e => log.push(`${name} no ${e}`),
    );
  const flush = async title => {
    for (let i = 0; i < 40; i++) {
      log.push(".");
      await null;
    }
    print(`${title}: ${log.join(" ").replace(/(\. ?)+$/, "")}`);
    log.length = 0;
  };
  {
    const s = new ReadableStream({
      pull(c) {
        c.enqueue(1);
      },
      cancel: () => Promise.resolve(3),
    });
    note("cancel", s.cancel());
    await flush("cancel promise");
  }
  {
    const s = new ReadableStream({
      start: () => Promise.resolve(),
      pull(c) {
        log.push("pull");
        c.enqueue(1);
      },
    });
    note("read", s.getReader().read());
    await flush("start promise");
  }
  {
    const s = new ReadableStream({
      start: () => ({
        then(f) {
          log.push("then");
          f();
        },
      }),
      pull(c) {
        log.push("pull");
        c.close();
      },
    });
    const r = s.getReader();
    note("closed", r.closed);
    note("read", r.read());
    await flush("start thenable");
  }
  {
    const [a, b] = new ReadableStream({
      start(c) {
        c.enqueue(1);
        c.enqueue(2);
        c.close();
      },
    }).tee();
    const ra = a.getReader(),
      rb = b.getReader();
    note("a", ra.read());
    note("a2", ra.read());
    note("a3", ra.read());
    note("b", rb.read());
    note("ac", ra.closed);
    note("bc", rb.closed);
    await flush("tee");
  }
  {
    const [a, b] = new ReadableStream({
      start(c) {
        c.enqueue(1);
      },
      cancel(r) {
        log.push(`src ${r}`);
        return Promise.reject("bad");
      },
    }).tee();
    note("a", a.cancel("x"));
    note("b", b.cancel("y"));
    await flush("tee cancel");
  }
  {
    const [a, b] = new ReadableStream({
      type: "bytes",
      start(c) {
        c.enqueue(new Uint8Array([1, 2]));
      },
      pull(c) {
        log.push("pull");
        c.close();
        c.byobRequest?.respond(0);
      },
    }).tee();
    const ra = a.getReader({ mode: "byob" }),
      rb = b.getReader();
    note(
      "a",
      ra.read(new Uint8Array(4)).then(r => [...r.value]),
    );
    note(
      "b",
      rb.read().then(r => [...r.value]),
    );
    note(
      "a2",
      ra.read(new Uint8Array(4)).then(r => [r.done, r.value?.length]),
    );
    note("b2", rb.read());
    await flush("byte tee");
  }
  {
    const t = new TransformStream({
      transform(x, c) {
        log.push(`t${x}`);
        c.enqueue(x * 2);
      },
      flush() {
        log.push("flush");
      },
    });
    const w = t.writable.getWriter(),
      r = t.readable.getReader();
    note("w1", w.write(1));
    note("w2", w.write(2));
    note("close", w.close());
    note("r1", r.read());
    note("r2", r.read());
    note("r3", r.read());
    note("wc", w.closed);
    note("ready", w.ready);
    await flush("transform");
  }
  {
    const t = new TransformStream({
      cancel(r) {
        log.push(`cancel ${r}`);
      },
    });
    const w = t.writable.getWriter();
    note("w", w.write(1));
    note("closed", w.closed);
    note("c", t.readable.cancel("why"));
    await flush("transform cancel");
  }
  {
    const t = new TransformStream({
      transform() {
        throw "boom";
      },
    });
    const w = t.writable.getWriter();
    const r = t.readable.getReader();
    note("w", w.write(1));
    note("r", r.read());
    note("closed", w.closed);
    note("rc", r.closed);
    await flush("transform error");
  }
  {
    const t = new TransformStream({});
    const w = t.writable.getWriter();
    note("abort", w.abort("a"));
    note("closed", w.closed);
    note("rc", t.readable.getReader().closed);
    await flush("transform abort");
  }
  {
    const w = new WritableStream({
      write(x) {
        log.push(`w${x}`);
        return Promise.resolve();
      },
      close() {
        log.push("close");
      },
    }).getWriter();
    note("1", w.write(1));
    note("2", w.write(2));
    note("c", w.close());
    note("closed", w.closed);
    note("ready", w.ready);
    await flush("write");
  }
  {
    let c;
    const w = new WritableStream({
      start(it) {
        c = it;
      },
      write() {
        return new Promise(() => {});
      },
      abort(r) {
        log.push(`abort ${r}`);
      },
    }).getWriter();
    await null;
    note("1", w.write(1));
    c.signal.onabort = () => log.push(`signal ${c.signal.reason}`);
    note("a", w.abort("r"));
    note("a2", w.abort("r2"));
    note("closed", w.closed);
    await flush("abort in flight");
  }
  {
    const w = new WritableStream({
      write() {
        throw "bad";
      },
    }).getWriter();
    note("1", w.write(1));
    note("2", w.write(2));
    note("ready", w.ready);
    note("closed", w.closed);
    await flush("write throws");
  }
  for (const o of [{}, { preventClose: true }]) {
    const s = new ReadableStream({
      start(c) {
        c.enqueue(1);
        c.enqueue(2);
        c.close();
      },
    });
    const w = new WritableStream(
      {
        write(x) {
          log.push(`w${x}`);
        },
        close() {
          log.push("close");
        },
      },
      { highWaterMark: 5 },
    );
    note("pipe", s.pipeTo(w, o));
    await flush(`pipe ${JSON.stringify(o)}`);
  }
  {
    const ac = new AbortController();
    const s = new ReadableStream({
      pull(c) {
        c.enqueue(1);
      },
      cancel(r) {
        log.push(`cancel ${r}`);
        return Promise.reject("c");
      },
    });
    const w = new WritableStream({
      write() {},
      abort(r) {
        log.push(`abort ${r}`);
        return Promise.reject("a");
      },
    });
    note("pipe", s.pipeTo(w, { signal: ac.signal }));
    await null;
    ac.abort("stop");
    await flush("pipe abort");
  }
  {
    const s = new ReadableStream({
      pull(c) {
        c.error("src");
      },
    });
    const w = new WritableStream({
      abort(r) {
        log.push(`abort ${r}`);
      },
    });
    note("pipe", s.pipeTo(w));
    await flush("pipe source error");
  }
  {
    const s = new ReadableStream({
      pull(c) {
        c.enqueue(1);
      },
      cancel(r) {
        log.push(`cancel ${r}`);
      },
    });
    const w = new WritableStream({
      write() {
        throw "dst";
      },
    });
    note("pipe", s.pipeTo(w));
    await flush("pipe destination error");
  }
  {
    const s = new ReadableStream({
      start(c) {
        c.enqueue(1);
        c.enqueue(2);
        c.close();
      },
    });
    const it = s.values();
    note("1", it.next());
    note("2", it.next());
    note("3", it.next());
    note("4", it.next());
    note("r", it.return("z"));
    await flush("iterator");
  }
  {
    const it = new ReadableStream({
      pull(c) {
        c.enqueue(1);
      },
      cancel() {
        log.push("cancel");
        return Promise.reject("no");
      },
    }).values();
    note("1", it.next());
    note("r", it.return("z"));
    note("2", it.next());
    await flush("iterator return");
  }
  {
    const r = new ReadableStream({
      type: "bytes",
      autoAllocateChunkSize: 4,
      pull(c) {
        const v = c.byobRequest.view;
        v[0] = 9;
        c.byobRequest.respond(1);
      },
    }).getReader();
    note(
      "1",
      r.read().then(x => [x.value.length, x.value[0], x.value.buffer.byteLength]),
    );
    r.closed.catch(e => log.push(String(e.message)));
    await null;
    r.releaseLock();
    await flush("byte auto");
  }
  {
    let c;
    const r = new ReadableStream({
      type: "bytes",
      start(it) {
        c = it;
      },
    }).getReader({ mode: "byob" });
    note(
      "1",
      r.read(new Uint16Array(4), { min: 2 }).then(x => [x.done, x.value.length]),
    );
    await null;
    c.enqueue(new Uint8Array(3));
    note(
      "2",
      r.read(new Uint8Array(2)).then(x => x.value.length),
    );
    c.enqueue(new Uint8Array(4));
    await flush("byob min");
  }
})();
