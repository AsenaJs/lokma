//! Which absolute paths are the program's own, in an executable that can load code from disk. `fork()` needs it: a path
//! that the executable doesn't know would otherwise be taken for the `__filename` of the program, which starts the program
//! again, without end. An executable that runs only what was compiled into it has the record of `lokma_entry_sources.rs`
//! in its place.
//!
//! The record ends right before the text of `--compile-exec-argv`: entries of a `u64` hash of a source path and the `u32`
//! offset and length of the name of a module, then the `u32` count of entries. An entry point has the name of its module.
//! A file that only uses its own `__filename` has the length 0. The paths themselves are not in it: an executable must not
//! tell the folders of the machine that built it. `Flags::HAS_OWN_SOURCES` says that the record is there.

use core::mem::size_of;

use bun_bundler::options::{self, OutputFile};
use bun_core::{StringPointer, bytes_at};

use crate::StandaloneModuleGraph::{Flags, StandaloneModuleGraph};

const HASH_SIZE: usize = size_of::<u64>();
const ENTRY_SIZE: usize = HASH_SIZE + 2 * size_of::<u32>();

/// FNV-1a. The build and the executable have to agree on it, and nothing else reads it.
fn hash_of(source: &[u8]) -> u64 {
    source.iter().fold(0xcbf2_9ce4_8422_2325, |hash, &byte| {
        (hash ^ u64::from(byte)).wrapping_mul(0x0000_0100_0000_01b3)
    })
}

fn is_entry_point(output_file: &OutputFile) -> bool {
    output_file.output_kind == options::OutputKind::EntryPoint
        && (output_file.side.is_none() || output_file.side == Some(options::Side::Server))
}

/// Reserves what `append` writes, and gives the files that it is to say use their own `__filename`. Another build of this
/// process can note more of them at any time, so both go by this one reading.
pub(crate) fn count(
    string_builder: &mut bun_core::StringBuilder,
    output_files: &[OutputFile],
    flags: Flags,
) -> Vec<Box<[u8]>> {
    if flags.contains(Flags::RUNS_ONLY_COMPILED_CODE) {
        return Vec::new();
    }
    let noted = bun_bundler::lokma_own_sources::noted();
    reserve(string_builder, output_files, noted.len());
    noted
}

fn reserve(
    string_builder: &mut bun_core::StringBuilder,
    output_files: &[OutputFile],
    noted: usize,
) {
    let entry_points = output_files.iter().filter(|file| is_entry_point(file));
    string_builder.cap += (entry_points.count() + noted) * ENTRY_SIZE + size_of::<u32>();
}

/// Writes the record, which has to be the last thing before the text of `--compile-exec-argv`, and gives the flag that
/// says so. `modules`: the name of each module of the graph and the file that it was made from.
pub(crate) fn append<'f>(
    string_builder: &mut bun_core::StringBuilder,
    modules: impl Iterator<Item = (StringPointer, &'f OutputFile)>,
    noted: &[Box<[u8]>],
    flags: Flags,
) -> Flags {
    if flags.contains(Flags::RUNS_ONLY_COMPILED_CODE) {
        return Flags::default();
    }
    let mut record = Vec::new();
    let mut push = |source: &[u8], name: StringPointer| {
        record.extend_from_slice(&hash_of(source).to_le_bytes());
        record.extend_from_slice(&name.offset.to_le_bytes());
        record.extend_from_slice(&name.length.to_le_bytes());
    };
    for (name, output_file) in modules.filter(|(_, output_file)| is_entry_point(output_file)) {
        push(&output_file.src_path, name);
    }
    for source in noted {
        push(source, StringPointer::default());
    }
    record.extend_from_slice(&((record.len() / ENTRY_SIZE) as u32).to_le_bytes());
    let _ = string_builder.append_count(&record);
    Flags::HAS_OWN_SOURCES
}

/// What a path is to the program.
#[derive(Debug, PartialEq, Eq)]
pub enum Source<'a> {
    /// The entry point that the program starts with, or a file that uses its own `__filename`.
    Program,
    /// Another entry point, by the name of its module.
    EntryPoint(&'a [u8]),
    Unknown,
}

