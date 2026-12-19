#include "src/Web/D3D11/Dxbc.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <format>
#include <set>

namespace D3D11Web::Dxbc {
    namespace {
        namespace OpType {
            constexpr std::uint32_t Temp = 0;
            constexpr std::uint32_t Input = 1;
            constexpr std::uint32_t Output = 2;
            constexpr std::uint32_t IndexableTemp = 3;
            constexpr std::uint32_t Immediate32 = 4;
            constexpr std::uint32_t Immediate64 = 5;
            constexpr std::uint32_t ConstantBuffer = 8;
            constexpr std::uint32_t ImmediateConstantBuffer = 9;
            constexpr std::uint32_t InputPrimitiveId = 11;
            constexpr std::uint32_t OutputDepth = 12;
            constexpr std::uint32_t Null = 13;
            constexpr std::uint32_t OutputCoverageMask = 15;
            constexpr std::uint32_t InputCoverageMask = 35;
            constexpr std::uint32_t OutputDepthGreaterEqual = 38;
            constexpr std::uint32_t OutputDepthLessEqual = 39;
        } // namespace OpType

        namespace Op {
            constexpr std::uint32_t Add = 0;
            constexpr std::uint32_t And = 1;
            constexpr std::uint32_t Break = 2;
            constexpr std::uint32_t Breakc = 3;
            constexpr std::uint32_t Case = 6;
            constexpr std::uint32_t Continue = 7;
            constexpr std::uint32_t Continuec = 8;
            constexpr std::uint32_t Default = 10;
            constexpr std::uint32_t DerivRtx = 11;
            constexpr std::uint32_t DerivRty = 12;
            constexpr std::uint32_t Discard = 13;
            constexpr std::uint32_t Div = 14;
            constexpr std::uint32_t Dp2 = 15;
            constexpr std::uint32_t Dp3 = 16;
            constexpr std::uint32_t Dp4 = 17;
            constexpr std::uint32_t Else = 18;
            constexpr std::uint32_t EndIf = 21;
            constexpr std::uint32_t EndLoop = 22;
            constexpr std::uint32_t EndSwitch = 23;
            constexpr std::uint32_t Eq = 24;
            constexpr std::uint32_t Exp = 25;
            constexpr std::uint32_t Frc = 26;
            constexpr std::uint32_t Ftoi = 27;
            constexpr std::uint32_t Ftou = 28;
            constexpr std::uint32_t Ge = 29;
            constexpr std::uint32_t Iadd = 30;
            constexpr std::uint32_t If = 31;
            constexpr std::uint32_t Ieq = 32;
            constexpr std::uint32_t Ige = 33;
            constexpr std::uint32_t Ilt = 34;
            constexpr std::uint32_t Imad = 35;
            constexpr std::uint32_t Imax = 36;
            constexpr std::uint32_t Imin = 37;
            constexpr std::uint32_t Imul = 38;
            constexpr std::uint32_t Ine = 39;
            constexpr std::uint32_t Ineg = 40;
            constexpr std::uint32_t Ishl = 41;
            constexpr std::uint32_t Ishr = 42;
            constexpr std::uint32_t Itof = 43;
            constexpr std::uint32_t Ld = 45;
            constexpr std::uint32_t LdMs = 46;
            constexpr std::uint32_t Log = 47;
            constexpr std::uint32_t Loop = 48;
            constexpr std::uint32_t Lt = 49;
            constexpr std::uint32_t Mad = 50;
            constexpr std::uint32_t Min = 51;
            constexpr std::uint32_t Max = 52;
            constexpr std::uint32_t CustomData = 53;
            constexpr std::uint32_t Mov = 54;
            constexpr std::uint32_t Movc = 55;
            constexpr std::uint32_t Mul = 56;
            constexpr std::uint32_t Ne = 57;
            constexpr std::uint32_t Nop = 58;
            constexpr std::uint32_t Not = 59;
            constexpr std::uint32_t Or = 60;
            constexpr std::uint32_t Resinfo = 61;
            constexpr std::uint32_t Ret = 62;
            constexpr std::uint32_t Retc = 63;
            constexpr std::uint32_t RoundNe = 64;
            constexpr std::uint32_t RoundNi = 65;
            constexpr std::uint32_t RoundPi = 66;
            constexpr std::uint32_t RoundZ = 67;
            constexpr std::uint32_t Rsq = 68;
            constexpr std::uint32_t Sample = 69;
            constexpr std::uint32_t SampleC = 70;
            constexpr std::uint32_t SampleCLz = 71;
            constexpr std::uint32_t SampleL = 72;
            constexpr std::uint32_t SampleD = 73;
            constexpr std::uint32_t SampleB = 74;
            constexpr std::uint32_t Sqrt = 75;
            constexpr std::uint32_t Switch = 76;
            constexpr std::uint32_t Sincos = 77;
            constexpr std::uint32_t Udiv = 78;
            constexpr std::uint32_t Ult = 79;
            constexpr std::uint32_t Uge = 80;
            constexpr std::uint32_t Umul = 81;
            constexpr std::uint32_t Umad = 82;
            constexpr std::uint32_t Umax = 83;
            constexpr std::uint32_t Umin = 84;
            constexpr std::uint32_t Ushr = 85;
            constexpr std::uint32_t Utof = 86;
            constexpr std::uint32_t Xor = 87;
            constexpr std::uint32_t DclResource = 88;
            constexpr std::uint32_t DclConstantBuffer = 89;
            constexpr std::uint32_t DclSampler = 90;
            constexpr std::uint32_t DclInputPs = 98;
            constexpr std::uint32_t DclTemps = 104;
            constexpr std::uint32_t DclIndexableTemp = 105;
            constexpr std::uint32_t DclGlobalFlags = 106;
            constexpr std::uint32_t SampleInfo = 111;
            constexpr std::uint32_t DerivRtxCoarse = 122;
            constexpr std::uint32_t DerivRtxFine = 123;
            constexpr std::uint32_t DerivRtyCoarse = 124;
            constexpr std::uint32_t DerivRtyFine = 125;
            constexpr std::uint32_t Rcp = 129;
            constexpr std::uint32_t F32tof16 = 130;
            constexpr std::uint32_t F16tof32 = 131;
            constexpr std::uint32_t Countbits = 134;
            constexpr std::uint32_t FirstbitHi = 135;
            constexpr std::uint32_t FirstbitLo = 136;
            constexpr std::uint32_t Ubfe = 138;
            constexpr std::uint32_t Ibfe = 139;
            constexpr std::uint32_t Bfi = 140;
            constexpr std::uint32_t Bfrev = 141;
            constexpr std::uint32_t Swapc = 142;
        } // namespace Op

        bool IsDeclaration(std::uint32_t op) {
            return (op >= 88 && op <= 106) || (op >= 143 && op <= 162) || op == Op::CustomData;
        }

        bool IsSample(std::uint32_t op) {
            return op == Op::Sample || op == Op::SampleL || op == Op::SampleD || op == Op::SampleB || op == Op::SampleC || op == Op::SampleCLz;
        }

        constexpr char Xyzw[4] = {'x', 'y', 'z', 'w'};

        std::optional<std::uint32_t> U32At(std::span<const std::uint8_t> bytes, std::size_t at) {
            if (at + 4 > bytes.size()) return std::nullopt;
            return static_cast<std::uint32_t>(bytes[at]) | static_cast<std::uint32_t>(bytes[at + 1]) << 8 | static_cast<std::uint32_t>(bytes[at + 2]) << 16 | static_cast<std::uint32_t>(bytes[at + 3]) << 24;
        }

        std::vector<SigElement> Signature(std::span<const std::uint8_t> chunk) {
            std::vector<SigElement> out;
            const std::uint32_t count = U32At(chunk, 0).value_or(0);
            for (std::uint32_t k = 0; k < count; ++k) {
                const std::size_t at = 8 + 24 * static_cast<std::size_t>(k);
                SigElement element;
                const std::size_t nameAt = U32At(chunk, at).value_or(0);
                for (std::size_t c = nameAt; c < chunk.size() && chunk[c]; ++c)
                    element.name.push_back(static_cast<char>(chunk[c]));
                element.index = U32At(chunk, at + 4).value_or(0);
                element.systemValue = U32At(chunk, at + 8).value_or(0);
                element.componentType = U32At(chunk, at + 12).value_or(0);
                element.reg = U32At(chunk, at + 16).value_or(0);
                element.mask = at + 20 < chunk.size() ? chunk[at + 20] : 0;
                out.push_back(std::move(element));
            }
            return out;
        }

        struct Tokens {
            const std::vector<std::uint32_t>& d;
            std::size_t end = 0;
            std::size_t at = 0;
            bool failed = false;

