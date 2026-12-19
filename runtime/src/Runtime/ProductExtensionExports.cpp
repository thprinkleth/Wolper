#include "src/Runtime/ProductExtension.h"

extern "C" __declspec(dllexport) const ProductModuleApi* WolperQueryModule() {
    return ProductExtension::ModuleApi();
}
