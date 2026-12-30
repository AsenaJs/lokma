const build = (Bun as any)[[..."dliub"].reverse().join("")];
const given = JSON.parse(atob("W3siYW90Ijp0cnVlfSx7ImFvdE9yZGVyIjoieCJ9LHsidGFyZ2V0IjoiYnVuLWxpbnV4LXg2NCJ9LHsidGFyZ2V0IjoiYnVuLWxpbnV4LXg2NCIsImNvbXBpbGUiOmZhbHNlfV0="));
for (const options of given)
  try {
    await build({ entrypoints: ["./_nowhere.ts"], ...options });
    console.log("built");
  } catch (error: any) {
    console.log(error.name, error.message.split("\n")[0]);
  }
process.exit(0);
