/** Streams that go into a sink of Rust: `assignToStream`, `onReady` and `onClose` of a ReadableSinkController. */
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
    const first = await Promise.race([promise, turn().then(() => nothing)]);
    return first === nothing ? "pending" : first;
  };

  /**
   * What Sink.rs does: a sink that ends or closes is detached first, then tells its source. `answers` are what `write`
   * returns.
   */
  const createSink = (answers = [], more = {}) => {
    const calls = [];
    const shown = chunk =>
      typeof chunk === "string" ? chunk : ArrayBuffer.isView(chunk) ? `<${chunk}>` : String(chunk);
    const sink = {
      kind: "sink",
      calls,
      isDetached: false,
      doStart: mark => void calls.push(`start ${mark}`),
      doWrite(chunk) {
        if (this.isDetached) throw new TypeError("already closed");
        calls.push(`write ${shown(chunk)}`);
        const answer = answers.shift();
        return typeof answer === "function" ? answer() : (answer ?? 1);
      },
      doEnd() {
        if (this.isDetached) return undefined;
        this.isDetached = true;
        calls.push("end");
        rust.sinkClosed(this, undefined, false);
        return "ended";
      },
      doClose(error) {
        if (this.isDetached) return;
        this.isDetached = true;
        calls.push(`close ${error?.message ?? error}`);
        if (error) rust.setFailReason(this, error);
        rust.sinkClosed(this, error || undefined, false);
      },
      doCloseWithError(error) {
        this.doClose(error ?? new Error("falsy"));
      },
      write(chunk) {
        return this.doWrite(chunk);
      },
      end() {
        return this.doEnd();
      },
      close(error) {
        return this.doClose(error);
      },
      flush: () => 0,
      /** The other end went away. */
      vanish(reason) {
        this.isDetached = true;
        rust.sinkClosed(this, reason, true);
      },
      ...more,
    };
    return sink;
  };
  const of = (...chunks) =>
    new ReadableStream({
      start(controller) {
        for (const chunk of chunks) controller.enqueue(chunk);
        controller.close();
      },
    });

  {
    const sink = createSink();
    const stream = of("a", new Uint8Array([1, 2]), "b");
    const result = rust.assignToStream(sink, stream);
    check(result instanceof Promise, "a pump gives a promise");
    same(await outcome(result), "ended", "it has the result of end()");
    same(sink.calls, ["start 0", "write a", "write <1,2>", "write b", "end"], "the calls of a pump");
    check(stream.locked && rust.isDisturbed(stream), "the stream stays locked");
    check(
      [0, 3].every(i => sink[`field${i}`] === undefined),
      "the sink forgets the pump",
    );
  }
  {
    const sink = createSink();
    let controller;
    const stream = new ReadableStream({ start: c => void (controller = c) }, { highWaterMark: 9 });
    const result = rust.assignToStream(sink, stream);
    same(sink.calls, ["start 9"], "a sink starts before the first chunk");
    check(rust.pipeStream(sink) === stream, "the sink knows the stream");
    controller.enqueue("a");
    controller.enqueue("b");
    same(await now(result), "pending", "it goes on until the stream ends");
    controller.close();
    same(await outcome(result), "ended", "the end of the stream");
    same(sink.calls, ["start 9", "write a", "write b", "end"], "chunks one after the other");
  }
  {
    const sink = createSink([-1]);
    const result = rust.assignToStream(sink, of("a", "b", "c"));
    same(await now(result), "pending", "a full sink stops the pump");
    same(sink.calls, ["start 0", "write a"], "nothing is written to it");
    rust.sinkReady(sink);
    same(await outcome(result), "ended", "onReady goes on");
    same(sink.calls, ["start 0", "write a", "write b", "write c", "end"], "with what was waiting");
    rust.sinkReady(sink);
  }
  {
    const sink = createSink([1, -1]);
    const result = rust.assignToStream(sink, of("a", "b"));
    same(await now(result), "pending", "a sink that is full at the last chunk");
    rust.sinkReady(sink);
    same(sink.calls, ["start 0", "write a", "write b"], "onReady reads again before the sink ends");
    same(await outcome(result), "ended", "and ends it then");
    same(sink.calls.at(-1), "end", "with end()");
  }
  {
    const started = () => {
      const sink = createSink([-1]);
      const stream = of("a", "b", "c");
      return { stream, result: rust.assignToStream(sink, stream), sink: new WeakRef(sink), calls: sink.calls };
    };
    const { stream, result, sink, calls } = started();
    await turn();
    collectGarbage();
    const kept = sink.deref();
    check(kept !== undefined && stream.locked, "the stream keeps the pump and its sink while the sink is full");
    if (kept !== undefined) {
      rust.sinkReady(kept);
      same(await outcome(result), "ended", "a pump that only the stream holds goes on");
      same(calls, ["start 0", "write a", "write b", "write c", "end"], "with the rest");
    }
  }
  {
    let settle;
    const sink = createSink([() => new Promise(resolve => (settle = resolve)), () => Promise.resolve(1)]);
    const result = rust.assignToStream(sink, of("a", "b"));
    same(await now(result), "pending", "a pending write stops the pump too");
    settle();
    same(await now(result), "pending", "only onReady goes on");
    rust.sinkReady(sink);
    same(await outcome(result), "ended", "a write that is done does not stop it");
  }
  {
    const sink = createSink([() => Promise.reject(new RangeError("disk full"))]);
    let reason;
    const stream = new ReadableStream({
      start: c => c.enqueue("a"),
      cancel: it => void (reason = it),
    });
    same(await outcome(rust.assignToStream(sink, stream)), "failed disk full", "a write that fails");
    same(reason?.message, "disk full", "it cancels the stream");
    same(sink.calls.at(-1), "close disk full", "and closes the sink with the error");
  }
  {
    const sink = createSink();
    let controller;
    const stream = new ReadableStream({ start: c => void (controller = c) });
    const result = rust.assignToStream(sink, stream);
    controller.enqueue("a");
    await turn();
    controller.error(new RangeError("source broke"));
    same(await outcome(result), "failed source broke", "a stream that fails");
    same(sink.calls, ["start 0", "write a", "close source broke"], "the sink hears of it");
  }
  {
    const sink = createSink();
    const failed = new ReadableStream({ start: c => c.error(new RangeError("before")) });
    same(await outcome(rust.assignToStream(sink, failed)), "failed before", "a stream that has failed");
    same(sink.calls, ["close before"], "the sink is closed with its error");
  }
  {
    const sink = createSink();
    let reason;
    const stream = new ReadableStream({ cancel: it => void (reason = it) });
    const result = rust.assignToStream(sink, stream);
    sink.vanish("gone");
    same(reason, "gone", "a sink that goes away cancels the stream");
    same(await now(result), undefined, "the pump ends");
    const full = createSink([-1]);
    const waiting = rust.assignToStream(full, of("a", "b"));
    await turn();
    full.vanish("gone");
    same(await outcome(waiting), undefined, "also while it waits for the sink");
    same(full.calls, ["start 0", "write a"], "nothing more is written");
  }
  {
    const sink = createSink([() => (sink.vanish(), 1)]);
    same(
      await outcome(rust.assignToStream(sink, of("a", "b"))),
      "failed already closed",
      "a sink that goes in write()",
    );
  }
  {
    const sink = createSink();
    const stream = new ReadableStream();
    const reader = stream.getReader();
    rust.setPipe(sink, stream, Promise.resolve(5));
    const result = rust.assignToStream(sink, stream);
    same((await outcome(result)).includes("locked"), true, "a locked stream is refused");
    check(rust.pipeStream(sink) === undefined, "and left alone by the owner of the sink");
    check(rust.takePipeDone(sink) instanceof Promise && rust.takePipeDone(sink) === undefined, "the promise of a pipe");
    reader.releaseLock();
    check(!rust.isDisturbed(stream), "nothing happened to it");
    rust.setPipe(sink, {}, 5);
    check(
      rust.pipeStream(sink) === undefined && rust.takePipeDone(sink) === undefined,
      "neither a stream nor a promise",
    );
  }
  {
    const failure = rust.assignToStream(createSink(), { not: "a stream" });
    check(failure instanceof TypeError && failure.message === "Expected a ReadableStream", "a failure is returned");
  }
  {
    const source = {
      kind: "file",
      start() {
        throw new RangeError("cannot open");
      },
      updateRef() {},
      cancel() {},
      resumed() {},
    };
    const sink = createSink();
    same(await outcome(rust.assignToStream(sink, rust.createNative(source))), "failed cannot open", "a lazy failure");
    same(sink.calls, ["close cannot open"], "it closes the sink");
  }

  const direct = (source, strategy) => new ReadableStream({ type: "direct", ...source }, strategy);
  {
    let pulls = 0;
    const stream = direct({ pull: () => void pulls++ });
    const sink = createSink();
    rust.errorStream(stream, new RangeError("aborted"));
    same(await outcome(rust.assignToStream(sink, stream)), "failed aborted", "a direct stream that failed before");
    same([pulls, sink.calls], [0, ["close aborted"]], "it does not pull and the sink hears of the error");
  }
  {
    const sink = createSink();
    const stream = direct({
      pull(controller) {
        check(controller === sink, "a direct stream writes to the sink itself");
        controller.write("a");
        controller.end();
      },
    });
    check(rust.assignToStream(sink, stream) === undefined, "a direct stream that ends at once gives nothing");
    same(sink.calls, ["start 64", "write a", "end"], "the calls of a direct stream");
    check(stream.locked && rust.isDisturbed(stream), "it stays locked");
  }
  {
    const sink = createSink();
    const stream = direct(
      {
        async pull(controller) {
          controller.write("a");
          await turn();
          controller.write("b");
        },
      },
      { highWaterMark: 100 },
    );
    const result = rust.assignToStream(sink, stream);
    check(result instanceof Promise && stream.locked, "an async pull gives a promise");
    same(await outcome(result), undefined, "it ends with pull()");
    same(sink.calls, ["start 100", "write a", "write b", "end"], "and ends the sink");
  }
  {
    const calls = [];
    const hooks = { cancel: reason => void calls.push(`cancel ${reason}`) };
    const sink = createSink();
    const result = rust.assignToStream(sink, direct({ pull: () => new Promise(() => {}), ...hooks }));
    sink.vanish("gone");
    same(await outcome(result), "failed gone", "the owner hears that the sink went away");
    same(calls, ["cancel gone"], "and so does the source");

    const rejecting = createSink();
    const failing = direct({
      async pull() {
        await turn();
        throw new RangeError("lost");
      },
      ...hooks,
    });
    same(await outcome(rust.assignToStream(rejecting, failing)), "failed lost", "a pull that rejects");
    same(rejecting.calls, ["start 64", "close lost"], "it closes the sink with the error");
    same(calls.length, 1, "its own error does not cancel the source");
    same(rust.storedError(failing)?.message, "lost", "the stream has the error");

    const closing = createSink();
    const closed = rust.assignToStream(closing, direct({ pull: c => c.close(new RangeError("told")) }));
    same(await outcome(closed), "failed told", "close(error) in pull()");

    const throwing = createSink();
    const failure = rust.assignToStream(
      throwing,
      direct({
        pull() {
          throw new RangeError("thrown");
        },
      }),
    );
    check(failure instanceof RangeError, "a pull that throws is a failure");

    const none = createSink();
    check(rust.assignToStream(none, direct({})) === undefined, "a source without pull()");
    same(none.calls, ["end"], "it ends the sink");
  }
  {
    const written = [];
    let release;
    const sink = createSink([1, -1]);
    sink.flush = waits => (written.push(`flush ${waits}`), new Promise(resolve => (release = resolve)));
    const result = rust.assignToStream(
      sink,
      rust.tagged(async function* () {
        yield "a";
        yield "b";
        yield "c";
      })[1],
    );
    same(await now(result), "pending", "a generator waits for a sink that is full");
    same(sink.calls, ["start 64", "write a", "write b"], "and writes nothing meanwhile");
    release?.();
    await outcome(result);
    same(sink.calls, ["start 64", "write a", "write b", "write c", "end"], "a generator writes to the sink");
    same(written, ["flush true"], "and waits when it is full");
  }
  {
    setAsyncContext("maker");
    let context;
    const stream = new ReadableStream({ cancel: () => void (context = getAsyncContext()) });
    setAsyncContext("other");
    const sink = createSink();
    void rust.assignToStream(sink, stream);
    sink.vanish();
    same(context, "maker", "the source runs in its async context");
    same(getAsyncContext(), "other", "which is put back");
    setAsyncContext(undefined);
  }
  {
    const round = async () => {
      await rust.assignToStream(createSink(), of("a", "b"));
      void rust.assignToStream(createSink([-1]), of("a", "b"));
      void rust.assignToStream(createSink(), new ReadableStream());
      void rust.assignToStream(createSink(), direct({ pull: () => new Promise(() => {}) }));
      await turn();
    };
    for (let i = 0; i < 5; i++) await round();
    const before = memoryUsed();
    for (let i = 0; i < 100; i++) await round();
    const growth = memoryUsed() - before;
    check(growth < 40_000, `400 sinks leave ${growth} bytes`);
  }

  await turn();
  same(takeUncaughtErrors().map(String), [], "no uncaught error");
  print(`${checks} checks`);
})().catch(error => print(`FAIL ${error}\n${error?.stack}`));
