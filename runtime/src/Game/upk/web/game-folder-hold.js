// Keeps the Paladins folder a viewer's page was given for as long as the page that includes this script lives, and
// answers every viewer page and module that asks for it (game-folder-page.js, GameFolder.js). A site that shows each
// replay in a frame of its own includes it in the page around them: a folder chosen through the file chooser is gone
// with the frame it was chosen in, and the next replay would ask for it again.
(() => {
  let held = null;
  const channel = new BroadcastChannel('wolper-game-folder');
  channel.onmessage = (event) => {
    const data = event.data;
    if (data?.type === 'files' && data.listing) held = data;
    else if ((data?.type === 'list' || data?.type === 'need') && held) channel.postMessage(held);
  };
})();
