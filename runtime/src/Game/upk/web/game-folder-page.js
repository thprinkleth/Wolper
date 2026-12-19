// The page's side of the game folder (GameFolder.js): finds the viewer's Paladins folder and hands its listing and
// files to every module thread that asks. What the modules read from it is kept in the browser's storage with the
// folder's listing, so a later visit starts from those without asking; the folder is asked for again only when a
// replay needs files that aren't kept yet. Chrome and Edge also remember a folder chosen through their folder picker,
// though that picker refuses folders under Program Files, where Steam and the Epic store install the game; there, and
// in Firefox, the older file chooser takes the folder.
// A page that has the folder also answers the modules of every other page of the site, in another frame or tab, so
// a page first asks whether one does before it asks its viewer; game-folder-hold.js keeps a folder between pages.
// `?gamefolder=http` serves the page's /game/ instead, for test runs; `?gamefolder=http-later` serves it only once the
// page would ask for the folder. `?warm` never asks the viewer for anything (see index.html).
(() => {
  const wanted = ['chaosgame/cookedpcconsole/', 'chaosgame/config/', 'binaries/win64/'];
  const cooked = wanted[0];
  const KeptCap = 20 * 1024 ** 3;
  const test = new URLSearchParams(location.search).get('gamefolder');
  const quiet = new URLSearchParams(location.search).has('warm');

  // The cooked folder's language folders (English(US)) hold the voice lines' sound packages.
  function used(path) {
    const lower = path.toLowerCase();
    return wanted.some((prefix) => lower.startsWith(prefix) && lower.slice(prefix.length).split('/').length <= (prefix === cooked ? 2 : 1));
  }

  // What every module gets when it asks: the listing it mounts, with the files or HTTP where the page has a source.
  let answer = null;
  let stored = null;
  let asking = null;
  const channel = new BroadcastChannel('wolper-game-folder');
  channel.onmessage = (event) => {
    const type = event.data?.type;
    if (type === 'list' && answer) channel.postMessage(answer);
    else if (type === 'need' && answer) supplyFolder();
    else if (type === 'changed') showChanged();
    else if (type === 'full') makeRoom();
  };

  function setAnswer(next) {
    answer = next;
    channel.postMessage(answer);
  }

  // What another page of the site answers its modules with, when one has the folder; null after a moment without.
  function fromAnotherPage() {
    return new Promise((resolve) => {
      const ask = new BroadcastChannel('wolper-game-folder');
      const done = (found) => {
        ask.close();
        resolve(found);
      };
      ask.onmessage = (event) => {
        if (event.data?.listing && event.data.type !== 'kept') done(event.data);
      };
      ask.postMessage({type: 'list'});
      setTimeout(() => done(null), 200);
    });
  }

  // Sorted, so a folder gives the same listing however it was chosen: the reader keys its answers by it.
  function listingOf(files) {
    return files.map(([path, file]) => `${path}\t${file.size}\t${file.lastModified}`).sort().join('\n');
  }

  async function gameFiles() {
    return (await navigator.storage.getDirectory()).getDirectoryHandle('game-files', {create: true});
  }

  async function keptListing() {
    try {
      return await (await (await (await gameFiles()).getFileHandle('listing.txt')).getFile()).text();
    } catch {
      return null;
    }
  }

  async function keepListing(listing) {
    try {
      const writable = await (await (await gameFiles()).getFileHandle('listing.txt', {create: true})).createWritable();
      await writable.write(listing);
      await writable.close();
      // Firefox asks the viewer first, and its answer may never come: the page doesn't wait for it.
      if (!(await navigator.storage.persisted())) navigator.storage.persist().catch(() => {});
    } catch {
    }
  }

  // Browsers refuse writes well short of the quota estimate() reports: Firefox counts the site's other subdomains
  // against it, and a quota Chrome was told to keep to doesn't show there. What the site held when a write was refused
  // is kept as its real limit, for a week: space freed elsewhere since (the other subdomains' data cleared) counts again.
  const LimitKey = 'wolper-storage-limit';
  const LimitKept = 7 * 86400000;
  let storageFull = false;

  function learnedLimit() {
    try {
      const {bytes, at} = JSON.parse(localStorage.getItem(LimitKey)) || {};
      return bytes > 0 && Date.now() - at < LimitKept ? bytes : Infinity;
    } catch {
      return Infinity;
    }
  }

  // The size of everything the page's storage holds outside the kept blocks. A write's temporary file left behind
  // (its page closed, or the storage refused it) is dropped once it is an hour old.
  async function storedBeside(folder, blocks) {
    let total = 0;
    const hourAgo = Date.now() - 3600000;
    for await (const [name, entry] of folder.entries()) {
      if (entry.kind === 'directory' && (await entry.isSameEntry(blocks))) continue;
      if (entry.kind === 'directory') {
        total += await storedBeside(entry, blocks);
        continue;
      }
      try {
        const file = await entry.getFile();
        if (name.includes('.tmp.') && file.lastModified < hourAgo) await folder.removeEntry(name);
        else total += file.size;
      } catch {
      }
    }
    return total;
  }

  // Drops the oldest kept blocks past the cap, half the storage the site may use, or what leaves too little room for
  // the rest (the reader's answers, matches, settings), and segments a closed page or a refused write left
  // unfinished. `refused`: a write was just refused, so what the site holds now is its limit. Resolves with how much
  // was dropped. One page at a time, as several hear of a refused write at once.
  function trimKept(refused = false) {
    return navigator.locks.request('wolper-game-files-trim', async () => {
      const root = await navigator.storage.getDirectory();
      const folder = await (await gameFiles()).getDirectoryHandle('blocks', {create: true});
      const names = new Set();
      for await (const [name] of folder.entries()) names.add(name);
      // A segment is written in seconds: one still without its .idx after that never gets one.
      const abandoned = (Date.now() - 600000).toString(36).padStart(9, '0');
      const segments = [];
      for (const name of [...names].sort()) {
        if (!name.endsWith('.bin')) continue;
        const stem = name.slice(0, -4);
        if (!names.has(stem + '.idx')) {
          if (stem < abandoned) await folder.removeEntry(name).catch(() => {});
          continue;
        }
        try {
          segments.push([stem, (await (await folder.getFileHandle(name)).getFile()).size]);
        } catch {
        }
      }
      let total = segments.reduce((sum, [, size]) => sum + size, 0);
      const beside = await storedBeside(root, folder);
      if (refused && total + beside < learnedLimit()) {
        try {
          localStorage.setItem(LimitKey, JSON.stringify({bytes: total + beside, at: Date.now()}));
        } catch {
        }
      }
      const {quota} = await navigator.storage.estimate();
      const limit = Math.min(quota || Infinity, learnedLimit());
      const room = Math.max(1024 ** 3, limit / 10);
      const most = Math.min(KeptCap, limit / 2, limit - room - beside);
      let dropped = 0;
      for (const [stem, size] of segments) {
        if (total <= most) break;
        await folder.removeEntry(stem + '.idx').catch(() => {});
        await folder.removeEntry(stem + '.bin').catch(() => {});
        total -= size;
        dropped += size;
      }
      return dropped;
    });
  }

  // A write was refused for want of room: nothing more is kept this visit, and the kept blocks make room for the next.
  async function makeRoom() {
    storageFull = true;
    try {
      return await trimKept(true);
    } catch {
      return 0;
    }
  }

  async function filesAnswer(files) {
    const listing = listingOf(files);
    await keepListing(listing);
    return {type: 'files', listing, files};
  }

  async function httpAnswer() {
    const listing = (await (await fetch('/game/.list')).text()).split('\n').filter(Boolean).sort().join('\n');
    await keepListing(listing);
    return {type: 'http', listing};
  }

  function handles(mode, act) {
    return new Promise((resolve, reject) => {
      const open = indexedDB.open('wolper-web', 1);
      open.onupgradeneeded = () => open.result.createObjectStore('handles');
      open.onerror = () => reject(open.error);
      open.onsuccess = () => {
        const request = act(open.result.transaction('handles', mode).objectStore('handles'));
        request.onsuccess = () => resolve(request.result);
        request.onerror = () => reject(request.error);
      };
    });
  }

  async function storedFolder() {
    try {
      return (await handles('readonly', (store) => store.get('game'))) || null;
    } catch {
      return null;
    }
  }

  async function filesOfFolder(root) {
    const files = [];
    for (const prefix of wanted) {
      let folder = root;
      try {
        for (const part of prefix.split('/').filter(Boolean)) {
          let found = null;
          for await (const [name, child] of folder.entries()) {
            if (child.kind === 'directory' && name.toLowerCase() === part) found = child;
          }
          if (!found) throw new Error('missing ' + part);
          folder = found;
        }
      } catch {
        if (prefix === cooked) return null;
        continue;
      }
      const path = prefix.split('/').filter(Boolean);
      const entries = [];
      const take = async (directory, at, depth) => {
        for await (const [name, child] of directory.entries()) {
          if (child.kind === 'file') entries.push(child.getFile().then((file) => [[...at, name].join('/'), file]));
          else if (depth > 0) await take(child, [...at, name], depth - 1);
        }
      };
      await take(folder, path, prefix === cooked ? 1 : 0);
      files.push(...(await Promise.all(entries)));
    }
    return files;
  }

  function filesOfList(list) {
    const files = [];
    for (const file of list) {
      const path = file.webkitRelativePath.split('/').slice(1).join('/');
      if (used(path)) files.push([path, file]);
    }
    return files.some(([path]) => path.toLowerCase().startsWith(cooked)) ? files : null;
  }

  function chooseWithFileChooser() {
    return new Promise((resolve) => {
      const input = document.createElement('input');
      input.type = 'file';
      input.webkitdirectory = true;
      input.onchange = () => resolve(filesOfList(input.files));
      input.oncancel = () => resolve(undefined);
      input.click();
    });
  }

  const system = (() => {
    const platform = navigator.userAgentData?.platform || navigator.platform || '';
    return /mac/i.test(platform) ? 'mac' : /linux|x11|cros/i.test(platform) ? 'linux' : 'windows';
  })();

  const where = {
    windows: 'It\u2019s the folder with ChaosGame and Binaries in it: for Steam usually ' +
             'C:\\Program Files (x86)\\Steam\\steamapps\\common\\Paladins, for the Epic store C:\\Program Files\\Epic Games\\Paladins.',
    linux: 'It\u2019s the folder with ChaosGame and Binaries in it: for Steam usually ' +
           '~/.local/share/Steam/steamapps/common/Paladins, or steamapps/common/Paladins in a library on another drive. ' +
           'Press Ctrl+H in the chooser to show hidden folders.',
    mac: 'It\u2019s the Windows game\u2019s folder, with ChaosGame and Binaries in it: a copy from a Windows PC, or the one ' +
         'in your CrossOver or Whisky bottle under drive_c/Program Files (x86)/Steam/steamapps/common/Paladins. ' +
         'Press Cmd+Shift+. in the chooser to show hidden folders.',
  }[system] + ' Your files stay on this computer, even if the browser asks to upload them.';

  const style = `
    .wgf { position: fixed; inset: 0; z-index: 10; display: grid; place-items: center; padding: 16px; background: #11111b;
           color: #cdd6f4; font: 15px/1.5 "Montserrat Variable", "Montserrat", ui-sans-serif, system-ui, sans-serif; }
    .wgf.over { background: rgba(17, 17, 27, 0.78); }
    .wgf div { max-width: 480px; padding: 28px; background: #1e1e2e; border: 1px solid #313244; border-radius: 8px; }
    .wgf h1 { margin: 0 0 8px; font-size: 19px; font-weight: 600; }
    .wgf p { margin: 0 0 18px; color: #a6adc8; }
    .wgf p.problem { color: #cdd6f4; }
    .wgf button { font: inherit; font-weight: 600; padding: 8px 16px; border-radius: 8px; border: 0; cursor: pointer;
                  background: #b4befe; color: #181825; }
    .wgf button.plain { background: none; color: #b4befe; padding: 8px 4px; margin-left: 8px; }
    .wgf button:focus-visible { outline: 2px solid #74c7ec; outline-offset: 2px; }
    .wgf small { display: block; margin-top: 18px; color: #7f849c; font-size: 13px; }`;

  // One card over the page: a title, a line of text, up to two buttons and an optional hint under them.
  function card(over) {
    if (!document.getElementById('wgf-style')) {
      const sheet = document.head.appendChild(document.createElement('style'));
      sheet.id = 'wgf-style';
      sheet.textContent = style;
    }
    const screen = document.body.appendChild(document.createElement('section'));
    screen.className = over ? 'wgf over' : 'wgf';
    const box = screen.appendChild(document.createElement('div'));
    return {
      show({title, text, problem, primary, secondary, hint}) {
        box.replaceChildren();
        box.appendChild(document.createElement('h1')).textContent = title;
        const paragraph = box.appendChild(document.createElement('p'));
        paragraph.textContent = text;
        if (problem) paragraph.className = 'problem';
        if (primary) {
          const button = box.appendChild(document.createElement('button'));
          button.textContent = primary.label;
          button.onclick = primary.act;
          button.focus();
        }
        if (secondary) {
          const plain = box.appendChild(document.createElement('button'));
          plain.className = 'plain';
          plain.textContent = secondary.label;
          plain.onclick = secondary.act;
        }
        if (hint) box.appendChild(document.createElement('small')).textContent = hint;
      },
      close: () => screen.remove(),
    };
  }

  // Asks for the folder and resolves with what the modules are to get from it. `need`: the page is already showing
  // a replay, kept from earlier visits, that needs more of the folder.
  function askForFolder(need) {
    const shown = card(need);
    return new Promise((resolve) => {
      const show = (screen) => shown.show({hint: where, ...screen});

      async function took(found) {
        if (found === undefined) return;
        if (!found) {
          show({...start, title: 'That folder doesn\u2019t hold Paladins', problem: true, text: 'Choose the folder Paladins is installed in.'});
          return;
        }
        shown.close();
        resolve(await filesAnswer(found));
      }

      const fileChooser = {label: 'Choose the folder', act: async () => took(await chooseWithFileChooser())};
      const blocked = {
        title: 'Choose the folder once more',
        text: 'If your browser wouldn\u2019t open the folder because it holds system files, choose it here instead. ' +
              'The browser may ask to upload its files: nothing is sent, the page only reads them where they are.',
        primary: fileChooser,
      };

      async function pick() {
        let folder;
        try {
          folder = await showDirectoryPicker({id: 'paladins', mode: 'read'});
        } catch {
          // Also what a folder refused for holding system files ends in, once its message is closed.
          show(blocked);
          return;
        }
        const found = await filesOfFolder(folder);
        if (found) {
          stored = folder;
          await handles('readwrite', (store) => store.put(folder, 'game')).catch(() => {});
        }
        took(found);
      }

      async function reopen() {
        if ((await stored.requestPermission({mode: 'read'})) === 'granted') took(await filesOfFolder(stored));
      }

      // Chromium's folder picker refuses where the game usually is on Linux and macOS (other drives under /run/media,
      // bottles under ~/Library), so there the file chooser comes first. On Windows it refuses Program Files, which
      // the file chooser is offered for beside it.
      const pickerFirst = 'showDirectoryPicker' in self && system === 'windows';
      const picker = pickerFirst ? {label: 'Choose your Paladins folder', act: pick} : {...fileChooser, label: 'Choose your Paladins folder'};
      const secondary = pickerFirst ? {label: 'Choose it another way', act: fileChooser.act} : undefined;
      const primary = test === 'http-later' ? {label: 'Choose your Paladins folder', act: async () => {
        shown.close();
        resolve(await httpAnswer());
      }} : picker;
      const why = need
        ? 'Some of what this match shows hasn\u2019t been read from your Paladins folder before. Choose it once more: ' +
          'what\u2019s read is kept in this browser for next time.'
        : 'The replay is drawn with your game\u2019s own files, read from your Paladins folder. What it reads is kept in ' +
          'this browser, so you won\u2019t be asked each time.';
      const start = {title: need ? 'This replay needs more of your game' : 'Where is Paladins installed?', text: why, primary, secondary};

      if (stored && test !== 'http-later') {
        show({title: need ? 'This replay needs more of your game' : 'Open your Paladins folder',
              text: need ? why : 'Let this page read your Paladins folder again.',
              primary: {label: 'Open the folder', act: reopen},
              secondary: {label: 'Choose another', act: pick}});
      } else {
        show(start);
      }
    });
  }

  // A module needs a block that isn't kept. Modules keep reading by the listing they mounted; a folder that has
  // changed since is reported back by them (showChanged).
  function supplyFolder() {
    if (answer.type !== 'kept') {
      channel.postMessage(answer);
      return;
    }
    asking ??= fromAnotherPage()
      .then((found) => found || (quiet ? null : askForFolder(true)))
      .then((found) => {
        if (found) setAnswer({...found, listing: answer.listing});
        else self.WolperGameFolder.onNoFolder?.();
      });
  }

  let changedShown = false;
  function showChanged() {
    if (changedShown) return;
    changedShown = true;
    card(true).show({
      title: 'Paladins has been updated',
      text: 'Your game\u2019s files changed since this replay opened. Reload the page to read them again.',
      primary: {label: 'Reload', act: () => location.reload()},
    });
  }

  // Resolves once every module can be told what to mount: true, or false for a page that asks its viewer nothing
  // and found neither a folder nor anything kept.
  async function ready() {
    await trimKept().catch(() => {});
    if (test === 'http') {
      setAnswer(await httpAnswer());
      return true;
    }
    stored = 'showDirectoryPicker' in self ? await storedFolder() : null;
    if (stored && (await stored.queryPermission({mode: 'read'})) === 'granted') {
      const files = await filesOfFolder(stored);
      if (files) {
        setAnswer(await filesAnswer(files));
        return true;
      }
    }
    const borrowed = await fromAnotherPage();
    if (borrowed) {
      setAnswer(borrowed);
      return true;
    }
    const listing = await keptListing();
    if (quiet && !listing) return false;
    setAnswer(listing ? {type: 'kept', listing} : await askForFolder(false));
    return true;
  }

  // Whether the page can read what isn't kept yet without asking its viewer.
  function hasFolder() {
    return answer !== null && answer.type !== 'kept';
  }

  // A notice in the same card, for the page's own problems (no WebGPU and the like).
  function notice(title, text) {
    card(false).show({title, text, problem: true});
  }

  // onNoFolder: set by a page that asks its viewer nothing, called when a read needs the folder and no page has it.
  // makeRoom: for the page's own refused writes; storageFull: whether one was refused this visit.
  self.WolperGameFolder = {ready, notice, hasFolder, makeRoom, get storageFull() { return storageFull; }, onNoFolder: null};
})();
