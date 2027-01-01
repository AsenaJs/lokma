import { join, resolve } from "node:path";

const root = resolve(import.meta.dir, "../../..");
const paths = [root];
if (process.env.LOKMA) paths.push(join(process.env.LOKMA, "bun"));
const ts: typeof import("typescript") = require(require.resolve("typescript", { paths }));

function comments(path: string, text: string) {
  const source = ts.createSourceFile(path, text, ts.ScriptTarget.Latest);
  const ranges = new Map<number, number>();
  const pending = [source as import("typescript").Node];
  while (pending.length) {
    const node = pending.pop()!;
    if (ts.isJSDoc(node)) continue;
    if (!ts.isToken(node)) {
      for (const child of node.getChildren(source)) pending.push(child);
      continue;
    }
    for (const read of [ts.getLeadingCommentRanges, ts.getTrailingCommentRanges]) {
      for (const range of read(text, node.pos) ?? []) ranges.set(range.pos, range.end);
    }
  }
  let previous = ts.getShebang(text)?.length ?? 0;
  return [...ranges].sort(([a], [b]) => a - b).map(([start, end]) => {
    const line = source.getLineAndCharacterOfPosition(start).line + 1;
    const gap = text.slice(previous, start).trim().length !== 0;
    previous = end;
    return [line, text.slice(start, end), gap];
  });
}

const inputs: [string, string][] = await Bun.stdin.json();
console.log(JSON.stringify(inputs.map(([path, text]) => comments(path, text))));