            std::uint32_t Next() {
                if (at >= end) {
                    failed = true;
                    return 0;
                }
                return d[at++];
            }

            Operand Read() {
                Operand o;
                const std::uint32_t t = Next();
                const std::uint32_t count = t & 3;
                o.components = count == 0 ? 0 : count == 1 ? 1 : 4;
                if (count == 3) failed = true;
                const std::uint32_t selection = (t >> 2) & 3;
                if (o.components == 4) {
                    if (selection == 0) {
                        o.mask = static_cast<std::uint8_t>((t >> 4) & 0xf);
                    } else if (selection == 1) {
                        for (int k = 0; k < 4; ++k)
                            o.swizzle[static_cast<std::size_t>(k)] = static_cast<std::uint8_t>((t >> (4 + 2 * k)) & 3);
                    } else {
                        const auto c = static_cast<std::uint8_t>((t >> 4) & 3);
                        o.swizzle = {c, c, c, c};
                        o.mask = static_cast<std::uint8_t>(1u << c);
                    }
                }
                o.type = (t >> 12) & 0xff;
                const std::uint32_t dims = (t >> 20) & 3;
                const std::uint32_t reps[3] = {(t >> 22) & 7, (t >> 25) & 7, (t >> 28) & 7};
                bool extended = (t & 0x80000000u) != 0;
                while (extended && !failed) {
                    const std::uint32_t e = Next();
                    if ((e & 0x3f) == 1) o.modifier = static_cast<std::uint8_t>((e >> 6) & 0xff);
                    extended = (e & 0x80000000u) != 0;
                }
                if (o.type == OpType::Immediate32) {
                    for (int k = 0; k < std::max<int>(o.components, 1); ++k)
                        o.imm.push_back(Next());
                } else if (o.type == OpType::Immediate64) {
                    for (int k = 0; k < std::max<int>(o.components, 1) * 2; ++k)
                        o.imm.push_back(Next());
                }
                for (std::uint32_t k = 0; k < dims && !failed; ++k) {
                    Index index;
                    switch (reps[k]) {
                        case 0:
                            index.imm = Next();
                            break;
                        case 1:
                            index.imm = Next();
                            Next();
                            break;
                        case 2:
                            index.relative = std::make_shared<Operand>(Read());
                            break;
                        case 3:
                            index.imm = Next();
                            index.relative = std::make_shared<Operand>(Read());
                            break;
                        default:
                            failed = true;
                            break;
                    }
                    o.indices.push_back(std::move(index));
                }
                return o;
            }
        };

        std::uint32_t SlotOf(const Operand& o) {
            return o.indices.empty() ? 0 : o.indices[0].imm;
        }

        ReturnType ReturnTypeOf(std::uint32_t token) {
            switch (token & 0xf) {
                case 3:
                    return ReturnType::Sint;
                case 4:
                    return ReturnType::Uint;
                default:
                    return ReturnType::Float;
            }
        }

        void Reflect(Shader& shader) {
            for (const Instruction& ins : shader.instructions) {
                if (ins.operands.empty()) continue;
                const Operand& first = ins.operands[0];
                if (ins.opcode == Op::DclConstantBuffer && first.indices.size() >= 2) {
                    shader.constantBuffers[first.indices[0].imm] = std::max(first.indices[1].imm, 1u);
                } else if (ins.opcode == Op::DclResource) {
                    ResourceUse& use = shader.resources[SlotOf(first)];
                    use.dimension = ins.control & 0x1f;
                    use.returnType = ins.raw.empty() ? ReturnType::Float : ReturnTypeOf(ins.raw.back());
                } else if (ins.opcode == Op::DclSampler) {
                    shader.samplers[SlotOf(first)] = (ins.control & 0xf) == 1;
                }
            }
            for (const Instruction& ins : shader.instructions) {
                if (!IsSample(ins.opcode) || ins.operands.size() < 4) continue;
                auto found = shader.resources.find(SlotOf(ins.operands[2]));
                if (found == shader.resources.end()) continue;
                const std::uint32_t sampler = SlotOf(ins.operands[3]);
                ResourceUse& use = found->second;
                if (ins.opcode == Op::SampleC || ins.opcode == Op::SampleCLz)
                    use.compared = true;
                else
                    use.sampled = true;
                if (std::find(use.samplers.begin(), use.samplers.end(), sampler) == use.samplers.end()) use.samplers.push_back(sampler);
            }
        }

        std::string Upper(std::string text) {
            for (char& c : text)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            return text;
        }

        bool IsDepth(Binding binding) {
            return binding == Binding::Depth;
        }

        class Emit {
        public:
            Emit(const Shader& shader, const Bindings& bindings) : sh_(shader), bindings_(bindings), p_(shader.kind == Kind::Vertex ? 'v' : 'p') {}

            std::string error;

            std::string Declarations() {
                const std::uint32_t constants = ConstantGroup(sh_.kind), resources = ResourceGroup(sh_.kind);
                std::string w;
                for (const auto& [slot, size] : sh_.constantBuffers)
                    w += std::format("struct Cb{0} {{ c: array<vec4<f32>, {1}> }}\n@group({2}) @binding({0}) var<uniform> cb{0}: Cb{0};\n", slot, size, constants);
                for (const auto& [slot, use] : sh_.resources) {
                    if (slot >= MaxSlots) {
                        error = std::format("texture slot {} is past the slots kept", slot);
                        return {};
                    }
                    const std::string type = TextureType(slot, use);
                    if (type.empty()) return {};
                    const std::uint32_t binding = TextureBindingBase + slot;
                    if (use.dimension == Dimension::Buffer)
                        w += std::format("@group({}) @binding({}) var<storage, read> {}buf{}: {};\n", resources, binding, p_, slot, type);
                    else
                        w += std::format("@group({}) @binding({}) var {}tex{}: {};\n", resources, binding, p_, slot, type);
                }
                for (const auto& [slot, comparison] : sh_.samplers) {
                    if (slot >= MaxSlots) {
                        error = std::format("sampler slot {} is past the slots kept", slot);
                        return {};
                    }
                    w += std::format("@group({}) @binding({}) var {}smp{}: {};\n", resources, SamplerBindingBase + slot, p_, slot, comparison ? "sampler_comparison" : "sampler");
                }
                return w;
            }

            // The stage's registers (module scope, so `ret` anywhere returns from its body function) and its body.
            std::string Stage() {
                std::string decl;
                std::uint32_t temps = 0;
                for (const Instruction& ins : sh_.instructions) {
                    if (ins.opcode == Op::DclTemps && !ins.raw.empty()) temps = ins.raw[0];
                    if (ins.opcode == Op::DclIndexableTemp && ins.raw.size() >= 2) decl += std::format("var<private> {}x{}: array<vec4<u32>, {}>;\n", p_, ins.raw[0], std::max(ins.raw[1], 1u));
                }
                for (std::uint32_t k = 0; k < temps; ++k)
                    decl += std::format("var<private> {}r{}: vec4<u32>;\n", p_, k);
                for (const Instruction& ins : sh_.instructions) {
                    if (ins.opcode != Op::CustomData || ins.control != 3) continue;
                    std::string rows;
                    for (std::size_t k = 0; k < ins.raw.size(); k += 4) {
                        const auto at = [&](std::size_t c) { return k + c < ins.raw.size() ? ins.raw[k + c] : 0u; };
                        rows += std::format("{}vec4<u32>({}u, {}u, {}u, {}u)", rows.empty() ? "" : ", ", at(0), at(1), at(2), at(3));
                    }
                    const std::size_t count = std::max<std::size_t>((ins.raw.size() + 3) / 4, 1);
                    decl += std::format("const {}icb = array<vec4<u32>, {}>({});\n", p_, count, rows.empty() ? "vec4<u32>(0u)" : rows);
                    break;
                }
                for (const std::uint32_t r : Registers(sh_.inputs))
                    decl += std::format("var<private> {}v{}: vec4<u32>;\n", p_, r);
                const bool relativeInputs = std::any_of(sh_.instructions.begin(), sh_.instructions.end(), [](const Instruction& ins) { return std::any_of(ins.operands.begin(), ins.operands.end(), [](const Operand& o) { return o.type == OpType::Input && !o.indices.empty() && o.indices[0].relative; }); });
                if (relativeInputs) {
                    std::string cases;
                    for (const std::uint32_t r : Registers(sh_.inputs))
                        cases += std::format("case {}: {{ return {}v{}; }} ", r, p_, r);
                    decl += std::format("fn {0}v_at(i: i32) -> vec4<u32> {{ switch i {{ {1}default: {{ return vec4<u32>(0u); }} }} }}\n", p_, cases);
                }
                // Every output the body writes: a generated vertex shader's signature keeps only the outputs asked for.
                auto outputs = Registers(sh_.outputs);
                for (const Instruction& ins : sh_.instructions) {
                    for (const Operand& o : ins.operands) {
                        if (o.type == OpType::Output && !o.indices.empty() && !o.indices[0].relative) outputs.insert(o.indices[0].imm);
                    }
                }
                for (const std::uint32_t r : outputs)
                    decl += std::format("var<private> {}o{}: vec4<u32>;\n", p_, r);
                decl += std::format("fn {}s_body() {{\n", p_);
                for (const Instruction& ins : sh_.instructions) {
                    Translate(ins);
                    if (!error.empty()) return {};
                }
                if (indent_ != 1) {
                    error = "unbalanced flow control";
                    return {};
                }
                decl += out_;
                decl += "}\n";
                return decl;
            }

