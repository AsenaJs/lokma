/** ByteLengthQueuingStrategy and CountQueuingStrategy. */
import type { Brand } from "./shared";

const { createBrand, defineInterface, throwCalledWithoutNew, constructorOf, createFrom } =
  require("internal/webstreams/shared") as typeof import("./shared").default;

interface HighWaterMark {
  readonly highWaterMark: number;
}

/** Converts a QueuingStrategyInit. */
function toHighWaterMark(init: any): HighWaterMark {
  if (init != null && !$isObject(init)) $throwTypeError("The QueuingStrategyInit argument must be an object");
  const highWaterMark = init == null ? undefined : (init as any).highWaterMark;
  if (highWaterMark === undefined) $throwTypeError("QueuingStrategyInit requires a 'highWaterMark' member");
  return { highWaterMark: +highWaterMark };
}

/** The accessors of a strategy. Every strategy of a realm has the same `size` function. */
function define(constructor: Function, brand: Brand<HighWaterMark>, size: Function): void {
  const { name } = constructor;
  const strategyOf = (value: unknown): HighWaterMark => {
    const strategy = brand.of(value);
    if (strategy === undefined) throw $ERR_INVALID_THIS(name);
    return strategy;
  };
  defineInterface(
    constructor,
    {
      constructor,
      get highWaterMark(): number {
        return strategyOf(this).highWaterMark;
      },
      get size(): Function {
        strategyOf(this);
        return size;
      },
    } as { constructor: Function },
    value => {
      const strategy = brand.of(value);
      return strategy && { highWaterMark: strategy.highWaterMark };
    },
  );
}

const byteLengths: Brand<HighWaterMark> = createBrand();
const counts: Brand<HighWaterMark> = createBrand();

const ByteLengthQueuingStrategy = constructorOf(
  {
    ByteLengthQueuingStrategy(this: Function | undefined, init: unknown) {
      if (this === undefined) throwCalledWithoutNew("ByteLengthQueuingStrategy");
      if ($argumentCount() < 1) $throwTypeError("Not enough arguments");
      const strategy = toHighWaterMark(init);
      const object = createFrom(this, ByteLengthQueuingStrategy.prototype);
      byteLengths.attach(object, strategy);
      return object;
    },
  }.ByteLengthQueuingStrategy,
);

const CountQueuingStrategy = constructorOf(
  {
    CountQueuingStrategy(this: Function | undefined, init: unknown) {
      if (this === undefined) throwCalledWithoutNew("CountQueuingStrategy");
      if ($argumentCount() < 1) $throwTypeError("Not enough arguments");
      const strategy = toHighWaterMark(init);
      const object = createFrom(this, CountQueuingStrategy.prototype);
      counts.attach(object, strategy);
      return object;
    },
  }.CountQueuingStrategy,
);

const byteLengthSize = {
  size(chunk: any): unknown {
    return chunk.byteLength;
  },
}.size;
const countSize = {
  size(): number {
    return 1;
  },
}.size;

define(ByteLengthQueuingStrategy, byteLengths, byteLengthSize);
define(CountQueuingStrategy, counts, countSize);

export default { ByteLengthQueuingStrategy, CountQueuingStrategy };
