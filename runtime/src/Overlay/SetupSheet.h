#pragma once

// The first time a page opens, its product can ask how the player wants it
// set up: a sheet in the middle of the menu, with the menu blurred behind it
// and closed to input until the sheet is answered. Draw the page first, then
// the sheet.
namespace SetupSheet {
    // Shows the sheet while `open` and fades it out once it is not. True while
    // it shows: draw its content, then call End. `width` is the sheet's.
    bool Begin(const char* id, bool open, const char* title, float width);
    void End();
} // namespace SetupSheet
