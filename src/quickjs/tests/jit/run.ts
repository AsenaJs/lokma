/**
 * Runs a Lokma binary with the JIT and without it. The programs of random.js have to see the same each time: always the first ones, and as many
 * that no run had before. The same with those of interrupted.js, in which something happens in the middle of functions that the second compiler trusts, those of numbers.js, at the edges where numbers change their kind, those of finallies.js, in which one `finally` is left in the middle of another, and those of engine-calls.js, around functions of the engine that answer compiled code directly, those of through.js, around `f.call`, `f.apply` and `own.call`, those of called-once-random.js, whose frames move when a loop turns hot, and those of walks.js, which go through the names of objects that change. So do the texts and symbols of names.js. calls.js, called-once.js, corners.js, sizes.js, conditions.js, captured.js, lent.js, borrow.js, literals.js, empty.js, returns.js, joins.js, leaks.js, promises.js, walked.js,
 * timeout.js, workers.js and second.js say themselves whether they are right.
 *
 *     . "$LOKMA/tools/env.sh" && bun src/quickjs/tests/jit/run.ts <binary> [programs] [first of the new ones]
 *
 * `SHOW=1 <binary> random.js <number> 1` prints one program and what it saw.
 */
import { join, resolve } from "node:path";
import { jitIsOnBySwitch } from "../../../../scripts/build/deps/quickjs.ts";

const INTERPRETER = "0";
const TRANSLATED = ["1", "2", "7"];
/** Everything at once: the first JIT after one call, functions into their callers after two runs, the second compiler after two more. */
const SECOND = "1 2 2";
/** The first JIT alone, also where the second compiler is on by itself. */
const FIRST_ALONE = "1 2 0";
/** The second compiler, but only from the seventh call on: a function that is called once comes to the machine code in the middle of its loop, and its frame moves. */
const IN_THE_LOOP = "7 2 2";
const DEFAULT = undefined;
const isOnBySwitch = jitIsOnBySwitch({ darwin: process.platform === "darwin" });
/** What a system does where the JIT is on by itself. */
const USUAL = isOnBySwitch ? "40" : DEFAULT;
const AT_ONCE = 4;
const MEMORY_OF_PROGRAMS = "300M";
const GROUP = 250;

const [path, programs = "4000", first] = process.argv.slice(2);
if (!path) throw new Error("usage: run.ts <binary> [programs] [first of the new ones]");
const binary = resolve(path);
const limited = Bun.which("limited");
let failures = 0;

const waiting: (() => void)[] = [];
let running = 0;

/** What a script prints with this setting of LOKMA_JIT, on both streams. */
async function output(setting: string | undefined, script: string, ...rest: string[]): Promise<string> {
  if (running >= AT_ONCE) await new Promise<void>(go => waiting.push(go));
  running++;
  const { LOKMA_JIT: _, LOKMA_INLINE: __, LOKMA_JIT2: ___, ...env } = process.env;
  const [calls, runs, second] = setting?.split(" ") ?? [];
  const command = [binary, ...(script === "-e" ? [script] : [join(import.meta.dirname, script)]), ...rest];
  const program = Bun.spawn(limited ? [limited, "run", ...command] : command, {
    env: {
      ...env,
      BUN_DEBUG_QUIET_LOGS: "1",
      ...(script === "random.js" || script === "interrupted.js" || script === "rounds.js" || script === "finallies.js" || script === "facts.js" || script === "numbers.js" || script === "known.js" || script === "matrix.js" || script === "engine-calls.js" || script === "through.js" || script === "growing.js" || script === "growing-elements.js" || script === "called-once-random.js" || script === "walks.js" ? { LIMIT_MEMORY: MEMORY_OF_PROGRAMS } : {}),
      ...(calls ? { LOKMA_JIT: calls } : {}),
      ...(runs ? { LOKMA_INLINE: runs, LOKMA_JIT2: second } : {}),
    },
    stdout: "pipe",
    stderr: "pipe",
  });
  const [out, err, status] = await Promise.all([program.stdout.text(), program.stderr.text(), program.exited]);
  running--;
  waiting.shift()?.();
  return out + err + (status === 0 ? "" : `ended with ${status}\n`);
}

function report(isRight: boolean, what: string, seen: string) {
  if (!isRight) failures++;
  console.log(isRight ? `ok    ${what}` : `FAIL  ${what}\n${seen.slice(0, 2000)}`);
}

/** Without a JIT in the binary, or with switches that do nothing, everything below would be the same and say nothing. */
async function hasSwitches() {
  for (const [setting, expected] of [[INTERPRETER, "off"], ...TRANSLATED.map(calls => [calls, "on"]), [DEFAULT, isOnBySwitch ? "off" : "on"]]) {
    const seen = await output(setting, "-e", "console.log(process.versions.jit)");
    report(seen.trim() === expected, `the JIT is ${expected}, LOKMA_JIT=${setting ?? ""}`, seen);
  }
}

/** The first program that saw something else, from two outputs of random.js. */
function difference(expected: string, seen: string): string {
  const lines = seen.split("\n");
  const at = expected.split("\n").findIndex((line, i) => line !== lines[i]);
  return `interpreter: ${expected.split("\n")[at]}\ntranslated:  ${lines[at]}\n`;
}

