// Copies the game's files whole into the browser's storage (OPFS game-files/whole), for a viewer who asked for it
// (game-folder-page.js): GameFolder.js then reads them there, and the folder is never needed again. copied.json names
// the finished files; a copy cut short, as with its page closed, goes on where it stopped.

const Piece = 8 * 1024 * 1024;
const NoteEveryMs = 5000;
const LeftFree = 3e9;

const reader = new FileReaderSync();

async function finishedBefore(kept) {
  try {
    return new Set(JSON.parse(reader.readAsText(await (await kept.getFileHandle('copied.json')).getFile())));
  } catch {
    return new Set();
  }
}

async function noteFinished(kept, finished) {
  const access = await (await kept.getFileHandle('copied.json', {create: true})).createSyncAccessHandle();
  try {
    access.truncate(0);
    access.write(new TextEncoder().encode(JSON.stringify([...finished])), {at: 0});
    access.flush();
  } finally {
    access.close();
  }
}

// Drops the file cut short and the newest copies: matches and the blocks a visit keeps need room in the same storage.
async function leaveRoom(whole, finished) {
  const newestFirst = [...finished].reverse();
  for await (const [name] of whole.entries())
    if (!finished.has(name)) newestFirst.unshift(name);
  let freed = 0;
  for (const name of newestFirst) {
    if (freed >= LeftFree) break;
    try {
      const {size} = await (await whole.getFileHandle(name)).getFile();
      await whole.removeEntry(name);
      finished.delete(name);
      freed += size;
    } catch {
      // A viewer is reading it.
    }
  }
}

// `files`: [name in the copy, file], in the order to copy them.
async function copy(files) {
  const root = await navigator.storage.getDirectory();
  const kept = await root.getDirectoryHandle('game-files', {create: true});
  const whole = await kept.getDirectoryHandle('whole', {create: true});

  const wanted = new Set(files.map(([name]) => name));
  const finished = new Set([...(await finishedBefore(kept))].filter((name) => wanted.has(name)));
  // Finished ones aren't opened again: a viewer may be reading them.
  const left = files.filter(([name]) => !finished.has(name));
  const total = files.reduce((sum, [, file]) => sum + file.size, 0);
  let done = total - left.reduce((sum, [, file]) => sum + file.size, 0);
  if (!left.length) return;

  for await (const [name] of whole.entries())
    if (!wanted.has(name)) await whole.removeEntry(name).catch(() => {});

  let toldAt = 0;
  let notedAt = performance.now();
  try {
    for (const [name, file] of left) {
      const access = await (await whole.getFileHandle(name, {create: true})).createSyncAccessHandle();
      try {
        let at = Math.min(access.getSize(), file.size);
        done += at;
        while (at < file.size) {
          const piece = new Uint8Array(reader.readAsArrayBuffer(file.slice(at, at + Piece)));
          // A browser may write part of a piece instead of refusing it when the storage fills.
          const wrote = access.write(piece, {at});
          at += wrote;
          done += wrote;
          if (wrote !== piece.length) throw new DOMException('Storage full', 'QuotaExceededError');
          if (performance.now() - toldAt > 500) {
            toldAt = performance.now();
            self.postMessage({done, total});
          }
        }
        access.flush();
      } finally {
        access.close();
      }
      finished.add(name);
      if (performance.now() - notedAt > NoteEveryMs) {
        notedAt = performance.now();
        await noteFinished(kept, finished);
      }
    }
  } catch (error) {
    if (error?.name !== 'QuotaExceededError') throw error;
    await leaveRoom(whole, finished);
    done = files.reduce((sum, [name, file]) => (finished.has(name) ? sum + file.size : sum), 0);
    self.postMessage({done, total, full: true});
    return;
  } finally {
    await noteFinished(kept, finished);
  }
  self.postMessage({done, total, finished: true});
}

self.onmessage = (event) => {
  // One page of the site copies at a time.
  navigator.locks.request('wolper-game-copy', {ifAvailable: true}, async (lock) => {
    if (!lock) return;
    try {
      await copy(event.data.files);
    } catch {
      self.postMessage({failed: true});
    }
  });
};
