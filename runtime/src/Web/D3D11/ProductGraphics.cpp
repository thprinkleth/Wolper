// The graphics device code shared with the in-game overlay draws on (ProductExtension.h): there it borrows the game's,
// on the page it is Direct3D 11 over the page's WebGPU device.
#include "src/Runtime/ProductExtension.h"

#include <d3d11.h>

#include "src/Web/D3D11/D3D11Web.h"
#include "src/Web/WebHost.h"

namespace ProductExtension {
    ProductGraphicsDevice GraphicsDevice() {
        WGPUDevice gpu = Web::Device();
        if (!gpu) return {ProductRenderer::None, nullptr};
        static ID3D11Device* device = D3D11Web::CreateDevice(gpu);
        return {ProductRenderer::D3D11, device};
    }
} // namespace ProductExtension
