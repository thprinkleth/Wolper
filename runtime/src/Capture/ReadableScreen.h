#pragma once

namespace Capture {
    // Has the game make its screen so that shaders can read it, where that is wanted then: it saves a copy of every picture
    // taken of it. Only what is made after the call is.
    void MakeScreenReadable(bool (*wanted)());
} // namespace Capture
