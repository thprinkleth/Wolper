#pragma once

#include <functional>
#include <optional>
#include <string>

#include "src/Game/GamePackage.h"

// Reads textures from the game's cooked packages on a worker thread, a package
// at a time, so the overlay never waits on the disk. The worker exits when its
// queue is empty and starts again for the next request.
namespace GameArtLoader {
    // Turns a texture into the image a caller shows, such as a crop or a
    // composite. It runs on the worker; an image without pixels is a failure.
    using Transform = std::function<GamePackage::Image(GamePackage::Image)>;

    // Queues a texture read whose result is stored under key, after transform
    // when one is given. Does nothing while key is queued or not yet taken.
    void Request(const std::string& key, const std::string& package, const std::string& texture, Transform transform = {});

    // The result stored under key, handed out once. An image without pixels
    // means the texture could not be read.
    std::optional<GamePackage::Image> Take(const std::string& key);

    // Requests the texture under the key "<package>/<texture>" and returns it
    // once it has been read, so callers ask again on a later frame.
    std::optional<GamePackage::Image> Take(const std::string& package, const std::string& texture);
} // namespace GameArtLoader
