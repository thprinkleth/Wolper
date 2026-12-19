// D3DCompile for the browser build: shaders compiled ahead of time by the real compiler on the Windows build host
// (HlslBake.ps1), embedded at /d3d11/hlsl.pack, found by their source, macros, entry, target and flags. A request whose
// macros include OUTPUTS and ASSIGNS (a vertex shader generated for a pixel shader's inputs, as `float4 aN : SEMANTIC;`
// and `output.aN = expression;`) is served from its template compiled once with every expression the generator gives, as
// outputs of their own: the shader handed back is that one with its output signature renamed to what was asked.

#include "src/Web/D3D11/D3D11Web.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "d3dcompiler.h"
#include "ext/json.hpp"
#include "src/Web/D3D11/Objects.h"

namespace D3D11Web {
    namespace {
        constexpr const char* PackPath = "/d3d11/hlsl.pack";
        constexpr const char* ExpressionSemantic = "WOLPEREXPR";

        using Defines = std::vector<std::pair<std::string, std::string>>;

        struct Request {
            std::string source;
            Defines defines;
            std::string entry;
            std::string target;
            std::uint32_t flags = 0;
        };

        struct Template {
            Request request;
            std::vector<std::string> expressions;
        };

        struct Recording {
            std::mutex lock;
            bool on = false;
            std::map<std::uint64_t, Request> plain;
            std::map<std::uint64_t, Template> templates;
        };

        Recording& Recorded() {
            static auto* recording = new Recording;
            return *recording;
        }

        struct PackEntry {
            std::vector<std::uint8_t> code;
            std::vector<std::string> expressions;
        };

        const std::unordered_map<std::uint64_t, PackEntry>& Pack() {
            static const auto* pack = [] {
                auto* entries = new std::unordered_map<std::uint64_t, PackEntry>;
                std::ifstream file(PackPath, std::ios::binary);
                const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
                std::size_t at = 0;
                const auto take = [&bytes, &at](void* out, std::size_t size) {
                    if (at + size > bytes.size()) return false;
                    std::memcpy(out, bytes.data() + at, size);
                    at += size;
                    return true;
                };
                char magic[4]{};
                std::uint32_t count = 0;
                if (!take(magic, 4) || std::memcmp(magic, "WD3P", 4) != 0 || !take(&count, 4)) {
                    Log("no compiled shaders at /d3d11/hlsl.pack");
                    return entries;
                }
                for (std::uint32_t k = 0; k < count; ++k) {
                    std::uint64_t key = 0;
                    std::uint32_t size = 0, expressions = 0;
                    PackEntry entry;
                    if (!take(&key, 8) || !take(&size, 4)) break;
                    entry.code.resize(size);
                    if (!take(entry.code.data(), size) || !take(&expressions, 4)) break;
                    for (std::uint32_t e = 0; e < expressions; ++e) {
                        std::uint32_t length = 0;
                        if (!take(&length, 4)) break;
                        std::string text(length, '\0');
                        if (!take(text.data(), length)) break;
                        entry.expressions.push_back(std::move(text));
                    }
                    entries->emplace(key, std::move(entry));
                }
                return entries;
            }();
            return *pack;
        }

        std::uint64_t KeyOf(const Request& request) {
            std::uint64_t hash = 0xcbf29ce484222325ull;
            const auto add = [&hash](std::string_view text) {
                for (const char c : text)
                    hash = (hash ^ static_cast<std::uint8_t>(c)) * 0x100000001b3ull;
                hash = (hash ^ 0xffu) * 0x100000001b3ull;
            };
            add(request.source);
            for (const auto& [name, definition] : request.defines) {
                add(name);
                add(definition);
            }
            add(request.entry);
            add(request.target);
            add(std::to_string(request.flags));
            return hash;
        }

        std::string Trim(std::string_view text) {
            const auto first = text.find_first_not_of(" \t\r\n");
            if (first == std::string_view::npos) return {};
            const auto last = text.find_last_not_of(" \t\r\n");
            return std::string(text.substr(first, last - first + 1));
        }

        std::vector<std::string> Statements(const std::string& text) {
            std::vector<std::string> out;
            std::size_t start = 0;
            while (start < text.size()) {
                const std::size_t end = text.find(';', start);
                std::string statement = Trim(std::string_view(text).substr(start, end == std::string::npos ? std::string::npos : end - start));
                if (!statement.empty()) out.push_back(std::move(statement));
                if (end == std::string::npos) break;
                start = end + 1;
            }
            return out;
        }

        // `output.aN = expression` by output name.
        std::map<std::string, std::string> Assigned(const std::string& assigns) {
            std::map<std::string, std::string> out;
            for (const std::string& statement : Statements(assigns)) {
                const std::size_t equals = statement.find('=');
                if (statement.rfind("output.", 0) != 0 || equals == std::string::npos) continue;
                out[Trim(std::string_view(statement).substr(7, equals - 7))] = Trim(std::string_view(statement).substr(equals + 1));
            }
            return out;
        }

        struct Output {
            std::string name;
            std::string semantic;
            std::uint32_t index = 0;
        };

