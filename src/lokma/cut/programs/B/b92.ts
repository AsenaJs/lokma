const build = (Bun as any)[[..."dliub"].reverse().join("")];
const given = JSON.parse(atob("W3siYW90Ijp0cnVlfSx7ImFvdE9yZGVyIjoieCJ9LHsidGFyZ2V0IjoiYnVuLWxpbnV4LXg2NCJ9XQ=="));
for (const options of given)
  try {
    await build({ entrypoints: [], ...options });
    console.log("built");
  } catch (error: any) {
    console.log(error.name, error.message);
  }
process.exit(0);
