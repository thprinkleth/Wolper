//! How much of the computer readers take, for a host that runs inside another program (Wolper, in the game).

use std::sync::atomic::{AtomicUsize, Ordering};

static THREADS: AtomicUsize = AtomicUsize::new(usize::MAX);
static KEPT_BYTES: AtomicUsize = AtomicUsize::new(usize::MAX);

/// From the next call on: at most this many threads side by side, and in each cache of packages at most this many
/// bytes.
pub fn limit(threads: usize, kept_bytes: usize) {
    THREADS.store(threads.max(1), Ordering::Relaxed);
    KEPT_BYTES.store(kept_bytes, Ordering::Relaxed);
}

/// Whether calls stay on the caller's thread.
pub fn limited() -> bool {
    THREADS.load(Ordering::Relaxed) == 1
}

/// The threads work spreads over: one for each processor, within the limit.
pub fn threads() -> usize {
    if limited() {
        return 1;
    }
    std::thread::available_parallelism().map(|n| n.get()).unwrap_or(1).min(THREADS.load(Ordering::Relaxed))
}

/// A cache's own budget, within the limit.
pub fn kept_bytes(budget: usize) -> usize {
    budget.min(KEPT_BYTES.load(Ordering::Relaxed))
}
