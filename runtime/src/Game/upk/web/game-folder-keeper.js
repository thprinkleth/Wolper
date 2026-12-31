// Writes the game-file blocks GameFolder.js keeps, a segment at a time, on a thread of its own: a write waits for
// the disk, and on a slow or nearly full one the thread that serves reads would wait with it.

self.onmessage = async (event) => {
  const {stem, runs, index} = event.data;
  let folder = null;
  let access = null;
  try {
    const root = await navigator.storage.getDirectory();
    folder = await (await root.getDirectoryHandle('game-files', {create: true})).getDirectoryHandle('blocks', {create: true});
    access = await (await folder.getFileHandle(stem + '.bin', {create: true})).createSyncAccessHandle();
    let at = 0;
    for (const run of runs) {
      // A browser may write part of a run instead of refusing it when the storage fills.
      if (access.write(new Uint8Array(run), {at}) !== run.byteLength) throw new DOMException('Storage full', 'QuotaExceededError');
      at += run.byteLength;
    }
    // Not flushed: that waits for the disk, at times for seconds, and holds up every segment after it. A power cut
    // meanwhile leaves the file without its end mark (GameFolder.js).
    access.close();
    access = null;

    // After its blocks: a segment without its .idx is unfinished and never read.
    const indexAccess = await (await folder.getFileHandle(stem + '.idx', {create: true})).createSyncAccessHandle();
    indexAccess.write(new TextEncoder().encode(JSON.stringify(index)), {at: 0});
    indexAccess.close();
    self.postMessage({stem, kept: true});
  } catch (error) {
    // The blocks stay unkept and are read from the folder again next time.
    access?.close();
    folder?.removeEntry(stem + '.bin').catch(() => {});
    self.postMessage({stem, kept: false, full: error?.name === 'QuotaExceededError'});
  }
};
