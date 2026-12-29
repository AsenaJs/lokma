import { spawn } from "node:child_process";
import { X509Certificate } from "node:crypto";
import { certificate, command } from "./lib.ts";

const [file, ...rest] = command(process.argv[2]!);
const child = spawn(file!, rest, { stdio: ["ignore", "inherit", "inherit", "ipc"], serialization: "advanced" });
child.send({ it: new X509Certificate(certificate().cert) } as any);
child.on("exit", code => process.exit(code ?? 1));