            static std::set<std::uint32_t> Registers(const std::vector<SigElement>& signature) {
                std::set<std::uint32_t> out;
                for (const SigElement& e : signature)
                    if (e.reg != 0xffffffffu) out.insert(e.reg);
                return out;
            }

        private:
            Binding BindingOf(std::uint32_t slot) const {
                return slot < MaxSlots ? bindings_[slot] : Binding::Float;
            }

            std::string TextureType(std::uint32_t slot, const ResourceUse& use) {
                const Binding binding = BindingOf(slot);
                if (use.dimension == Dimension::Buffer) {
                    switch (binding) {
                        case Binding::BufferUint4:
                            return "array<vec4<u32>>";
                        case Binding::BufferFloat:
                            return "array<f32>";
                        case Binding::BufferUint:
                            return "array<u32>";
                        default:
                            return "array<vec4<f32>>";
                    }
                }
                const bool depth = IsDepth(binding) || use.compared;
                const char* scalar = binding == Binding::Stencil || binding == Binding::Uint ? "u32" : binding == Binding::Sint ? "i32" : "f32";
                switch (use.dimension) {
                    case Dimension::Texture2D:
                        return depth ? "texture_depth_2d" : std::format("texture_2d<{}>", scalar);
                    case Dimension::Texture2DMS:
                        return depth ? "texture_depth_multisampled_2d" : std::format("texture_multisampled_2d<{}>", scalar);
                    case Dimension::Texture2DArray:
                        return depth ? "texture_depth_2d_array" : std::format("texture_2d_array<{}>", scalar);
                    case Dimension::TextureCube:
                        return depth ? "texture_depth_cube" : std::format("texture_cube<{}>", scalar);
                    case Dimension::TextureCubeArray:
                        return depth ? "texture_depth_cube_array" : std::format("texture_cube_array<{}>", scalar);
                    case Dimension::Texture3D:
                        return std::format("texture_3d<{}>", scalar);
                    default:
                        error = std::format("resource dimension {} is not handled", use.dimension);
                        return {};
                }
            }

            void Line(const std::string& text) {
                for (int k = 0; k < indent_; ++k)
                    out_ += "    ";
                out_ += text;
                out_ += '\n';
            }

            std::string Tmp() {
                return std::format("t{}", ++n_);
            }

            void Fail(std::string why) {
                if (error.empty()) error = std::move(why);
            }

            std::string IndexExpr(const Index& index, std::int64_t base) {
                if (!index.relative) return std::to_string(static_cast<std::int64_t>(index.imm) + base);
                const std::string r = Raw(*index.relative);
                return std::format("(bitcast<i32>({}.{}) + {})", r, Xyzw[index.relative->swizzle[0]], static_cast<std::int64_t>(index.imm) + base);
            }

            std::uint32_t ImmIndex(const Operand& o, std::size_t k = 0) {
                if (o.indices.size() <= k) {
                    Fail("an operand without its index");
                    return 0;
                }
                if (o.indices[k].relative) Fail("a register index that should be immediate is relative");
                return o.indices[k].imm;
            }

            // An operand's register as a `vec4<u32>` expression, before its swizzle.
            std::string Raw(const Operand& o) {
                switch (o.type) {
                    case OpType::Temp:
                        return std::format("{}r{}", p_, ImmIndex(o));
                    case OpType::Input:
                        if (!o.indices.empty() && o.indices[0].relative) return std::format("{}v_at({})", p_, IndexExpr(o.indices[0], 0));
                        return std::format("{}v{}", p_, ImmIndex(o));
                    case OpType::Output:
                        return std::format("{}o{}", p_, ImmIndex(o));
                    case OpType::IndexableTemp:
                        if (o.indices.size() < 2) break;
                        return std::format("{}x{}[{}]", p_, ImmIndex(o), IndexExpr(o.indices[1], 0));
                    case OpType::Immediate32: {
                        std::string v;
                        for (std::size_t k = 0; k < 4; ++k) {
                            const std::uint32_t value = k < o.imm.size() ? o.imm[k] : o.imm.empty() ? 0 : o.imm[0];
                            v += std::format("{}{}u", k ? ", " : "", value);
                        }
                        return std::format("vec4<u32>({})", v);
                    }
                    case OpType::ConstantBuffer: {
                        const std::uint32_t slot = ImmIndex(o);
                        const auto declared = sh_.constantBuffers.find(slot);
                        if (declared == sh_.constantBuffers.end() || o.indices.size() < 2) {
                            Fail(std::format("constant buffer {} is not declared", slot));
                            return "vec4<u32>(0u)";
                        }
                        if (!o.indices[1].relative) return std::format("bitcast<vec4<u32>>(cb{}.c[{}])", slot, std::min(o.indices[1].imm, declared->second - 1));
                        return std::format("bitcast<vec4<u32>>(cb{}.c[u32(clamp({}, 0, {}))])", slot, IndexExpr(o.indices[1], 0), declared->second - 1);
                    }
                    case OpType::ImmediateConstantBuffer:
                        if (o.indices.empty()) break;
                        return std::format("{}icb[u32(max({}, 0))]", p_, IndexExpr(o.indices[0], 0));
                    case OpType::InputPrimitiveId:
                        return "vec4<u32>(0u)";
                    case OpType::InputCoverageMask:
                        return "vec4<u32>(0xffffffffu)";
                    default:
                        break;
                }
                Fail(std::format("operand type {} is not handled", o.type));
                return "vec4<u32>(0u)";
            }

            std::string Swizzled(const Operand& o) {
                const std::string r = Raw(o);
                if (o.components == 1 && o.type == OpType::Immediate32) return r;
                std::string sw;
                for (const std::uint8_t c : o.swizzle)
                    sw += Xyzw[c];
                return sw == "xyzw" ? r : std::format("{}.{}", r, sw);
            }

            std::string F(const Operand& o) {
                const std::string v = std::format("bitcast<vec4<f32>>({})", Swizzled(o));
                switch (o.modifier) {
                    case 1:
                        return std::format("(-{})", v);
                    case 2:
                        return std::format("abs({})", v);
                    case 3:
                        return std::format("(-abs({}))", v);
                    default:
                        return v;
                }
            }

            std::string I(const Operand& o) {
                const std::string v = std::format("bitcast<vec4<i32>>({})", Swizzled(o));
                return (o.modifier & 1) ? std::format("(-{})", v) : v;
            }

            std::string U(const Operand& o) {
                return Swizzled(o);
            }

            void Store(const Operand& d, const std::string& value) {
                if (d.type == OpType::Null || d.type == OpType::OutputDepth || d.type == OpType::OutputDepthGreaterEqual || d.type == OpType::OutputDepthLessEqual || d.type == OpType::OutputCoverageMask) return;
                const std::string target = Raw(d);
                const std::string t = Tmp();
                Line(std::format("let {} = {};", t, value));
                for (int k = 0; k < 4; ++k)
                    if ((d.mask >> k) & 1) Line(std::format("{}.{} = {}.{};", target, Xyzw[k], t, Xyzw[k]));
            }

            void StoreF(const Instruction& ins, const Operand& d, const std::string& value) {
                const bool saturate = (ins.control & (1u << 2)) != 0;
                Store(d, std::format("bitcast<vec4<u32>>({})", saturate ? std::format("clamp({}, vec4<f32>(0.0), vec4<f32>(1.0))", value) : value));
            }

            std::string Cond(const Instruction& ins, const Operand& o) {
                return std::format("({}.x {} 0u)", U(o), (ins.control & (1u << 7)) ? "!=" : "==");
            }

            const Operand* OperandAt(const Instruction& ins, std::size_t k) {
                if (k < ins.operands.size()) return &ins.operands[k];
                Fail(std::format("instruction {} lacks operand {}", ins.opcode, k));
                return nullptr;
            }

