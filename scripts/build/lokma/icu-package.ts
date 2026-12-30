/**
 * `bun scripts/build/lokma/icu-package.ts <output folder> [macho]` makes the data package of `src/icu` for the build with
 * quickjs-ng from ICU's package inside the bun that runs it, and writes `icu_items.bin` and `icu_items.S`.
 * `src/icu/sys/lokma_package.rs` reads what they hold. The data are ICU 79.1's, of Unicode, Inc., under the Unicode License v3
 * (https://www.unicode.org/license.txt), which `LICENSE.md` names. Nothing is downloaded. `macho` writes the assembly for
 * macOS, where all of it lies in one section. A bun for macOS has no such package: there LOKMA_ICU_FROM names the
 * file of a bun for Linux, which is only read.
 *
 * Every item is a zstd frame of its own, with the last bytes of the package's dictionary as raw content, and has its own
 * section. A table lists the items of a language, one more the items that all share, and one the languages. A reference
 * is a 32-bit offset from its own place, and 0 stands for a section that was left out.
 */
import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { promisify } from "node:util";
import { constants, zstdCompress, zstdDecompressSync } from "node:zlib";
import { writeOutputs } from "../../../src/codegen/generator.ts";

const icuVersion = "79";
const bunVersion = "1.5.0";
const itemsHash = "a9abb657cc9560a6601e5ba2b8cb9e35527c9abc3dd93b49b78b33dab3e8d6b7";

const prefix = `icudt${icuVersion}l/`;
const compiledIn = new Set(["coll/ucadata.icu", "uts46.nrm"]);
const packageDictionaryBytes = 131072;
const dictionaryBytes = 32768;
const compressionLevel = 22;
const atOnce = 8;

const zstdMagic = Buffer.from([0x28, 0xb5, 0x2f, 0xfd]);
const dictionaryMagic = Buffer.from([0x37, 0xa4, 0x30, 0xec]);
const headerAfterItsSize = Buffer.from([0xda, 0x27, 20, 0, 0, 0, 0, 0, 2, 0]);

type Item = { name: string; bytes: Buffer };

const [output, format] = process.argv.slice(2);
if (output === undefined || (format !== undefined && format !== "macho")) {
  throw new Error("usage: bun scripts/build/lokma/icu-package.ts <output folder> [macho]");
}
const isMachO = format === "macho";
const from = process.env.LOKMA_ICU_FROM || process.execPath;

function otherIcu(found: string): Error {
  return new Error(
    `${from}: ${found}. The build takes ICU's data from the bun that runs it, and needs those of ICU ` +
      `${icuVersion} as bun ${bunVersion} has them: run the build with bun ${bunVersion} (this is ${Bun.version}).`,
  );
}

function packageEntries(binary: Buffer): { name: string; start: number; end: number | undefined }[] {
  for (let at = binary.indexOf("CmnD"); at >= 0; at = binary.indexOf("CmnD", at + 1)) {
    const header = at - 12;
    if (header < 0 || !binary.subarray(header + 2, at).equals(headerAfterItsSize)) continue;
    const toc = header + binary.readUInt16LE(header);
    const count = binary.readUInt32LE(toc);
    if (count === 0 || toc + 4 + 8 * count > binary.length) continue;
    const offset = (index: number, field: number) => toc + binary.readUInt32LE(toc + 4 + 8 * index + 4 * field);
    const entries = Array.from({ length: count }, (_, index) => {
      const name = offset(index, 0);
      return {
        name: binary.toString("latin1", name, binary.indexOf(0, name)),
        start: offset(index, 1),
        end: index + 1 < count ? offset(index + 1, 1) : undefined,
      };
    });
    if (!entries[0]!.name.startsWith("icudt")) continue;
    if (!entries.every(entry => entry.name.startsWith(prefix))) throw otherIcu(`ICU's data are ${entries[0]!.name}`);
    return entries;
  }
  throw otherIcu("no package of ICU's data is in it");
}

function frameLength(binary: Buffer, start: number): number {
  const descriptor = binary[start + 4]!;
  const singleSegment = (descriptor & 0x20) !== 0;
  const sizeFlag = descriptor >> 6;
  let at = start + 5 + (singleSegment ? 0 : 1) + [0, 1, 2, 4][descriptor & 3]!;
  at += sizeFlag === 0 ? Number(singleSegment) : [0, 2, 4, 8][sizeFlag]!;
  for (;;) {
    const block = binary.readUIntLE(at, 3);
    at += 3 + (((block >> 1) & 3) === 1 ? 1 : block >> 3);
    if (block & 1) return at + (descriptor & 4) - start;
  }
}

function isItem(bytes: Buffer): boolean {
  return bytes[2] === 0xda && bytes[3] === 0x27;
}

function packageDictionary(binary: Buffer, frames: Buffer[]): Buffer {
  for (let at = binary.indexOf(dictionaryMagic); at >= 0; at = binary.indexOf(dictionaryMagic, at + 1)) {
    const dictionary = binary.subarray(at, at + packageDictionaryBytes);
    try {
      if (frames.slice(0, 40).every(frame => isItem(zstdDecompressSync(frame, { dictionary })))) return dictionary;
    } catch {}
  }
  throw otherIcu("the dictionary of ICU's data is not in it");
}

function unpackedItems(binary: Buffer): { items: Item[]; dictionary: Buffer } {
  const stored = packageEntries(binary).map(({ name, start, end }) => {
    const isFrame = binary.subarray(start, start + 4).equals(zstdMagic);
    if (!isFrame && end === undefined) throw otherIcu(`the length of ${name} is not known`);
    return { name, isFrame, bytes: binary.subarray(start, isFrame ? start + frameLength(binary, start) : end) };
  });
  const dictionary = packageDictionary(
    binary,
    stored.filter(item => item.isFrame).map(item => item.bytes),
  );
  const items = stored.map(({ name, isFrame, bytes }) => {
    const item = isFrame ? zstdDecompressSync(bytes, { dictionary }) : bytes;
    if (!isItem(item)) throw otherIcu(`${name} is not an item of ICU`);
    return { name, bytes: item };
  });
  return { items, dictionary };
}

