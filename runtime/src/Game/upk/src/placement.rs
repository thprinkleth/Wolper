//! Keeps the reader out of the game's way, as its own process used to be, at a low priority: the calling
//! thread for each call, and every thread the reader spawns, which starts at the standard library's thread
//! entry.

use std::ffi::c_void;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::Once;

type Handle = *mut c_void;

#[link(name = "kernel32")]
extern "system" {
    fn GetCurrentThread() -> Handle;
    fn GetThreadPriority(thread: Handle) -> i32;
    fn SetThreadPriority(thread: Handle, priority: i32) -> i32;
}

#[link(name = "ntdll")]
extern "system" {
    fn NtQueryInformationThread(thread: Handle, class: u32, information: *mut c_void, size: u32, returned: *mut u32) -> i32;
}

const THREAD_PRIORITY_LOWEST: i32 = -2;
const THREAD_PRIORITY_ERROR_RETURN: i32 = 0x7fff_ffff;
const THREAD_QUERY_SET_WIN32_START_ADDRESS: u32 = 9;
const DLL_THREAD_ATTACH: u32 = 2;

/// The entry of threads the standard library spawns in this module; zero until a reader first runs.
static SPAWNED_ENTRY: AtomicUsize = AtomicUsize::new(0);

fn start_address() -> usize {
    let mut address = 0usize;
    // SAFETY: the buffer is a usize, the size this class writes.
    let status = unsafe { NtQueryInformationThread(GetCurrentThread(), THREAD_QUERY_SET_WIN32_START_ADDRESS, (&mut address as *mut usize).cast(), std::mem::size_of::<usize>() as u32, std::ptr::null_mut()) };
    if status < 0 {
        0
    } else {
        address
    }
}

/// Lowers the calling thread and gives back the priority it had, if lowering changed it.
fn lower_current_thread() -> Option<i32> {
    // SAFETY: the pseudo handle of the calling thread.
    unsafe {
        let thread = GetCurrentThread();
        let priority = GetThreadPriority(thread);
        if priority == THREAD_PRIORITY_ERROR_RETURN || priority <= THREAD_PRIORITY_LOWEST {
            return None;
        }
        (SetThreadPriority(thread, THREAD_PRIORITY_LOWEST) != 0).then_some(priority)
    }
}

// Runs on every new thread of the process before its entry, under the loader lock: one query, nothing more,
// for threads that are not the reader's.
unsafe extern "system" fn on_thread_attach(_module: *mut c_void, reason: u32, _reserved: *mut c_void) {
    if reason != DLL_THREAD_ATTACH {
        return;
    }
    let spawned = SPAWNED_ENTRY.load(Ordering::Relaxed);
    if spawned != 0 && start_address() == spawned {
        lower_current_thread();
    }
}

#[used]
#[link_section = ".CRT$XLW"]
static ON_THREAD_ATTACH: unsafe extern "system" fn(*mut c_void, u32, *mut c_void) = on_thread_attach;

/// The calling thread lowered for one call, put back when dropped.
pub struct Scope {
    priority: Option<i32>,
}

impl Scope {
    pub fn enter() -> Scope {
        static LEARN: Once = Once::new();
        LEARN.call_once(|| {
            let entry = std::thread::spawn(start_address).join().unwrap_or(0);
            SPAWNED_ENTRY.store(entry, Ordering::Relaxed);
        });
        Scope { priority: lower_current_thread() }
    }
}

impl Drop for Scope {
    fn drop(&mut self) {
        if let Some(priority) = self.priority {
            // SAFETY: the pseudo handle of the calling thread, the one that entered.
            unsafe { SetThreadPriority(GetCurrentThread(), priority) };
        }
    }
}
