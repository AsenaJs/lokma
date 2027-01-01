/// The pieces of `engine/quickjs.c`. `engine/cut.tsv` names them in their order, `engine/quickjs.c` includes them in the same one.
///
///     engine-join.ts join <file>         the engine as one file, as quickjs-ng has it: patches apply to it as before
///     engine-join.ts patch <patch>...    applies patches made against the one file and writes what they change into the pieces
///     engine-join.ts split <file>        cuts a whole file where `cut.tsv` says, by the first line of each piece (`first_line`)
///     engine-join.ts check               is every piece named, included once and in order, and does cutting the joined file give the same pieces?
///
/// Whoever reads the engine as text calls `engineText()`, and `pieceOf()` for the place of a line in it.
import { copyFileSync, existsSync, lstatSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, readlinkSync, realpathSync, rmSync, statSync, writeFileSync } from "node:fs";
import { basename, dirname, isAbsolute, join, relative, resolve, sep } from "node:path";
import { tmpdir } from "node:os";

export interface Piece {
  /// Below `engine/`, for example `library/map.c`.
  file: string;
  /// `core`: another core replaces it. `shared`: both cores have it.
  half: "core" | "shared";
  /// Its first line in the file that was cut.
  firstLine: number;
}

export const engineFolder = resolve(import.meta.dirname, "../engine");
const gap = String.raw`(?:[ \t\v\f]|\\\r?\n|/\*(?:[^*]|\*(?!/))*\*/)*`;
const lineStart = String.raw`(?:^\uFEFF?|(?<=\n))`;
const includePrefix = `${gap}(?:#|%:)${gap}include${gap}`;
const included = new RegExp(`${lineStart}${includePrefix}(?:"([^"\\n]+)"|<([^>\\n]+)>)`, "g");
const splice = /\\[ \t\v\f]*\r?\n/g;
const quotedOrComment = /"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'|\/\/[^\n]*|\/\*[\s\S]*?(?:\*\/|$)/;
const directiveTokens = new RegExp(included.source + "|" + quotedOrComment.source, "g");
const lf = (text: string) => text.replaceAll("\r\n", "\n");

export function pieces(engine = engineFolder): Piece[] {
  const [header, ...rows] = lf(readFileSync(join(engine, "cut.tsv"), "utf8")).trimEnd().split("\n");
  if (header !== "file\thalf\tfirst_line") throw new Error("cut.tsv: invalid header");
  const seen = new Set<string>();
  let previous = 0;
  if (!rows.length) throw new Error("cut.tsv: no pieces");
  return rows.map(row => {
    const [file, half, firstLine, extra] = row.split("\t");
    if (!/^[\w-]+\/[\w-]+\.c$/.test(file) || extra !== undefined) throw new Error(`cut.tsv: invalid row: ${row}`);
    if (seen.has(file.toLowerCase())) throw new Error(`cut.tsv: duplicate piece: ${file}`);
    seen.add(file.toLowerCase());
    const start = Number(firstLine);
    if (!Number.isSafeInteger(start) || start <= previous || (!previous && start !== 1)) throw new Error(`cut.tsv: invalid first line for ${file}`);
    previous = start;
    if (half !== "core" && half !== "shared") throw new Error(`cut.tsv: ${file} belongs to neither half`);
    return { file, half, firstLine: start };
  });
}

/// An include of a piece is seen from a folder below `engine/`, one of the whole file from `engine/` itself.
function convertIncludes(text: string, direction: "piece" | "whole") {
  const continuations = text.matchAll(splice);
  let next = continuations.next(), removed = 0, from = 0, result = "";
  function physicalOffset(index: number) {
    while (!next.done && next.value.index <= index + removed) {
      removed += next.value[0].length;
      next = continuations.next();
    }
    return index + removed;
  }
  for (const match of text.replace(splice, "").matchAll(directiveTokens)) {
    const file = match[1];
    if (!file || (direction === "piece" ? file.startsWith("/") : !file.startsWith("../"))) continue;
    const start = match.index + match[0].length - file.length - 1;
    if (direction === "piece") {
      const offset = physicalOffset(start - 1) + 1;
      result += text.slice(from, offset) + "../";
      from = offset;
    } else {
      for (let i = 0; i < 3; i++) {
        const offset = physicalOffset(start + i);
        result += text.slice(from, offset);
        from = offset + 1;
      }
    }
  }
  return result + text.slice(from);
}