/// `length`: of the whole payload. `part`: the bytes of the payload at an offset. `main`: the name of the module that the
/// program starts with. `None`: the executable has no record.
fn read<'a>(
    flags: Flags,
    length: usize,
    exec_argv_length: usize,
    part: impl Fn(usize, usize) -> Option<&'a [u8]>,
    source: &[u8],
    main: &[u8],
) -> Option<Source<'a>> {
    if !flags.contains(Flags::HAS_OWN_SOURCES) {
        return None;
    }
    let word = |at: usize| {
        let bytes = part(at, size_of::<u32>())?;
        Some(u32::from_le_bytes(bytes_at(bytes, 0)) as usize)
    };
    let find = || {
        let end = length.checked_sub(exec_argv_length + 1 + size_of::<u32>())?;
        let size = word(end)?.checked_mul(ENTRY_SIZE)?;
        let record = part(end.checked_sub(size)?, size)?;
        let hash = hash_of(source).to_le_bytes();
        let mut found = Source::Unknown;
        for entry in record.chunks_exact(ENTRY_SIZE) {
            if entry[..HASH_SIZE] != hash {
                continue;
            }
            let offset = u32::from_le_bytes(bytes_at(entry, HASH_SIZE)) as usize;
            let name_length = u32::from_le_bytes(bytes_at(entry, HASH_SIZE + 4)) as usize;
            if name_length == 0 {
                if found == Source::Unknown {
                    found = Source::Program;
                }
                continue;
            }
            let name = part(offset, name_length)?;
            return Some(match name == main {
                true => Source::Program,
                false => Source::EntryPoint(name),
            });
        }
        Some(found)
    };
    Some(find().unwrap_or(Source::Unknown))
}

/// What `source`, an absolute path, is to the program of this executable. `None`: the executable has no record.
/// `fork(process.execPath)` asks for the program itself, as its `__filename` does.
pub fn recorded(source: &[u8]) -> Option<Source<'static>> {
    let graph = StandaloneModuleGraph::get_ref()?;
    let main = graph
        .files
        .values()
        .get(graph.entry_point_id as usize)?
        .name;
    let found = read(
        graph.flags,
        graph.bytes.len(),
        graph.compile_exec_argv.len(),
        |offset, length| crate::lokma_entry_sources::part(graph, offset, length),
        source,
        main,
    )?;
    if bun_core::self_exe_path().is_ok_and(|executable| executable.as_bytes() == source) {
        return Some(Source::Program);
    }
    Some(match found {
        Source::EntryPoint(name) => match graph.files.get(name) {
            Some(file) => Source::EntryPoint(file.name),
            None => Source::Unknown,
        },
        found => found,
    })
}

/// How `fork()` goes on with a path that names neither a module of the executable nor a file that it starts from disk.
#[derive(Debug, PartialEq, Eq)]
pub enum Fork<'a> {
    /// The executable is started again, with the path as its first argument.
    ProgramAgain,
    Module(&'a [u8]),
    /// The child runs the path as `bun` runs a file.
    AsBun,
    /// Nothing can run the path: the child says so and ends.
    Refused,
}

/// `recorded`: of the path, resolved from the working directory. `runs_from_disk`: the executable can run a script from
/// disk. `runs_only_compiled_code`: `Flags::RUNS_ONLY_COMPILED_CODE`.
pub fn choose(
    recorded: Option<Source<'_>>,
    is_absolute: bool,
    runs_from_disk: bool,
    runs_only_compiled_code: bool,
) -> Fork<'_> {
    let is_without_record = recorded.is_none() && !runs_only_compiled_code;
    match recorded {
        Some(Source::Program) if is_absolute => Fork::ProgramAgain,
        Some(Source::EntryPoint(name)) if is_absolute || !runs_from_disk => Fork::Module(name),
        None if is_without_record && is_absolute => Fork::ProgramAgain,
        _ if runs_from_disk || is_without_record => Fork::AsBun,
        _ => Fork::Refused,
    }
}

