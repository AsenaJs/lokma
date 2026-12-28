use bun_jsc::JSGlobalObject;

/// The handles of one step. Tests that don't wait run one after the other in one call, and what a handle holds is not
/// collected.
pub(crate) struct StepScope<'a> {
    global: &'a JSGlobalObject,
    mark: usize,
}

impl<'a> StepScope<'a> {
    pub(crate) fn open(global: &'a JSGlobalObject) -> Self {
        unsafe extern "C" {
            safe fn BunTest__openScope(global: &JSGlobalObject) -> usize;
        }
        Self { global, mark: BunTest__openScope(global) }
    }
}

impl Drop for StepScope<'_> {
    fn drop(&mut self) {
        unsafe extern "C" {
            safe fn BunTest__closeScope(global: &JSGlobalObject, mark: usize);
        }
        BunTest__closeScope(self.global, self.mark);
    }
}