            static std::string Swizzle(const Operand& o) {
                std::string sw;
                for (const std::uint8_t c : o.swizzle)
                    sw += Xyzw[c];
                return sw;
            }

            static std::string Swizzle(const std::string& value, const Operand& o) {
                const std::string sw = Swizzle(o);
                return sw == "xyzw" ? value : std::format("({}).{}", value, sw);
            }

            // A texture's value as its declared type gives it: a vec4 of the return type.
            std::string AsVector(const std::string& call, Binding binding, bool depth) {
                if (depth) return std::format("vec4<f32>({}, 0.0, 0.0, 1.0)", call);
                if (binding == Binding::Stencil) return std::format("{}stencil({})", p_, call);
                return call;
            }

            void StoreTexel(const Instruction& ins, const Operand& d, const ResourceUse& use, const std::string& value) {
                if (use.returnType == ReturnType::Float)
                    StoreF(ins, d, value);
                else if (use.returnType == ReturnType::Uint)
                    Store(d, value);
                else
                    Store(d, std::format("bitcast<vec4<u32>>({})", value));
            }

            std::string Offset2(const Instruction& ins) const {
                return std::format("vec2<i32>({}, {})", ins.offsets[0], ins.offsets[1]);
            }

            bool HasOffset(const Instruction& ins) const {
                return ins.offsets[0] || ins.offsets[1] || ins.offsets[2];
            }

            void Load(const Instruction& ins) {
                const Operand* d = OperandAt(ins, 0);
                const Operand* coord = OperandAt(ins, 1);
                const Operand* res = OperandAt(ins, 2);
                if (!d || !coord || !res) return;
                const std::uint32_t slot = ImmIndex(*res);
                const auto found = sh_.resources.find(slot);
                if (found == sh_.resources.end()) return Fail(std::format("texture {} is not declared", slot));
                const ResourceUse& use = found->second;
                const Binding binding = BindingOf(slot);
                const std::string a = I(*coord);
                std::string call;
                if (use.dimension == Dimension::Buffer) {
                    const std::string element = std::format("{}buf{}[u32(max({}.x, 0))]", p_, slot, a);
                    switch (binding) {
                        case Binding::BufferFloat:
                            call = std::format("vec4<f32>({}, 0.0, 0.0, 1.0)", element);
                            break;
                        case Binding::BufferUint:
                            call = std::format("vec4<u32>({}, 0u, 0u, 1u)", element);
                            break;
                        default:
                            call = element;
                            break;
                    }
                    if (use.returnType == ReturnType::Uint && (binding == Binding::BufferFloat4 || binding == Binding::BufferFloat)) call = std::format("bitcast<vec4<u32>>({})", call);
                    return StoreTexel(ins, *d, use, Swizzle(call, *res));
                }
                const bool depth = IsDepth(binding) || use.compared;
                const std::string tex = std::format("{}tex{}", p_, slot);
                const std::string xy = HasOffset(ins) ? std::format("({}.xy + {})", a, Offset2(ins)) : std::format("{}.xy", a);
                if (ins.opcode == Op::LdMs) {
                    const Operand* sample = OperandAt(ins, 3);
                    if (!sample) return;
                    call = std::format("textureLoad({}, {}, {}.x)", tex, xy, I(*sample));
                } else {
                    switch (use.dimension) {
                        case Dimension::Texture2D:
                            call = std::format("textureLoad({}, {}, {}.w)", tex, xy, a);
                            break;
                        case Dimension::Texture2DMS:
                            call = std::format("textureLoad({}, {}, 0)", tex, xy);
                            break;
                        case Dimension::Texture2DArray:
                            call = std::format("textureLoad({}, {}, {}.z, {}.w)", tex, xy, a, a);
                            break;
                        case Dimension::Texture3D:
                            call = std::format("textureLoad({}, {}.xyz, {}.w)", tex, a, a);
                            break;
                        default:
                            return Fail(std::format("loads from resource dimension {} are not handled", use.dimension));
                    }
                }
                StoreTexel(ins, *d, use, Swizzle(AsVector(call, binding, depth), *res));
            }

            void Sample(const Instruction& ins) {
                const Operand* d = OperandAt(ins, 0);
                const Operand* coord = OperandAt(ins, 1);
                const Operand* res = OperandAt(ins, 2);
                const Operand* smp = OperandAt(ins, 3);
                if (!d || !coord || !res || !smp) return;
                const std::uint32_t slot = ImmIndex(*res);
                const auto found = sh_.resources.find(slot);
                if (found == sh_.resources.end()) return Fail(std::format("texture {} is not declared", slot));
                const ResourceUse& use = found->second;
                const Binding binding = BindingOf(slot);
                const bool depth = IsDepth(binding) || use.compared;
                const std::string tex = std::format("{}tex{}", p_, slot), sampler = std::format("{}smp{}", p_, ImmIndex(*smp));
                const std::string c = F(*coord);
                std::string at, dims = "xy";
                switch (use.dimension) {
                    case Dimension::Texture2D:
                        at = std::format("{}.xy", c);
                        break;
                    case Dimension::Texture2DArray:
                        at = std::format("{0}.xy, i32(round({0}.z))", c);
                        break;
                    case Dimension::Texture3D:
                    case Dimension::TextureCube:
                        at = std::format("{}.xyz", c);
                        dims = "xyz";
                        break;
                    case Dimension::TextureCubeArray:
                        at = std::format("{0}.xyz, i32(round({0}.w))", c);
                        dims = "xyz";
                        break;
                    default:
                        return Fail(std::format("sampling resource dimension {} is not handled", use.dimension));
                }
                const bool offsetAllowed = use.dimension == Dimension::Texture2D || use.dimension == Dimension::Texture2DArray || use.dimension == Dimension::Texture3D;
                std::string offset;
                if (HasOffset(ins) && offsetAllowed) offset = use.dimension == Dimension::Texture3D ? std::format(", vec3<i32>({}, {}, {})", ins.offsets[0], ins.offsets[1], ins.offsets[2]) : std::format(", {}", Offset2(ins));
                const bool vertex = sh_.kind != Kind::Pixel;
                const std::string zeroLevel = depth ? "0" : "0.0";
                std::string call;
                switch (ins.opcode) {
                    case Op::Sample:
                        call = vertex ? std::format("textureSampleLevel({}, {}, {}, {}{})", tex, sampler, at, zeroLevel, offset) : std::format("textureSample({}, {}, {}{})", tex, sampler, at, offset);
                        break;
                    case Op::SampleL: {
                        const Operand* lod = OperandAt(ins, 4);
                        if (!lod) return;
                        call = depth ? std::format("textureSampleLevel({}, {}, {}, i32({}.x){})", tex, sampler, at, F(*lod), offset) : std::format("textureSampleLevel({}, {}, {}, {}.x{})", tex, sampler, at, F(*lod), offset);
                        break;
                    }
                    case Op::SampleB: {
                        const Operand* bias = OperandAt(ins, 4);
                        if (!bias) return;
                        if (vertex || depth)
                            call = std::format("textureSampleLevel({}, {}, {}, {}{})", tex, sampler, at, zeroLevel, offset);
                        else
                            call = std::format("textureSampleBias({}, {}, {}, {}.x{})", tex, sampler, at, F(*bias), offset);
                        break;
                    }
                    case Op::SampleD: {
                        const Operand* dx = OperandAt(ins, 4);
                        const Operand* dy = OperandAt(ins, 5);
                        if (!dx || !dy) return;
                        call = std::format("textureSampleGrad({}, {}, {}, {}.{}, {}.{}{})", tex, sampler, at, F(*dx), dims, F(*dy), dims, offset);
                        break;
                    }
                    case Op::SampleC:
                    case Op::SampleCLz: {
                        const Operand* reference = OperandAt(ins, 4);
                        if (!reference) return;
                        const bool level = ins.opcode == Op::SampleCLz || vertex;
                        call = std::format("vec4<f32>({}({}, {}, {}, {}.x{}))", level ? "textureSampleCompareLevel" : "textureSampleCompare", tex, sampler, at, F(*reference), offset);
                        return StoreF(ins, *d, Swizzle(call, *res));
                    }
                    default:
                        return Fail(std::format("texture instruction {} is not handled", ins.opcode));
                }
                StoreTexel(ins, *d, use, Swizzle(AsVector(call, binding, depth), *res));
            }

