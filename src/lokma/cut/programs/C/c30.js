const { cron } = Bun;
console.log(cron.parse("0 0 1 1 *", new Date(0)) instanceof Date);
const job = cron("* * * * *", () => {});
job.stop();
