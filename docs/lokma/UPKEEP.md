# Upkeep: updates from Bun and from quickjs-ng

**The answer.** We can follow Bun once a week, with one tree as it is.

1. **Seven of ten commits of Bun come in by themselves.** Of 574 in four weeks, 403 need nobody, 67 need a merge and 104 change C++ that we ported [M].
2. **A week means about 100 files with a conflict. After a clean-up it is about 70** [M]: we take back changes that the engine never needed. Most of the rest is the price of another engine.
3. **What gets lost without a word is the real danger, not the conflict.** A map from each C++ file of Bun to ours, and a list that wants an answer for each change, deal with it.
4. **quickjs-ng is the smaller job:** 20 of 57 patches need a hand after a month, in 58 places, half of them in one patch that only changes error texts [M].

Research of 23 December 2026. **[M]** measured, **[E]** estimate, **[K]** from general knowledge of other projects, not looked up. The measurements were made by replaying the history of both projects; no build was made for them. The scripts and tables of the research are not part of this repository.

## 1. The rule that keeps updates cheap

What is new goes into a file of ours, and a file of Bun gets one line that calls it.

- New code goes into `src/quickjs/`, `src/lokma/` or a new module beside Bun's.
- Change as few places as possible. The number of places counts, not their size.
- Nothing without need: no tidying, renaming, reordering, new line breaks or reworded comments.
- Delete no file of Bun. What is not built stays in the tree and out of the build.
- A port of a C++ file of Bun names that file in its first `//!` or `///` line, with its path. That is how a later repair in Bun's file finds its way to ours.

Why, from the simulation of four weeks [M]: 390 of our 547 changed files were changed by Bun too, and 210 collide. A place with one to three new lines collides in 24 %, one with more in 20 %. A place where we take more than three of Bun's lines away collides in 49 %.

For a new crate, `Cargo.toml` takes one line once (`"src/lokma/*"` in `members`), and a crate of Bun that uses it names it by `path`, not through `[workspace.dependencies]`.

## 2. What our changes are

The 547 changed files of Bun, sorted by hand and by script. The classes are a judgement; nothing was compiled.

| Class | Files | Of them in conflict after 4 weeks [M] |
|---|---|---|
| Needed, in the right place | 247 | 119 |
| **Not needed, can go back to Bun's text** | **163** | 34 |
| New code of ours inside a file of Bun | 79 | 30 |
| Other: the switch that leaves the code tools out, other size work | 57 | 27 |
| `Cargo.lock`, made by cargo | 1 | 0 |

The 163: 67 only say `removable`, 30 differ only in spaces or comments, 22 lost dead code, 17 are tables for JavaScriptCore that our build does not read, 27 are the rest.

**What makes the conflicts:** ported C++ (72 of the 210 files), generators (19), guards for features (17), the engine switch in the build (16), build scripts (15). Ten commits of Bun make 189 of the 472 conflicts of a month, nearly all of them large rewrites.

## 3. The structure

| | Files by hand, one month [M] | Verdict |
|---|---|---|
| **(a)** one branch, merges | 210, after the clean-up 148 | **Keep** |
| **(b)** our files beside Bun's, one line in Bun's | up to 29 fewer | **Add** |
| (c) Bun's tree untouched, our copies on top | 431 | No. Every copy goes stale when Bun changes the original, and nothing says so |
| (d) a queue of patches | 256 refused, 82 of 88 patches touched | No. Right for the engine, wrong for 547 files |

**The 1,055 deleted files stay gone.** Putting them back saves no work: git asks about each one that Bun changes (97 a week), always with the same answer. Their text is in the branch `upstream`. The map of section 4 is then the only thing that reports a change in them.

**Two facts about this repository decide how an update is made:**

- `lokma` shares no history with Bun. It starts at the commit "Import Bun eb769f9e47d". An update is a new import on the branch `upstream`, merged into `lokma`.
- **That one pull request must not be squashed.** Otherwise git does not know that the update is in, and the next one brings every conflict again.

## 4. Changes that no conflict shows

For each C++ file of Bun the map says where it went. How sure it is:

| Evidence | Ported files | Lines |
|---|---|---|
| The same C function is defined in ours | 88 | 83,340 |
| Same name, or ours names it, or it stands beside one that is known | 194 | 35,400 |
| The same messages and property names in both | 93 | 42,929 |
| Only the unit is known: a guess | 443 | 50,921 |
| Nobody knows | 48 | 4,278 |

Of 24 samples among recently changed files, 23 pointed to a plausible place. New ports name their C++ file, so the guesses become fewer.

**How a change is followed.** Each change in ported C++ is listed with our files, and each line gets an answer: ported, or nothing to do and why. The update is done when no line is open. A week has about 149 lines in 30 commits [M]; many are headers or parts that we do not have, such as `WebAssembly`.

| Also silent | How it is found |
|---|---|
| New C functions that Rust calls | Listed; the build stops on them anyway |
| New private names in `src/js`, new forms in `.bind.ts` | Listed. In four weeks: 1 and 4 [M] |
| A new WebKit | Its commits are listed: 15 in four weeks [M]. The description and Bun's new tests for it are read |
| New tests | 42 test files a week [M]. They run against the released Bun of the same state |

