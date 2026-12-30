import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, isLinux, tempDir } from "harness";
import { join } from "node:path";

const zones = ["Pacific/Chuuk", "Indian/Mayotte", "Europe/Stockholm", "Asia/Aden", "America/Grenada"];

const program = `
  const at = -1619143385444;
  const zone = process.argv[2];
  const answer = [
    new Date(at).getTimezoneOffset(),
    Temporal.Instant.fromEpochMilliseconds(at).toZonedDateTimeISO(zone).offset,
  ];
  for (const language of ["en-US", "de-DE"]) {
    const format = new Intl.DateTimeFormat(language, { timeZone: zone, timeZoneName: "longOffset" });
    answer.push(format.formatToParts(at).find(part => part.type === "timeZoneName").value);
  }
  console.log(answer.join(" "));
`;

const expected: Record<string, string> = {
  "Pacific/Chuuk": "-600 +10:00 GMT+10:00 GMT+10:00",
  "Indian/Mayotte": "-150 +02:30 GMT+02:30 GMT+02:30",
  "Europe/Stockholm": "-120 +02:00 GMT+02:00 GMT+02:00",
  "Asia/Aden": "-186 +03:06:52 GMT+03:06:52 GMT+03:06:52",
  "America/Grenada": "240 -04:00 GMT-04:00 GMT-04:00",
};

function falseZoneFile() {
  const file = Buffer.alloc(54);
  file.write("TZif");
  file.writeUInt32BE(1, 36);
  file.writeUInt32BE(4, 40);
  file.writeInt32BE(5 * 3600, 44);
  file.write("XXX", 50);
  return file;
}

const files = Object.fromEntries(zones.map(zone => [`zoneinfo/${zone}`, falseZoneFile()]));

async function outputOf(command: string[], timeZone: string) {
  await using proc = Bun.spawn(command, { env: { ...bunEnv, TZ: timeZone }, stdout: "pipe", stderr: "pipe" });
  const [out, err, code] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  return { out: out.trim(), code, err: code === 0 ? "" : err };
}

const unshare = ["unshare", "--user", "--map-root-user", "--mount"];
const canMount =
  isLinux &&
  Bun.which("unshare") !== null &&
  Bun.spawnSync([...unshare, "mount", "-t", "tmpfs", "tmpfs", "/mnt"]).exitCode === 0;

