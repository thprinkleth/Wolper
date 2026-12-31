// The reader's worker hands its memory and mailboxes to the host worker that started it (reader-host.js).
// Its own threads load this script too, and stay quiet.
if (!ENVIRONMENT_IS_PTHREAD) {
  Module['onRuntimeInitialized'] = () => {
    const mailboxes = [];
    for (let box; (box = Module['_reader_mailbox'](mailboxes.length)); )
      mailboxes.push(box);
    self.postMessage({readerMemory: wasmMemory, mailboxes});
  };
}
