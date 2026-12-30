const { TWO_AT, SAFE_AT, THREE_AT, CERT } = process.env as Record<string, string>;
for (const [at, protocol] of [[TWO_AT, "http2"], [SAFE_AT, "http1.1"]]) {
  const all = await Promise.all([1, 2, 3].map(() => fetch(at!, { protocol, tls: { ca: CERT } } as any).then(it => it.text(), error => error.code)));
  console.log(protocol, all);
}