            void Resinfo(const Instruction& ins) {
                const Operand* d = OperandAt(ins, 0);
                const Operand* mip = OperandAt(ins, 1);
                const Operand* res = OperandAt(ins, 2);
                if (!d || !mip || !res) return;
                const std::uint32_t slot = ImmIndex(*res);
                const auto found = sh_.resources.find(slot);
                if (found == sh_.resources.end()) return Fail(std::format("texture {} is not declared", slot));
                const std::string tex = std::format("{}tex{}", p_, slot), level = std::format("{}.x", U(*mip));
                std::string v;
                switch (found->second.dimension) {
                    case Dimension::Texture2D:
                    case Dimension::TextureCube:
                        v = std::format("vec4<u32>(textureDimensions({0}, {1}), 0u, textureNumLevels({0}))", tex, level);
                        break;
                    case Dimension::Texture2DArray:
                    case Dimension::TextureCubeArray:
                        v = std::format("vec4<u32>(textureDimensions({0}, {1}), textureNumLayers({0}), textureNumLevels({0}))", tex, level);
                        break;
                    case Dimension::Texture3D:
                        v = std::format("vec4<u32>(textureDimensions({0}, {1}), textureNumLevels({0}))", tex, level);
                        break;
                    case Dimension::Texture2DMS:
                        v = std::format("vec4<u32>(textureDimensions({0}), 0u, 1u)", tex);
                        break;
                    default:
                        return Fail("resinfo of this resource is not handled");
                }
                v = Swizzle(v, *res);
                switch (ins.control & 3) {
                    case 2:
                        return Store(*d, v);
                    case 1:
                        return StoreF(ins, *d, std::format("(vec4<f32>(1.0) / vec4<f32>({}))", v));
                    default:
                        return StoreF(ins, *d, std::format("vec4<f32>({})", v));
                }
            }

            void SampleInfo(const Instruction& ins) {
                const Operand* d = OperandAt(ins, 0);
                const Operand* res = OperandAt(ins, 1);
                if (!d || !res) return;
                const std::uint32_t slot = ImmIndex(*res);
                const auto found = sh_.resources.find(slot);
                if (found == sh_.resources.end() || found->second.dimension != Dimension::Texture2DMS) return Fail("sampleinfo of a resource that isn't multisampled");
                const std::string v = Swizzle(std::format("vec4<u32>(textureNumSamples({}tex{}), 0u, 0u, 0u)", p_, slot), *res);
                if (ins.control & 1)
                    Store(*d, v);
                else
                    StoreF(ins, *d, std::format("vec4<f32>({})", v));
            }

            void Float1(const Instruction& ins, const char* function) {
                const Operand* d = OperandAt(ins, 0);
                const Operand* a = OperandAt(ins, 1);
                if (!d || !a) return;
                const std::string x = F(*a);
                StoreF(ins, *d, std::vformat(function, std::make_format_args(x)));
            }

            void Float2(const Instruction& ins, const char* function) {
                const Operand* d = OperandAt(ins, 0);
                const Operand* a = OperandAt(ins, 1);
                const Operand* b = OperandAt(ins, 2);
                if (!d || !a || !b) return;
                const std::string x = F(*a), y = F(*b);
                StoreF(ins, *d, std::vformat(function, std::make_format_args(x, y)));
            }

            enum class Conv {
                F,
                I,
                U
            };

            std::string As(Conv conv, const Operand& o) {
                return conv == Conv::F ? F(o) : conv == Conv::I ? I(o) : U(o);
            }

            void Compare(const Instruction& ins, Conv conv, const char* op) {
                const Operand* d = OperandAt(ins, 0);
                const Operand* a = OperandAt(ins, 1);
                const Operand* b = OperandAt(ins, 2);
                if (!d || !a || !b) return;
                Store(*d, std::format("select(vec4<u32>(0u), vec4<u32>(0xffffffffu), {} {} {})", As(conv, *a), op, As(conv, *b)));
            }

            void Int2(const Instruction& ins, Conv conv, const char* function) {
                const Operand* d = OperandAt(ins, 0);
                const Operand* a = OperandAt(ins, 1);
                const Operand* b = OperandAt(ins, 2);
                if (!d || !a || !b) return;
                const std::string x = As(conv, *a), y = As(conv, *b);
                const std::string v = std::vformat(function, std::make_format_args(x, y));
                Store(*d, conv == Conv::U ? v : std::format("bitcast<vec4<u32>>({})", v));
            }

