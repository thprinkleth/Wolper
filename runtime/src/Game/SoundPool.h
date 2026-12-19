#pragma once

namespace SoundPool {
    // Wwise keeps loaded banks' structures, sound sources and playing sounds in
    // one 16 MB pool, and once it is full the whole game falls silent. A product
    // that loads banks beyond a match's own makes the pool larger while the
    // sound engine has not started yet; afterwards its size is fixed.
    void EnlargeBeforeEngineStart();
} // namespace SoundPool
