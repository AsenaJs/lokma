//! `content_mapper_process` in a build without the type checker (`--code-tools=off`), which alone starts such programs.

use bun_io::IoEvent;

/// Stops the programs of a type check. There are none.
#[derive(Clone, Default)]
pub(crate) struct KillSwitch;

impl KillSwitch {
    pub(crate) fn stop(&self) {}
}

/// A running program. The type has no values.
pub(crate) enum Child {}

impl Child {
    pub(crate) fn on_writer_io(&self, _event: IoEvent) {
        match *self {}
    }

    pub(crate) fn on_io(&self, _event: IoEvent) {
        match *self {}
    }
}