            void Translate(const Instruction& ins) {
                const auto op = [&](std::size_t k) -> const Operand* { return OperandAt(ins, k); };
                if (IsDeclaration(ins.opcode)) return;
                switch (ins.opcode) {
                    case Op::Nop:
                        return;
                    case Op::Mov: {
                        const Operand* d = op(0);
                        const Operand* s = op(1);
                        if (!d || !s) return;
                        if (s->modifier || (ins.control & (1u << 2)))
                            StoreF(ins, *d, F(*s));
                        else
                            Store(*d, U(*s));
                        return;
                    }
                    case Op::Movc: {
                        const Operand* d = op(0);
                        const Operand* c = op(1);
                        const Operand* a = op(2);
                        const Operand* b = op(3);
                        if (!d || !c || !a || !b) return;
                        const std::string v = std::format("select({}, {}, {} != vec4<u32>(0u))", U(*b), U(*a), U(*c));
                        if (ins.control & (1u << 2))
                            StoreF(ins, *d, std::format("bitcast<vec4<f32>>({})", v));
                        else
                            Store(*d, v);
                        return;
                    }
                    case Op::Add:
                        return Float2(ins, "({} + {})");
                    case Op::Mul:
                        return Float2(ins, "({} * {})");
                    case Op::Div:
                        return Float2(ins, "({} / {})");
                    case Op::Min:
                        return Float2(ins, "min({}, {})");
                    case Op::Max:
                        return Float2(ins, "max({}, {})");
                    case Op::Dp2:
                        return Float2(ins, "vec4<f32>(dot({}.xy, {}.xy))");
                    case Op::Dp3:
                        return Float2(ins, "vec4<f32>(dot({}.xyz, {}.xyz))");
                    case Op::Dp4:
                        return Float2(ins, "vec4<f32>(dot({}, {}))");
                    case Op::Mad: {
                        const Operand* d = op(0);
                        const Operand* a = op(1);
                        const Operand* b = op(2);
                        const Operand* c = op(3);
                        if (!d || !a || !b || !c) return;
                        return StoreF(ins, *d, std::format("({} * {} + {})", F(*a), F(*b), F(*c)));
                    }
                    case Op::Exp:
                        return Float1(ins, "exp2({})");
                    case Op::Log:
                        return Float1(ins, "log2({})");
                    case Op::Frc:
                        return Float1(ins, "fract({})");
                    case Op::Rsq:
                        return Float1(ins, "inverseSqrt({})");
                    case Op::Sqrt:
                        return Float1(ins, "sqrt({})");
                    case Op::Rcp:
                        return Float1(ins, "(vec4<f32>(1.0) / {})");
                    case Op::RoundNe:
                        return Float1(ins, "round({})");
                    case Op::RoundNi:
                        return Float1(ins, "floor({})");
                    case Op::RoundPi:
                        return Float1(ins, "ceil({})");
                    case Op::RoundZ:
                        return Float1(ins, "trunc({})");
                    case Op::DerivRtx:
                    case Op::DerivRtxCoarse:
                        return Float1(ins, sh_.kind == Kind::Pixel ? "dpdxCoarse({})" : "(({}) * 0.0)");
                    case Op::DerivRtxFine:
                        return Float1(ins, sh_.kind == Kind::Pixel ? "dpdxFine({})" : "(({}) * 0.0)");
                    case Op::DerivRty:
                    case Op::DerivRtyCoarse:
                        return Float1(ins, sh_.kind == Kind::Pixel ? "dpdyCoarse({})" : "(({}) * 0.0)");
                    case Op::DerivRtyFine:
                        return Float1(ins, sh_.kind == Kind::Pixel ? "dpdyFine({})" : "(({}) * 0.0)");
                    case Op::Sincos: {
                        const Operand* s = op(0);
                        const Operand* c = op(1);
                        const Operand* a = op(2);
                        if (!s || !c || !a) return;
                        const std::string t = Tmp();
                        Line(std::format("let {} = {};", t, F(*a)));
                        StoreF(ins, *s, std::format("sin({})", t));
                        StoreF(ins, *c, std::format("cos({})", t));
                        return;
                    }
                    case Op::Eq:
                        return Compare(ins, Conv::F, "==");
                    case Op::Ne:
                        return Compare(ins, Conv::F, "!=");
                    case Op::Lt:
                        return Compare(ins, Conv::F, "<");
                    case Op::Ge:
                        return Compare(ins, Conv::F, ">=");
                    case Op::Ieq:
                        return Compare(ins, Conv::I, "==");
                    case Op::Ine:
                        return Compare(ins, Conv::I, "!=");
                    case Op::Ilt:
                        return Compare(ins, Conv::I, "<");
                    case Op::Ige:
                        return Compare(ins, Conv::I, ">=");
                    case Op::Ult:
                        return Compare(ins, Conv::U, "<");
                    case Op::Uge:
                        return Compare(ins, Conv::U, ">=");
                    case Op::And:
                        return Int2(ins, Conv::U, "({} & {})");
                    case Op::Or:
                        return Int2(ins, Conv::U, "({} | {})");
                    case Op::Xor:
                        return Int2(ins, Conv::U, "({} ^ {})");
                    case Op::Not: {
                        const Operand* d = op(0);
                        const Operand* a = op(1);
                        if (!d || !a) return;
                        return Store(*d, std::format("(~{})", U(*a)));
                    }
                    case Op::Iadd:
                        return Int2(ins, Conv::I, "({} + {})");
                    case Op::Imax:
                        return Int2(ins, Conv::I, "max({}, {})");
                    case Op::Imin:
                        return Int2(ins, Conv::I, "min({}, {})");
                    case Op::Umax:
                        return Int2(ins, Conv::U, "max({}, {})");
                    case Op::Umin:
                        return Int2(ins, Conv::U, "min({}, {})");
                    case Op::Ishl:
                        return Int2(ins, Conv::I, "({} << (bitcast<vec4<u32>>({}) & vec4<u32>(31u)))");
                    case Op::Ishr:
                        return Int2(ins, Conv::I, "({} >> (bitcast<vec4<u32>>({}) & vec4<u32>(31u)))");
                    case Op::Ushr:
                        return Int2(ins, Conv::U, "({} >> ({} & vec4<u32>(31u)))");
                    case Op::Ineg: {
                        const Operand* d = op(0);
                        const Operand* a = op(1);
                        if (!d || !a) return;
                        return Store(*d, std::format("bitcast<vec4<u32>>(-{})", I(*a)));
                    }
                    case Op::Imad:
                    case Op::Umad: {
                        const Operand* d = op(0);
                        const Operand* a = op(1);
                        const Operand* b = op(2);
                        const Operand* c = op(3);
                        if (!d || !a || !b || !c) return;
                        if (ins.opcode == Op::Imad) return Store(*d, std::format("bitcast<vec4<u32>>({} * {} + {})", I(*a), I(*b), I(*c)));
                        return Store(*d, std::format("({} * {} + {})", U(*a), U(*b), U(*c)));
                    }
                    case Op::Imul:
                    case Op::Umul: {
                        // The high bits' destination is always null in compiler output.
                        const Operand* lo = op(1);
                        const Operand* a = op(2);
                        const Operand* b = op(3);
                        if (!lo || !a || !b) return;
                        if (ins.opcode == Op::Imul) return Store(*lo, std::format("bitcast<vec4<u32>>({} * {})", I(*a), I(*b)));
                        return Store(*lo, std::format("({} * {})", U(*a), U(*b)));
                    }
                    case Op::Udiv: {
                        const Operand* q = op(0);
                        const Operand* r = op(1);
                        const Operand* a = op(2);
                        const Operand* b = op(3);
                        if (!q || !r || !a || !b) return;
                        const std::string t = Tmp(), x = Tmp();
                        Line(std::format("let {} = max({}, vec4<u32>(1u));", t, U(*b)));
                        Line(std::format("let {} = {};", x, U(*a)));
                        Store(*q, std::format("({} / {})", x, t));
                        Store(*r, std::format("({} % {})", x, t));
                        return;
                    }
                    case Op::Itof: {
                        const Operand* d = op(0);
                        const Operand* a = op(1);
                        if (!d || !a) return;
                        return StoreF(ins, *d, std::format("vec4<f32>({})", I(*a)));
                    }
                    case Op::Utof: {
                        const Operand* d = op(0);
                        const Operand* a = op(1);
                        if (!d || !a) return;
                        return StoreF(ins, *d, std::format("vec4<f32>({})", U(*a)));
                    }
                    case Op::Ftoi: {
                        const Operand* d = op(0);
                        const Operand* a = op(1);
                        if (!d || !a) return;
                        return Store(*d, std::format("bitcast<vec4<u32>>(vec4<i32>({}))", F(*a)));
                    }
                    case Op::Ftou: {
                        const Operand* d = op(0);
                        const Operand* a = op(1);
                        if (!d || !a) return;
                        return Store(*d, std::format("vec4<u32>(max({}, vec4<f32>(0.0)))", F(*a)));
                    }
                    case Op::F16tof32: {
                        const Operand* d = op(0);
                        const Operand* a = op(1);
                        if (!d || !a) return;
                        const std::string t = Tmp();
                        Line(std::format("let {} = {};", t, U(*a)));
                        return StoreF(ins, *d, std::format("vec4<f32>(unpack2x16float({0}.x).x, unpack2x16float({0}.y).x, unpack2x16float({0}.z).x, unpack2x16float({0}.w).x)", t));
                    }
                    case Op::F32tof16: {
                        const Operand* d = op(0);
                        const Operand* a = op(1);
                        if (!d || !a) return;
                        const std::string t = Tmp();
                        Line(std::format("let {} = {};", t, F(*a)));
                        return Store(*d, std::format("vec4<u32>(pack2x16float(vec2<f32>({0}.x, 0.0)) & 0xffffu, pack2x16float(vec2<f32>({0}.y, 0.0)) & 0xffffu, pack2x16float(vec2<f32>({0}.z, 0.0)) & 0xffffu, pack2x16float(vec2<f32>({0}.w, 0.0)) & 0xffffu)", t));
                    }
                    case Op::Countbits: {
                        const Operand* d = op(0);
                        const Operand* a = op(1);
                        if (!d || !a) return;
                        return Store(*d, std::format("countOneBits({})", U(*a)));
                    }
                    case Op::Bfrev: {
                        const Operand* d = op(0);
                        const Operand* a = op(1);
                        if (!d || !a) return;
                        return Store(*d, std::format("reverseBits({})", U(*a)));
                    }
                    case Op::FirstbitLo: {
                        const Operand* d = op(0);
                        const Operand* a = op(1);
                        if (!d || !a) return;
                        return Store(*d, std::format("firstTrailingBit({})", U(*a)));
                    }
                    case Op::FirstbitHi: {
                        // Direct3D counts from the top.
                        const Operand* d = op(0);
                        const Operand* a = op(1);
                        if (!d || !a) return;
                        const std::string t = Tmp();
                        Line(std::format("let {} = firstLeadingBit({});", t, U(*a)));
                        return Store(*d, std::format("select(vec4<u32>(31u) - {0}, vec4<u32>(0xffffffffu), {0} == vec4<u32>(0xffffffffu))", t));
                    }
                    case Op::Ubfe:
                    case Op::Ibfe: {
                        const Operand* d = op(0);
                        const Operand* w = op(1);
                        const Operand* o = op(2);
                        const Operand* v = op(3);
                        if (!d || !w || !o || !v) return;
                        const std::string wv = Tmp(), ov = Tmp(), vv = Tmp();
                        Line(std::format("let {} = {};", wv, U(*w)));
                        Line(std::format("let {} = {};", ov, U(*o)));
                        Line(std::format("let {} = {};", vv, ins.opcode == Op::Ubfe ? U(*v) : I(*v)));
                        std::string parts;
                        for (int k = 0; k < 4; ++k)
                            parts += std::format("{}extractBits({}.{}, {}.{} & 31u, {}.{} & 31u)", k ? ", " : "", vv, Xyzw[k], ov, Xyzw[k], wv, Xyzw[k]);
                        return Store(*d, ins.opcode == Op::Ubfe ? std::format("vec4<u32>({})", parts) : std::format("bitcast<vec4<u32>>(vec4<i32>({}))", parts));
                    }
                    case Op::Bfi: {
                        const Operand* d = op(0);
                        const Operand* w = op(1);
                        const Operand* o = op(2);
                        const Operand* insert = op(3);
                        const Operand* base = op(4);
                        if (!d || !w || !o || !insert || !base) return;
                        const std::string wv = Tmp(), ov = Tmp(), iv = Tmp(), bv = Tmp();
                        Line(std::format("let {} = {};", wv, U(*w)));
                        Line(std::format("let {} = {};", ov, U(*o)));
                        Line(std::format("let {} = {};", iv, U(*insert)));
                        Line(std::format("let {} = {};", bv, U(*base)));
                        std::string parts;
                        for (int k = 0; k < 4; ++k)
                            parts += std::format("{}insertBits({}.{}, {}.{}, {}.{} & 31u, {}.{} & 31u)", k ? ", " : "", bv, Xyzw[k], iv, Xyzw[k], ov, Xyzw[k], wv, Xyzw[k]);
                        return Store(*d, std::format("vec4<u32>({})", parts));
                    }
                    case Op::Ld:
                    case Op::LdMs:
                        return Load(ins);
                    case Op::Sample:
                    case Op::SampleL:
                    case Op::SampleB:
                    case Op::SampleD:
                    case Op::SampleC:
                    case Op::SampleCLz:
                        return Sample(ins);
                    case Op::Resinfo:
                        return Resinfo(ins);
                    case Op::SampleInfo:
                        return SampleInfo(ins);
                    case Op::Swapc: {
                        const Operand* d0 = op(0);
                        const Operand* d1 = op(1);
                        const Operand* c = op(2);
                        const Operand* a = op(3);
                        const Operand* b = op(4);
                        if (!d0 || !d1 || !c || !a || !b) return;
                        const std::string t = Tmp(), x = Tmp(), y = Tmp();
                        Line(std::format("let {} = {} != vec4<u32>(0u);", t, U(*c)));
                        Line(std::format("let {} = {};", x, U(*a)));
                        Line(std::format("let {} = {};", y, U(*b)));
                        Store(*d0, std::format("select({}, {}, {})", x, y, t));
                        Store(*d1, std::format("select({}, {}, {})", y, x, t));
                        return;
                    }
                    case Op::If: {
                        const Operand* c = op(0);
                        if (!c) return;
                        Line(std::format("if {} {{", Cond(ins, *c)));
                        ++indent_;
                        return;
                    }
                    case Op::Else:
                        indent_ = std::max(indent_ - 1, 0);
                        Line("} else {");
                        ++indent_;
                        return;
                    case Op::EndIf:
                    case Op::EndLoop:
                        indent_ = std::max(indent_ - 1, 0);
                        Line("}");
                        return;
                    case Op::Loop:
                        Line("loop {");
                        ++indent_;
                        return;
                    case Op::Break:
                        return Line("break;");
                    case Op::Continue:
                        return Line("continue;");
                    case Op::Breakc:
                    case Op::Continuec:
                    case Op::Retc:
                    case Op::Discard: {
                        const Operand* c = op(0);
                        if (!c) return;
                        const char* what = ins.opcode == Op::Breakc ? "break;" : ins.opcode == Op::Continuec ? "continue;" : ins.opcode == Op::Retc ? "return;" : sh_.kind == Kind::Pixel ? "discard;" : "return;";
                        return Line(std::format("if {} {{ {} }}", Cond(ins, *c), what));
                    }
                    case Op::Ret:
                        return Line("return;");
                    case Op::Switch: {
                        const Operand* v = op(0);
                        if (!v) return;
                        Line(std::format("switch ({}.x) {{", I(*v)));
                        ++indent_;
                        switches_.push_back(false);
                        return;
                    }
                    case Op::Case:
                    case Op::Default: {
                        if (!switches_.empty() && switches_.back()) {
                            indent_ = std::max(indent_ - 1, 0);
                            Line("}");
                        }
                        std::string label = "default";
                        if (ins.opcode == Op::Case) {
                            const Operand* v = op(0);
                            if (!v) return;
                            label = std::format("case {}", v->imm.empty() ? 0 : static_cast<std::int32_t>(v->imm[0]));
                        }
                        Line(label + ": {");
                        ++indent_;
                        if (!switches_.empty()) switches_.back() = true;
                        return;
                    }
                    case Op::EndSwitch: {
                        const bool open = !switches_.empty() && switches_.back();
                        if (!switches_.empty()) switches_.pop_back();
                        if (open) {
                            indent_ = std::max(indent_ - 1, 0);
                            Line("}");
                        }
                        indent_ = std::max(indent_ - 1, 0);
                        Line("}");
                        return;
                    }
                    default:
                        return Fail(std::format("instruction {} is not handled", ins.opcode));
                }
            }

