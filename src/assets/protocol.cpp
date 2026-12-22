#include <assets/protocol.h>

#include <algorithm>
#include <cstring>

namespace assets {

std::string NormalizeHandle(const std::string& input)
{
    std::string s = input;
    if (!s.empty() && s[0] == '@') {
        s.erase(0, 1);
    }
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return s;
}

bool IsValidHandle(const std::string& normalized)
{
    if (normalized.size() < HANDLE_MIN_LEN || normalized.size() > HANDLE_MAX_LEN) {
        return false;
    }
    if (normalized.front() == '.' || normalized.back() == '.') {
        return false;
    }
    bool prev_dot = false;
    for (char c : normalized) {
        const bool ok = (c >= 'a' && c <= 'z') ||
                        (c >= '0' && c <= '9') ||
                        c == '_' || c == '-' || c == '.';
        if (!ok) {
            return false;
        }
        if (c == '.') {
            if (prev_dot) return false;
            prev_dot = true;
        } else {
            prev_dot = false;
        }
    }
    return true;
}

CScript BuildHandleOpReturn(AssetOpCode opcode, const std::string& normalized_handle)
{
    std::vector<unsigned char> data;
    data.reserve(7 + normalized_handle.size());
    data.insert(data.end(), ASSET_MAGIC, ASSET_MAGIC + 4);
    data.push_back(ASSET_PROTOCOL_VERSION);
    data.push_back(static_cast<uint8_t>(opcode));
    data.push_back(static_cast<uint8_t>(normalized_handle.size()));
    data.insert(data.end(), normalized_handle.begin(), normalized_handle.end());
    return CScript() << OP_RETURN << data;
}

ParseStatus ParseAssetOpReturn(const CScript& script, AssetPayload& out, std::string& err)
{
    if (script.empty() || script[0] != OP_RETURN) {
        return ParseStatus::NOT_ASSET;
    }

    CScript::const_iterator pc = script.begin() + 1;
    opcodetype op;
    std::vector<unsigned char> data;
    if (!script.GetOp(pc, op, data)) {
        return ParseStatus::NOT_ASSET;
    }
    if (data.size() < 4 || std::memcmp(data.data(), ASSET_MAGIC, 4) != 0) {
        return ParseStatus::NOT_ASSET;
    }
    if (pc != script.end()) {
        err = "unexpected trailing data in asset OP_RETURN";
        return ParseStatus::INVALID;
    }
    if (data.size() < 6) {
        err = "truncated asset payload";
        return ParseStatus::INVALID;
    }

    out.version = data[4];
    if (out.version != ASSET_PROTOCOL_VERSION) {
        err = "unsupported asset protocol version";
        return ParseStatus::INVALID;
    }

    out.opcode = static_cast<AssetOpCode>(data[5]);
    switch (out.opcode) {
        case AssetOpCode::HANDLE_REGISTER:
        case AssetOpCode::HANDLE_TRANSFER:
        case AssetOpCode::HANDLE_BURN:
        case AssetOpCode::HANDLE_ACCEPT:
        case AssetOpCode::HANDLE_REJECT:
        case AssetOpCode::HANDLE_CANCEL: {
            if (data.size() < 7) {
                err = "missing handle length";
                return ParseStatus::INVALID;
            }
            const size_t handle_len = data[6];
            if (data.size() != 7 + handle_len) {
                err = "handle length mismatch";
                return ParseStatus::INVALID;
            }
            out.handle.assign(reinterpret_cast<const char*>(data.data() + 7), handle_len);
            if (!IsValidHandle(out.handle)) {
                err = "invalid handle format";
                return ParseStatus::INVALID;
            }
            return ParseStatus::OK;
        }
        default:
            err = "unsupported asset opcode";
            return ParseStatus::INVALID;
    }
}

ParseStatus FindAssetOpReturn(const CTransaction& tx, int& out_index, AssetPayload& out, std::string& err)
{
    out_index = -1;
    for (size_t i = 0; i < tx.vout.size(); ++i) {
        AssetPayload candidate;
        std::string candidate_err;
        ParseStatus st = ParseAssetOpReturn(tx.vout[i].scriptPubKey, candidate, candidate_err);
        if (st == ParseStatus::NOT_ASSET) {
            continue;
        }
        if (st == ParseStatus::INVALID) {
            err = candidate_err;
            return ParseStatus::INVALID;
        }
        if (out_index != -1) {
            err = "multiple asset OP_RETURN outputs in single transaction";
            return ParseStatus::INVALID;
        }
        out_index = static_cast<int>(i);
        out = std::move(candidate);
    }
    return out_index == -1 ? ParseStatus::NOT_ASSET : ParseStatus::OK;
}

} // namespace assets
