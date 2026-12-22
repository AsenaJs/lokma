/**
 * What JavaScript sees of a class without an instance. `shapes.json` has it for the classes of Bun 1.5.0:
 *
 *     bun shape.ts > shapes.json
 */
export const classes = ["Event", "CustomEvent", "ErrorEvent", "CloseEvent", "Headers", "MIMEParams", "MIMEType"];
/** These call Rust instead of throwing. */
const callable = ["MIMEParams", "MIMEType"];

export function shapeOf(constructor: any): string[] {
  const lines: string[] = [];
  const thrownBy = (body: () => unknown) => {
    try {
      return `returned ${typeof body()}`;
    } catch (error: any) {
      return `${error.name} ${error.code}: ${error.message}`;
    }
  };
  const describe = (value: unknown) =>
    typeof value === "function"
      ? `function ${JSON.stringify(value.name)} ${value.length} ${Object.getOwnPropertyNames(value)}`
      : `${typeof value} ${typeof value === "object" ? "" : String(value)}`;
  const parentOf = (object: object) => {
    const parent = Object.getPrototypeOf(object);
    if (parent === Function.prototype) return "Function.prototype";
    return typeof parent === "function" ? parent.name : `${parent.constructor.name}.prototype`;
  };
  for (const [side, object] of Object.entries({ constructor, prototype: constructor.prototype })) {
    lines.push(`${side} inherits from ${parentOf(object)}`);
    for (const key of Reflect.ownKeys(object)) {
      const { value, get, set, ...attributes } = Object.getOwnPropertyDescriptor(object, key)!;
      const name = `${side} ${String(key)}`;
      const flags = Object.entries(attributes).flatMap(([flag, on]) => (on ? [flag] : []));
      lines.push(`${name}: ${flags}`);
      for (const [kind, member] of Object.entries({ value, get, set })) {
        if (member === undefined) continue;
        lines.push(`${name}: ${kind} ${describe(member)}`);
        if (side === "prototype" && key !== "constructor" && typeof member === "function")
          lines.push(`${name}: ${kind} of another object ${thrownBy(() => member.call({}))}`);
      }
    }
  }
  if (!callable.includes(constructor.name)) lines.push(`without new: ${thrownBy(() => constructor())}`);
  return lines;
}

if (import.meta.main) {
  const { MIMEParams, MIMEType } = await import("node:util");
  const all: Record<string, unknown> = { Event, CustomEvent, ErrorEvent, CloseEvent, Headers, MIMEParams, MIMEType };
  console.log(JSON.stringify(Object.fromEntries(classes.map(name => [name, shapeOf(all[name])])), null, 2));
}
