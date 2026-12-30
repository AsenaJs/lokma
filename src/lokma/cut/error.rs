//! Why a runtime could not be laid out anew.

#[derive(Debug, Clone, PartialEq, Eq, thiserror::Error)]
pub enum Error {
    #[error("the runtime is not an ELF executable for x86-64")]
    NotAnExecutable,
    #[error("the runtime carries no tables for a cut")]
    NoTables,
    #[error("the tables of the runtime have version {0}, this build reads another one")]
    OtherVersion(u32),
    #[error("the tables of the runtime end early or contradict themselves")]
    MalformedTables,
    #[error("the runtime has no {0}")]
    Missing(&'static str),
    #[error("the headers of the runtime are damaged: {0}")]
    Damaged(&'static str),
    #[error("the section {0} of the runtime does not keep its address")]
    Moves(&'static str),
    #[error("the runtime that was laid out anew would have {0} bytes")]
    TooLarge(u64),
    #[error("nothing is known about address {0:#x} of the runtime")]
    UnknownAddress(u64),
    #[error("{0} bytes do not fit in front of the data of the runtime")]
    NoRoom(u64),
    #[error("the reference at {0:#x} is not in an instruction that can hold it")]
    NotAnInstruction(u64),
    #[error("the reference at {0:#x} does not reach its target any more")]
    OutOfReach(u64),
    #[error(
        "the code at {source_address:#x} reads the data at {target:#x}, which no rule lets stay. It would read zeros, and nobody would know"
    )]
    LeftOutData { source_address: u64, target: u64 },
    #[error("the part at {0:#x} of the new runtime does not have the bytes of the old one")]
    OtherBytes(u64),
    #[error("the reference at {place:#x} leads to {actual:#x} and not to {expected:#x}")]
    WrongReference {
        place: u64,
        actual: u64,
        expected: u64,
    },
}
