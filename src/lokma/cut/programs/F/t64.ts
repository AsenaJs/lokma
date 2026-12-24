for (const name of ["SIGUSR1", "SIGUSR2"] as const) process.on(name, told => console.log("heard", told));
process.kill(process.pid, "SIGUSR2");
setTimeout(() => {}, 100);
