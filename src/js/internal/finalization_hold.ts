/// Keeps what `process.finalization` registers over one collection: the engine frees an object with its last reference,
/// and in a short program Node collects nothing.
let young: object[] = [];
let old: object[] = [];
let collections: FinalizationRegistry<undefined> | undefined;

function watchCollection() {
  const cycle: { self?: object } = {};
  cycle.self = cycle;
  collections!.register(cycle, undefined);
}

export default function holdOverOneCollection(object: object) {
  collections ??= new FinalizationRegistry(() => {
    old = young;
    young = [];
    if (old.length) watchCollection();
  });
  if (young.length === 0 && old.length === 0) watchCollection();
  young.push(object);
}