        // `float4 aN : SEMANTIC#` in order.
        std::vector<Output> Outputs(const std::string& outputs) {
            std::vector<Output> out;
            for (const std::string& statement : Statements(outputs)) {
                const std::size_t colon = statement.find(':');
                if (colon == std::string::npos) continue;
                const std::string declared = Trim(std::string_view(statement).substr(0, colon));
                const std::string semantic = Trim(std::string_view(statement).substr(colon + 1));
                Output output;
                output.name = Trim(std::string_view(declared).substr(declared.find_last_of(" \t") + 1));
                std::size_t digits = semantic.size();
                while (digits > 0 && semantic[digits - 1] >= '0' && semantic[digits - 1] <= '9')
                    --digits;
                output.semantic = semantic.substr(0, digits);
                output.index = digits < semantic.size() ? static_cast<std::uint32_t>(std::stoul(semantic.substr(digits))) : 0;
                out.push_back(std::move(output));
            }
            return out;
        }

        std::uint32_t U32(const std::vector<std::uint8_t>& bytes, std::size_t at) {
            std::uint32_t value = 0;
            if (at + 4 <= bytes.size()) std::memcpy(&value, bytes.data() + at, 4);
            return value;
        }

        void PutU32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
            const auto* raw = reinterpret_cast<const std::uint8_t*>(&value);
            bytes.insert(bytes.end(), raw, raw + 4);
        }

        struct SignatureElement {
            std::string name;
            std::uint32_t index = 0;
            std::uint32_t systemValue = 0;
            std::uint32_t componentType = 3;
            std::uint32_t reg = 0;
            std::uint8_t mask = 0xf;
        };

        std::vector<std::uint8_t> SignatureChunk(const std::vector<SignatureElement>& elements) {
            std::vector<std::uint8_t> chunk;
            PutU32(chunk, static_cast<std::uint32_t>(elements.size()));
            PutU32(chunk, 8);
            std::string names;
            const std::size_t namesAt = 8 + 24 * elements.size();
            for (const SignatureElement& e : elements) {
                PutU32(chunk, static_cast<std::uint32_t>(namesAt + names.size()));
                names += e.name;
                names += '\0';
                PutU32(chunk, e.index);
                PutU32(chunk, e.systemValue);
                PutU32(chunk, e.componentType);
                PutU32(chunk, e.reg);
                chunk.push_back(e.mask);
                chunk.push_back(0);
                chunk.push_back(0);
                chunk.push_back(0);
            }
            chunk.insert(chunk.end(), names.begin(), names.end());
            while (chunk.size() % 4)
                chunk.push_back(0);
            return chunk;
        }

        // The container with its output signature replaced.
        std::vector<std::uint8_t> WithOutputs(const std::vector<std::uint8_t>& blob, const std::vector<std::uint8_t>& outputs) {
            const std::uint32_t count = U32(blob, 28);
            std::vector<std::vector<std::uint8_t>> chunks;
            for (std::uint32_t k = 0; k < count; ++k) {
                const std::uint32_t at = U32(blob, 32 + 4 * k);
                const std::uint32_t size = U32(blob, at + 4);
                std::vector<std::uint8_t> chunk(blob.begin() + at, blob.begin() + at + 8 + size);
                if (std::memcmp(chunk.data(), "OSGN", 4) == 0) {
                    chunk.resize(8);
                    const std::uint32_t newSize = static_cast<std::uint32_t>(outputs.size());
                    std::memcpy(chunk.data() + 4, &newSize, 4);
                    chunk.insert(chunk.end(), outputs.begin(), outputs.end());
                }
                chunks.push_back(std::move(chunk));
            }
            std::vector<std::uint8_t> out(blob.begin(), blob.begin() + 32);
            std::uint32_t at = 32 + 4 * count;
            for (const auto& chunk : chunks) {
                PutU32(out, at);
                at += static_cast<std::uint32_t>(chunk.size());
            }
            for (const auto& chunk : chunks)
                out.insert(out.end(), chunk.begin(), chunk.end());
            const std::uint32_t total = static_cast<std::uint32_t>(out.size());
            std::memcpy(out.data() + 24, &total, 4);
            return out;
        }

        std::optional<std::vector<std::uint8_t>> FromTemplate(const PackEntry& entry, const std::string& outputs, const std::string& assigns, std::string& missing) {
            std::string error;
            const auto superset = Dxbc::Shader::Parse(entry.code, error);
            if (!superset) {
                missing = error;
                return std::nullopt;
            }
            const auto assigned = Assigned(assigns);
            std::vector<SignatureElement> elements;
            for (const Output& output : Outputs(outputs)) {
                const auto expression = assigned.find(output.name);
                if (expression == assigned.end()) {
                    missing = "no expression for " + output.name;
                    return std::nullopt;
                }
                const auto found = std::find(entry.expressions.begin(), entry.expressions.end(), expression->second);
                if (found == entry.expressions.end()) {
                    missing = "the expression `" + expression->second + "`";
                    return std::nullopt;
                }
                const auto index = static_cast<std::uint32_t>(found - entry.expressions.begin());
                const auto source = std::find_if(superset->outputs.begin(), superset->outputs.end(), [index](const Dxbc::SigElement& e) { return e.name == ExpressionSemantic && e.index == index; });
                if (source == superset->outputs.end()) {
                    missing = "the template's output for `" + expression->second + "`";
                    return std::nullopt;
                }
                elements.push_back({output.semantic, output.index, 0, 3, source->reg, source->mask});
            }
            for (const Dxbc::SigElement& e : superset->outputs)
                if (e.systemValue != 0) elements.push_back({e.name, e.index, e.systemValue, e.componentType, e.reg, e.mask});
            return WithOutputs(entry.code, SignatureChunk(elements));
        }

