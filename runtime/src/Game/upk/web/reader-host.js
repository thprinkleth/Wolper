// Carries the viewer's game-file calls to the reader and the answers back. This worker holds both memories:
// the viewer's (UpkToolWeb.cpp's mailbox) and the reader's (ReaderMain.cpp's), whose threads can each reach only
// their own. It waits without blocking (Atomics.waitAsync), and ends the reader's worker to free its memory.

const Viewer = {state: 0, kind: 1, method: 2, methodSize: 3, params: 4, paramsSize: 5, data: 6, size: 7, stampLow: 8, stampHigh: 9, ready: 10};
const ViewerState = {Idle: 0, Request: 1, Size: 2, Buffer: 3, Copied: 4, Waiting: 5, Close: 6};
const Reader = {state: 0, kind: 1, methodSize: 2, paramsSize: 3, method: 4, params: 5, data: 6, size: 7, stampLow: 8, stampHigh: 9, files: 10};
const ReaderState = {Starting: 0, Idle: 1, Sizes: 2, Buffers: 3, Filled: 4, Answer: 5, Taken: 6};

let viewerMemory, viewerBox, readerScript;
let reader = null;

const words = (memory) => new Int32Array(memory.buffer);
const bytes = (memory) => new Uint8Array(memory.buffer);
const at = (box, field) => (box >> 2) + field;

function set(memory, box, field, value) {
  Atomics.store(words(memory), at(box, field), value);
  Atomics.notify(words(memory), at(box, field));
}

function get(memory, box, field) {
  return Atomics.load(words(memory), at(box, field)) >>> 0;
}

async function waitWhile(memory, box, field, value) {
  for (;;) {
    const view = words(memory);
    if (Atomics.load(view, at(box, field)) !== value) return;
    const wait = Atomics.waitAsync(view, at(box, field), value);
    if (wait.async) await wait.value;
  }
}

function startReader() {
  const worker = new Worker(readerScript);
  const ready = new Promise((resolve, reject) => {
    worker.onmessage = (event) => {
      if (event.data && event.data.readerMemory) resolve(event.data);
    };
    worker.onerror = (event) => reject(event.message);
  });
  reader = {worker, ready: ready.then(async ({readerMemory, mailbox}) => {
    await waitWhile(readerMemory, mailbox, Reader.state, ReaderState.Starting);
    return {memory: readerMemory, box: mailbox};
  })};
  return reader.ready;
}

function stopReader() {
  if (!reader) return;
  reader.worker.terminate();
  reader = null;
}

async function call() {
  const {memory, box} = await (reader ? reader.ready : startReader());
  // The reader marks itself idle after taking the last answer's hand-over; a call posted before that would be
  // overwritten, and its sizes would meet the last call's freed buffers.
  await waitWhile(memory, box, Reader.state, ReaderState.Taken);
  const methodSize = get(viewerMemory, viewerBox, Viewer.methodSize);
  const paramsSize = get(viewerMemory, viewerBox, Viewer.paramsSize);
  set(memory, box, Reader.methodSize, methodSize);
  set(memory, box, Reader.paramsSize, paramsSize);
  set(memory, box, Reader.state, ReaderState.Sizes);
  await waitWhile(memory, box, Reader.state, ReaderState.Sizes);

  const from = get(viewerMemory, viewerBox, Viewer.method);
  const params = get(viewerMemory, viewerBox, Viewer.params);
  bytes(memory).set(bytes(viewerMemory).subarray(from, from + methodSize), get(memory, box, Reader.method));
  bytes(memory).set(bytes(viewerMemory).subarray(params, params + paramsSize), get(memory, box, Reader.params));
  set(memory, box, Reader.state, ReaderState.Filled);

  for (;;) {
    await waitWhile(memory, box, Reader.state, ReaderState.Filled);
    await waitWhile(memory, box, Reader.state, ReaderState.Taken);
    const kind = get(memory, box, Reader.kind);
    const size = get(memory, box, Reader.size);
    const data = get(memory, box, Reader.data);

    set(viewerMemory, viewerBox, Viewer.kind, kind);
    set(viewerMemory, viewerBox, Viewer.size, size);
    set(viewerMemory, viewerBox, Viewer.state, ViewerState.Size);
    await waitWhile(viewerMemory, viewerBox, Viewer.state, ViewerState.Size);
    bytes(viewerMemory).set(bytes(memory).subarray(data, data + size), get(viewerMemory, viewerBox, Viewer.data));
    set(viewerMemory, viewerBox, Viewer.state, ViewerState.Copied);
    set(memory, box, Reader.state, ReaderState.Taken);
    if (kind === 0) return;
    await waitWhile(viewerMemory, viewerBox, Viewer.state, ViewerState.Copied);
  }
}

async function serve(startNow) {
  // The first reader's stamp first: the viewer's answer cache is keyed by it. Any other reader starts at its first
  // call, as most visits never need one.
  if (startNow) {
    const {memory, box} = await startReader();
    set(viewerMemory, viewerBox, Viewer.stampLow, get(memory, box, Reader.stampLow));
    set(viewerMemory, viewerBox, Viewer.stampHigh, get(memory, box, Reader.stampHigh));
    set(viewerMemory, viewerBox, Viewer.ready, 1);
  }

  for (;;) {
    await waitWhile(viewerMemory, viewerBox, Viewer.state, ViewerState.Idle);
    const state = get(viewerMemory, viewerBox, Viewer.state);
    if (state === ViewerState.Close) {
      stopReader();
      set(viewerMemory, viewerBox, Viewer.state, ViewerState.Idle);
    } else if (state === ViewerState.Request) {
      await call();
      await waitWhile(viewerMemory, viewerBox, Viewer.state, ViewerState.Copied);
    } else {
      await new Promise((resolve) => setTimeout(resolve, 0));
    }
  }
}

self.onmessage = (event) => {
  viewerMemory = event.data.memory;
  viewerBox = event.data.mailbox;
  readerScript = event.data.reader;
  serve(event.data.startNow).catch((error) => console.error('game files reader:', error));
};
