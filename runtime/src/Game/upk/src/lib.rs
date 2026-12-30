//! Tempest's game-file reader, the methods of its `upk serve`, called in-process by UpkTool.cpp. A reader is
//! used by one thread at a time; nothing unwinds out of these functions.

use std::ffi::c_void;
use std::io::{Read, Seek, SeekFrom};
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::path::Path;

use serde_json::{json, Value as J};
use tempest_assets::audio;
use tempest_assets::mcts::workspace::Workspace;
use tempest_assets::serve::Server;
use tempest_assets::wwise::vorbis;

#[cfg(windows)]
mod placement;

// The browser's reader has its own worker and memory: nothing to keep out of the way of.
#[cfg(not(windows))]
mod placement {
    pub struct Scope;

    impl Scope {
        pub fn enter() -> Scope {
            Scope
        }
    }
}

include!(concat!(env!("OUT_DIR"), "/stamp.rs"));

// As in Tempest's upk: faster than the system heap for these parsers, and `mi_collect` returns what a closed
// reader held. The browser's reader frees its memory by ending its worker.
#[cfg(windows)]
#[global_allocator]
static ALLOCATOR: mimalloc::MiMalloc = mimalloc::MiMalloc;

/// Hands the caller one part of an answer, or an event.
pub type Receive = unsafe extern "C" fn(context: *mut c_void, part: u32, data: *const u8, size: usize);

const RESULT: u32 = 0;
const ERROR: u32 = 1;
const PAYLOAD: u32 = 2;
const EVENT: u32 = 3;

struct Sink {
    receive: Receive,
    context: *mut c_void,
}

// SAFETY: the caller keeps the context alive for the reader's life and calls from one thread at a time.
unsafe impl Send for Sink {}

impl Sink {
    fn give(&self, part: u32, data: &[u8]) {
        // SAFETY: the caller's receive function copies what it keeps before returning.
        unsafe { (self.receive)(self.context, part, data.as_ptr(), data.len()) }
    }
}

pub struct Reader {
    server: Server,
}

/// One Wwise medium as its sound package holds it.
fn medium(path: &str, offset: u64, size: usize) -> Result<Vec<u8>, String> {
    let mut bytes = vec![0; size];
    let mut file = std::fs::File::open(path).map_err(|e| e.to_string())?;
    file.seek(SeekFrom::Start(offset)).and_then(|_| file.read_exact(&mut bytes)).map_err(|e| e.to_string())?;
    Ok(bytes)
}

/// `wolper.wem {path, offset, size}`: one Wwise medium of a sound package as a file a browser decodes, Ogg Vorbis
/// or else WAV. The browser viewer plays the game's sounds itself, as it has no Wwise.
fn wem_file(params: &J) -> Result<(J, Vec<Vec<u8>>), String> {
    let path = params["path"].as_str().ok_or("missing parameter path")?;
    let offset = params["offset"].as_u64().ok_or("missing parameter offset")?;
    let size = params["size"].as_u64().ok_or("missing parameter size")? as usize;
    let bytes = medium(path, offset, size)?;
    if let Ok((ogg, info)) = vorbis::wem_to_ogg(&bytes) {
        return Ok((json!({ "type": "ogg", "channels": info.channels, "sampleRate": info.sample_rate, "duration": info.duration() }), vec![ogg]));
    }
    let pcm = audio::decode_any(&bytes).map_err(|e| e.to_string())?;
    Ok((json!({ "type": "wav", "channels": pcm.channels.len(), "sampleRate": pcm.sample_rate, "duration": pcm.duration() }), vec![audio::encode_wav(&pcm)]))
}

/// Four or six channels, in Vorbis's order, mixed for two speakers as a browser mixes them; one or two stay.
fn for_two_speakers(channels: Vec<Vec<f32>>) -> Vec<Vec<f32>> {
    const SIDE: f32 = std::f32::consts::FRAC_1_SQRT_2;
    let mix = |parts: &[(usize, f32)]| -> Vec<f32> {
        (0..channels[0].len()).map(|frame| parts.iter().map(|&(channel, share)| channels[channel][frame] * share).sum()).collect()
    };
    match channels.len() {
        4 => vec![mix(&[(0, 0.5), (2, 0.5)]), mix(&[(1, 0.5), (3, 0.5)])],
        6 => vec![mix(&[(0, 1.0), (1, SIDE), (3, SIDE)]), mix(&[(2, 1.0), (1, SIDE), (4, SIDE)])],
        _ => channels,
    }
}

