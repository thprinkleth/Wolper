# Wolper runtime

This directory is the shared build and runtime boundary for every Wolper product.
`src` contains initialization, game discovery, hooks, the common overlay,
shared state, generic settings storage, and the versioned product-extension API.

Each product is self-contained below `products/<name>`:

```text
products/
`-- <product>/
```

Every product owns its `src`, optional `assets`, package metadata, CMake source
manifest, extension callbacks, product state, and product UI. CMake discovers
the product manifests that are present and can build one product or all of them.

CMake compiles `src`, ImGui, and kiero once into the `WolperRuntime` object
library and links those objects into every product DLL. Each product's
generated `ProductInfo.cpp` defines the identity that `src/Runtime/BuildConfig.h`
declares: its DLL name, settings file, menu window id, product bit, and tab.
