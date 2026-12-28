import { connect } from "node:quic";
for (const name of ["MORE", "LESS"]) {
  const options = JSON.parse(process.env[name]!);
  for (const key in options) if (options[key].length > 99) options[key] = Buffer.from(options[key]);
  try {
    const session: any = await connect({ address: "127.0.0.1", port: Number(process.env.PORT) } as any, options);
    const info = await session.opened;
    console.log(name, info.protocol, info.cipher, info.validationErrorCode, info.validationErrorReason);
    const other = session.peerCertificate;
    console.log(other?.subject, other?.checkHost?.("localhost"), other?.publicKey?.asymmetricKeyType);
    await session.close();
  } catch (error: any) {
    console.log(name, error.name, error.code, error.message);
  }
}
process.exit(0);
