// Firefox builds a render pipeline on the thread that also shows the page, asynchronous or not, so a replay loses
// frames whenever something new comes into view. Chromium builds them aside and keeps them on disk. Elsewhere the page
// does that itself: it keeps what each pipeline was made from (IndexedDB) and builds the ones a replay will likely need
// while it loads, one at a time, and the device's own calls hand out what is built already.

addToLibrary({
  wolper_keep_pipelines__deps: ['$WebGPU'],
  wolper_keep_pipelines__sig: 'vp',
  wolper_keep_pipelines: function(devicePtr) {
    // Only Chromium has this property.
    if (navigator.userAgentData) return;
    // Several replays' worth: one uses 250 to 700.
    const MostKept = 2000;
    const MostVisitsNoted = 8;
    // The share of this visit's pipelines so far that an earlier one used too, for its others to be worth building.
    const AlikeFrom = 0.6;

    const device = WebGPU.getJsObject(devicePtr);
    const native = {};
    for (const name of ['createShaderModule', 'createBindGroupLayout', 'createPipelineLayout', 'createRenderPipeline', 'createRenderPipelineAsync']) native[name] = device[name].bind(device);

    // What a pipeline's modules and layout were made from, so its descriptor written as JSON says all of it: that text
    // is the pipeline's key. A module stands in it as the hash of its code.
    const madeFrom = new WeakMap();
    const codes = new Map();
    const keyOf = (descriptor) => JSON.stringify(descriptor, (name, value) => madeFrom.get(value) ?? value);
    const hashOf = (text) => {
      let a = 0xdeadbeef, b = 0x41c6ce57;
      for (let k = 0; k < text.length; k++) {
        const c = text.charCodeAt(k);
        a = Math.imul(a ^ c, 2654435761);
        b = Math.imul(b ^ c, 1597334677);
      }
      a = Math.imul(a ^ (a >>> 16), 2246822507) ^ Math.imul(b ^ (b >>> 13), 3266489909);
      b = Math.imul(b ^ (b >>> 16), 2246822507) ^ Math.imul(a ^ (a >>> 13), 3266489909);
      return (a >>> 0).toString(16) + '-' + (b >>> 0).toString(16);
    };
    const modulesOf = (pipeline) => [pipeline.vertex.module, pipeline.fragment?.module].filter(Boolean);

    const database = new Promise((resolve, reject) => {
      const open = indexedDB.open('wolper-pipelines', 1);
      open.onupgradeneeded = () => {
        open.result.createObjectStore('codes');
        open.result.createObjectStore('pipelines');
      };
      open.onsuccess = () => resolve(open.result);
      open.onerror = () => reject(open.error);
    });
    const change = (what) => database.then((db) => {
      const transaction = db.transaction(['codes', 'pipelines'], 'readwrite');
      what(transaction.objectStore('codes'), transaction.objectStore('pipelines'));
    }).catch(() => {});

    const visit = Date.now();
    const keptCodes = new Set();
    const used = new Set();
    const noteUsed = (key) => {
      if (used.has(key)) return;
      used.add(key);
      const modules = modulesOf(JSON.parse(key)).filter((id) => !keptCodes.has(id));
      for (const id of modules) keptCodes.add(id);
      const order = used.size;
      change((codeStore, pipelineStore) => {
        for (const id of modules) codeStore.put(codes.get(id), id);
        const known = pipelineStore.get(key);
        known.onsuccess = () => pipelineStore.put({visits: [visit, ...(known.result?.visits ?? [])].slice(0, MostVisitsNoted), order}, key);
      });
    };

    const ready = new Map();
    const coming = new Map();
    const asked = [];
    const kept = new Map(); // The earlier visits that used each.
    // The next one worth building, if any: from the earlier visit most like this one so far, as one to the same map or
    // with the same champions is. Building what other replays used would cost this one the frames it is meant to save.
    const nextKept = () => {
      const shared = new Map();
      for (const key of used)
        for (const earlier of kept.get(key) ?? []) shared.set(earlier, (shared.get(earlier) ?? 0) + 1);
      let best = null;
      let mostShared = used.size * AlikeFrom;
      for (const [key, visits] of kept) {
        if (ready.has(key) || coming.has(key)) continue;
        const most = Math.max(...visits.map((earlier) => shared.get(earlier) ?? 0));
        if (most <= mostShared) continue;
        best = key;
        mostShared = most;
      }
      return best;
    };
    let building = false;
    const build = async () => {
      if (building) return;
      building = true;
      for (;;) {
        const wanted = asked.shift();
        const key = wanted ? null : nextKept();
        if (wanted) await wanted();
        else if (key) await buildKept(key);
        else break;
      }
      building = false;
    };
    const make = async (key, descriptor) => {
      const pipeline = await native.createRenderPipelineAsync(descriptor);
      ready.set(key, pipeline);
      return pipeline;
    };

    device.createShaderModule = (descriptor) => {
      const module = native.createShaderModule(descriptor);
      const id = hashOf(descriptor.code);
      codes.set(id, descriptor.code);
      madeFrom.set(module, id);
      return module;
    };
    for (const name of ['createBindGroupLayout', 'createPipelineLayout']) {
      device[name] = (descriptor) => {
        const layout = native[name](descriptor);
        madeFrom.set(layout, descriptor);
        return layout;
      };
    }
    device.createRenderPipeline = (descriptor) => {
      const key = keyOf(descriptor);
      noteUsed(key);
      if (!ready.has(key)) ready.set(key, native.createRenderPipeline(descriptor));
      return ready.get(key);
    };
    device.createRenderPipelineAsync = (descriptor) => {
      const key = keyOf(descriptor);
      noteUsed(key);
      if (ready.has(key)) return Promise.resolve(ready.get(key));
      if (!coming.has(key)) {
        coming.set(key, new Promise((resolve, reject) => asked.push(() => make(key, descriptor).then(resolve, reject))));
        build();
      }
      return coming.get(key);
    };

    const layouts = new Map();
    const layoutFrom = (description) => {
      const text = JSON.stringify(description);
      if (!layouts.has(text)) layouts.set(text, native.createPipelineLayout({bindGroupLayouts: description.bindGroupLayouts.map(native.createBindGroupLayout)}));
      return layouts.get(text);
    };
    const modules = new Map();
    const moduleFrom = (id) => {
      if (!modules.has(id)) modules.set(id, native.createShaderModule({code: codes.get(id)}));
      return modules.get(id);
    };
    const buildKept = async (key) => {
      try {
        const descriptor = JSON.parse(key);
        descriptor.layout = layoutFrom(descriptor.layout);
        descriptor.vertex.module = moduleFrom(descriptor.vertex.module);
        if (descriptor.fragment) descriptor.fragment.module = moduleFrom(descriptor.fragment.module);
        const made = make(key, descriptor);
        coming.set(key, made);
        await made;
      } catch {
        kept.delete(key);
        coming.delete(key);
      }
    };
    const answer = (request) => new Promise((resolve, reject) => {
      request.onsuccess = () => resolve(request.result);
      request.onerror = () => reject(request.error);
    });
    database.then(async (db) => {
      const transaction = db.transaction(['codes', 'pipelines']);
      const codeStore = transaction.objectStore('codes');
      const pipelineStore = transaction.objectStore('pipelines');
      const [ids, texts, keys, uses] = await Promise.all([codeStore.getAllKeys(), codeStore.getAll(), pipelineStore.getAllKeys(), pipelineStore.getAll()].map(answer));
      const latest = keys.map((key, k) => ({key, ...uses[k]})).sort((a, b) => b.visits[0] - a.visits[0]);
      const old = latest.splice(MostKept);
      // What most replays use first, in the order the last one came to need it.
      latest.sort((a, b) => b.visits.length - a.visits.length || a.order - b.order);
      const needed = new Set(latest.flatMap(({key}) => modulesOf(JSON.parse(key))));
      ids.forEach((id, k) => {
        if (!needed.has(id)) return;
        codes.set(id, texts[k]);
        keptCodes.add(id);
      });
      if (old.length) {
        change((codeStore, pipelineStore) => {
          for (const {key} of old) pipelineStore.delete(key);
          for (const id of ids) if (!needed.has(id) && !keptCodes.has(id)) codeStore.delete(id);
        });
      }
      for (const {key, visits} of latest) kept.set(key, visits);
      build();
    }).catch(() => {});
  }
});
