// Keeps the Paladins folder a viewer's page was given, and answers every viewer page and module that asks for it
// (game-folder-page.js, GameFolder.js). A folder chosen through the file chooser is gone with the page it was chosen
// in, and the next replay, or the same one reloaded, would ask for it again. The folder is held in a shared worker, this
// same script, which lives while any page that includes it does and in Chrome for a moment longer, so through a reload.
// A site that shows each replay in a frame of its own includes it in the page around them.
(() => {
  if ('document' in self && 'SharedWorker' in self) {
    try {
      new SharedWorker(document.currentScript.src, {extendedLifetime: true});
      return;
    } catch {
    }
  }

  let held = null;
  const channel = new BroadcastChannel('wolper-game-folder');
  channel.onmessage = (event) => {
    const data = event.data;
    if ((data?.type === 'files' || data?.type === 'hold') && data.listing) held = {...data, type: 'files'};
    else if (data?.type === 'stale') held = null;
    else if ((data?.type === 'list' || data?.type === 'need') && held) channel.postMessage(held);
  };
  // Whoever has it already.
  channel.postMessage({type: 'list'});
})();
