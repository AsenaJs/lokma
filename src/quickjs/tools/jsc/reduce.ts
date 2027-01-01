/// A program as text, cut smaller: no parser, only words and brackets, so it takes every program that an engine takes. Which cut still fails says the caller.
type Word = { text: string; kind: "name" | "number" | "text" | "mark"; mate: number };

const shape = /\s+|\/\/[^\n]*|\/\*[\s\S]*?\*\/|"(?:\\[\s\S]|[^"\\])*"|'(?:\\[\s\S]|[^'\\])*'|`(?:\\[\s\S]|[^`\\])*`|0[xXbBoO][\da-fA-F]+n?|(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?n?|[\p{ID_Start}$_#][\p{ID_Continue}$\u200c\u200d]*|>>>=|\.\.\.|===|!==|\*\*=|<<=|>>=|>>>|&&=|\|\|=|\?\?=|=>|==|!=|<=|>=|&&|\|\||\?\?|\?\.|\+\+|--|\+=|-=|\*=|\/=|%=|&=|\|=|\^=|<<|>>|\*\*|[\s\S]/gu;

export function words(text: string): Word[] {
  const all: Word[] = [], open: number[] = [];
  for (const [each] of text.matchAll(shape)) {
    if (/^\s/.test(each) || /^\/[/*]/.test(each)) continue;
    const kind = /^["'`]/.test(each) ? "text" : /^\.?\d/.test(each) ? "number" : /^[\p{ID_Start}$_#]/u.test(each) ? "name" : "mark";
    const at = all.push({ text: each, kind, mate: -1 }) - 1;
    if ("([{".includes(each)) open.push(at);
    else if (")]}".includes(each) && open.length) {
      const from = open.pop()!;
      [all[from].mate, all[at].mate] = [at, from];
    }
  }
  return all;
}
export const write = (all: Word[]) => all.reduce((out, word, i) => {
  const before = all[i - 1];
  const apart = before && ((before.kind !== "mark" && word.kind !== "mark" && word.kind !== "text") || (before.kind === "mark" && word.kind === "mark" && /[+\-/<>&|=!?*.]$/.test(before.text) && /^[+\-/<>&|=!?*.]/.test(word.text)));
  return out + (apart ? " " : "") + word.text;
}, "");

/// Words from `from` up to `to` go, `by` comes.
export type Cut = { from: number; to: number; by: string };
export function apply(all: Word[], cuts: Cut[]): string {
  const out: Word[] = [];
  let at = 0;
  for (const cut of [...cuts].sort((a, b) => a.from - b.from)) {
    if (cut.from < at) continue;
    out.push(...all.slice(at, cut.from), ...(cut.by ? words(cut.by) : []));
    at = cut.to;
  }
  return write([...out, ...all.slice(at)]);
}

export function cuts(all: Word[]): Cut[] {
  const found: Cut[] = [], heads: boolean[] = all.map(() => false);
  all.forEach((word, i) => { if (word.text === "(" && word.mate > i && /^(for|while|await)$/.test(all[i - 1]?.text ?? "")) for (let k = i + 1; k < word.mate; k++) heads[k] = true; });
  const put = (from: number, to: number, by = "") => { if (from < to && !(heads[from] && heads[to - 1])) found.push({ from, to, by }); };
  const pieces = (from: number, to: number, mark: string) => {
    const edges = [from];
    for (let i = from; i < to; i++) {
      if (all[i].mate > i) { const block = all[i].text === "{" && mark === ";"; i = all[i].mate; if (block && !/^(else|catch|finally|while|[,).;(\[=?:+\-*/])/.test(all[i + 1]?.text ?? ")")) edges.push(i + 1); }
      else if (all[i].text === mark) edges.push(i + 1);
    }
    if (edges.at(-1) !== to) edges.push(to);
    for (let size = edges.length - 1; size >= 1; size = size >> 1) for (let k = 0; k + size < edges.length; k += size) {
      if (mark === "," && edges[k + size] === to && edges[k] > from) put(edges[k] - 1, to);
      else put(edges[k], edges[k + size]);
    }
  };
  pieces(0, all.length, ";");
  all.forEach((word, i) => {
    if (word.mate > i) {
      pieces(i + 1, word.mate, ";");
      pieces(i + 1, word.mate, ",");
      put(i, word.mate + 1);
      put(i, word.mate + 1, "0");
      if (word.text !== "[") found.push({ from: i, to: word.mate + 1, by: write(all.slice(i + 1, word.mate)) });
      let start = i;
      while (start > 0 && /^[\w$.]+$/.test(all[start - 1].text)) start--;
      if (start < i) { put(start, word.mate + 1); put(start, word.mate + 1, "0"); }
      if (all[word.mate + 1]?.text === "{" && all[word.mate + 1].mate > 0) { put(start, all[word.mate + 1].mate + 1); put(start, all[word.mate + 1].mate + 1, "0"); put(start, word.mate + 1); }
    }
    if (word.kind === "number" && !/^[01]n?$/.test(word.text)) {
      const value = Number(word.text.replace(/n$/, "")), big = word.text.endsWith("n") ? "n" : "";
      for (const by of [0, 1, 2, 10, Math.trunc(value / 2), Math.trunc(value * 0.9)]) if (by < value) found.push({ from: i, to: i + 1, by: by + big });
    }
    if (word.kind === "text" && word.text.length > 2) found.push({ from: i, to: i + 1, by: '""' });
    if (word.kind !== "mark" || word.mate < 0) {
      put(i, i + 1);
      put(i, i + 2);
      put(i, i + 3);
      if (word.kind === "name") put(i, i + 1, "0");
    }
  });
  const seen = new Set<string>();
  return found.filter(cut => cut.to <= all.length && !seen.has(`${cut.from} ${cut.to} ${cut.by}`) && seen.add(`${cut.from} ${cut.to} ${cut.by}`));
}

/// Smaller and smaller until no cut is left that still fails, or the time is over. `fails` gets many programs at once and answers for each.
export async function reduce(text: string, fails: (programs: string[]) => Promise<boolean[]>, until: number, told: (text: string) => void): Promise<{ text: string; whole: boolean }> {
  const refused = new Set<string>();
  for (;;) {
    const all = words(text), size = write(all).length;
    const fresh = cuts(all).map(cut => ({ cut, text: apply(all, [cut]) })).filter(each => each.text.length < size && !refused.has(each.text)).sort((a, b) => a.text.length - b.text.length);
    let next: string | undefined;
    for (let first = 0; first < fresh.length && !next; first += 160) {
      if (Date.now() > until) return { text, whole: false };
      const part = fresh.slice(first, first + 160), answers = await fails(part.map(each => each.text)), good = part.filter((_, i) => answers[i]);
      part.forEach((each, i) => { if (!answers[i]) refused.add(each.text); });
      if (!good.length) continue;
      const joined: string[] = [];
      for (let count = good.length; count > 1; count = count >> 1) joined.push(apply(all, good.slice(0, count).map(each => each.cut)), apply(all, good.slice(-count).map(each => each.cut)));
      const together = joined.length ? await fails(joined) : [];
      next = [good[0].text, ...joined.filter((_, i) => together[i])].sort((a, b) => a.length - b.length)[0];
    }
    if (next === undefined) return { text, whole: true };
    told(text = next);
  }
}
