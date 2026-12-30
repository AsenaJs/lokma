const { SAFE_AT, CERT } = process.env as Record<string, string>;
process.env.NODE_TLS_REJECT_UNAUTHORIZED = "1";
const refused = await fetch(SAFE_AT!, { keepalive: false, tls: { ca: CERT, checkServerIdentity: () => new Error("not this one") } }).catch(error => error);
console.log(refused.message);
const seen: unknown[] = [];
const response = await fetch(SAFE_AT!, { tls: { ca: CERT, checkServerIdentity: (host: string, cert: any) => void seen.push(host, cert.subject.CN, cert.raw.length > 0) } });
console.log(response.status, await response.text(), seen);
