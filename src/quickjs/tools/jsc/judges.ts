/// Other engines' answers to the same programs. They change only with the program, so each is asked once and kept: known/<name of the judge>.tsv, key and answer.
import { appendFileSync, existsSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { cleanEnvironment, hub, keyOf, start, work, type Answer } from "./engine";

export const judges: Record<string, () => string> = {
  bun: () => process.execPath,
  lokma: () => process.env.LOKMA_TODAY ?? join(hub, ".cache/bin/lokma-latest"),
};

export async function askJudge(name: string, programs: string[], folder: string): Promise<(Answer | undefined)[]> {
  const binary = judges[name](), file = join(work, "known", `${name}.tsv`), known = new Map<string, string>();
  mkdirSync(join(work, "known"), { recursive: true });
  mkdirSync(folder, { recursive: true });
  if (existsSync(file)) for (const line of readFileSync(file, "utf8").split("\n")) if (line) known.set(line.slice(0, line.indexOf("\t")), line.slice(line.indexOf("\t") + 1));
  const unknown = [...new Set(programs.filter(text => !known.has(keyOf(text))))];
  for (let first = 0; first < unknown.length; first += 400) {
    const part = unknown.slice(first, first + 400), asked = join(folder, "asked.json");
    writeFileSync(asked, JSON.stringify(part));
    let at = 0;
    while (at < part.length) {
      const run = await start([binary, join(import.meta.dir, "judge.js"), asked, String(at)], cleanEnvironment({ LIMIT_SECONDS: "120" }));
      const said = run.out.split("\n").filter(line => line.startsWith("\u0001")).map(line => line.slice(1));
      for (const line of said) {
        const [i, how, text] = JSON.parse(line) as [number, string, string];
        const row = `${how}\t${text}`;
        known.set(keyOf(part[i]), row);
        appendFileSync(file, `${keyOf(part[i])}\t${row}\n`);
      }
      const next = said.length ? JSON.parse(said.at(-1)!)[0] + 1 : at;
      if (next >= part.length) break;
      const row = `crash\tthe judge ended with ${run.code}`;
      known.set(keyOf(part[next]), row);
      appendFileSync(file, `${keyOf(part[next])}\t${row}\n`);
      at = next + 1;
    }
  }
  return programs.map(text => {
    const row = known.get(keyOf(text));
    if (row === undefined) return undefined;
    const tab = row.indexOf("\t");
    return { how: row.slice(0, tab) as Answer["how"], text: row.slice(tab + 1) };
  });
}
