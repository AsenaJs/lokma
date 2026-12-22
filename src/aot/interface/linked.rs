use bun_options_types::aot_options::{AotOptions, ExplainSet};
use bun_trim::UsedFeatures;

use crate::engine::{EngineModuleId, EngineResult, RejectedOptionWord};
use crate::report::{ReportEntry, ReportInput, ReportMessage, SourceChanged, SourceTexts};
use crate::statistics::{StatisticId, Statistics};

#[macro_export]
macro_rules! define_linked_functions {
    ($(fn $name:ident $(<$($lifetime:lifetime),*>)? ($($argument:ident: $type:ty),* $(,)?) $(-> $result:ty)? $body:block)*) => {$(
        $crate::$name! {{
            #[inline(never)]
            fn $name $(<$($lifetime),*>)? ($($argument: $type),*) $(-> $result)? $body
        }}
    )*};
}

bun_core::declare_linked! {
    pub fn bun_aot_check_option_word(earlier_words: &[Box<[u8]>], word: &[u8]) -> Result<(), RejectedOptionWord>;
    pub fn bun_aot_used_features(result: &EngineResult) -> UsedFeatures;
    pub(crate) fn bun_aot_image(result: &EngineResult) -> Option<&[u8]>;
    pub(crate) fn bun_aot_image_mut_and_symbols(result: &mut EngineResult) -> (Option<&mut [u8]>, &[u8]);
    pub(crate) fn bun_aot_entry_module_ids(result: &EngineResult) -> &[EngineModuleId];
    pub(crate) fn bun_aot_new_statistics() -> Statistics;
    pub(crate) fn bun_aot_statistic(statistics: &Statistics, id: StatisticId) -> u64;
    pub fn bun_aot_log_time_outside_stages(name: &str);
    pub fn bun_aot_log_part_outside_stages(name: &str);
    pub fn bun_aot_globals_that_a_window_replaces() -> Vec<u32>;
    pub fn bun_aot_lists_laid_anew_between_test_files() -> Vec<u32>;
    pub fn bun_aot_imports_vitest(path: &[u8], text: &[u8]) -> bool;
    pub(crate) fn bun_aot_new_report_line(kind: ExplainSet, text: Vec<u8>) -> ReportEntry;
    pub fn bun_aot_write_summary(input: &ReportInput<'_>, has_colors: bool, out: &mut Vec<u8>);
    pub fn bun_aot_write_developer_options(options: &AotOptions, out: &mut Vec<u8>);
    pub fn bun_aot_collect_report_entries(input: &ReportInput<'_>, kinds: ExplainSet) -> Vec<ReportEntry>;
    pub fn bun_aot_report_entries_to_messages(texts: &SourceTexts, entries: &[ReportEntry]) -> Vec<ReportMessage>;
    pub fn bun_aot_write_obfuscation_map(engine: &EngineResult, texts: &SourceTexts, file_name: &[u8], debug_id: Option<&[u8]>) -> Result<Vec<u8>, SourceChanged>;
}
