/**
 * How codec streams go through a chunk in steps, with a coder that changes nothing (`tests/streams/native.h`): it gives
 * out no more than the highWaterMark at a time and fails at a byte 0xff.
 */
"use strict";

(async () => {
  let checks = 0;
  const check = (isGood, name) => {
    checks++;
    if (!isGood) print(`FAIL ${name}`);
  };
  const same = (actual, expected, name) => {
    const [left, right] = [JSON.stringify(actual), JSON.stringify(expected)];
    check(left === right, `${name}: ${left} is not ${right}`);
  };
  const outcome = async promise => {
    try {
      return await promise;
    } catch (error) {
      return `failed ${error?.message ?? error}`;
    }
  };
  const turn = () => new Promise(resolve => setTimeout(resolve));
  const nothing = {};
  const now = async promise => {
    const first = await Promise.race([outcome(promise), turn().then(() => nothing)]);
    return first === nothing ? "pending" : first;
  };
  const bytes = (...values) => new Uint8Array(values);
  const text = chunk => (chunk instanceof Uint8Array ? chunk.join("") : chunk);
  const gzip = (highWaterMark = 2) => new CompressionStream("gzip", { highWaterMark });
  /** The finalizers of objects that are gone run when a native call returns, so the second answer counts. */
  const coderCount = () => (rust.coderCount(), rust.coderCount());
  const read = async reader => {
    const { value, done } = await reader.read();
    return done ? "done" : text(value);
  };

  {
    const stream = gzip();
    const reader = stream.readable.getReader();
    const writer = stream.writable.getWriter();
    const written = writer.write(bytes(1, 2, 3, 4, 5));
    same(await now(written), "pending", "a chunk that needs many steps keeps the write");
    same([await read(reader), await read(reader)], ["12", "34"], "each step gives what fits");
    same(await read(reader), "5", "the last step");
    same(await now(written), undefined, "then the write ends");
    const closed = writer.close();
    same([await read(reader), await now(closed)], ["done", undefined], "the end");
    same(coderCount(), 0, "the coder is released at once");
  }
  {
    const stream = gzip();
    const writer = stream.writable.getWriter();
    const written = writer.write(bytes(1, 2, 3, 4, 5));
    await turn();
    await stream.readable.cancel("why");
    same(await now(written), undefined, "a cancelled reader ends the write");
    same(coderCount(), 0, "and releases the coder");
  }
  {
    const stream = gzip();
    const reader = stream.readable.getReader();
    const writer = stream.writable.getWriter();
    const written = writer.write(bytes(1, 2, 3, 4, 5));
    written.catch(() => {});
    await turn();
    same(await now(writer.abort(new RangeError("stop"))), undefined, "abort() does not wait for the rest of a chunk");
    same(await outcome(reader.read()), "failed stop", "the reader gets the reason");
    same(coderCount(), 0, "the coder is released");
  }
  {
    const stream = gzip();
    const reader = stream.readable.getReader();
    const writer = stream.writable.getWriter();
    const written = outcome(writer.write(bytes(1, 255)));
    same(await outcome(reader.read()), "failed bad data", "bad data reaches the reader");
    same(await written, "failed bad data", "and the writer");
    same(coderCount(), 0, "the coder is released");
  }
  {
    const stream = gzip(1000);
    const reader = stream.readable.getReader();
    const writer = stream.writable.getWriter();
    const large = new Uint8Array(128 * 1024 + 1);
    const written = writer.write(large);
    await turn();
    check(rust.runCoderJob(), "a large chunk goes to another thread");
    same((await reader.read()).value.length, 1000, "its first step");
    await turn();
    check(rust.runCoderJob(), "a read asks for the next step");
    same((await reader.read()).value.length, 1000, "its second step");
    same(await now(written), "pending", "the write waits for all of it");
    await turn();
    const cancelled = reader.cancel();
    same(coderCount(), 1, "a coder on another thread is not released");
    same(await now(written), undefined, "a cancelled reader ends the write");
    await cancelled;
    check(rust.runCoderJob(), "the step ends later");
    same(coderCount(), 0, "then the coder is released");
    check(!rust.runCoderJob(), "no step follows");
  }
  {
    const stream = gzip(200_000);
    const writer = stream.writable.getWriter();
    const large = new Uint8Array(150_000);
    const written = writer.write(large);
    await turn();
    rust.runCoderJob();
    same(await now(written), undefined, "a large chunk that fits in one step");
    same((await stream.readable.getReader().read()).value.length, 150_000, "its output");
    large[5] = 255;
    const failing = outcome(writer.write(large));
    await turn();
    rust.runCoderJob();
    same(await failing, "failed bad data", "an error on another thread");
    same(coderCount(), 0, "the coder is released");
  }
  {
    const text = Array.from({ length: 40 }, (_, i) => i);
    const restored = new Blob([new Uint8Array(text)]);
    const stream = new ReadableStream({ start: c => (c.enqueue(new Uint8Array(text)), c.close()) });
    const all = await stream
      .pipeThrough(gzip(3))
      .pipeThrough(new DecompressionStream("gzip", { highWaterMark: 7 }))
      .bytes();
    same([...all], text, "small steps through two streams");
    same(restored.size, all.length, "nothing is lost");
  }
  {
    rust.refuseCoders(true);
    for (const constructor of [CompressionStream, DecompressionStream]) {
      const failure = await outcome((async () => new constructor("gzip"))());
      same(failure.replace("de", ""), "failed failed to initialize compressor", "a coder that cannot be made");
    }
    rust.refuseCoders(false);
    void new CompressionStream("zstd", { level: 5 });
    same(rust.lastLevel(), 5, "the level reaches the coder");
    void new CompressionStream("zstd");
    same(rust.lastLevel(), -1, "no level");
    await turn();
    collectGarbage();
    same(coderCount(), 0, "the end of a stream that nobody used releases its coder");
  }

  const createSink = (answers = []) => {
    const calls = [];
    const sink = {
      kind: "sink",
      calls,
      isDetached: false,
      doStart: () => {},
      doWrite(chunk) {
        if (this.isDetached) throw new TypeError("already closed");
        calls.push(text(chunk));
        return answers.shift() ?? 1;
      },
      doEnd() {
        if (this.isDetached) return undefined;
        this.isDetached = true;
        calls.push("end");
        rust.sinkClosed(this, undefined, false);
        return "ended";
      },
      doCloseWithError(error) {
        if (this.isDetached) return;
        this.isDetached = true;
        calls.push(`close ${error.message}`);
        rust.sinkClosed(this, error, false);
      },
      vanish(reason) {
        this.isDetached = true;
        rust.sinkClosed(this, reason, true);
      },
    };
    return sink;
  };
  {
    const sink = createSink();
    const stream = gzip();
    const writer = stream.writable.getWriter();
    void writer.write(bytes(9));
    await turn();
    const result = rust.assignToStream(sink, stream.readable);
    same(await now(writer.write(bytes(1, 2, 3))), undefined, "a sink takes all steps of a chunk");
    await writer.close();
    same(await outcome(result), "ended", "the pump ends with the stream");
    same(sink.calls, ["9", "12", "3", "end"], "first what was in the queue, then the output of the codec");
  }
  {
    const sink = createSink([1, -1, -1]);
    const stream = gzip();
    const writer = stream.writable.getWriter();
    const result = rust.assignToStream(sink, stream.readable);
    same(await now(writer.write(bytes(8))), undefined, "a write that fits");
    const written = writer.write(bytes(1, 2, 3));
    same([await now(written), sink.calls.length], ["pending", 2], "a full sink stops the steps");
    rust.sinkReady(sink);
    same([await now(written), sink.calls.length], ["pending", 3], "the last step filled it again");
    rust.sinkReady(sink);
    same(await now(written), undefined, "onReady ends the write");
    await writer.close();
    same(await outcome(result), "ended", "and the stream goes on");
    same(sink.calls, ["8", "12", "3", "end"], "nothing is written twice");
  }
  {
    const sink = createSink([-1]);
    const stream = gzip();
    const writer = stream.writable.getWriter();
    const result = rust.assignToStream(sink, stream.readable);
    const written = writer.write(bytes(1, 2, 3));
    written.catch(() => {});
    await turn();
    sink.vanish(new RangeError("gone"));
    same(await now(written), undefined, "a sink that goes away ends the write");
    same(await now(result), undefined, "and the pump");
    same(coderCount(), 0, "the coder is released");
  }
  {
    const sink = createSink([-1]);
    const stream = gzip(100_000);
    const writer = stream.writable.getWriter();
    void rust.assignToStream(sink, stream.readable);
    const written = writer.write(new Uint8Array(150_000));
    await turn();
    rust.runCoderJob();
    same(
      sink.calls.map(({ length }) => length),
      [100_000],
      "output of another thread goes to the sink",
    );
    check(!rust.runCoderJob(), "a full sink stops that too");
    rust.sinkReady(sink);
    check(rust.runCoderJob(), "until it is ready");
    same(await now(written), undefined, "then the write ends");
    await writer.close();
  }
  {
    const sink = createSink([-1]);
    const stream = new TextEncoderStream();
    const writer = stream.writable.getWriter();
    const result = rust.assignToStream(sink, stream.readable);
    const written = writer.write("a\ud83d");
    same(await now(written), "pending", "text waits for a full sink as well");
    rust.sinkReady(sink);
    same(await now(written), undefined, "until it is ready");
    await writer.write("\ude00");
    await writer.write("\ud83d");
    await writer.close();
    same(await outcome(result), "ended", "the end of a text");
    same(sink.calls, ["a", "\ud83d\ude00", "\ud83d", "end"], "text goes to the sink as it is");
  }
  {
    const sink = createSink();
    const stream = new TextDecoderStream();
    const writer = stream.writable.getWriter();
    const result = rust.assignToStream(sink, stream.readable);
    await writer.write(bytes(97));
    await writer.close();
    same([await outcome(result), sink.calls], ["ended", ["a", "end"]], "decoded text goes through the pump");
  }
  {
    const round = async () => {
      const stream = gzip();
      void stream.writable.getWriter().write(bytes(1, 2, 3, 4, 5));
      const sunk = gzip();
      void rust.assignToStream(createSink([-1]), sunk.readable);
      void sunk.writable.getWriter().write(bytes(1, 2, 3, 4, 5));
      void new TextEncoderStream().writable.getWriter().write("a");
      void new TextDecoderStream().writable.getWriter().write(bytes(97));
      await turn();
    };
    for (let i = 0; i < 5; i++) await round();
    const used = memoryUsed();
    for (let i = 0; i < 50; i++) await round();
    const growth = memoryUsed() - used;
    check(growth < 40_000, `200 streams leave ${growth} bytes`);
    await turn();
    same(coderCount(), 0, "no coder is left");
  }

  await turn();
  same(takeUncaughtErrors().map(String), [], "no uncaught error");
  print(`${checks} checks`);
})().catch(error => print(`FAIL ${error}\n${error?.stack}`));