/// The word that `fork()` starts the executable with for a path that nothing can run. The path follows it.
pub const REFUSED_FORK: &[u8] = b"--bun-fork-refused=";

/// The path of the `fork()` that started this process only to end. `words`: of the command line, the name of the
/// executable first. `option_words`: how many of those after it came from `BUN_OPTIONS`. Without a channel to a parent
/// the word is an argument of the program like any other.
pub fn refused_fork<'a>(
    words: impl IntoIterator<Item = &'a [u8]>,
    option_words: usize,
    has_channel: bool,
) -> Option<&'a [u8]> {
    if !has_channel {
        return None;
    }
    words
        .into_iter()
        .nth(1 + option_words)?
        .strip_prefix(REFUSED_FORK)
}

#[cfg(test)]
mod tests {
    use bun_core::StringBuilder;

    use super::*;

    const MAIN: &[u8] = b"/$bunfs/root/main.js";
    const WORKER: &[u8] = b"/$bunfs/root/worker.js";
    const EXEC_ARGV: &[u8] = b"--smol";

    fn file(src_path: &[u8], output_kind: options::OutputKind) -> OutputFile {
        let mut file = OutputFile::zero_value();
        file.src_path = src_path.to_vec().into();
        file.output_kind = output_kind;
        file
    }

    /// The payload of an executable as `to_bytes` writes its end, and the flags that say what is in it.
    fn write(noted: &[&[u8]], flags: Flags) -> (Vec<u8>, Flags) {
        let files = [
            file(b"/project/main.ts", options::OutputKind::EntryPoint),
            file(b"/project/worker.ts", options::OutputKind::EntryPoint),
            file(b"/project/data.txt", options::OutputKind::Asset),
        ];
        let names: [&[u8]; 3] = [MAIN, WORKER, b"/$bunfs/root/data.txt"];
        let noted: Vec<Box<[u8]>> = noted.iter().map(|&source| source.into()).collect();
        let mut string_builder = StringBuilder::default();
        for name in names {
            string_builder.count_z(name);
        }
        reserve(&mut string_builder, &files, noted.len());
        string_builder.count_z(EXEC_ARGV);
        string_builder.allocate();
        let names = names.map(|name| string_builder.append_count_z(name));
        let flags = append(
            &mut string_builder,
            names.into_iter().zip(&files),
            &noted,
            flags,
        );
        let _ = string_builder.append_count_z(EXEC_ARGV);
        (string_builder.written_slice().to_vec(), flags)
    }

