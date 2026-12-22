/**
 * Runs the web platform tests of test/js/third_party/wpt-streams in quickjs-ng. run.ts bundles this with the
 * testharness shim of that folder, and puts `wptFiles` and `idlFiles` in front.
 */
import {
  setRegistrar,
  setSubtestTimeout,
  SUBTEST_TIMEOUT_MS,
  wptTest,
} from "../../../../test/js/third_party/wpt-testharness-shim";

declare const wptFiles: Record<string, string>;
declare const idlFiles: Record<string, string>;
declare const print: (text: string) => void;
declare const takeUncaughtErrors: () => unknown[];

/** `<file> :: <subtest>`: why quickjs-ng cannot run it. */
const notApplicable: Record<string, string> = {};
const needsWebAssembly = "there is no WebAssembly";
for (const name of [
  "ReadableStream with byte source: read() with a non-transferable buffer",
  "ReadableStream with byte source: fill() with a non-transferable buffer",
  "ReadableStream with byte source: enqueue() with a non-transferable buffer",
  "ReadableStream with byte source: respondWithNewView() with a non-transferable buffer",
]) {
  notApplicable[`streams/readable-byte-streams/non-transferable-buffers.any.js :: ${name}`] = needsWebAssembly;
}

type Run = () => Promise<void>;
const describe = (error: any) =>
  error instanceof Error ? `${error.name}: ${error.message}\n${error.stack}` : String(error);

let passed = 0;
let skipped = 0;
const failed: string[] = [];

async function judge(key: string, run: Run): Promise<void> {
  if (key in notApplicable) {
    skipped++;
    return;
  }
  let problem: string | undefined;
  try {
    await run();
  } catch (error) {
    problem = describe(error);
  }
  for (const error of takeUncaughtErrors()) problem ??= `nobody handled ${describe(error)}`;
  if (problem === undefined) {
    passed++;
  } else {
    failed.push(key);
    print(`FAIL ${key}\n     ${problem.replaceAll("\n", "\n     ")}`);
  }
}

(globalThis as any).fetch_spec = async (spec: string) => ({ spec, idl: idlFiles[spec] });

/** idlharness.js registers its subtests while one of them runs. `test()` runs at once, `promise_test()` in turn. */
async function runDynamically(file: string, source: string): Promise<void> {
  const before = setSubtestTimeout(SUBTEST_TIMEOUT_MS * 8);
  let queue = Promise.resolve();
  let count = 0;
  setRegistrar((name, run, kind) => {
    count++;
    const started = kind === "promise_test" ? undefined : run();
    queue = queue.then(() => judge(`${file} :: ${name}`, () => started ?? run()));
    started?.catch(() => {});
  });
  new Function("test", source)(wptTest);
  for (let settled = -1; settled !== count;) {
    settled = count;
    await queue;
  }
  setSubtestTimeout(before);
}

async function runFile(file: string, source: string): Promise<void> {
  if (file.endsWith("idlharness.any.js")) return runDynamically(file, source);
  const subtests: { name: string; run: Run }[] = [];
  setRegistrar((name, run) => void subtests.push({ name, run }));
  new Function("test", source)(wptTest);
  for (const { name, run } of subtests) await judge(`${file} :: ${name}`, run);
}

(async () => {
  let files = 0;
  for (const [file, source] of Object.entries(wptFiles)) {
    files++;
    try {
      await runFile(file, source);
    } catch (error) {
      failed.push(file);
      print(`FAIL ${file} did not evaluate\n     ${describe(error)}`);
    }
  }
  print(
    `${files} files, ${passed} subtests pass, ${failed.length} fail, ${skipped} need what quickjs-ng does not have`,
  );
})();
