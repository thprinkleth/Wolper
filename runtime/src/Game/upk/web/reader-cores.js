// The cores the reader's Rust code spreads its work over (available_parallelism): one for every eight the device has,
// up to four. Each reader starts that many threads for every batch of work it splits, beside a second reader and the
// viewer's own threads. Four took a first visit's search index from 4.6 s to 3.2 and its conversions' reading time by
// a fifth; thirty-two took a first load twice as long as one.
addToLibrary({
  emscripten_num_logical_cores: () => Math.min(4, Math.max(1, Math.floor((navigator.hardwareConcurrency || 4) / 8))),
});
