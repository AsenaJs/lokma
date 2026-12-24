import { connect } from "node:quic";
const session: any = await connect({ address: "127.0.0.1", port: 1 } as any);
session.closed?.catch(() => {});
console.log(typeof session);
process.exit(0);
