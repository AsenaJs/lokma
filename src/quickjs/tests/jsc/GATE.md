# JSC regression gate

Source the project tools/env.sh, set OUT to a fresh absolute directory and run
`python3 -I src/quickjs/tests/jsc/gate.py src/quickjs/jsc/jit/RegisterSet.c`
from the repository root. Pass every changed path as a separate argument, including
deleted paths. The gate keeps one log per suite under OUT and exits nonzero for
invalid input, inventory errors or any failed suite.

Register each driver in `registry` in gate.py. A suite normally pairs a C file
with a Bash script of the same name. Shared helpers take explicit arguments.
Source patterns match paths under src/quickjs/jsc without the last extension.
Test patterns start with tests/jsc/ and include the extension. The shell also
selects canonical paths from each .sources file. Repeated entries are invalid. Shared source changes can select
several suites. The gate reports unmapped paths and checks the JIT defaults and
both link orders of the options override for them.

The inventory checks shell scripts, shell manifests, flags, Python and JS/TS
programs and every C driver or helper. List supporting programs explicitly. When both.sh
is installed, its units.tsv owns the listed engine scripts. Its own checks
validate their prerequisites. The gate accepts direct sh and bash invocations,
including the marks output setup and the bindings output argument. It rejects
ambiguous commands. HOST_INPUTS lists the engine and glue changes that also
select host_fields. The gate runs the other regressions independently.

B3 replay must report a matching comparison for each phase in REPLAY_PHASES.
The gate clears NO_VALIDATION before launching the round-trip test.

Changing gate.py or test_gate.py runs the selection and failure tests in addition
to the options contract. The fixture replaces a test in a temporary copy and
requires the resulting binary failure to reach the final count.