const toPiece = (text: string) => convertIncludes(text, "piece");
const toWhole = (text: string) => convertIncludes(text, "whole");

function tailOf(engine: string, all: Piece[]) {
  const lines = readFileSync(join(engine, "quickjs.c"), "utf8").split("\n");
  all.forEach((piece, at) => {
    if (lines[at] !== `#include "${piece.file}"`) throw new Error(`quickjs.c:${at + 1} does not include ${piece.file}`);
  });
  if (lines[all.length] !== "") throw new Error(`quickjs.c:${all.length + 1} is not empty`);
  return lines.slice(all.length + 1).join("\n");
}

export function engineText(engine = engineFolder): string {
  const all = pieces(engine);
  return all.map(piece => toWhole(readFileSync(join(engine, piece.file), "utf8"))).join("") + tailOf(engine, all);
}

/// Where a line of the joined text lies, both counted from 1.
export function pieceOf(line: number, engine = engineFolder): { file: string; line: number } {
  const all = pieces(engine);
  let before = 0;
  for (const piece of all) {
    const has = readFileSync(join(engine, piece.file), "utf8").split("\n").length - 1;
    if (line <= before + has) return { file: piece.file, line: line - before };
    before += has;
  }
  return { file: "quickjs.c", line: line - before + all.length + 1 };
}

function directiveSource(source: string, file: string) {
  return source.replace(splice, "").replace(
    directiveTokens,
    (token, quoted: string | undefined, angle: string | undefined) => {
      if (quoted) return '#include "' + quoted + '"';
      if (angle) return "#include <" + angle + ">";
      if (token.startsWith("/*") && (token.length < 4 || !token.endsWith("*/"))) throw new Error("unterminated comment in " + file);
      return token.startsWith("/") ? " " : token;
    },
  );
}

function namesPiece(named: Set<string>, file: string) {
  if (named.has(file)) return true;
  const folded = file.toLowerCase();
  if (!folded.endsWith(".c")) return false;
  const piece = [...named].find(name => name.toLowerCase() === folded);
  if (!piece) return false;
  const path = join(engineFolder, piece);
  let target = join(engineFolder, file);
  if (existsSync(path)) return sameFile(path, target);
  const parent = dirname(path);
  if (existsSync(target)) return false;
  const seen = new Set<string>();
  while (lstatSync(target, { throwIfNoEntry: false })?.isSymbolicLink()) {
    if (seen.has(target)) throw new Error("cyclic include alias: " + file);
    seen.add(target);
    const link = readlinkSync(target);
    const raw = isAbsolute(link) ? link : dirname(target) + sep + link;
    if (!existsSync(dirname(raw))) throw new Error("unresolved include alias: " + file);
    target = join(realpathSync.native(dirname(raw)), basename(raw));
  }
  if (!existsSync(parent)) return foldsCase(engineFolder);
  const name = basename(path), other = basename(target);
  return name.toLowerCase() === other.toLowerCase() && sameFile(parent, dirname(target)) && (name === other || foldsCase(parent));
}

function sameFile(path: string, target: string) {
  const expected = statSync(path);
  const actual = statSync(target, { throwIfNoEntry: false });
  return actual?.dev === expected.dev && actual.ino === expected.ino;
}

function foldsCase(folder: string): boolean {
  const entries = new Set(readdirSync(folder));
  for (const entry of entries) {
    const other = entry.replace(/[a-zA-Z]/, c => c === c.toUpperCase() ? c.toLowerCase() : c.toUpperCase());
    if (entry !== other) return !entries.has(other) && !!lstatSync(join(folder, other), { throwIfNoEntry: false });
  }
  return folder !== engineFolder && foldsCase(engineFolder);
}

function checkIncludes(named: Set<string>, folder: string, source: string) {
  for (const match of directiveSource(source, folder).matchAll(included)) {
    const file = match[1] ?? match[2];
    const roots = match[1] ? [folder, engineFolder] : [engineFolder];
    if (roots.some(root => namesPiece(named, relative(engineFolder, resolve(root, file)).replaceAll("\\", "/"))))
      throw new Error(`a piece is included twice: ${match[0]}`);
  }
}