            const Shader& sh_;
            const Bindings& bindings_;
            char p_;
            std::string out_;
            int indent_ = 1;
            int n_ = 0;
            std::vector<bool> switches_;
        };

        std::string Interpolation(const Shader& ps, std::uint32_t reg, bool integer) {
            if (integer) return " @interpolate(flat)";
            switch (ps.InterpolationOf(reg)) {
                case 1:
                    return " @interpolate(flat)";
                case 3:
                    return " @interpolate(perspective, centroid)";
                case 4:
                    return " @interpolate(linear)";
                case 5:
                    return " @interpolate(linear, centroid)";
                case 6:
                    return " @interpolate(perspective, sample)";
                case 7:
                    return " @interpolate(linear, sample)";
                default:
                    return "";
            }
        }

        // Reads X24_G8's stencil where Direct3D puts it, in green, from a WebGPU stencil view's red.
        std::string StencilHelper(char prefix) {
            return std::format("fn {}stencil(v: vec4<u32>) -> vec4<u32> {{ return vec4<u32>(v.x, v.x, 0u, 1u); }}\n", prefix);
        }
    } // namespace

    bool SigElement::SameSemantic(const SigElement& other) const {
        return index == other.index && Upper(name) == Upper(other.name);
    }

    std::optional<Shader> Shader::Parse(std::span<const std::uint8_t> blob, std::string& error) {
        if (blob.size() < 32 || std::memcmp(blob.data(), "DXBC", 4) != 0) {
            error = "not a DXBC container";
            return std::nullopt;
        }
        Shader shader;
        const std::uint32_t count = U32At(blob, 28).value_or(0);
        std::span<const std::uint8_t> code;
        for (std::uint32_t k = 0; k < count; ++k) {
            const auto at = U32At(blob, 32 + 4 * static_cast<std::size_t>(k));
            if (!at || *at + 8 > blob.size()) {
                error = "a chunk out of range";
                return std::nullopt;
            }
            const std::uint32_t size = U32At(blob, *at + 4).value_or(0);
            if (*at + 8 + static_cast<std::size_t>(size) > blob.size()) {
                error = "a chunk out of range";
                return std::nullopt;
            }
            const std::span<const std::uint8_t> body = blob.subspan(*at + 8, size);
            const char* tag = reinterpret_cast<const char*>(blob.data() + *at);
            if (std::memcmp(tag, "ISGN", 4) == 0) shader.inputs = Signature(body);
            if (std::memcmp(tag, "OSGN", 4) == 0) shader.outputs = Signature(body);
            if (std::memcmp(tag, "SHEX", 4) == 0 || std::memcmp(tag, "SHDR", 4) == 0) code = body;
        }
        if (code.size() < 8) {
            error = "no SHEX chunk";
            return std::nullopt;
        }
        std::vector<std::uint32_t> d(code.size() / 4);
        for (std::size_t k = 0; k < d.size(); ++k)
            d[k] = *U32At(code, k * 4);
        const std::uint32_t program = d[0] >> 16;
        shader.kind = program == 0 ? Kind::Pixel : program == 1 ? Kind::Vertex : Kind::Other;
        const std::size_t length = std::min<std::size_t>(d[1], d.size());
        Tokens t{d, length, 2};
        while (t.at < length) {
            const std::size_t start = t.at;
            const std::uint32_t token = t.Next();
            Instruction ins;
            ins.opcode = token & 0x7ff;
            ins.control = (token >> 11) & 0x1fff;
            std::size_t n = (token >> 24) & 0x7f;
            if (ins.opcode == Op::CustomData) n = t.Next();
            if (n == 0 || start + n > length) {
                error = std::format("instruction {} has no length", ins.opcode);
                return std::nullopt;
            }
            const std::size_t end = start + n;
            bool extended = (token & 0x80000000u) != 0 && ins.opcode != Op::CustomData;
            while (extended && !t.failed) {
                const std::uint32_t e = t.Next();
                if ((e & 0x3f) == 1) {
                    const auto nibble = [e](int shift) { return static_cast<std::int8_t>(static_cast<std::int8_t>(((e >> shift) & 0xf) << 4) >> 4); };
                    ins.offsets = {nibble(9), nibble(13), nibble(17)};
                }
                extended = (e & 0x80000000u) != 0;
            }
            if (IsDeclaration(ins.opcode)) {
                ins.raw.assign(d.begin() + static_cast<std::ptrdiff_t>(std::min(t.at, end)), d.begin() + static_cast<std::ptrdiff_t>(end));
                if (ins.opcode != Op::CustomData && ins.opcode != Op::DclTemps && ins.opcode != Op::DclGlobalFlags && ins.opcode != Op::DclIndexableTemp) {
                    Tokens sub{d, end, t.at};
                    Operand o = sub.Read();
                    if (!sub.failed) ins.operands.push_back(std::move(o));
                }
            } else {
                Tokens sub{d, end, t.at};
                while (sub.at < end && !sub.failed)
                    ins.operands.push_back(sub.Read());
                if (sub.failed) {
                    error = std::format("instruction {} runs past its length", ins.opcode);
                    return std::nullopt;
                }
            }
            t.at = end;
            shader.instructions.push_back(std::move(ins));
        }
        Reflect(shader);
        return shader;
    }

