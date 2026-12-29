use bun_react_compiler::{PendingCompile, lokma_left_out};

use crate::p::P;

impl<const TYPESCRIPT: bool> P<'_, '_, TYPESCRIPT> {
    /// An error of the file for a function that the React Compiler would compile, in an executable that was built without it.
    pub(super) fn refuse_left_out_react_compiler(&mut self, pending: Option<&PendingCompile>) {
        if let Some(pending) = pending
            && self.react_compiler_may_replace_body
            && self.react_compiler.is_some()
            && lokma_left_out::is_left_out()
        {
            self.react_compiler = None;
            self.log().add_error(
                Some(self.source),
                pending.body_loc,
                lokma_left_out::MESSAGE,
            );
        }
    }
}
