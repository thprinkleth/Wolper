#pragma once

// The page's own lasting files: the origin private file system, mounted for the viewer's code to use as a folder.
namespace Web {
    // Off the browser's main thread (its backend works through a thread of its own), once, before anything uses
    // the folder. False when the browser has no such storage; the folder is then memory and lasts the visit.
    bool MountPageStorage(const char* at);
} // namespace Web
