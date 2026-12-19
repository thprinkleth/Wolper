#pragma once

// The game's folder in the browser (GameFolder.cpp): mounts it at `at` and returns how many files it holds, or -1.
// Off the browser's main thread, once per module.
extern "C" int game_folder_mount(const char* at);