/// One Wwise medium of a sound package as samples, on any thread. `receive` gets `{"channels", "sampleRate"}` and
/// then the samples as 32-bit floats, each channel's after the one before, or the error text.
///
/// # Safety
/// `path` points to that many bytes of UTF-8.
#[no_mangle]
pub unsafe extern "C" fn wolper_upk_sound(path: *const u8, path_size: usize, offset: u64, size: usize, receive: Receive, context: *mut c_void) {
    let sink = Sink { receive, context };
    let path = std::slice::from_raw_parts(path, path_size);
    let outcome = catch_unwind(AssertUnwindSafe(|| {
        let path = std::str::from_utf8(path).map_err(|_| "bad file name".to_string())?;
        let sound = audio::decode_any(&medium(path, offset, size)?).map_err(|e| e.to_string())?;
        let channels = for_two_speakers(sound.channels);
        let samples: Vec<u8> = channels.iter().flatten().flat_map(|sample| sample.to_le_bytes()).collect();
        Ok::<_, String>((json!({ "channels": channels.len(), "sampleRate": sound.sample_rate }), samples))
    }));
    match outcome {
        Ok(Ok((format, samples))) => {
            sink.give(RESULT, format.to_string().as_bytes());
            sink.give(PAYLOAD, &samples);
        }
        Ok(Err(error)) => sink.give(ERROR, error.as_bytes()),
        Err(_) => sink.give(ERROR, b"The sound could not be read."),
    }
}

/// A reader with no folder open. `events` gets the progress events of its calls.
#[no_mangle]
pub extern "C" fn wolper_upk_open(events: Receive, context: *mut c_void) -> *mut Reader {
    let sink = Sink { receive: events, context };
    catch_unwind(AssertUnwindSafe(move || {
        let server = Server::with_events(move |event| sink.give(EVENT, event.to_string().as_bytes()));
        Box::into_raw(Box::new(Reader { server }))
    }))
    .unwrap_or(std::ptr::null_mut())
}

/// One call. Before it returns, `receive` gets the result JSON and then each payload, or the error text.
///
/// # Safety
/// `reader` comes from `wolper_upk_open`; `method` and `params` point to that many bytes.
#[no_mangle]
pub unsafe extern "C" fn wolper_upk_call(reader: *mut Reader, method: *const u8, method_size: usize, params: *const u8, params_size: usize, receive: Receive, context: *mut c_void) {
    let sink = Sink { receive, context };
    let reader = &mut *reader;
    let method = std::slice::from_raw_parts(method, method_size);
    let params = std::slice::from_raw_parts(params, params_size);
    let outcome = catch_unwind(AssertUnwindSafe(|| {
        let _placement = placement::Scope::enter();
        let method = std::str::from_utf8(method).map_err(|_| "bad method name".to_string())?;
        let params: J = serde_json::from_slice(params).map_err(|e| format!("bad request: {e}"))?;
        let (result, payloads) = match method {
            "wolper.wem" => wem_file(&params)?,
            _ => reader.server.call_read_bin(method, &params)?,
        };
        let result = serde_json::to_vec(&result).map_err(|e| e.to_string())?;
        Ok::<_, String>((result, payloads))
    }));
    match outcome {
        Ok(Ok((result, payloads))) => {
            const LARGE: usize = 4 << 20;
            let large = payloads.iter().map(Vec::len).sum::<usize>() > LARGE;
            sink.give(RESULT, &result);
            for payload in payloads {
                sink.give(PAYLOAD, &payload);
            }
            if large && tempest_upk::share::limited() {
                // SAFETY: no arguments to uphold.
                unsafe { libmimalloc_sys::mi_collect(true) };
            }
        }
        Ok(Err(error)) => sink.give(ERROR, error.as_bytes()),
        Err(_) => sink.give(ERROR, b"The game files reader failed."),
    }
}

