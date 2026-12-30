/**
 * The places of the object files that the linker filled in, for the check that none is lost: `cut-tables.ts` either makes a reference of
 * each, or says here why it needs none.
 */
import type { Reference } from "./cut-tables.ts";

/** Why nothing has to be written at a place when the parts of the runtime move. */
export type Reason =
  | "the name is not there"
  | "it leads to what never moves"
  | "a distance in the memory of a thread"
  | "the linker wrote other instructions for a thread local"
  | "the other half of an entry of the table of addresses";

export class SettledPlaces {
  readonly #reasons = new Map<number, Reason>();

  note(place: number, reason: Reason): void {
    this.#reasons.set(place, reason);
  }

  has(place: number): boolean {
    return this.#reasons.has(place);
  }

  toString(): string {
    const counts = new Map<Reason, number>();
    for (const reason of this.#reasons.values()) counts.set(reason, (counts.get(reason) ?? 0) + 1);
    return [...counts].map(([reason, count]) => `${count} ${reason}`).join(", ");
  }
}

/**
 * The offsets in a section at `start` that its object leaves to the linker, and for which there is neither a reference nor a reason.
 * `before` is how many bytes in front of one its reference may stand: the linker of x64 makes shorter instructions.
 */
export function lostPlaces(
  offsets: Iterable<number>,
  start: number,
  { references, settled, before }: { references: readonly Pick<Reference, "offset" | "kind">[]; settled: SettledPlaces; before: number },
): number[] {
  const known = new Set(references.flatMap(({ offset, kind }) => (kind === markKind ? [] : [offset])));
  return [...offsets].filter(offset => {
    if (settled.has(start + offset)) return false;
    for (let at = offset; at >= offset - before; at--) if (known.has(at)) return false;
    return true;
  });
}

/** `Kind.Mark` in `cut-tables.ts`. */
const markKind = 4;
