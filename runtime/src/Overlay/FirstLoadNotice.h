#pragma once

// The first time the game runs with Wolper, a small panel at the top of the
// screen says that it is running and which key opens the menu. It shows once
// ever: until it has been up for a while in front of the player, or the menu
// opens.
namespace FirstLoadNotice {
    bool Pending();
    // Presentation thread, every overlay frame while Pending.
    void Render(bool menuOpen);
} // namespace FirstLoadNotice
