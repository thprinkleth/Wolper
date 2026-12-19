// The reader's worker hands its memory and mailbox to the host worker that started it (reader-host.js).
// Its own threads load this script too, and stay quiet.
if (!ENVIRONMENT_IS_PTHREAD) {
  Module['onRuntimeInitialized'] = () => {
    self.postMessage({readerMemory: wasmMemory, mailbox: Module['_reader_mailbox']()});
  };
}
