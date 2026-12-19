#pragma once

#include "d3d11web_win32.h"
#include "dxgiformat.h"

struct DXGI_SAMPLE_DESC {
    UINT Count;
    UINT Quality;
};

// Named by shared headers only: there is no swap chain on the web.
struct IDXGISwapChain;
