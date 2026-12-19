#pragma once

// Direct3D 11 shader bytecode (DXBC, shader model 4 and 5) and its translation to WGSL, one stage per module, bound
// as runtime/src/Web/D3D11/README.md describes. Ported from Tempest's dxbc.rs (runtime/ext/tempest), which was checked
// against every pixel shader of the game.

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace D3D11Web::Dxbc {
    struct SigElement {
        std::string name;
        std::uint32_t index = 0;
        std::uint32_t systemValue = 0;   // D3D_NAME: 1 position, 6 vertex id, 8 instance id, 9 front face, 10 sample index, 64 target.
        std::uint32_t componentType = 0; // 1 uint, 2 sint, 3 float.
        std::uint32_t reg = 0;
        std::uint8_t mask = 0;
        bool SameSemantic(const SigElement& other) const;
    };

    enum class Kind {
        Pixel,
        Vertex,
        Other
    };

    struct Operand;

    struct Index {
        std::uint32_t imm = 0;
        std::shared_ptr<Operand> relative; // `[operand + imm]` when set.
    };

    struct Operand {
        std::uint32_t type = 0;
        std::uint8_t components = 0;
        std::uint8_t mask = 0xf;
        std::array<std::uint8_t, 4> swizzle{0, 1, 2, 3};
        std::vector<Index> indices;
        std::vector<std::uint32_t> imm;
        std::uint8_t modifier = 0; // 1 negate, 2 absolute, 3 both.
    };

    struct Instruction {
        std::uint32_t opcode = 0;
        std::uint32_t control = 0;
        std::array<std::int8_t, 3> offsets{};
        std::vector<Operand> operands;
        std::vector<std::uint32_t> raw; // A declaration's dwords after the opcode token.
    };

    // D3D10_SB_RESOURCE_DIMENSION.
    enum Dimension : std::uint32_t {
        Buffer = 1,
        Texture2D = 3,
        Texture2DMS = 4,
        Texture3D = 5,
        TextureCube = 6,
        Texture2DArray = 8,
        TextureCubeArray = 10
    };

    enum class ReturnType : std::uint8_t {
        Float,
        Uint,
        Sint
    };

    struct ResourceUse {
        std::uint32_t dimension = Texture2D;
        ReturnType returnType = ReturnType::Float;
        bool sampled = false;  // Read through a sampler that may filter.
        bool compared = false; // Read through a comparison sampler.
        std::vector<std::uint32_t> samplers;
    };

    struct Shader {
        Kind kind = Kind::Other;
        std::vector<SigElement> inputs;
        std::vector<SigElement> outputs;
        std::vector<Instruction> instructions;
        // Reflection, filled by Parse.
        std::map<std::uint32_t, std::uint32_t> constantBuffers; // Slot to size in registers.
        std::map<std::uint32_t, ResourceUse> resources;         // By t slot.
        std::map<std::uint32_t, bool> samplers;                 // By s slot: whether a comparison sampler.

        static std::optional<Shader> Parse(std::span<const std::uint8_t> blob, std::string& error);
        // The `dcl_input_ps` interpolation mode of a pixel shader's input register (2, linear, when undeclared).
        std::uint32_t InterpolationOf(std::uint32_t reg) const;
        // Pixel inputs that are interpolated (not system values), by register: whether integer (flat).
        std::map<std::uint32_t, bool> Interpolated() const;
    };

    // How a texture slot is bound, which decides its WGSL type.
    enum class Binding : std::uint8_t {
        Float,             // A filterable colour format.
        UnfilterableFloat, // A colour format that can't be filtered, or a multisampled colour texture.
        Depth,             // A depth view of a depth format.
        Stencil,           // A stencil view, read as Direct3D reads X24_G8 (the value in green).
        Uint,
        Sint,
        BufferFloat4, // A buffer view of 16-byte float elements.
        BufferUint4,
        BufferFloat, // 4-byte elements.
        BufferUint
    };

    using Bindings = std::array<Binding, 32>;

    inline constexpr std::uint32_t MaxSlots = 32;
    inline constexpr std::uint32_t TextureBindingBase = 16;
    inline constexpr std::uint32_t SamplerBindingBase = 48;

    // The groups a stage's constant buffers and resources go in: the vertex stage's 0 and 2, the pixel stage's 1 and 3.
    inline constexpr std::uint32_t ConstantGroup(Kind kind) {
        return kind == Kind::Vertex ? 0 : 1;
    }

    inline constexpr std::uint32_t ResourceGroup(Kind kind) {
        return kind == Kind::Vertex ? 2 : 3;
    }

    // What a vertex stage is linked with: its attributes' types by input register ('f', 'u' or 'i', 0 for none
    // bound) and the pixel shader its outputs feed, matched by semantic. Null for a pass with no pixel shader.
    struct VertexLink {
        std::array<char, 32> attributes{};
        const Shader* pixel = nullptr;
    };

    // `vs_main` and its WGSL module, or an empty string and the reason.
    std::string EmitVertex(const Shader& vs, const VertexLink& link, const Bindings& bindings, std::string& error);
    // `fs_main` and its WGSL module.
    std::string EmitPixel(const Shader& ps, const Bindings& bindings, std::string& error);
} // namespace D3D11Web::Dxbc
