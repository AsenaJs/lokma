/** What node:stream asks a web stream, behind `$webStreamClosedPromise` and `$webStreamControllerError`. */
const readables = require("internal/webstreams/readable") as typeof import("./readable").default;
const writables = require("internal/webstreams/writable") as typeof import("./writable").default;

const expected = "Expected a ReadableStream or WritableStream";

/** Settles when the stream has ended or failed, and locks nothing. */
function closedPromise(value: unknown): Promise<void> {
  const readable = readables.readableBrand.of(value);
  if (readable !== undefined) return readables.closedPromiseOf(readable);
  const writable = writables.writableBrand.of(value);
  if (writable === undefined) $throwTypeError(expected);
  return writables.closedPromiseOf(writable);
}

/** What `controller.error(error)` does. */
function controllerError(value: unknown, error: unknown): void {
  const readable = readables.readableBrand.of(value);
  if (readable !== undefined) {
    readables.errorStream(readable, error);
    return;
  }
  const writable = writables.writableBrand.of(value);
  if (writable === undefined) $throwTypeError(expected);
  writables.errorStream(writable, error);
}

export default { closedPromise, controllerError };
