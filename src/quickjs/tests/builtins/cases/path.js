const path = load("node:path");

const describe = value => (typeof value === "string" ? JSON.stringify(value) : typeof value);
for (const [name, module] of Object.entries({ path, posix: path.posix, win32: path.win32 })) {
  print(`${name}: ${Object.keys(module).join()}`);
  for (const key of Object.keys(module)) print(`${name}.${key} ${describe(module[key])}`);
}
print(path === path.posix);
print(path.posix.win32 === path.win32 && path.win32.posix === path.posix && path.win32.win32 === path.win32);
print(path._makeLong === path.toNamespacedPath);
print(path.win32._makeLong === path.win32.toNamespacedPath);
print(Object.isFrozen(path));
const { writable, enumerable, configurable } = Object.getOwnPropertyDescriptor(path, "join");
print([writable, enumerable, configurable].join());

const failure = run => {
  try {
    return run();
  } catch (error) {
    return `${error.name} ${error.code} ${error.message}`;
  }
};
print(failure(() => path.matchesGlob(5, "a")));
print(failure(() => path.matchesGlob("a", {})));
print(failure(() => path.win32.matchesGlob(null, "a")));
print(`${path.matchesGlob.name} ${path.matchesGlob.length}`);
