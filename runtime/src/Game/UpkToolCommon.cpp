#include "UpkTool.h"

// What both readers share: the in-process one (UpkTool.cpp) and the browser's (UpkToolWeb.cpp).
namespace UpkTool {
    std::string Utf8(const std::filesystem::path& path) {
        const auto text = path.u8string();
        return {reinterpret_cast<const char*>(text.data()), text.size()};
    }

    Reply UnparsedReply::Parse() && {
        Reply reply{std::move(error), nullptr, std::move(payloads)};
        if (!result.empty()) reply.result = nlohmann::json::parse(result, nullptr, false);
        return reply;
    }

    Reply Session::Call(const char* method, const nlohmann::json& params) {
        return CallUnparsed(method, params).Parse();
    }

    UnparsedReply Session::CallUnparsed(const char* method, const nlohmann::json& params) {
        if (!opened_) {
            opened_ = true;
            Open();
        }
        return Send(method, params);
    }
} // namespace UpkTool
