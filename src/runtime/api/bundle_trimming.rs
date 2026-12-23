//! `compile: { trim }` of `Bun.build` for a program that is bundled.

use bun_ast::{Data, Kind, Log, Msg};
use bun_bundler::options;
use bun_standalone_graph::StandaloneModuleGraph::Flags as StandaloneFlags;

use super::CompileOptions;
use crate::cli::compile_command::RequestOrigin;

pub(super) fn add_notes(log: &Log, lines: Vec<Vec<u8>>) {
    for line in lines {
        log.add_msg(Msg {
            kind: Kind::Note,
            data: Data {
                text: line.into(),
                location: None,
            },
            ..Default::default()
        });
    }
}

pub(super) fn plan_bundle_trimming(
    compile_options: &CompileOptions,
    output_files: &mut [options::OutputFile],
    maps: crate::cli::lokma_compile::Maps,
    format: options::Format,
    log: &Log,
    env: &mut bun_dotenv::Loader,
    flags: StandaloneFlags,
) -> Result<Option<bun_trim::TrimPlan>, Vec<u8>> {
    let template_path = compile_options.executable_path.list.as_slice();
    let mut lines = Vec::new();
    let plan = crate::cli::build_command::plan_bundle_trimming(
        &compile_options.compile_target,
        output_files,
        maps,
        format,
        env,
        (!template_path.is_empty()).then_some(template_path),
        &compile_options.exec_argv.list,
        flags,
        &compile_options.trim,
        &mut lines,
    );
    add_notes(log, lines.into_iter().map(String::into_bytes).collect());
    plan.map_err(|failure| {
        let mut message = Vec::new();
        failure.write_message(
            RequestOrigin::BuildApi,
            &compile_options.compile_target,
            &mut message,
        );
        message
    })
}
