// The JS half of GameFolder.cpp, on the backend's proxy thread. The page (game-folder-page.js) hands every module's
// threads the folder's listing over a BroadcastChannel, with the folder's files when it has them (or, in its test
// mode, the folder over HTTP, read here with range requests). Every block read from the folder is also kept in the
// browser's storage (OPFS game-files/blocks), so later visits read it back without the folder: the page then hands
// out only the listing it kept, and the folder is asked for once a read needs a block that isn't kept. A viewer can
// also have every file copied there whole (game-folder-copy.js).

addToLibrary({
  _game_folder_setup_js__deps: ['_game_folder_file_path', '$wasmFS$backends'],
  _game_folder_setup_js: async function(backend) {
    const Block = 64 * 1024;
    // A block's key is its file's id times this plus its index: files up to 128 GB.
    const PerFile = 2097152;
    const Straight = 4 * Block;
    const MemoryBudget = 128 * 1024 * 1024;
    const SegmentSize = 32 * 1024 * 1024;
    // Blocks read ahead of a file read in order: at first, and at most.
    const FirstAhead = 4;
    const MostAhead = 128;

    // Keyed lower case: the mount is case-insensitive, which hands this backend lower-case names.
    const entries = new Map();
    const keyIds = new Map();
    const keys = [];
    let listing = null;
    let listed = null;
    let mounted = null;
    let source = null;
    let sourceArrived = null;

    // Firefox serves a worker's promised reads of the page's files through the page's main thread, which may be
    // the very thread waiting on this read; FileReaderSync reads them here, and the kept blocks too.
    const fileReader = new FileReaderSync();

    // A folder chosen later, after a read needed it, reaches every module at once. One that holds other files than those
    // listed here, as another page's may, is the page's to deal with.
    const channel = new BroadcastChannel('wolper-game-folder');
    channel.onmessage = (event) => {
      if (!source && mounted && event.data?.listing === mounted) useSource(event.data);
    };

    function useSource(answer) {
      if (answer.type === 'files') source = {files: new Map(answer.files.map(([path, file]) => [path.toLowerCase(), file]))};
      else if (answer.type === 'http') source = {http: true};
      if (source && sourceArrived) sourceArrived.resolve(source);
    }

    function askPage() {
      return new Promise((resolve) => {
        const ask = new BroadcastChannel('wolper-game-folder');
        ask.onmessage = (event) => {
          if (!event.data?.listing) return;
          ask.close();
          resolve(event.data);
        };
        ask.postMessage({type: 'list'});
      });
    }

    async function list() {
      listed ??= (async () => {
        const answer = await askPage();
        mounted = answer.listing;
        for (const line of answer.listing.split('\n')) {
          const [path, size, time] = line.split('\t');
          if (!path || size === undefined) continue;
          const key = path.toLowerCase() + '\t' + size + '\t' + time;
          const id = keys.push(key) - 1;
          keyIds.set(key, id);
          entries.set(path.toLowerCase(), {id, name: path, size: Number(size), readTo: -1, ahead: 0, copy: null});
        }
        useSource(answer);
        await openKept();
        listing = new TextEncoder().encode(answer.listing);
      })();
      await listed;
      return listing;
    }

    // Kept blocks: segments of blocks, each a .bin written once and the .idx that lists its blocks, written after
    // it. A segment without its .idx, or without the mark after its last block, is unfinished and never read. Segments
    // are named by the time they were written, so read in name order the newest copy of a block wins.
    const EndMark = new TextEncoder().encode('complete');
    let keptFolder = null;
    const segments = [];
    const kept = new Map();
    // A FileReaderSync read of a kept segment is a trip to the browser's process, about a millisecond: most of a later
    // visit's load. A sync access handle reads the file in place, but only a browser that shares read-only handles
    // between modules and tabs can keep one open on each segment.
    let sharedReads = false;

    async function openKept() {
      try {
        const root = await navigator.storage.getDirectory();
        const files = await root.getDirectoryHandle('game-files', {create: true});
        keptFolder = await files.getDirectoryHandle('blocks', {create: true});
        sharedReads = await sharesReadHandles(files);
        await findCopied(files).catch(() => {});
        const names = [];
        for await (const [name] of keptFolder.entries())
          if (name.endsWith('.idx')) names.push(name);
        names.sort();
        for (const name of names) {
          try {
            const index = JSON.parse(fileReader.readAsText(await (await keptFolder.getFileHandle(name)).getFile()));
            await addSegment(await keptFolder.getFileHandle(name.slice(0, -4) + '.bin'), index);
          } catch {
          }
        }
      } catch {
        keptFolder = null;
      }
    }

    // The files copied whole, each read like a kept segment of its own, opened at its first read.
    async function findCopied(files) {
      const names = JSON.parse(fileReader.readAsText(await (await files.getFileHandle('copied.json')).getFile()));
      const whole = await files.getDirectoryHandle('whole');
      const copied = new Set(names);
      for (const entry of entries.values()) {
        const name = keys[entry.id].replaceAll('/', '!').replaceAll('\t', '~');
        if (copied.has(name)) entry.copy = {open: () => whole.getFileHandle(name), segment: null};
      }
    }

    async function readCopy(entry, offset, length) {
      try {
        // Its File only where a read needs it: each is a trip to the browser's process, and the reader's index opens
        // every package.
        entry.copy.segment ??= entry.copy.open().then((handle) => segments.push({handle, file: null, access: null}) - 1);
        const segment = await entry.copy.segment;
        const data = segments[segment] && await readKept(segment, offset, length);
        if (data) return data;
      } catch {
      }
      entry.copy = null;
      return null;
    }

    // A browser that ignores the read-only mode opens every handle exclusively, so a second one on the same file fails.
    async function sharesReadHandles(folder) {
      const name = 'probe-' + Math.random().toString(36).slice(2, 10);
      const probe = await folder.getFileHandle(name, {create: true});
      let first = null;
      let shared = false;
      try {
        first = await probe.createSyncAccessHandle({mode: 'read-only'});
        (await probe.createSyncAccessHandle({mode: 'read-only'})).close();
        shared = true;
      } catch {
      }
      first?.close();
      await folder.removeEntry(name).catch(() => {});
      return shared;
    }

    async function addSegment(handle, index) {
      const blocks = index.blocks;
      const at = segments.push({handle, file: await handle.getFile(), access: null, end: blocks.at(-2) + blocks.at(-1)}) - 1;
      // A block of a file that has changed since, or is gone, is under a key this listing doesn't have.
      const ids = index.files.map((key) => keyIds.get(key));
      for (let i = 0; i < blocks.length; i += 4) {
        const id = ids[blocks[i]];
        if (id !== undefined) kept.set(id * PerFile + blocks[i + 1], [at, blocks[i + 2], blocks[i + 3]]);
      }
    }

    function keptAt(key) {
      const found = kept.get(key);
      return found && segments[found[0]] ? found : null;
    }

    // Another tab may have dropped the segment to keep the storage in bounds, or a power cut left it unfinished; its
    // blocks are then read again.
    async function readKept(segment, offset, length) {
      const held = segments[segment];
      if (held.end && !held.finished) {
        held.finished = readHeld(held, held.end, EndMark.length).then((bytes) => String(bytes) === String(EndMark));
        channel.postMessage({type: 'used', segment: held.handle.name});
      }
      const data = (!held.end || await held.finished) && await readHeld(held, offset, length);
      if (!data) segments[segment] = null;
      return data;
    }

    async function readHeld(held, offset, length) {
      if (sharedReads) {
        try {
          held.access ??= held.handle.createSyncAccessHandle({mode: 'read-only'});
          const out = new Uint8Array(length);
          if ((await held.access).read(out, {at: offset}) === length) return out;
        } catch {
        }
      }
      try {
        held.file ??= await held.handle.getFile();
        return new Uint8Array(fileReader.readAsArrayBuffer(held.file.slice(offset, offset + length)));
      } catch {
        return null;
      }
    }

    let pending = [];
    let pendingBytes = 0;
    // Blocks read from the folder and not yet in a segment, by key. The reader reads a package it opens twice over
    // and again soon after, and a read that came before the segment was written went to the folder again: on a
    // first visit, more than half of everything read from it.
    const queued = new Map();
    let queuedBytes = 0;
    let keepTimer = 0;
    let keeping = false;
    // Segments are written by a worker of their own (game-folder-keeper.js): a write waits for the disk, and every
    // read of this module would wait with it here. What isn't written yet waits in memory, up to this much: past
    // it, as with a slow or nearly full disk, a read of the folder is noted here and done again once the rest is written.
    const MostWaiting = 256 * 1024 * 1024;
    const skipped = [];
    let keeper = null;
    const written = new Map();
    // Once the storage refused a segment, this visit keeps nothing more, and the page makes room for the next one.
    let storageFull = false;

    function roomToKeep() {
      return keptFolder && !storageFull && queuedBytes < MostWaiting;
    }

    function writeSegment(stem, runs, index) {
      if (!keeper) {
        keeper = new Worker(new URL('game-folder-keeper.js', self.location.href));
        keeper.onmessage = (event) => {
          if (event.data.full && !storageFull) {
            storageFull = true;
            channel.postMessage({type: 'full'});
          }
          written.get(event.data.stem)?.(event.data.kept);
          written.delete(event.data.stem);
        };
        keeper.onerror = () => {
          for (const answer of written.values()) answer(false);
          written.clear();
        };
      }
      return new Promise((resolve) => {
        written.set(stem, resolve);
        keeper.postMessage({stem, runs, index}, runs);
      });
    }

    // What one read of the folder gave, from this block on.
    function keep(entry, block, data) {
      if (queuedBytes >= MostWaiting) {
        skipped.push([entry, block, data.length]);
        return;
      }
      for (let at = 0; at < data.length; at += Block)
        remember(entry.id, block + at / Block, data.subarray(at, at + Block));
    }

    async function keepSkipped() {
      while (skipped.length && source && !keeping && !storageFull) {
        const [entry, block, length] = skipped.pop();
        const data = await fromSource(entry, block * Block, length);
        if (data) keep(entry, block, data);
      }
    }

    function remember(id, block, bytes) {
      const key = id * PerFile + block;
      if (!keptFolder || storageFull || keptAt(key) || queued.has(key)) return;
      queued.set(key, bytes);
      queuedBytes += bytes.length;
      pending.push([id, block, bytes]);
      pendingBytes += bytes.length;
      clearTimeout(keepTimer);
      if (pendingBytes >= SegmentSize) keepPending();
      else keepTimer = setTimeout(keepPending, 2000);
    }

    async function keepPending() {
      if (keeping || !pending.length) return;
      keeping = true;
      const batch = pending;
      pending = [];
      pendingBytes = 0;
      const stem = Date.now().toString(36).padStart(9, '0') + '-' + Math.random().toString(36).slice(2, 10);
      try {
        const fileOf = new Map();
        const files = [];
        const blocks = [];
        const runs = [];
        let at = 0;
        // The blocks of one read of the folder lie side by side in its buffer and go as one run, copied: reads are
        // served from that buffer until the segment is there.
        let run = null;
        const endRun = () => {
          if (run) runs.push(run.buffer.slice(run.offset, run.offset + run.length));
          run = null;
        };
        for (const [id, block, bytes] of batch) {
          if (!fileOf.has(id)) fileOf.set(id, files.push(keys[id]) - 1);
          if (run && bytes.buffer === run.buffer && bytes.byteOffset === run.offset + run.length) {
            run.length += bytes.length;
          } else {
            endRun();
            run = {buffer: bytes.buffer, offset: bytes.byteOffset, length: bytes.length};
          }
          blocks.push(fileOf.get(id), block, at, bytes.length);
          at += bytes.length;
        }
        endRun();
        runs.push(EndMark.slice().buffer);

        const index = {files, blocks};
        if (await writeSegment(stem, runs, index)) await addSegment(await keptFolder.getFileHandle(stem + '.bin'), index);
      } catch {
      } finally {
        for (const [id, block, bytes] of batch) {
          queued.delete(id * PerFile + block);
          queuedBytes -= bytes.length;
        }
        keeping = false;
        if (pendingBytes >= SegmentSize) keepPending();
        else if (pending.length) keepTimer = setTimeout(keepPending, 2000);
        else keepSkipped();
      }
    }

    // Each read is a trip from this thread to the file and back, so small reads (headers, tables, an ini read line
    // by line) are kept in memory too, for the next ones.
    const memory = new Map();
    let memoryBytes = 0;

    function inMemory(key) {
      const bytes = memory.get(key);
      if (!bytes) return null;
      memory.delete(key);
      memory.set(key, bytes);
      return bytes;
    }

    function keepInMemory(key, bytes) {
      if (memory.has(key)) return;
      // A block is a view of the whole read it came in, up to 8 MB read ahead: kept as it is, it would hold all of it.
      if (bytes.byteLength !== bytes.buffer.byteLength) bytes = bytes.slice();
      memory.set(key, bytes);
      memoryBytes += bytes.length;
      for (const [old, data] of memory) {
        if (memoryBytes <= MemoryBudget) break;
        memory.delete(old);
        memoryBytes -= data.length;
      }
    }

    function sourceReady() {
      if (source) return Promise.resolve(source);
      if (!sourceArrived) {
        let resolve;
        const promise = new Promise((done) => (resolve = done));
        sourceArrived = {promise, resolve};
        channel.postMessage({type: 'need'});
      }
      return sourceArrived.promise;
    }

    async function fromSource(entry, offset, length) {
      for (let tries = 0; tries < 2; tries++) {
        const from = await sourceReady();
        if (from.http) {
          const response = await fetch('/game/' + entry.name, {headers: {'Range': `bytes=${offset}-${offset + length - 1}`}});
          return new Uint8Array(await response.arrayBuffer());
        }
        try {
          return new Uint8Array(fileReader.readAsArrayBuffer(from.files.get(entry.name.toLowerCase()).slice(offset, offset + length)));
        } catch {
          // A file written over since the folder was chosen can't be read through it any more: the page finds the
          // folder again.
          if (source !== from) continue;
          source = sourceArrived = null;
          channel.postMessage({type: 'stale'});
        }
      }
      return null;
    }

    function place(out, offset, at, data) {
      const from = Math.max(offset, at);
      const to = Math.min(offset + out.length, at + data.length);
      if (to > from) out.set(data.subarray(from - at, to - at), from - offset);
    }

    // Whole blocks: from memory, from the kept segments (a run of neighbours in one read), else from the folder
    // (a run of missing neighbours in one read), which keeps them for later.
    async function readRange(entry, offset, length) {
      const small = length < Straight;
      const base = entry.id * PerFile;
      const last = Math.floor((offset + length - 1) / Block);
      const out = new Uint8Array(length);
      for (let block = Math.floor(offset / Block); block <= last;) {
        const remembered = small && inMemory(base + block);
        if (remembered) {
          place(out, offset, block * Block, remembered);
          block++;
          continue;
        }

        const waiting = queued.get(base + block);
        if (waiting) {
          place(out, offset, block * Block, waiting);
          block++;
          continue;
        }

        const found = keptAt(base + block);
        if (found) {
          let end = block;
          let bytes = found[2];
          for (let next; end < last && (next = keptAt(base + end + 1)) && next[0] === found[0] && next[1] === found[1] + bytes; end++)
            bytes += next[2];
          const data = await readKept(found[0], found[1], bytes);
          if (data) {
            place(out, offset, block * Block, data);
            if (small)
              for (let b = block; b <= end; b++)
                keepInMemory(base + b, data.subarray((b - block) * Block, (b - block + 1) * Block));
            block = end + 1;
            continue;
          }
        }

        let end = block;
        while (end < last && !keptAt(base + end + 1) && !queued.has(base + end + 1) && !(small && memory.has(base + end + 1)))
          end++;
        // A file read in order, as a package the reader unpacks whole a chunk at a time, is read ahead of the asks,
        // twice as far each time it goes on: a read of the folder costs about the same whatever its size. A texture
        // file, read a few chunks here and there, is hardly read ahead. Only with room to keep blocks, as what was
        // read ahead waits there for its ask.
        entry.ahead = !entry.copy && roomToKeep() && entry.readTo === block ? Math.min(Math.max(entry.ahead * 2, FirstAhead), MostAhead) : 0;
        const lastBlock = Math.floor((entry.size - 1) / Block);
        for (let more = entry.ahead; more > 0 && end < lastBlock && !keptAt(base + end + 1) && !queued.has(base + end + 1) && !memory.has(base + end + 1); more--)
          end++;
        entry.readTo = end + 1;
        const start = block * Block;
        const wanted = Math.min((end + 1) * Block, entry.size) - start;
        const data = (entry.copy && await readCopy(entry, start, wanted)) || await fromSource(entry, start, wanted);
        if (!data) return null;
        place(out, offset, start, data);
        if (!entry.copy) keep(entry, block, data);
        if (small)
          for (let b = block; b <= end; b++)
            keepInMemory(base + b, data.subarray((b - block) * Block, (b - block + 1) * Block));
        block = end + 1;
      }
      return out;
    }

    wasmFS$backends[backend] = {
      allocFile: async (file) => {},
      freeFile: async (file) => {},
      write: async (file, buffer, length, offset) => -{{{ cDefs.EACCES }}},
      read: async (file, buffer, length, offset) => {
        const path = UTF8ToString(__game_folder_file_path(file));
        if (path === '.list') {
          const bytes = (await list()).subarray(offset, offset + length);
          HEAPU8.set(bytes, buffer);
          return bytes.length;
        }
        const entry = entries.get(path.toLowerCase());
        length = Math.min(length, (entry?.size ?? 0) - offset);
        if (length <= 0) return 0;
        const bytes = await readRange(entry, offset, length);
        if (!bytes) return -{{{ cDefs.EIO }}};
        HEAPU8.set(bytes, buffer);
        return bytes.length;
      },
    };
  },
});
