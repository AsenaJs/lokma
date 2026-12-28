import { describe, expect, test } from "bun:test";

const variantsOf = Object.getOwnPropertyDescriptor(Intl.Locale.prototype, "variants")!.get!;
const baseNameOf = Object.getOwnPropertyDescriptor(Intl.Locale.prototype, "baseName")!.get!;

describe("Intl.Locale", () => {
  test("asks the getter of the variants option once", () => {
    let asked = 0;
    const locale = new Intl.Locale("en", {
      get variants() {
        asked++;
        return "fonipa";
      },
    } as Intl.LocaleOptions);
    expect(locale.toString()).toBe("en-fonipa");
    expect(asked).toBe(1);
  });

  test("variants runs no method that the program has replaced", () => {
    const locale: any = new Intl.Locale("en-fonipa");
    const split = String.prototype.split;
    let calls = 0;
    String.prototype.split = function (this: string, ...args: any[]) {
      calls++;
      return split.apply(this, args as any);
    } as any;
    let variants: unknown;
    try {
      variants = locale.variants;
    } finally {
      String.prototype.split = split;
    }
    expect({ variants, calls }).toEqual({ variants: "fonipa", calls: 0 });
  });

  test("the getters of variants and baseName refuse another receiver", () => {
    expect(() => variantsOf.call({ baseName: "en-abcde" })).toThrow(TypeError);
    expect(() => baseNameOf.call({})).toThrow(TypeError);
  });

  test("variants does not follow a baseName of a subclass", () => {
    class Other extends Intl.Locale {
      get baseName() {
        return "en-abcde";
      }
    }
    expect((new Other("en-fonipa") as any).variants).toBe("fonipa");
  });
});
