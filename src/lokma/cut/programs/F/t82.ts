const signals = ["SIGUSR1", "SIGUSR2"] as const;
const heard: string[] = [];
for (const name of signals) process.on(name, told => heard.push(`of ${told}`));
["SIGUSR1", "SIGUSR2"].forEach((name, place) => process.once(name, () => heard.push(`each ${place}`)));
for (const name in { SIGUSR2: 1 }) process.on(name, () => heard.push("in"));
process.kill(process.pid, "SIGUSR1");
setTimeout(() => process.kill(process.pid, "SIGUSR2"), 50);
setTimeout(() => console.log(heard.join(", ")), 150);