describe.skipIf(!isLinux)("the zones that the program carries go before the files of the system", () => {
  test.each(zones)("a path in TZ to another file of %s", async zone => {
    using folder = tempDir("own-time-zones", { "program.js": program, ...files });
    const result = await outputOf(
      [bunExe(), join(String(folder), "program.js"), zone],
      join(String(folder), "zoneinfo", zone),
    );
    expect(result).toEqual({ out: expected[zone], code: 0, err: "" });
  });

  test.skipIf(!process.versions.jit)("a path that only ends in zoneinfo is a file like any other", async () => {
    using folder = tempDir("own-time-zones", {
      "program.js": `console.log(new Date(0).getTimezoneOffset())`,
      "myzoneinfo/Europe/Berlin": falseZoneFile(),
    });
    const result = await outputOf(
      [bunExe(), join(String(folder), "program.js")],
      join(String(folder), "myzoneinfo/Europe/Berlin"),
    );
    expect(result).toEqual({ out: "-300", code: 0, err: "" });
  });

  test("posix/ and right/ name the zone that follows them", async () => {
    using folder = tempDir("own-time-zones", {
      "program.js": `console.log(new Date(0).getTimezoneOffset(), Temporal.Now.timeZoneId(), new Intl.DateTimeFormat().resolvedOptions().timeZone)`,
    });
    const program = [bunExe(), join(String(folder), "program.js")];
    for (const timeZone of ["right/Asia/Tokyo", "posix/Asia/Tokyo", "/nowhere/zoneinfo/right/Asia/Tokyo"]) {
      expect(await outputOf(program, timeZone)).toEqual({ out: "-540 Asia/Tokyo Asia/Tokyo", code: 0, err: "" });
    }
  });

  test("UTC is UTC whatever a folder in TZDIR says", async () => {
    using folder = tempDir("own-time-zones", {
      "program.js": `console.log(new Date(0).getTimezoneOffset())`,
      "Etc/UTC": falseZoneFile(),
    });
    await using proc = Bun.spawn([bunExe(), join(String(folder), "program.js")], {
      env: { ...bunEnv, TZ: "Etc/UTC", TZDIR: String(folder) },
      stdout: "pipe",
    });
    expect((await proc.stdout.text()).trim()).toBe("0");
  });

  test.skipIf(!canMount || !process.versions.jit)(
    "a copy as /etc/localtime counts as the file says, for every zone",
    async () => {
      const names = [...Intl.supportedValuesOf("timeZone"), "Etc/GMT-3", "Etc/GMT+12"];
      using folder = tempDir("own-time-zones", {
        "names": names.join("\n") + "\n",
        "program.js": `
          const times = [-3786825600000, -2524521600000, -1619143385444, -757382400000, 157766400000, 1909958400000];
          console.log(times.map(time => new Date(time).getTimezoneOffset()).join(" "));
        `,
        "compare.sh": `
          set -e
          mount -t tmpfs tmpfs /etc
          while read -r zone; do
            [ -f "/usr/share/zoneinfo/$zone" ] || continue
            rm -f /etc/localtime
            cp "/usr/share/zoneinfo/$zone" /etc/localtime
            cp "/usr/share/zoneinfo/$zone" "$1/file"
            copied=$(env -u TZ "$2" "$1/program.js")
            said=$(TZ="$1/file" "$2" "$1/program.js")
            [ "$copied" = "$said" ] || echo "$zone: $copied, the file says $said"
            echo . >> "$1/count"
          done < "$1/names"
        `,
      });
      const root = String(folder);
      await using proc = Bun.spawn([...unshare, "sh", join(root, "compare.sh"), root, bunExe()], {
        env: bunEnv,
        stdout: "pipe",
        stderr: "pipe",
      });
      const [out, err, code] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
      expect({ out, err, code }).toEqual({ out: "", err: "", code: 0 });
      expect((await Bun.file(join(root, "count")).text()).split("\n").length).toBeGreaterThan(400);
    },
    120_000,
  );

  test.skipIf(!canMount).each([
    ["whose target does not exist", "mount -t tmpfs tmpfs /usr/share/zoneinfo"],
    ["that leads back to itself", "mkdir -p /etc/zoneinfo/Asia && ln -sfn /etc/zoneinfo/Asia/Tokyo /etc/localtime && ln -s /etc/localtime /etc/zoneinfo/Asia/Tokyo"],
  ])("a link as /etc/localtime %s is UTC, whatever it is called", async (_, breakIt) => {
    const script = `mount -t tmpfs tmpfs /etc && ln -s /usr/share/zoneinfo/Asia/Tokyo /etc/localtime && ${breakIt} && exec env -u TZ "$1" -e "$2"`;
    const program = `console.log(new Date(0).getTimezoneOffset(), Temporal.Now.timeZoneId(), new Intl.DateTimeFormat("en-US", { timeZoneName: "longOffset" }).format(0))`;
    await using proc = Bun.spawn([...unshare, "sh", "-c", script, "sh", bunExe(), program], {
      env: bunEnv,
      stdout: "pipe",
      stderr: "pipe",
    });
    const [out, err, code] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
    expect({ out: out.trim(), code, err: code === 0 ? "" : err }).toEqual({
      out: "0 UTC 1/1/1970, GMT+00:00",
      code: 0,
      err: "",
    });
  });

  test.skipIf(!canMount).each(zones)("another /usr/share/zoneinfo/%s", async zone => {
    using folder = tempDir("own-time-zones", { "program.js": program, ...files });
    const result = await outputOf(
      [
        ...unshare,
        "sh",
        "-c",
        'mount --bind "$1" /usr/share/zoneinfo && exec "$2" "$3" "$4"',
        "sh",
        join(String(folder), "zoneinfo"),
        bunExe(),
        join(String(folder), "program.js"),
        zone,
      ],
      zone,
    );
    expect(result).toEqual({ out: expected[zone], code: 0, err: "" });
  });
});
