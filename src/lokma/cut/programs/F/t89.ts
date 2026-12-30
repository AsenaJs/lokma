import * as all from "./t90.ts";
for (const name in all) (process as any).on(name, (all as any)[name]);
