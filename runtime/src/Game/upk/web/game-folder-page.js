// The page's side of the game folder (GameFolder.js): finds the viewer's Paladins folder and hands its listing and
// files to every module thread that asks. What the modules read from it is kept in the browser's storage with the
// folder's listing, so a later visit starts from those without asking; the folder is asked for again only when a
// replay needs files that aren't kept yet. Chrome and Edge also remember a folder chosen through their folder picker,
// though that picker refuses folders under Program Files, where Steam and the Epic store install the game; there, and
// in Firefox, the older file chooser takes the folder.
// A page that has the folder also answers the modules of every other page of the site, in another frame or tab, so
// a page first asks whether one does before it asks its viewer; game-folder-hold.js keeps a folder between pages.
// Where the browser can't remember the folder, a viewer can have the whole game copied into its storage instead
// (game-folder-copy.js).
// `?gamefolder=http` serves the page's /game/ instead, for test runs; `?gamefolder=http-later` serves it only once the
// page would ask for the folder. `?warm` never asks the viewer for anything (see index.html).
(() => {
  const cooked = 'ChaosGame/CookedPCConsole/';
  // All the modules read outside the cooked folder. The game and its launcher write other files there (settings,
  // logs), which would make the folder look like another one each time.
  const single = ['ChaosGame/Config/DefaultGame.ini', 'Binaries/Win64/MctsInterface.dll', 'Binaries/Win64/Paladins.exe'];
  // A match reads about 1 GB, much of it the same for all of them.
  const KeptCap = 4 * 1024 ** 3;
  const test = new URLSearchParams(location.search).get('gamefolder');
  const quiet = new URLSearchParams(location.search).has('warm');

  // The path a file is listed under, the same however the folder was chosen; null for one no module reads. The cooked
  // folder's language folders (English(US)) hold the voice lines' sound packages.
  function listedAs(path) {
    const lower = path.toLowerCase();
    if (!lower.startsWith(cooked.toLowerCase())) return single.find((one) => one.toLowerCase() === lower) ?? null;
    const rest = path.slice(cooked.length);
    return rest.split('/').length <= 2 ? cooked + rest : null;
  }

  // What every module gets when it asks: the listing it mounts, with the files or HTTP where the page has a source.
  let answer = null;
  let asking = null;
  // The kept segments read this visit, by file name.
  const used = new Set();
  const channel = new BroadcastChannel('wolper-game-folder');
  channel.onmessage = (event) => {
    const type = event.data?.type;
    if (type === 'list' && answer) channel.postMessage(answer);
    else if (type === 'need' && answer) supplyFolder();
    else if (type === 'stale') forgetFiles();
    else if (type === 'full') makeRoom();
    else if (type === 'used') used.add(event.data.segment);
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

  async function gameFiles() {
    return (await navigator.storage.getDirectory()).getDirectoryHandle('game-files', {create: true});
  }

  async function readKeptText(name) {
    try {
      return await (await (await (await gameFiles()).getFileHandle(name)).getFile()).text();
    } catch {
      return null;
    }
  }

  async function writeKeptText(name, text) {
    try {
      const writable = await (await (await gameFiles()).getFileHandle(name, {create: true})).createWritable();
      await writable.write(text);
      await writable.close();
    } catch {
    }
  }

  // What tells one version of a file from another, beside its size: a number made of its first and last bytes. Its
  // date doesn't, as a repair or another copy of the install dates every file anew. Listed in the date's place, it is
  // also the date the modules see, so it stays a possible one.
  async function markOf(file) {
    const End = 4096;
    const ends = file.size <= 2 * End ? file : new Blob([file.slice(0, End), file.slice(-End)]);
    const hash = new DataView(await crypto.subtle.digest('SHA-1', await ends.arrayBuffer()));
    return hash.getUint32(0) * 256 + hash.getUint8(4);
  }

  // Sorted, so a folder gives the same listing however it was chosen: with another one the page begins again. Files
  // whose date hasn't changed keep the mark they had.
  async function listingOf(files) {
    const before = JSON.parse((await readKeptText('marks.json')) || '{}');
    const marks = {};
    let next = 0;
    const work = async () => {
      while (next < files.length) {
        const [path, file] = files[next++];
        const known = before[path];
        marks[path] = known && known[0] === file.size && known[1] === file.lastModified ? known
          : [file.size, file.lastModified, await markOf(file)];
      }
    };
    await Promise.all(Array.from({length: 16}, work));
    await writeKeptText('marks.json', JSON.stringify(marks));
    return Object.entries(marks).map(([path, [size, , mark]]) => `${path}\t${size}\t${mark}`).sort().join('\n');
  }

  async function keepListing(listing) {
    await writeKeptText('files.txt', listing);
    // Firefox asks the viewer first, and its answer may never come: the page doesn't wait for it.
    navigator.storage.persisted().then((lasting) => lasting || navigator.storage.persist()).catch(() => {});
  }

  // Older builds listed and kept files by their dates, in listing.txt: nothing finds those blocks any more.
  async function dropKeptByDate() {
    const folder = await gameFiles();
    await folder.removeEntry('listing.txt');
    await folder.removeEntry('blocks', {recursive: true});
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

  // What the site may store in all, as far as anyone can tell before a write is refused: Chrome tells every site that it
  // has 10 GB left, whatever the disk holds.
  function storageLimit({quota = 0, usage = 0}) {
    const told = quota - usage === 10 * 1024 ** 3 ? Infinity : quota || Infinity;
    return Math.min(told, learnedLimit());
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

  // The name of a listed file's copy (game-folder-copy.js): another version of the file has another.
  const copyOf = (line) => line.toLowerCase().replaceAll('/', '!').replaceAll('\t', '~');

  async function copiedWhole() {
    const copied = new Set(JSON.parse((await readKeptText('copied.json')) || '[]'));
    return answer?.listing.split('\n').every((line) => copied.has(copyOf(line)));
  }

  // Drops the oldest kept blocks past the cap, half the storage the site may use, or what leaves too little room for
  // the rest (matches, settings), all of them once every file is copied whole, and segments a closed page or a refused
  // write left unfinished. Those read this visit go last: the oldest hold what every match reads. `refused`: a write
  // was just refused, so what the site holds now is its limit. Resolves with how much was dropped. One page at a time,
  // as several hear of a refused write at once.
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
      const limit = storageLimit(await navigator.storage.estimate());
      // The limit can be Infinity, and a difference of two such is no number.
      const most = (await copiedWhole()) ? 0 : Math.min(KeptCap, limit / 2, limit * 0.9 - beside, limit - 1024 ** 3 - beside);
      segments.sort(([a], [b]) => used.has(a + '.bin') - used.has(b + '.bin'));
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

  // `files`: [listed path, file] each.
  async function filesAnswer(files) {
    const listing = await listingOf(files);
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

  // The file or folder at a path under one, in whatever case the disk has it; null without.
  async function within(folder, path) {
    let at = folder;
    for (const part of path.toLowerCase().split('/').filter(Boolean)) {
      let found = null;
      for await (const [name, child] of at.entries())
        if (name.toLowerCase() === part) found = child;
      if (!found) return null;
      at = found;
    }
    return at;
  }

  async function filesOfFolder(root) {
    const packages = await within(root, cooked);
    if (!packages) return null;
    const files = [];
    const take = async (directory, at, depth) => {
      for await (const [name, child] of directory.entries()) {
        if (child.kind === 'file') files.push(child.getFile().then((file) => [at + name, file]));
        else if (depth > 0) await take(child, at + name + '/', depth - 1);
      }
    };
    await take(packages, cooked, 1);
    for (const path of single) {
      const file = await within(root, path);
      if (file) files.push(file.getFile().then((found) => [path, found]));
    }
    return Promise.all(files);
  }

  function filesOfList(list) {
    const files = [];
    for (const file of list) {
      const path = listedAs(file.webkitRelativePath.split('/').slice(1).join('/'));
      if (path) files.push([path, file]);
    }
    return files.some(([path]) => path.startsWith(cooked)) ? files : null;
  }

  // The folder, when the page can have it without asking its viewer: from another page of the site, or the one
  // remembered, while the browser lets the page read it.
  async function folderWithoutAsking() {
    const found = await fromAnotherPage();
    if (found) return found;
    const stored = await storedFolder();
    if (!stored || (await stored.queryPermission({mode: 'read'})) !== 'granted') return null;
    const files = await filesOfFolder(stored).catch(() => null);
    return files && filesAnswer(files);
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
    .wgf small { display: block; margin-top: 18px; color: #7f849c; font-size: 13px; }
    .wgf label { display: flex; gap: 10px; align-items: baseline; margin: 0 0 18px; cursor: pointer; }
    .wgf input { accent-color: #b4befe; }
    .wgf-copy { position: fixed; left: 10px; bottom: 58px; z-index: 5; display: flex; gap: 12px; align-items: center;
                padding: 6px 12px; border-radius: 6px; background: rgba(17, 17, 27, 0.85); color: #cdd6f4;
                font: 13px/1.5 "Montserrat Variable", "Montserrat", ui-sans-serif, system-ui, sans-serif; }
    .wgf-copy button { font: inherit; font-weight: 600; padding: 2px 4px; border: 0; background: none; color: #b4befe; cursor: pointer; }
    .wgf-copy button:focus-visible { outline: 2px solid #74c7ec; outline-offset: 2px; }`;

  function addStyle() {
    if (document.getElementById('wgf-style')) return;
    const sheet = document.head.appendChild(document.createElement('style'));
    sheet.id = 'wgf-style';
    sheet.textContent = style;
  }

  // A copy of the whole game in this browser's storage, for a viewer whose browser can't remember the folder.
  const CopyKey = 'wolper-keep-copy';
  const Gigabyte = 1e9;
  const CopySize = 30 * Gigabyte;
  // What the site keeps beside it: the blocks kept until the copy is whole, matches, settings.
  const BesideCopy = 5 * Gigabyte;

  function wantsCopy() {
    try {
      return localStorage.getItem(CopyKey) === 'on';
    } catch {
      return false;
    }
  }

  function setWantsCopy(on) {
    try {
      localStorage.setItem(CopyKey, on ? 'on' : 'off');
    } catch {
    }
  }

  async function copyFits() {
    const estimate = await navigator.storage.estimate();
    if (storageLimit(estimate) - estimate.usage > CopySize + BesideCopy) return true;
    // Firefox gives a site at most 10 GB until the viewer lets it keep its storage, which ticking the box asks for.
    return estimate.quota <= 10 * 1024 ** 3 && !(await navigator.storage.persisted());
  }

  // One card over the page: a title, a line of text, up to two buttons and an optional hint under them. `copy`: with the
  // choice to keep a copy of the game.
  function card(over) {
    addStyle();
    const screen = document.body.appendChild(document.createElement('section'));
    screen.className = over ? 'wgf over' : 'wgf';
    const box = screen.appendChild(document.createElement('div'));
    return {
      show({title, text, problem, primary, secondary, hint, copy}) {
        box.replaceChildren();
        box.appendChild(document.createElement('h1')).textContent = title;
        const paragraph = box.appendChild(document.createElement('p'));
        paragraph.textContent = text;
        if (problem) paragraph.className = 'problem';
        if (copy) {
          const label = box.appendChild(document.createElement('label'));
          const tick = label.appendChild(document.createElement('input'));
          tick.type = 'checkbox';
          tick.checked = wantsCopy();
          tick.onchange = () => {
            setWantsCopy(tick.checked);
            if (tick.checked) navigator.storage.persist().catch(() => {});
          };
          label.append(`Keep a copy of the game in this browser (${CopySize / Gigabyte} GB), so it never has to ask again`);
        }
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
  async function askForFolder(need) {
    let stored = 'showDirectoryPicker' in self ? await storedFolder() : null;
    const copy = await copyFits().catch(() => false);
    const shown = card(need);
    return new Promise((resolve) => {
      const show = (screen) => shown.show({hint: where, copy, ...screen});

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
              text: 'Let this page read your Paladins folder again. With \u201cAllow on every visit\u201d the browser won\u2019t ask any more.',
              primary: {label: 'Open the folder', act: reopen},
              secondary: {label: 'Choose another', act: pick}});
      } else {
        show(start);
      }
    });
  }

  // The files a module had can't be read any more, as after a game update: it asks again.
  function forgetFiles() {
    if (answer?.type !== 'files') return;
    answer = {type: 'kept', listing: answer.listing};
    asking = null;
  }

  // Where the page last began again (startOver), for a moment: two pages holding different folders could otherwise send
  // it back and forth.
  const StartedOverKey = 'wolper-started-over';

  function startedOverJustNow() {
    return Date.now() - Number(sessionStorage.getItem(StartedOverKey)) < 60000;
  }

  // The game's files are others than those this replay started from, which only a real change to them brings about: the
  // page begins again from them. Whoever holds the folder between pages gets it first (game-folder-hold.js).
  async function startOver(found) {
    await keepListing(found.listing);
    channel.postMessage({...found, type: 'hold'});
    await fromAnotherPage();
    sessionStorage.setItem(StartedOverKey, Date.now());
    location.reload();
  }

  // A module needs a block that isn't kept.
  function supplyFolder() {
    if (answer.type !== 'kept') {
      channel.postMessage(answer);
      return;
    }
    asking ??= (startedOverJustNow() ? Promise.resolve(null) : folderWithoutAsking())
      .then((found) => found || (quiet ? null : askForFolder(true)))
      .then((found) => {
        if (!found) self.WolperGameFolder.onNoFolder?.();
        else if (found.type === 'files' && found.listing !== answer.listing) startOver(found);
        else setAnswer({...found, listing: answer.listing});
      });
  }

  // Resolves once every module can be told what to mount: true, or false for a page that asks its viewer nothing
  // and found neither a folder nor anything kept.
  async function ready() {
    if (test === 'http') {
      setAnswer(await httpAnswer());
      return true;
    }
    const listing = await readKeptText('files.txt');
    if (listing) {
      setAnswer({type: 'kept', listing});
      return true;
    }
    await dropKeptByDate().catch(() => {});
    const found = (await folderWithoutAsking()) || (quiet ? null : await askForFolder(false));
    if (found) setAnswer(found);
    return Boolean(found);
  }

  // Once the replay has nothing left to load: takes the folder where the page can have it without asking, for what comes
  // next, keeps the storage in bounds and goes on with the copy.
  async function loaded() {
    if (answer?.type === 'kept') {
      const found = await folderWithoutAsking();
      if (found && found.listing === answer.listing) setAnswer(found);
    }
    await trimKept().catch(() => {});
    keepCopy();
  }

  function keepCopy() {
    if (quiet || answer?.type !== 'files' || !wantsCopy()) return;
    const files = new Map(answer.files);
    const inOrder = answer.listing.split('\n').map((line) => [copyOf(line), files.get(line.split('\t')[0])]);
    // The textures last: they are most of it, and a replay needs few of them.
    const texture = ([name]) => name.includes('.tfc~');
    const worker = new Worker(new URL('game-folder-copy.js', location.href));
    let line = null;
    const say = (text, stops) => {
      if (!line) {
        addStyle();
        line = document.body.appendChild(document.createElement('div'));
        line.className = 'wgf-copy';
        line.setAttribute('role', 'status');
        line.appendChild(document.createElement('span'));
      }
      line.firstChild.textContent = text;
      if (stops && !line.lastChild.onclick) {
        const stop = line.appendChild(document.createElement('button'));
        stop.textContent = 'Stop';
        stop.onclick = () => {
          setWantsCopy(false);
          end();
        };
      } else if (!stops) {
        line.querySelector('button')?.remove();
      }
    };
    const end = (text) => {
      worker.terminate();
      if (text) say(text);
      setTimeout(() => line?.remove(), text ? 8000 : 0);
    };
    worker.onmessage = ({data}) => {
      const amount = `${Math.floor(data.done / Gigabyte)} of ${Math.ceil(data.total / Gigabyte)} GB`;
      if (data.finished) {
        trimKept().catch(() => {});
        end('Paladins is kept in this browser now. It won\u2019t ask for the folder again.');
      } else if (data.full) {
        setWantsCopy(false);
        end(`This browser has no room for all of Paladins. ${amount} are kept.`);
      } else if (data.failed) {
        end('The copy of Paladins stopped. It goes on with the next replay.');
      } else {
        say(`Keeping a copy of Paladins: ${amount}`, true);
      }
    };
    worker.postMessage({files: [...inOrder.filter((one) => !texture(one)), ...inOrder.filter(texture)]});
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
  self.WolperGameFolder = {ready, loaded, notice, hasFolder, makeRoom, get storageFull() { return storageFull; }, onNoFolder: null};
})();