**Bun does some of our work.** Its C++ fell from 1,376 to 1,127 files in eight weeks [M]. When Bun ports to Rust what we ported to Rust, we take Bun's version and drop ours.

## 5. How often

Eight weeks of Bun, taken in at different intervals [M]:

| Every | Times | Files by hand each time (median) | Places in all | After the clean-up |
|---|---|---|---|---|
| day | 56 | 9 | 1,658 | 5 files, 1,176 places |
| **week** | 8 | **102** | 1,391 | **70 files**, 1,007 places |
| two weeks | 4 | 141 | 1,231 | 102 files, 922 places |
| month | 2 | 210 | 1,045 | 148 files, 801 places |

Waiting saves a quarter of the work, but each portion is then three times as large and its conflicts are harder to understand. **Recommended: every week, and a full comparison at each release of Bun**, which comes about once a month.

The simulation runs the history backwards. Run forwards the table differs by at most 2 % in files and 10 % in places [M].

**Security repairs.** Bun rarely marks them. So the report of an update puts first what names security words or repairs something in the network, TLS, archive, install or SQL code: 16 commits a week, 42 in four weeks [M]. Somebody reads that list, and one such commit can come in alone, ahead of the weekly update.

## 6. An update of Bun, step by step

1. Fetch Bun and make the report: numbers, first the possible security repairs.
2. New import on `upstream`, merged into a branch of its own. Files that we do not have stay away.
3. Solve the conflicts, area by area.
4. Answer the open lines of the ledger: port the repair or say why not.
5. Review, then merge **without squash**.

**What must be true at the end:** no open line in the ledger, no missing function, our unit tests pass, no step back in the gate ([TESTS.md](TESTS.md)), sizes and benchmarks as before.

Merging word by word instead of line by line resolves 37 of 148 conflicting files by itself, and the 23 Rust files among them still parse [M]. That does not prove that they are right, so they need a reader.

## 7. quickjs-ng

Our patches on older versions of quickjs-ng, one after the other [M]:

| Older by | Patches that need a hand | Places | Of these in 0017 (error texts) |
|---|---|---|---|
| 2 weeks | 13 | 20 | 0 |
| 1 month | 20 | 58 | 27 |
| 3 months | 23 | 71 | 29 |
| 6 months | 30 | 122 | 49 |

- **Error texts in a table** would cut the conflicts: the engine asks one table of pairs, in place of changes in many places. With it a month costs 43 places instead of 58, three months 12 instead of 29 in patch 0017, six months 21 instead of 49 [M]. In return a text that quickjs-ng rewords makes no conflict any more, so a unit test has to notice it. This change is under way.
- **Our C sits on the engine's insides:** 505 of its functions. In six months none went away and 7 got other parameters [M]. The compiler finds those.
- **Take the newest state, not releases, once a month.** Releases come every one to two months and bring no fewer conflicts. A repair of a crash comes at once.
- **One patch for each reason.** Order: repairs of the engine first (they leave when quickjs-ng has them), then hooks for the host, then texts and positions, speed and the JIT last. The JIT belongs in files of its own.
- **Made again after an update:** the precompiled `builtin-*.h`, the built-in modules as bytecode, and compiled programs: the bytecode version went from 26 to 30 in six months [M]. **Checked:** `engine-tests`, the unit tests, the benchmarks.

Repairs of the engine are numbered patches under `src/quickjs/patches/`, each with its test.

## 8. The way there, best ratio first

Conflicts in a month, step on step [M]. Each step needs one build.

| # | Step | Files in conflict, 4 weeks | Saves |
|---|---|---|---|
| 0 | At the time of the research | 210 | |
| 1 | The rule of section 1, and a check for new pull requests | - | stops the growth |
| 2 | 286 places without effect go back, and later the 67 files that only say `removable` | 202 | 8 |
| 3 | 66 more files that the engine does not need | 175 | 27 |
| 4 | Without the switch that leaves the code tools out, 57 files go back. Without it a release build took 10 min 13 s instead of 8 min 51 s and the binary had 67.1 MB instead of 49.4 (measured separately, one build each of the same commit [M]). The switch stays until the new way of cutting programs works | 148 | 27 |
| 5 | Move the new code of ours out of 79 files of Bun | at best 119 | up to 29 |
| 6 | Error texts of the engine in a table | - | 15 of 58 places a month in quickjs-ng |

## 9. Short answers

- **Version.** `Bun.version` stays the number of the last import, programs ask for it. Lokma gets its own number beside it, in `lokma --version` and `process.versions.lokma`.
- **The Bun to compare with** has to be of the same state as the import. At a release take the release, in between the canary build of the imported commit.
- **Baseline of the tests.** A week changes 283 of the 6,622 test files we count and brings 42 new ones [M]. For files that Bun did not change the list may only grow. For changed files the released Bun of the new state is measured first.
- **Other forks [K].** Forks that update all the time, in small steps, keep up; forks that wait for months tend to stop following. Common advice: give the seam to the original project when it wants it, keep own code in own files, and never mix an update with own changes.

## 10. What is not proved

- No build was made to check that the text of Bun can come back in the 163 files.
- How long a conflict or a ported repair takes.
- That a merge without a conflict is right. Only the tests show that.
- The share of the open lines of a week that really need a port.