    fn read_back<'a>(payload: &'a [u8], flags: Flags, source: &[u8]) -> Option<Source<'a>> {
        read(
            flags,
            payload.len(),
            EXEC_ARGV.len(),
            |offset, length| payload.get(offset..offset.checked_add(length)?),
            source,
            MAIN,
        )
    }

    #[test]
    fn writes_and_reads_what_each_path_is() {
        let noted: [&[u8]; 3] = [
            b"/project/main.ts",
            b"/project/worker.ts",
            b"/project/own.cjs",
        ];
        let (payload, flags) = write(&noted, Flags::default());
        assert!(flags.bits() == Flags::HAS_OWN_SOURCES.bits());
        let of = |source: &[u8]| read_back(&payload, flags, source);
        assert_eq!(of(b"/project/main.ts"), Some(Source::Program));
        assert_eq!(of(b"/project/worker.ts"), Some(Source::EntryPoint(WORKER)));
        assert_eq!(of(b"/project/own.cjs"), Some(Source::Program));
        assert_eq!(of(b"/project/data.txt"), Some(Source::Unknown));
        assert_eq!(of(b"/project/_missing.ts"), Some(Source::Unknown));
    }

    #[test]
    fn holds_no_path() {
        let (payload, _) = write(&[b"/project/own.cjs"], Flags::default());
        assert!(!bun_core::strings::contains(&payload, b"/project"));
    }

    #[test]
    fn is_not_written_where_only_compiled_code_runs() {
        let (payload, flags) = write(&[], Flags::RUNS_ONLY_COMPILED_CODE);
        assert!(flags.bits() == Flags::default().bits());
        assert_eq!(read_back(&payload, flags, b"/project/main.ts"), None);
    }

    #[test]
    fn is_not_read_without_its_flag() {
        let (payload, _) = write(&[], Flags::default());
        assert_eq!(
            read_back(&payload, Flags::default(), b"/project/main.ts"),
            None
        );
    }

    #[test]
    fn a_damaged_count_leaves_every_path_unknown() {
        let (mut payload, flags) = write(&[], Flags::default());
        let count_at = payload.len() - (EXEC_ARGV.len() + 1) - size_of::<u32>();
        for damaged in [u32::MAX, payload.len() as u32] {
            payload[count_at..count_at + 4].copy_from_slice(&damaged.to_le_bytes());
            let found = read_back(&payload, flags, b"/project/main.ts");
            assert_eq!(found, Some(Source::Unknown));
        }
        assert_eq!(
            read_back(&payload[..3], flags, b"/project/main.ts"),
            Some(Source::Unknown)
        );
    }

    #[test]
    fn chooses_how_fork_goes_on() {
        let choice = |recorded, is_absolute, runs_from_disk| {
            choose(recorded, is_absolute, runs_from_disk, false)
        };
        let worker = || Some(Source::EntryPoint(WORKER));
        for runs_from_disk in [false, true] {
            let program = choice(Some(Source::Program), true, runs_from_disk);
            assert_eq!(program, Fork::ProgramAgain);
            assert_eq!(choice(worker(), true, runs_from_disk), Fork::Module(WORKER));
        }
        for is_absolute in [false, true] {
            let unknown = Some(Source::Unknown);
            assert_eq!(choice(unknown, is_absolute, true), Fork::AsBun);
            let unknown = Some(Source::Unknown);
            assert_eq!(choice(unknown, is_absolute, false), Fork::Refused);
        }
        assert_eq!(choice(Some(Source::Program), false, true), Fork::AsBun);
        assert_eq!(choice(Some(Source::Program), false, false), Fork::Refused);
        assert_eq!(choice(worker(), false, true), Fork::AsBun);
        assert_eq!(choice(worker(), false, false), Fork::Module(WORKER));
    }

    #[test]
    fn reads_the_word_of_a_refused_fork() {
        let words = |words: &[&'static str]| -> Vec<&'static [u8]> {
            words.iter().map(|word| word.as_bytes()).collect()
        };
        let plain = words(&["app", "--bun-fork-refused=./a b=c.js", "one"]);
        let path: &[u8] = b"./a b=c.js";
        assert_eq!(refused_fork(plain, 0, true), Some(path));
        let after_options = words(&["app", "--smol", "--bun-fork-refused=./a b=c.js"]);
        assert_eq!(refused_fork(after_options.clone(), 1, true), Some(path));
        assert_eq!(refused_fork(after_options, 0, true), None);
    }

    #[test]
    fn the_word_is_an_argument_like_any_other_elsewhere() {
        let word: &[u8] = b"--bun-fork-refused=a.js";
        let app: &[u8] = b"app";
        assert_eq!(refused_fork([app, word], 0, false), None);
        assert_eq!(refused_fork([app, b"one", word], 0, true), None);
        assert_eq!(refused_fork([word], 0, true), None);
        assert_eq!(refused_fork([app, b"--bun-fork=a.js"], 0, true), None);
        assert_eq!(refused_fork([app, word], 5, true), None);
    }

    #[test]
    fn an_executable_without_a_record_goes_on_as_before() {
        for runs_from_disk in [false, true] {
            assert_eq!(
                choose(None, true, runs_from_disk, false),
                Fork::ProgramAgain
            );
            assert_eq!(choose(None, false, runs_from_disk, false), Fork::AsBun);
        }
        assert_eq!(choose(None, true, false, true), Fork::Refused);
        assert_eq!(choose(None, false, false, true), Fork::Refused);
    }
}
