const signal = AbortSignal.timeout(20);
for (let i = 0; i < 12; i++) signal.addEventListener("abort", () => {});