async function randomPrograms(from: number, count: number, script = "random.js") {
  const settings = [...TRANSLATED, FIRST_ALONE, SECOND, ...(script === "called-once-random.js" ? [IN_THE_LOOP] : [])];
  const groups = Array.from({ length: Math.ceil(count / GROUP) }, (_, i) => from + i * GROUP);
  const wrong = await Promise.all(
    groups.map(async start => {
      const [expected, ...seen] = await Promise.all(
        [INTERPRETER, ...settings].map(setting => output(setting, script, String(start), String(GROUP))),
      );
      if (expected.trimEnd().split("\n").length !== GROUP) return `the interpreter alone stopped:\n${expected.slice(-500)}`;
      return seen
        .map((text, i) => (text === expected ? "" : `LOKMA_JIT=${settings[i]}\n${difference(expected, text)}`))
        .join("");
    }),
  );
  report(wrong.every(text => !text), `${groups.length * GROUP} random programs of ${script} from ${from} on`, wrong.join(""));
}

/** names.js sees the same with every setting. */
async function names(number: number) {
  const settings = [INTERPRETER, ...TRANSLATED, USUAL, SECOND];
  const seen = await Promise.all(settings.map(setting => output(setting, "names.js", String(number), "14000")));
  const isRight = /^-?\d+\n$/.test(seen[0]) && seen.every(text => text === seen[0]);
  report(isRight, `names.js ${number}`, seen.map((text, i) => `LOKMA_JIT=${settings[i] ?? ""}: ${text}`).join(""));
}

const EXPECTED: Record<string, RegExp> = {
  "corners.js": /^nothing wrong in the corners\n$/,
  "loops.js": /^nothing wrong in the loops\n$/,
  "calls.js": /^every call is right\n$/,
  "called-once.js": /^every frame moves whole\n$/,
  "sizes.js": /^every size is right\n$/,
  "conditions.js": /^every condition is right\n$/,
  "edges.js": /^all right\n$/,
  "empty.js": /^every variable holds its value\n$/,
  "looks.js": /^every answer is still true\n$/,
  "leaks.js": /^no leaks in \d+ constructs\n$/,
  "second.js": /^nothing is wrong\n$/,
  "captured.js": /^every element is right\n$/,
  "bits.js": /^every bit is right\n$/,
  "lent.js": /^nobody takes what is lent\n$/,
  "borrow.js": /^nobody loses what is borrowed\n$/,
  "literals.js": /^nothing wrong with the literals\n$/,
  "promises.js": /^the order of Bun\n$/,
  "properties.js": /^nothing wrong with the properties\n$/,
  "returns.js": /^every return brings its value\n$/,
  "joins.js": /^nothing is wrong when texts are joined\n$/,
  "grown.js": /^nothing is wrong with texts that grow\n$/,
  "grown-elements.js": /^nothing is wrong with elements that grow\n$/,
  "walked.js": /^every walk finds its names\n$/,
  "timeout.js": /^(ERR_SCRIPT_EXECUTION_TIMEOUT true\n){5}worker stopped\n$/,
  "workers.js": /: the same\n$/,
};

async function says(script: string, setting: string | undefined) {
  const seen = await output(setting, script);
  report(EXPECTED[script].test(seen), `${script}, LOKMA_JIT=${setting ?? ""}`, seen);
}

const count = Number(programs);
const fresh = first === undefined ? Math.floor(Date.now() / 1000) % 1_000_000_000 : Number(first);
await Promise.all([
  hasSwitches(),
  ...Object.keys(EXPECTED).flatMap(script => [INTERPRETER, "1", USUAL, FIRST_ALONE, SECOND].map(setting => says(script, setting))),
  ...[1, 2, 3, 4, fresh].map(names),
  randomPrograms(0, count),
  randomPrograms(fresh, count),
  randomPrograms(1, count, "interrupted.js"),
  randomPrograms(fresh, count, "interrupted.js"),
  randomPrograms(1, count, "rounds.js"),
  randomPrograms(fresh, count, "rounds.js"),
  randomPrograms(1, count, "finallies.js"),
  randomPrograms(fresh, count, "finallies.js"),
  randomPrograms(1, count, "facts.js"),
  randomPrograms(fresh, count, "facts.js"),
  randomPrograms(1, count, "numbers.js"),
  randomPrograms(fresh, count, "numbers.js"),
  randomPrograms(1, count, "known.js"),
  randomPrograms(fresh, count, "known.js"),
  randomPrograms(1, count, "matrix.js"),
  randomPrograms(fresh, count, "matrix.js"),
  randomPrograms(1, count, "engine-calls.js"),
  randomPrograms(fresh, count, "engine-calls.js"),
  randomPrograms(1, count, "through.js"),
  randomPrograms(fresh, count, "through.js"),
  randomPrograms(1, count, "growing.js"),
  randomPrograms(fresh, count, "growing.js"),
  randomPrograms(1, count, "growing-elements.js"),
  randomPrograms(fresh, count, "growing-elements.js"),
  randomPrograms(1, count, "called-once-random.js"),
  randomPrograms(fresh, count, "called-once-random.js"),
  randomPrograms(1, count, "walks.js"),
  randomPrograms(fresh, count, "walks.js"),
]);
console.log(failures ? `${failures} of the checks failed` : "the same with the JIT and without it");
process.exitCode = failures ? 1 : 0;
