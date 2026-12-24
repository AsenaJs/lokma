/**
 * Writes `data/zone-histories.zst`, the history of every zone of `data/zones.txt`, for a system without zone files.
 *
 * `bun src/intl/generate-histories.ts [tzdata.zi]`, without an argument from the text of the system. It needs `zic`, which
 * turns that text into zone files. The first line of the table has the version of tzdata. To be run anew with a new version
 * and whenever `zones.txt` gets other zones. `history.rs` describes the format.
 */
import { execFileSync } from "node:child_process";
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

type Kind = { offset: number; summer: number };
type History = { first: Kind; changes: { time: number; kind: Kind }[]; rule: string };

const source = process.argv[2] ?? "/usr/share/zoneinfo/tzdata.zi";
const data = join(import.meta.dir, "data");
const text = readFileSync(source, "latin1");
const version = text.match(/^# version (\w+)$/m)?.[1];
if (!version) throw new Error(`${source} does not say its version`);
/** Without `EST5EDT` and others that are kept for old systems. */
const ownNames = new Set([...text.matchAll(/^Z (\S+\/\S+)/gm)].map(match => match[1]));
const [, list] = readFileSync(join(data, "zones.txt"), "utf8").split("\n\n");
const names = list
  .trim()
  .split("\n")
  .map(line => line.split(";")[0]);

/** The second part of a zone file, which has times of 8 bytes. Abbreviations are not kept: `AAA` stands for each. */
function read(file: Buffer): History {
  const counts = (at: number) => [20, 24, 28, 32, 36, 40].map(field => file.readUInt32BE(at + field));
  const [universal, standard, leaps, times, kinds, letters] = counts(0);
  const start = 44 + times * 5 + kinds * 6 + letters + leaps * 8 + standard + universal;
  const [universal8, standard8, leaps8, times8, kinds8, letters8] = counts(start);
  const timesAt = start + 44;
  const kindsAt = timesAt + times8 * 8;
  const recordsAt = kindsAt + times8;
  const kind = (index: number): Kind => ({
    offset: file.readInt32BE(recordsAt + index * 6),
    summer: file[recordsAt + index * 6 + 4],
  });
  const footer = recordsAt + kinds8 * 6 + letters8 + leaps8 * 12 + standard8 + universal8;
  return {
    first: kind(0),
    changes: Array.from({ length: times8 }, (_, index) => ({
      time: Number(file.readBigInt64BE(timesAt + index * 8)),
      kind: kind(file[kindsAt + index]),
    })),
    rule: file
      .toString("latin1", footer)
      .trim()
      .replace(/<[^>]*>|[A-Za-z]{3,}/g, "AAA"),
  };
}

function number(value: number): number[] {
  if (!Number.isSafeInteger(value) || value < 0) throw new Error(`${value} cannot be written`);
  const bytes: number[] = [];
  for (; value > 127; value = Math.floor(value / 128)) bytes.push((value % 128) | 128);
  return [...bytes, value];
}

const signed = (value: number) => (value < 0 ? value * -2 - 1 : value * 2);
const quarter = 15 * 60;
const start = -(2 ** 33);

const folder = mkdtempSync(join(tmpdir(), "zones-"));
const found = new Map<string, History>();
const keys: string[] = [];
try {
  execFileSync("zic", ["-b", "slim", "-d", folder, source]);
  for (const name of names) {
    const history = read(readFileSync(join(folder, name)));
    const key = JSON.stringify(history);
    found.set(key, history);
    keys.push(key);
  }
} finally {
  rmSync(folder, { recursive: true });
}

const compare = (a: string | number, b: string | number) => (a < b ? -1 : a > b ? 1 : 0);
const sorted = [...found].sort(
  ([keyA, a], [keyB, b]) =>
    compare(a.rule, b.rule) ||
    a.first.offset - b.first.offset ||
    (a.changes.at(-1)?.time ?? 0) - (b.changes.at(-1)?.time ?? 0) ||
    compare(keyA, keyB),
);
const places = new Map(sorted.map(([key], place) => [key, place]));
const rules = [...new Set(sorted.map(([, history]) => history.rule))];
if (rules.length > 256 || sorted.length > 1 << 15) throw new Error("too many for the format");

const heads: number[] = [];
const kinds: number[] = [];
const times: number[] = [];
for (const [, { first, changes, rule }] of sorted) {
  const code = ({ offset, summer }: Kind) => signed(offset) * 2 + summer;
  const known = [...new Set([first, ...changes.map(change => change.kind)].map(code))];
  heads.push(...number(changes.length), rules.indexOf(rule), known.length, ...known.flatMap(number));
  let last = start;
  let offset = first.offset;
  for (const { time, kind } of changes) {
    kinds.push(known.indexOf(code(kind)));
    const clock = time + offset;
    const passed = clock - last;
    times.push(...number(passed % quarter === 0 ? (passed / quarter) * 2 : passed * 2 + 1));
    last = clock;
    offset = kind.offset;
  }
}
const lines = keys.map((key, line) => places.get(key)! | (ownNames.has(names[line]) ? 1 << 15 : 0));
const table = Buffer.concat([
  Buffer.from(`tzdata ${version}\n${rules.join("\n")}\n\n`, "latin1"),
  Buffer.from(lines.map(line => line & 255)),
  Buffer.from(lines.map(line => line >> 8)),
  Buffer.from(heads),
  Buffer.from(kinds),
  Buffer.from(times),
]);
const frame = Bun.zstdCompressSync(table, { level: 22 });
await Bun.write(join(data, "zone-histories.zst"), frame);
console.log(`tzdata ${version}, ${names.length} zones, ${sorted.length} histories, ${table.length} bytes, packed ${frame.length}`);