/// Frees the reader and what it read, the caches its calls share across readers too.
///
/// # Safety
/// `reader` comes from `wolper_upk_open` or is null, and is not used again.
#[no_mangle]
pub unsafe extern "C" fn wolper_upk_close(reader: *mut Reader) {
    if reader.is_null() {
        return;
    }
    let mut reader = Box::from_raw(reader);
    let _ = catch_unwind(AssertUnwindSafe(move || {
        let _ = reader.server.call_read_bin("workspace.trim", &J::Object(Default::default()));
        drop(reader);
        // SAFETY: no arguments to uphold.
        unsafe { libmimalloc_sys::mi_collect(true) };
    }));
}

/// The data tables of a cooked folder alone (assembly.dat and the English texts), for a caller that reads no
/// packages: linking only these functions leaves the package reader out of its DLL. Null when they can't be read,
/// after `receive` got the error text.
///
/// # Safety
/// `folder` points to that many bytes of UTF-8.
#[no_mangle]
pub unsafe extern "C" fn wolper_upk_tables_open(folder: *const u8, folder_size: usize, receive: Receive, context: *mut c_void) -> *mut Workspace {
    let sink = Sink { receive, context };
    let folder = std::slice::from_raw_parts(folder, folder_size);
    let outcome = catch_unwind(AssertUnwindSafe(|| {
        let _placement = placement::Scope::enter();
        let folder = std::str::from_utf8(folder).map_err(|_| "bad folder name".to_string())?;
        Workspace::open(Path::new(folder)).map_err(|e| e.to_string())
    }));
    match outcome {
        Ok(Ok(tables)) => Box::into_raw(Box::new(tables)),
        Ok(Err(error)) => {
            sink.give(ERROR, error.as_bytes());
            std::ptr::null_mut()
        }
        Err(_) => {
            sink.give(ERROR, b"The game's tables could not be read.");
            std::ptr::null_mut()
        }
    }
}

/// One table read (`mcts.find`, `mcts.rows`, `mcts.rowFull`, `mcts.usages`), answered as by `wolper_upk_call`.
///
/// # Safety
/// `tables` comes from `wolper_upk_tables_open`; `method` and `params` point to that many bytes.
#[no_mangle]
pub unsafe extern "C" fn wolper_upk_tables_call(tables: *mut Workspace, method: *const u8, method_size: usize, params: *const u8, params_size: usize, receive: Receive, context: *mut c_void) {
    let sink = Sink { receive, context };
    let tables = &*tables;
    let method = std::slice::from_raw_parts(method, method_size);
    let params = std::slice::from_raw_parts(params, params_size);
    let outcome = catch_unwind(AssertUnwindSafe(|| {
        let _placement = placement::Scope::enter();
        let params: J = serde_json::from_slice(params).map_err(|e| format!("bad request: {e}"))?;
        let result = match method {
            b"mcts.find" => tables.find(&params),
            b"mcts.rows" => tables.rows(&params),
            b"mcts.rowFull" => tables.row_full(&params),
            b"mcts.usages" => tables.usages(&params),
            _ => return Err(format!("unknown method {}", String::from_utf8_lossy(method))),
        };
        let result = result.map_err(|e| e.to_string())?;
        serde_json::to_vec(&result).map_err(|e| e.to_string())
    }));
    match outcome {
        Ok(Ok(result)) => sink.give(RESULT, &result),
        Ok(Err(error)) => sink.give(ERROR, error.as_bytes()),
        Err(_) => sink.give(ERROR, b"The game's tables could not be read."),
    }
}

/// # Safety
/// `tables` comes from `wolper_upk_tables_open` or is null, and is not used again.
#[no_mangle]
pub unsafe extern "C" fn wolper_upk_tables_close(tables: *mut Workspace) {
    if tables.is_null() {
        return;
    }
    let tables = Box::from_raw(tables);
    let _ = catch_unwind(AssertUnwindSafe(move || {
        drop(tables);
        // SAFETY: no arguments to uphold.
        unsafe { libmimalloc_sys::mi_collect(true) };
    }));
}

/// What every reader takes from its next call on: threads side by side, and bytes in each cache of packages.
#[no_mangle]
pub extern "C" fn wolper_upk_limit(threads: usize, kept_bytes: usize) {
    tempest_upk::share::limit(threads, kept_bytes);
}

/// Changes whenever the reader's sources or dependencies do.
#[no_mangle]
pub extern "C" fn wolper_upk_stamp() -> u64 {
    READER_STAMP
}
