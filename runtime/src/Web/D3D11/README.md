# Direct3D 11 over WebGPU

The browser build runs renderers written for the game's Direct3D 11 device, unchanged, on the page's WebGPU device
(emscripten's emdawnwebgpu). `include/` stands in for the Windows SDK headers they include (`d3d11.h`, `d3d11_1.h`,
`dxgi.h`, `dxgiformat.h`, `d3dcompiler.h`, `wrl/client.h`, and `windows.h`, `wincodec.h`, `objbase.h` with the few
names shared code uses beside Direct3D); only targets linking `WolperWebD3D11` see them, never the Windows build.
`D3D11Web::CreateDevice` makes the device once the page has its WebGPU device; `ProductGraphics.cpp` hands it to
shared code as `ProductExtension::GraphicsDevice()`. `D3D11Web::ImGuiTexture` turns a shader resource view into the
`WGPUTextureView` ImGui's WebGPU renderer takes as `ImTextureID`.

## Threads

Direct3D 11 creates on any thread; WebGPU objects live in the page's JavaScript on the main thread. Creation records
the description and a copy of the first contents, and the WebGPU object is made on the main thread at first use (at
once when created there). Releases from other threads wait for the next frame. The immediate context is used on the
main thread only, as Direct3D's is used on one thread.

## The immediate context

- State is kept as Direct3D keeps it; a draw turns it into WebGPU's: the render pass follows the bound targets and
  breaks when they change or for clears, copies and resolves. Clears wait to become the next pass's load operation.
- A break costs a tile-based GPU (every Apple one) the whole picture written out and read back, so the pass is kept
  where it can be: depth-only draws on its depth stay in it, and clearing its depth is a draw. `DiscardView` clears the
  target as its next pass begins, so contents nothing reads aren't loaded.
- Render pipelines are immutable combinations, cached by shaders, input layout and the strides of the slots it reads,
  blend, rasterizer and depth-stencil states, topology, target formats, sample count and how each texture slot is
  bound.
- One binding model serves every shader: the vertex stage's constant buffers in group 0 and resources in group 2, the
  pixel stage's in groups 1 and 3; constant buffer `b#` at binding `#`, texture or buffer `t#` at `16 + #`, sampler `s#`
  at `48 + #`. Layouts are explicit, as a depth view, a stencil view and an unfilterable format each need their own
  sample type; a view the pass draws into reads as nothing, as Direct3D unbinds it.
- Constant and dynamic buffers are written into rings for each submission (`writeBuffer`s before the submit), so a
  draw sees the contents it was recorded with; constant buffers bind with dynamic offsets, and so do buffer views when
  the pipeline has no more than the device's dynamic storage buffers, so one bind group serves every frame. A constant
  buffer keeps a home past the ring's end, written only when its contents change; a second change within one
  submission goes to the ring. A buffer is copied only as far as draws read it: a constant buffer to the size the
  shader declares, a vertex buffer to the draw's last vertex or instance, found for indexed draws from the largest
  index in each run of 64 of a static index buffer. Other buffers and textures have their own storage; an update
  after the current submission used them submits first, as a queue write lands before what is recorded.
- A draw reuses what the one before it worked out (pipeline, layout, bind groups) until something it depends on is set
  to something else, a buffer it reads is written, or a pass or submission starts.
- Pipelines, shader modules, layouts and bind groups are cached and let go once unused for a time in seconds (10
  minutes, and 30 s for bind groups). A released WebGPU object is freed only when the page's garbage collector finds
  it, and the GPU process frees everything found at once, so nothing is made and released each frame.
- What was recorded is submitted at each frame's end (`Web::AddFrameHooks`), before ImGui draws.
- Occlusion queries take WebGPU occlusion queries in each pass they span, from one query set kept for every
  submission; answers are read back asynchronously through reused buffers and `GetData` returns `S_FALSE` until they
  arrive. Timestamp and pipeline-statistics queries never answer.
- Formats WebGPU lacks are converted on upload (RGB32F to RGBA32F; 16-bit UNORM to half floats unless the device has
  texture-formats-tier1). Multisampling is 1 or 4 samples. `R24G8_TYPELESS` is `depth24plus-stencil8`, its
  `R24_UNORM_X8` view the depth aspect and its `X24_G8_UINT` view the stencil aspect, whose value shaders read in green.

## Shaders

`CreateVertexShader` and `CreatePixelShader` take DXBC (shader model 4 and 5), as on Windows. `Dxbc.cpp` translates it
to WGSL when a pipeline is made, one stage per module, its texture declarations following what is bound. It is a port
of Tempest's `dxbc.rs` (runtime/ext/tempest), checked against every game pixel shader Match Ledger draws with: C++ keeps
the viewer free of a second Rust runtime and lets the translation follow bindings at link time.

The renderers' own HLSL is compiled ahead of time by the real compiler, keeping the viewer free of a multi-megabyte
compiler download and giving exactly the DXBC the game's build gives. `wolper_web_hlsl_pack()` builds a node program
from the product's driver sources that runs the renderers' shader setup with `D3DCompile` recording each call
(`RecordShaderRequests`); `HlslBake.ps1` compiles the recording with the build host's `d3dcompiler_47.dll` into a pack
embedded at `/d3d11/hlsl.pack`, which `D3DCompile` reads by a hash of source, macros, entry, target and flags. An HLSL
change on Windows reaches the page with the next web build.

Vertex shaders generated at run time for a game pixel shader's inputs (macros `OUTPUTS` as `float4 aN : SEMANTIC;` and
`ASSIGNS` as `output.aN = expression;`) can't be listed ahead. The driver asks each generator for one input at a time
over every input it tells apart, so the recording knows every expression each template takes; the template is compiled
once with all of them, each to an output of its own. At run time `D3DCompile` hands back that shader with its output
signature renamed to the outputs asked for, and the vertex stage links to the pixel stage by semantic. An expression
the bake never saw fails the compile, as a compile error would on Windows.