    std::uint32_t Shader::InterpolationOf(std::uint32_t reg) const {
        for (const Instruction& ins : instructions)
            if (ins.opcode == Op::DclInputPs && !ins.operands.empty() && !ins.operands[0].indices.empty() && ins.operands[0].indices[0].imm == reg) return ins.control & 0xf;
        return 2;
    }

    std::map<std::uint32_t, bool> Shader::Interpolated() const {
        std::map<std::uint32_t, bool> out;
        for (const SigElement& e : inputs)
            if (e.systemValue == 0 && e.reg != 0xffffffffu) out[e.reg] = out[e.reg] || e.componentType != 3;
        return out;
    }

    std::string EmitPixel(const Shader& ps, const Bindings& bindings, std::string& error) {
        if (ps.kind != Kind::Pixel) {
            error = "not a pixel shader";
            return {};
        }
        Emit emit(ps, bindings);
        std::string w = "diagnostic(off, derivative_uniformity);\n";
        w += emit.Declarations();
        if (std::any_of(bindings.begin(), bindings.end(), [](Binding b) { return b == Binding::Stencil; })) w += StencilHelper('p');
        w += emit.Stage();
        if (!emit.error.empty()) {
            error = std::move(emit.error);
            return {};
        }

        const auto interpolated = ps.Interpolated();
        w += "struct PsIn {\n    @builtin(position) position: vec4<f32>,\n";
        for (const auto& [reg, integer] : interpolated)
            w += std::format("    @location({}){} v{}: vec4<{}>,\n", reg, Interpolation(ps, reg, integer), reg, integer ? "u32" : "f32");
        w += "}\n";

        std::vector<const SigElement*> targets;
        for (const SigElement& e : ps.outputs)
            if (Upper(e.name) == "SV_TARGET" && e.reg != 0xffffffffu) targets.push_back(&e);
        if (!targets.empty()) {
            w += "struct PsOut {\n";
            for (const SigElement* e : targets)
                w += std::format("    @location({}) o{}: vec4<{}>,\n", e->index, e->index, e->componentType == 1 ? "u32" : e->componentType == 2 ? "i32" : "f32");
            w += "}\n";
        }

        const auto has = [&ps](std::uint32_t sv) { return std::any_of(ps.inputs.begin(), ps.inputs.end(), [sv](const SigElement& e) { return e.systemValue == sv && e.reg != 0xffffffffu; }); };
        std::string parameters = "input: PsIn";
        if (has(9)) parameters += ", @builtin(front_facing) front: bool";
        if (has(10)) parameters += ", @builtin(sample_index) sample_id: u32";
        w += std::format("@fragment fn fs_main({}){} {{\n", parameters, targets.empty() ? "" : " -> PsOut");
        for (const auto& [reg, integer] : interpolated)
            w += integer ? std::format("    pv{0} = input.v{0};\n", reg) : std::format("    pv{0} = bitcast<vec4<u32>>(input.v{0});\n", reg);
        for (const SigElement& e : ps.inputs) {
            if (e.systemValue == 0 || e.reg == 0xffffffffu) continue;
            // Direct3D's position carries the clip w where WGSL's carries its reciprocal.
            const char* v = e.systemValue == 1 ? "bitcast<vec4<u32>>(vec4<f32>(input.position.xyz, 1.0 / input.position.w))" : e.systemValue == 9 ? "vec4<u32>(select(0u, 0xffffffffu, front))" : e.systemValue == 10 ? "vec4<u32>(sample_id)" : "vec4<u32>(0u)";
            for (int k = 0; k < 4; ++k)
                if ((e.mask >> k) & 1) w += std::format("    pv{}.{} = {}.{};\n", e.reg, Xyzw[k], v, Xyzw[k]);
        }
        w += "    ps_body();\n";
        if (!targets.empty()) {
            w += "    var out: PsOut;\n";
            for (const SigElement* e : targets)
                w += e->componentType == 1 ? std::format("    out.o{} = po{};\n", e->index, e->reg) : std::format("    out.o{} = bitcast<vec4<{}>>(po{});\n", e->index, e->componentType == 2 ? "i32" : "f32", e->reg);
            w += "    return out;\n";
        }
        w += "}\n";
        return w;
    }

    std::string EmitVertex(const Shader& vs, const VertexLink& link, const Bindings& bindings, std::string& error) {
        if (vs.kind != Kind::Vertex) {
            error = "not a vertex shader";
            return {};
        }
        Emit emit(vs, bindings);
        std::string w = emit.Declarations();
        if (std::any_of(bindings.begin(), bindings.end(), [](Binding b) { return b == Binding::Stencil; })) w += StencilHelper('v');
        w += emit.Stage();
        if (!emit.error.empty()) {
            error = std::move(emit.error);
            return {};
        }

        std::string attributes;
        for (const SigElement& e : vs.inputs) {
            if (e.systemValue != 0 || e.reg >= MaxSlots || !link.attributes[e.reg]) continue;
            const char type = link.attributes[e.reg];
            attributes += std::format("    @location({}) a{}: vec4<{}>,\n", e.reg, e.reg, type == 'u' ? "u32" : type == 'i' ? "i32" : "f32");
        }
        if (!attributes.empty()) w += "struct VsIn {\n" + attributes + "}\n";

        std::map<std::uint32_t, bool> varyings;
        if (link.pixel) varyings = link.pixel->Interpolated();
        w += "struct VsOut {\n    @builtin(position) position: vec4<f32>,\n";
        for (const auto& [reg, integer] : varyings)
            w += std::format("    @location({}){} v{}: vec4<{}>,\n", reg, Interpolation(*link.pixel, reg, integer), reg, integer ? "u32" : "f32");
        w += "}\n";

        std::string parameters = attributes.empty() ? "" : "input: VsIn, ";
        parameters += "@builtin(vertex_index) vertex_id: u32, @builtin(instance_index) instance_id: u32";
        w += std::format("@vertex fn vs_main({}) -> VsOut {{\n", parameters);
        for (const SigElement& e : vs.inputs) {
            if (e.reg == 0xffffffffu) continue;
            if (e.systemValue == 6) {
                w += std::format("    vv{}.x = vertex_id;\n", e.reg);
                continue;
            }
            if (e.systemValue == 8) {
                w += std::format("    vv{}.x = instance_id;\n", e.reg);
                continue;
            }
            if (e.systemValue != 0 || e.reg >= MaxSlots || !link.attributes[e.reg]) continue;
            const char type = link.attributes[e.reg];
            w += type == 'u' ? std::format("    vv{0} = input.a{0};\n", e.reg) : std::format("    vv{0} = bitcast<vec4<u32>>(input.a{0});\n", e.reg);
        }
        w += "    vs_body();\n    var out: VsOut;\n";
        const auto position = std::find_if(vs.outputs.begin(), vs.outputs.end(), [](const SigElement& e) { return e.systemValue == 1; });
        if (position == vs.outputs.end()) {
            error = "the vertex shader writes no position";
            return {};
        }
        w += std::format("    out.position = bitcast<vec4<f32>>(vo{});\n", position->reg);
        if (link.pixel) {
            for (const SigElement& input : link.pixel->inputs) {
                if (input.systemValue != 0 || input.reg == 0xffffffffu) continue;
                const bool integer = varyings[input.reg];
                const auto source = std::find_if(vs.outputs.begin(), vs.outputs.end(), [&input](const SigElement& e) { return e.SameSemantic(input); });
                for (int k = 0; k < 4; ++k) {
                    if (!((input.mask >> k) & 1)) continue;
                    if (source == vs.outputs.end())
                        w += std::format("    out.v{}.{} = {};\n", input.reg, Xyzw[k], integer ? "0u" : "0.0");
                    else
                        w += integer ? std::format("    out.v{}.{} = vo{}.{};\n", input.reg, Xyzw[k], source->reg, Xyzw[k]) : std::format("    out.v{}.{} = bitcast<f32>(vo{}.{});\n", input.reg, Xyzw[k], source->reg, Xyzw[k]);
                }
            }
        }
        w += "    return out;\n}\n";
        return w;
    }
} // namespace D3D11Web::Dxbc
