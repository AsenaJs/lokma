# Air in gate 8

Run from the QuickJS source root under the same resource limits as the B3 gate. The full gate runs plain native x64 and then sanitized native x64 and emulated arm64 before the B3 generators and replay checks. The encoding suite remains a separate x64 unit.

The standalone command uses the native host unless ARCHS is set. Each target runs the whole registered Air suite with -O0, -O1 and -O2. Some tests deliberately select their own levels. A real arm64 host can run the native Air subcommand. The full B3 gate requires an x64 host.

```sh
JOBS=2 MODE=asan ARCHS="x64 arm64" limited run bash tests/jsc/gate8-b3.sh air
```

The emulator uses the four files listed in [emulator.sha256](emulator.sha256). The joined B3 tree supplies these files under tests/jsc. For a standalone snapshot, point GATE8_EMULATOR_ROOT at the provisioned directory containing the same layout. The gate verifies the files before compiling. No download occurs.

Set OUT to retain logs in MODE/ARCH/air-native or MODE/ARCH/air-emulated. The summary and directory identify the target and backend. The unit shell cannot identify the simulated processor from host compiler macros. The emulator runs one worker because its register state is global. It intercepts the cold C helper, bounds instruction fetches to the current executable allocation and checks the saved registers and stack on return. It is a test interpreter for trusted generated code. Its memory accesses use host addresses. Alignment instrumentation is disabled for the interpreter translation unit only.
