const mine = JSON.parse(process.env.DATA!).tls;
export const port = Number(process.env.PORT);
export { mine as tls };