function checkCut(source: string, file: string) {
  const code = directiveSource(source, file);
  let depth = 0;
  for (const [, directive] of code.matchAll(/(?:^|\n)[^\S\n]*(?:#|%:)[^\S\n]*(if|ifdef|ifndef|else|elif|endif)\b/g)) {
    if (directive.startsWith("if")) depth++;
    else if (!depth) throw new Error("unmatched conditional in " + file);
    else if (directive === "endif") depth--;
  }
  if (depth) throw new Error("unterminated conditional in " + file);
}

/// `borders`: the first line of each piece, and of what stays in `quickjs.c`, in `text`.
function writePieces(text: string, all: Piece[], borders: number[], engine: string) {
  const lines = text.split("\n");
  if (lines.indexOf("#undef malloc") + 1 !== borders.at(-1)) throw new Error("the cut would move the tail marker");
  if (borders.length !== all.length + 1 || borders.at(-1)! > lines.length || borders.some((line, i) => i > 0 && line <= borders[i - 1]))
    throw new Error("the cut would leave an empty or missing piece");
  for (const start of borders.slice(1)) {
    if (/\\[ \t\v\f]*\r?$/.test(lines[start - 2])) throw new Error("the cut would split a continued line");
  }
  const named = new Set(all.map(piece => piece.file));
  const tail = lines.slice(borders[all.length] - 1).join("\n");
  checkIncludes(named, engineFolder, tail);
  const bodies = all.map((piece, at) => {
    const body = lines.slice(borders[at] - 1, borders[at + 1] - 1).join("\n") + "\n";
    checkCut(body, piece.file);
    const converted = toPiece(body);
    checkIncludes(named, dirname(join(engineFolder, piece.file)), converted);
    return converted;
  });
  all.forEach((piece, at) => {
    const path = join(engine, piece.file);
    mkdirSync(dirname(path), { recursive: true });
    const now = bodies[at];
    if (!existsSync(path) || readFileSync(path, "utf8") !== now) writeFileSync(path, now);
  });
  const main = `${all.map(piece => `#include "${piece.file}"\n`).join("")}\n${tail}`;
  const manifest = "file\thalf\tfirst_line\n" + all.map(({ file, half }, i) => `${file}\t${half}\t${borders[i]}\n`).join("");
  const table = join(engine, "cut.tsv");
  if (!existsSync(table) || lf(readFileSync(table, "utf8")) !== manifest) writeFileSync(table, manifest);
  const path = join(engine, "quickjs.c");
  if (!existsSync(path) || readFileSync(path, "utf8") !== main) writeFileSync(path, main);
}

function bordersOf(engine: string, all: Piece[]) {
  const borders = [1];
  for (const piece of all) borders.push(borders.at(-1)! + readFileSync(join(engine, piece.file), "utf8").split("\n").length - 1);
  return borders;
}

/// An extracted leading function can take the inferred border with it. Verify both parts of the split against the original piece.
function extractedStart(original: string, retained: string, extracted: string, patched: string) {
  const firstBlock = (source: string) => source.replace(/^\n+/, "").split("\n\n", 1)[0].trimEnd();
  const moved = firstBlock(original), kept = firstBlock(retained);
  function unique(source: string, block: string) {
    const body = "\n" + source + "\n", needle = "\n" + block + "\n";
    return body.includes(needle) && body.indexOf(needle) === body.lastIndexOf(needle);
  }
  if (!moved || !kept || moved === kept || !unique(original, moved) || !unique(original, kept)) return false;
  const start = original.indexOf("\n" + kept + "\n");
  if (start < 0) return false;
  const prefix = original.slice(0, start).replace(/^\n+|\n+$/g, "");
  return unique(extracted, moved) && unique(extracted, prefix) && unique(retained, kept)
    && unique(patched, moved) && unique(patched, kept);
}

/// Moves each border by the lines that changes before it added or took away. What is added exactly at a border goes to the piece before it.
function moveBorders(borders: number[], before: string, after: string) {
  const run = Bun.spawnSync(["diff", "-U0", before, after]);
  if (run.exitCode !== 0 && run.exitCode !== 1) throw new Error(run.stderr.toString() || "diff failed");
  const moved = borders.slice(), earliest = borders.slice();
  for (const [, from, count, , added] of run.stdout.toString().matchAll(/^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@/gm)) {
    const gone = count === undefined ? 1 : Number(count), start = gone === 0 ? Number(from) + 1 : Number(from), more = (added === undefined ? 1 : Number(added)) - gone;
    borders.forEach((border, at) => {
      if (at === 0 || border < start) return;
      if (border > start && border < start + gone) throw new Error(`a change at line ${start} goes over the border at line ${border}: cut by hand`);
      if (border === start && gone > 0) return;
      earliest[at] += border === start + gone ? -gone : more;
      moved[at] += more;
    });
  }
  return { borders: moved, earliest };
}

function patchFiles(folder: string, validate: boolean) {
  const files: string[] = [];
  function visit(parent: string) {
    for (const entry of readdirSync(join(folder, parent), { withFileTypes: true })) {
      const name = join(parent, entry.name);
      if (!parent && (name === "quickjs.c" || name === "cut.tsv") && entry.isFile()) continue;
      if (validate) {
        const target = lstatSync(join(engineFolder, name), { throwIfNoEntry: false });
        if (target && !(entry.isDirectory() ? target.isDirectory() : target.isFile())) throw new Error("invalid header path: " + name);
      }
      if (entry.isDirectory()) {
        if (validate && name.endsWith(".c")) throw new Error("unsupported patch output: " + name);
        visit(name);
      } else if (entry.isFile() && (name.endsWith(".h") || (!parent && name.endsWith(".c")))) {
        files.push(name);
      } else if (validate) {
        throw new Error("unsupported patch output: " + name);
      }
    }
  }
  visit("");
  return files;
}

function patch(files: string[]) {
  const all = pieces(), folder = mkdtempSync(join(tmpdir(), "engine-join-")), text = engineText();
  try {
    const plain = patchFiles(engineFolder, false);
    for (const name of plain) {
      mkdirSync(dirname(join(folder, name)), { recursive: true });
      copyFileSync(join(engineFolder, name), join(folder, name));
    }
    writeFileSync(join(folder, "cut.tsv"), lf(readFileSync(join(engineFolder, "cut.tsv"), "utf8")));
    writeFileSync(join(folder, "quickjs.c"), text);
    for (const file of files) {
      const run = Bun.spawnSync(["patch", "--no-backup-if-mismatch", "-s", "-p1", "-i", resolve(file)], { cwd: folder });
      if (run.exitCode !== 0) throw new Error(`${file} does not apply, nothing is written:\n${run.stdout}${run.stderr}`);
    }
    const output = patchFiles(folder, true);
    const before = join(folder, "before.txt");
    writeFileSync(before, text);
    const { borders, earliest } = moveBorders(bordersOf(engineFolder, all), before, join(folder, "quickjs.c"));
    let layout = all;
    if (lf(readFileSync(join(folder, "cut.tsv"), "utf8")) !== lf(readFileSync(join(engineFolder, "cut.tsv"), "utf8"))) {
      const updated = pieces(folder);
      const patched = readFileSync(join(folder, "quickjs.c"), "utf8");
      let lines: string[] | undefined;
      function slice(i: number) {
        lines ??= patched.split("\n");
        return lines.slice(updated[i].firstLine - 1, (updated[i + 1]?.firstLine ?? borders.at(-1)!) - 1).join("\n");
      }
      const known = new Set(all.map(piece => piece.file));
      let at = 0;
      for (const [i, piece] of updated.entries()) {
        if (piece.file !== all[at]?.file) {
          const path = join(engineFolder, piece.file);
          const parent = lstatSync(dirname(path), { throwIfNoEntry: false });
          if (parent && !parent.isDirectory()) throw new Error("invalid piece directory for " + piece.file);
          if (lstatSync(path, { throwIfNoEntry: false })) throw new Error("cut.tsv would overwrite " + piece.file);
          continue;
        }
        const next = updated[i + 1];
        const matches = piece.firstLine === borders[at] || (piece.firstLine >= earliest[at] && patched !== text && next && !known.has(next.file) &&
          extractedStart(toWhole(readFileSync(join(engineFolder, piece.file), "utf8")), slice(i), slice(i + 1), patched));
        if (piece.half !== all[at].half || !matches)
          throw new Error("cut.tsv in the patch does not match the patched source");
        at++;
      }
      if (at !== all.length) throw new Error("cut.tsv in the patch dropped a piece");
      layout = updated;
    }
    const named = new Set(layout.map(piece => piece.file));
    for (const file of named) {
      if (existsSync(join(folder, file))) throw new Error("patch output conflicts with " + file);
    }
    for (const name of output) {
      if (name.endsWith(".h")) checkIncludes(named, dirname(join(engineFolder, name)), readFileSync(join(folder, name), "utf8"));
    }
    const starts = layout === all ? borders : [...layout.map(piece => piece.firstLine), borders.at(-1)!];
    writePieces(readFileSync(join(folder, "quickjs.c"), "utf8"), layout, starts, engineFolder);
    for (const name of output) {
      mkdirSync(dirname(join(engineFolder, name)), { recursive: true });
      const now = readFileSync(join(folder, name)), path = join(engineFolder, name);
      if (!existsSync(path) || !now.equals(readFileSync(path))) writeFileSync(path, now);
    }
    for (const name of plain) if (!existsSync(join(folder, name))) rmSync(join(engineFolder, name));
  } finally {
    rmSync(folder, { recursive: true });
  }
}

function split(text: string, all: Piece[], engine: string) {
  const tail = text.split("\n").indexOf("#undef malloc") + 1;
  if (!tail) throw new Error("no line `#undef malloc`: is this quickjs.c?");
  writePieces(text, all, [...all.map(piece => piece.firstLine), tail], engine);
}

function check(patched?: string) {
  const all = pieces(), named = new Set(all.map(piece => piece.file)), text = engineText();
  for (const entry of readdirSync(engineFolder, { withFileTypes: true })) {
    if (!entry.isDirectory()) continue;
    for (const name of readdirSync(join(engineFolder, entry.name), { recursive: true, encoding: "utf8" })) {
      const file = `${entry.name}/${name.replaceAll("\\", "/")}`;
      if (file.endsWith(".c") && !named.has(file)) throw new Error(`${file} is not in cut.tsv`);
    }
  }
  const actual = bordersOf(engineFolder, all);
  for (const [i, piece] of all.entries())
    if (actual[i] !== piece.firstLine) throw new Error(`cut.tsv: wrong first line for ${piece.file}, expected ${actual[i]}`);
  checkIncludes(named, engineFolder, tailOf(engineFolder, all));
  const headers = (dir: string) => new Set(patchFiles(dir, false).filter(name => name.endsWith(".h")));
  const local = headers(engineFolder);
  for (const file of [...named, ...local]) {
    const path = join(engineFolder, file);
    checkIncludes(named, dirname(path), readFileSync(path, "utf8"));
  }
  const folder = mkdtempSync(join(tmpdir(), "engine-join-"));
  try {
    if (patched) {
      const replay = headers(patched);
      for (const file of new Set([...local, ...replay])) {
        if (dirname(file) === ".") continue;
        if (!local.has(file) || !replay.has(file)) throw new Error("missing nested header: " + file);
        if (!readFileSync(join(engineFolder, file)).equals(readFileSync(join(patched, file))))
          throw new Error(file + " differs from the patched header");
      }
      split(readFileSync(join(patched, "quickjs.c"), "utf8"), pieces(patched), folder);
    } else split(text, all, folder);
    for (const file of [...named, "quickjs.c", "cut.tsv"]) {
      const current = readFileSync(join(engineFolder, file), "utf8");
      if (readFileSync(join(folder, file), "utf8") !== (file === "cut.tsv" ? lf(current) : current))
        throw new Error(`${file} is another one after joining and cutting`);
    }
  } finally {
    rmSync(folder, { recursive: true });
  }
  console.log(`${all.length} pieces, ${text.split("\n").length - 1} lines`);
}

if (import.meta.main) {
  const [what, ...files] = process.argv.slice(2);
  if (what === "join" && files.length === 1) writeFileSync(files[0], engineText());
  else if (what === "patch" && files.length) patch(files);
  else if (what === "split" && files.length === 1) split(readFileSync(files[0], "utf8"), pieces(), engineFolder);
  else if (what === "check" && files.length <= 1) check(files[0]);
  else {
    console.error("usage: engine-join.ts join <file> | patch <patch>... | split <file> | check [patched-directory]");
    process.exit(1);
  }
}
