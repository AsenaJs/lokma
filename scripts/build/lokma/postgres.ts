/**
 * A server that speaks enough of the Postgres wire protocol for `Bun.sql`: every query answers with rows of one table.
 */
const columns = [
  { name: "id", type: 23, value: (row: number) => row },
  { name: "name", type: 25, value: (row: number) => `User ${row}` },
  { name: "email", type: 25, value: (row: number) => `user${row}@example.com` },
  { name: "age", type: 23, value: (row: number) => 18 + (row % 50) },
  { name: "city", type: 25, value: (row: number) => ["Istanbul", "London", "Paris", "Berlin"][row % 4]! },
];

interface Session {
  pending: Buffer;
  started: boolean;
  statements: Map<string, string>;
  portals: Map<string, { query: string; formats: number[]; parameters: (Buffer | null)[] }>;
}

function message(type: string, ...parts: Buffer[]): Buffer {
  const body = Buffer.concat(parts);
  const head = Buffer.alloc(5);
  head.write(type, 0, "latin1");
  head.writeInt32BE(body.length + 4, 1);
  return Buffer.concat([head, body]);
}

function int16(value: number): Buffer {
  const out = Buffer.alloc(2);
  out.writeInt16BE(value);
  return out;
}

function int32(value: number): Buffer {
  const out = Buffer.alloc(4);
  out.writeInt32BE(value);
  return out;
}

const text = (value: string) => Buffer.from(value + "\0");

const ready = () => message("Z", Buffer.from("I"));

function description(): Buffer {
  return message(
    "T",
    int16(columns.length),
    ...columns.flatMap((column, at) => [
      text(column.name),
      int32(16384),
      int16(at + 1),
      int32(column.type),
      int16(column.type === 23 ? 4 : -1),
      int32(-1),
      int16(0),
    ]),
  );
}

function rows(query: string, parameters: (Buffer | null)[], formats: number[]): Buffer[] {
  const one = /\bwhere\b/i.test(query);
  const first = parameters[0];
  const asked = !first ? 1 : first.length === 4 && first[0] === 0 ? first.readInt32BE() : Number(first.toString()) || 1;
  const out: Buffer[] = [];
  const count = one ? 1 : 20;
  for (let at = 0; at < count; at++) {
    const row = one ? asked : at + 1;
    out.push(
      message(
        "D",
        int16(columns.length),
        ...columns.flatMap((column, index) => {
          const binary = (formats.length > 1 ? formats[index] : formats[0]) === 1;
          const value = column.value(row);
          const bytes = binary && typeof value === "number" ? int32(value) : Buffer.from(String(value));
          return [int32(bytes.length), bytes];
        }),
      ),
    );
  }
  out.push(message("C", text(`SELECT ${count}`)));
  return out;
}

function cursor(body: Buffer) {
  let at = 0;
  return {
    string() {
      const end = body.indexOf(0, at);
      const out = body.toString("utf8", at, end);
      at = end + 1;
      return out;
    },
    int16() {
      at += 2;
      return body.readInt16BE(at - 2);
    },
    int32() {
      at += 4;
      return body.readInt32BE(at - 4);
    },
    bytes(length: number) {
      at += length;
      return body.subarray(at - length, at);
    },
  };
}

function answer(session: Session, type: string, body: Buffer): Buffer[] {
  const read = cursor(body);
  switch (type) {
    case "P": {
      const name = read.string();
      session.statements.set(name, read.string());
      return [message("1")];
    }
    case "D": {
      const kind = String.fromCharCode(body[0]!);
      if (kind === "P") return [description()];
      const query = session.statements.get(body.toString("utf8", 1, body.length - 1)) ?? "";
      const count = new Set(query.match(/\$\d+/g)).size;
      return [message("t", int16(count), ...Array.from({ length: count }, () => int32(23))), description()];
    }
    case "B": {
      const portal = read.string();
      const query = session.statements.get(read.string()) ?? "";
      for (let left = read.int16(); left > 0; left--) read.int16();
      const parameters = Array.from({ length: read.int16() }, () => {
        const length = read.int32();
        return length < 0 ? null : read.bytes(length);
      });
      const formats = Array.from({ length: read.int16() }, () => read.int16());
      session.portals.set(portal, { query, formats, parameters });
      return [message("2")];
    }
    case "E": {
      const portal = session.portals.get(read.string())!;
      return rows(portal.query, portal.parameters, portal.formats);
    }
    case "Q":
      return [description(), ...rows(read.string(), [], []), ready()];
    case "C":
      return [message("3")];
    case "S":
      return [ready()];
    default:
      return [];
  }
}

export function postgres() {
  return Bun.listen<Session>({
    hostname: "127.0.0.1",
    port: 0,
    socket: {
      open(socket) {
        socket.data = { pending: Buffer.alloc(0), started: false, statements: new Map(), portals: new Map() };
      },
      data(socket, chunk) {
        const session = socket.data;
        let pending = Buffer.concat([session.pending, chunk]);
        const out: Buffer[] = [];
        while (pending.length >= (session.started ? 5 : 8)) {
          if (!session.started) {
            const length = pending.readInt32BE(0);
            if (pending.length < length) break;
            if (pending.readInt32BE(4) === 80877103) {
              out.push(Buffer.from("N"));
            } else {
              session.started = true;
              out.push(
                message("R", int32(0)),
                message("S", text("server_version"), text("17.0")),
                message("S", text("client_encoding"), text("UTF8")),
                message("K", int32(1), int32(1)),
                ready(),
              );
            }
            pending = pending.subarray(length);
            continue;
          }
          const length = pending.readInt32BE(1) + 1;
          if (pending.length < length) break;
          out.push(...answer(session, String.fromCharCode(pending[0]!), pending.subarray(5, length)));
          pending = pending.subarray(length);
        }
        session.pending = Buffer.from(pending);
        const reply = Buffer.concat(out);
        if (reply.length && socket.write(reply) !== reply.length) throw new Error("postgres: an answer was cut off");
      },
    },
  });
}