function hashOf(items: Item[]): string {
  const hash = createHash("sha256");
  const length = Buffer.alloc(4);
  for (const { name, bytes } of items) {
    for (const part of [Buffer.from(name, "latin1"), bytes]) {
      length.writeUInt32LE(part.length);
      hash.update(length).update(part);
    }
  }
  return hash.digest("hex");
}

async function packed(items: Item[], dictionary: Buffer): Promise<Buffer[]> {
  const compress = promisify(zstdCompress);
  const frames = new Array<Buffer>(items.length);
  let next = 0;
  await Promise.all(
    Array.from({ length: atOnce }, async () => {
      while (next < items.length) {
        const index = next++;
        const { bytes } = items[index]!;
        frames[index] = await compress(bytes, {
          dictionary,
          params: {
            [constants.ZSTD_c_compressionLevel]: compressionLevel,
            [constants.ZSTD_c_contentSizeFlag]: 1,
            [constants.ZSTD_c_dictIDFlag]: 0,
          },
        });
      }
    }),
  );
  return frames;
}

/** `name` is without the prefix. */
type Packed = { name: string; symbol: string; offset: number; length: number };

function symbolOf(name: string): string {
  const [file, folder = "root"] = name.split("/").reverse();
  const symbol = `lokma_icu_item_${folder}_${file!.replace(/\.[^.]*$/, "")}`;
  if (!/^\w+$/.test(symbol)) throw new Error(`${name} does not make a symbol`);
  return symbol;
}

function section(symbol: string, alignment: number, body: string[]): string[] {
  if (isMachO) {
    return [`.balign ${alignment}`, `.globl _${symbol}`, `.private_extern _${symbol}`, `_${symbol}:`, ...body];
  }
  return [
    `.section .rodata.${symbol},"a",%progbits`,
    `.balign ${alignment}`,
    `.globl ${symbol}`,
    `.hidden ${symbol}`,
    `.type ${symbol},%object`,
    `${symbol}:`,
    ...body,
    `.size ${symbol}, . - ${symbol}`,
  ];
}

const global = (symbol: string) => (isMachO ? `_${symbol}` : symbol);
const local = (symbol: string, index: number) => `${isMachO ? "L" : ".L"}${symbol}.${index}`;

function itemTable(symbol: string, items: Packed[]): string[] {
  return section(symbol, 4, [
    `.long ${items.length}`,
    ...items.map(
      (item, index) =>
        `.long ${global(item.symbol)} - .\n.long ${item.length}\n.long ${local(symbol, index)} - .\n.long ${item.name.length}`,
    ),
    ...items.map((item, index) => `${local(symbol, index)}: .ascii "${item.name}"`),
  ]);
}

function assembly(items: Packed[], dictionaryOffset: number): string {
  const inRoot = new Set(items.map(item => item.name));
  const languages = new Map<string, Packed[]>();
  const shared: Packed[] = [];
  for (const item of items) {
    const language = /(?:^|\/)([a-z]{2,3})(?:_[^/]*)?\.res$/.exec(item.name)?.[1];
    if (language === undefined || !inRoot.has(`${language}.res`)) shared.push(item);
    else if (languages.has(language)) languages.get(language)!.push(item);
    else languages.set(language, [item]);
  }
  const codes = [...languages.keys()].sort();
  const data = (symbol: string, alignment: number, offset: number, length: number) =>
    section(symbol, alignment, [`.incbin "icu_items.bin", ${offset}, ${length}`]);
  return [
    isMachO ? ".section __TEXT,__const" : `.section .note.GNU-stack,"",%progbits`,
    ...items.flatMap(item => data(item.symbol, 1, item.offset, item.length)),
    ...codes.flatMap(code => itemTable(`lokma_icu_language_${code}`, languages.get(code)!)),
    ...itemTable("lokma_icu_shared", shared),
    ...section("lokma_icu_languages", 4, [
      `.long ${codes.length}`,
      ...codes.map(
        code => `.ascii "${code}${"\\0".repeat(4 - code.length)}"\n.long ${global(`lokma_icu_language_${code}`)} - .`,
      ),
    ]),
    ...data("lokma_icu_dictionary", 1, dictionaryOffset, dictionaryBytes),
    ...(isMachO ? [".subsections_via_symbols"] : []),
    "",
  ].join("\n");
}

const { items, dictionary } = unpackedItems(readFileSync(from));
const hash = hashOf(items);
if (hash !== itemsHash) throw otherIcu(`ICU's data hash to ${hash}`);

const kept = items
  .map(({ name, bytes }) => ({ name: name.slice(prefix.length), bytes }))
  .filter(item => !compiledIn.has(item.name));
const rawDictionary = dictionary.subarray(dictionary.length - dictionaryBytes);
const frames = await packed(kept, rawDictionary);

let offset = 0;
const placed = kept.map(({ name }, index) => {
  const item = { name, symbol: symbolOf(name), offset, length: frames[index]!.length };
  offset += item.length;
  return item;
});
if (new Set(placed.map(item => item.symbol)).size !== placed.length) throw new Error("two items make one symbol");

writeOutputs(
  new Map<string, string | Uint8Array>([
    [join(output, "icu_items.bin"), Buffer.concat([...frames, rawDictionary])],
    [join(output, "icu_items.S"), assembly(placed, offset)],
  ]),
);