        HRESULT Hand(std::vector<std::uint8_t> bytes, ID3DBlob** code) {
            if (!code) return S_OK;
            *code = new Blob(std::move(bytes));
            return S_OK;
        }
    } // namespace

    void Log(const std::string& text) {
        std::fprintf(stderr, "[d3d11] %s\n", text.c_str());
    }

    void RecordShaderRequests() {
        Recorded().on = true;
    }

    bool WriteShaderRequests(const std::string& path) {
        Recording& recording = Recorded();
        std::scoped_lock hold(recording.lock);
        nlohmann::json out = nlohmann::json::array();
        const auto write = [&out](std::uint64_t key, const Request& request, const std::vector<std::string>* expressions) {
            nlohmann::json defines = nlohmann::json::array();
            for (const auto& [name, definition] : request.defines)
                defines.push_back({name, definition});
            if (expressions) {
                std::string outputs, assigns;
                for (std::size_t k = 0; k < expressions->size(); ++k) {
                    outputs += "float4 a" + std::to_string(k) + " : " + ExpressionSemantic + std::to_string(k) + "; ";
                    assigns += "output.a" + std::to_string(k) + " = " + (*expressions)[k] + "; ";
                }
                defines.push_back({"OUTPUTS", outputs});
                defines.push_back({"ASSIGNS", assigns});
            }
            char hex[17];
            std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(key));
            out.push_back({{"key", hex}, {"source", request.source}, {"defines", defines}, {"entry", request.entry}, {"target", request.target}, {"flags", request.flags}, {"expressions", expressions ? *expressions : std::vector<std::string>{}}});
        };
        for (const auto& [key, request] : recording.plain)
            write(key, request, nullptr);
        for (const auto& [key, made] : recording.templates)
            write(key, made.request, &made.expressions);
        std::ofstream file(path, std::ios::binary);
        file << out.dump(1);
        return static_cast<bool>(file);
    }
} // namespace D3D11Web

HRESULT D3DCreateBlob(SIZE_T size, ID3DBlob** blob) {
    if (!blob) return E_INVALIDARG;
    *blob = new D3D11Web::Blob(std::vector<std::uint8_t>(size));
    return S_OK;
}

HRESULT D3DCompile(LPCVOID source, SIZE_T sourceSize, LPCSTR, const D3D_SHADER_MACRO* defines, ID3DInclude*, LPCSTR entryPoint, LPCSTR target, UINT flags1, UINT, ID3DBlob** code, ID3DBlob** errors) {
    using namespace D3D11Web;
    if (errors) *errors = nullptr;
    Request request;
    request.source.assign(static_cast<const char*>(source), sourceSize);
    request.entry = entryPoint ? entryPoint : "";
    request.target = target ? target : "";
    request.flags = flags1;
    std::string outputs, assigns;
    bool generated = false;
    for (const D3D_SHADER_MACRO* define = defines; define && define->Name; ++define) {
        const std::string name = define->Name, definition = define->Definition ? define->Definition : "";
        if (name == "OUTPUTS") {
            outputs = definition;
            generated = true;
        } else if (name == "ASSIGNS") {
            assigns = definition;
            generated = true;
        } else {
            request.defines.emplace_back(name, definition);
        }
    }
    const std::uint64_t key = KeyOf(request);

    Recording& recording = Recorded();
    if (recording.on) {
        std::scoped_lock hold(recording.lock);
        if (generated) {
            Template& made = recording.templates[key];
            made.request = request;
            for (const auto& [name, expression] : Assigned(assigns))
                if (std::find(made.expressions.begin(), made.expressions.end(), expression) == made.expressions.end()) made.expressions.push_back(expression);
        } else {
            recording.plain[key] = request;
        }
        return Hand({'D', 'X', 'B', 'C'}, code);
    }

    const auto& pack = Pack();
    const auto found = pack.find(key);
    if (found == pack.end()) {
        Log("a shader that wasn't compiled ahead: " + request.entry + " " + request.target);
        return E_FAIL;
    }
    if (!generated) return Hand(found->second.code, code);
    std::string missing;
    auto made = FromTemplate(found->second, outputs, assigns, missing);
    if (!made) {
        Log("a generated vertex shader its template can't give: " + missing);
        return E_FAIL;
    }
    return Hand(std::move(*made), code);
}
