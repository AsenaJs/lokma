//! What the bundler itself needs of `aot`, in a build without the type checker (`--code-tools=off`): such a build
//! compiles nothing ahead of time.

#[path = "aot/database_log.rs"]
mod database_log;
#[path = "aot/file_identity.rs"]
mod file_identity;

pub use database_log::read_database_with_log;
pub use file_identity::FileIdentity;

/// Those who wait for a plugin while a program is compiled ahead of time. There are none, so the types have no values.
pub mod plugins {
    use crate::bundle_v2::api::JSBundler::{LoadValue, ResolveValue};
    use bun_ast::Msg;

    pub enum PluginWaiter {}

    impl PluginWaiter {
        pub fn defer(&self) {
            match *self {}
        }

        pub(crate) fn with_messages(&self, _messages: Vec<Msg>) -> &Self {
            match *self {}
        }

        pub(crate) fn answer_load(&self, _value: LoadValue) {
            match *self {}
        }

        pub(crate) fn answer_resolve(&self, _value: ResolveValue) {
            match *self {}
        }

        pub(crate) fn answer_drained(&self) {
            match *self {}
        }
    }

    pub enum ResolveBatch {}

    impl ResolveBatch {
        pub(crate) fn answer(&self, _place: usize, _value: ResolveValue, _messages: Vec<Msg>) {
            match *self {}
        }
    }
}
