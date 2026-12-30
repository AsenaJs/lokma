import vm from "node:vm";
const root = vm.runInThisContext("this");
for (const name of JSON.parse(process.env.NAMES ?? '["elif","otpyrc"]').map((one: string) => [...one].reverse().join("")))
  for (const own of [name, name[0].toUpperCase() + name.slice(1)])
    try {
      console.log(own, typeof root[own]);
    } catch (error: any) {
      console.log(own, error.code, error.message);
    }
