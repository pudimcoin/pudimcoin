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

namespace {

void AppendUint32LE(std::vector<unsigned char>& out, uint32_t v)
{
    out.push_back(static_cast<unsigned char>(v & 0xFF));
    out.push_back(static_cast<unsigned char>((v >> 8) & 0xFF));
    out.push_back(static_cast<unsigned char>((v >> 16) & 0xFF));
    out.push_back(static_cast<unsigned char>((v >> 24) & 0xFF));
}

bool ReadUint32LE(const std::vector<unsigned char>& data, size_t& pos, uint32_t& out)
{
    if (pos + 4 > data.size()) return false;
    out = static_cast<uint32_t>(data[pos]) |
          (static_cast<uint32_t>(data[pos + 1]) << 8) |
          (static_cast<uint32_t>(data[pos + 2]) << 16) |
          (static_cast<uint32_t>(data[pos + 3]) << 24);
    pos += 4;
    return true;
}

void AppendString8(std::vector<unsigned char>& out, const std::string& s)
{
    out.push_back(static_cast<unsigned char>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

bool ReadString8(const std::vector<unsigned char>& data, size_t& pos, std::string& out)
{
    if (pos + 1 > data.size()) return false;
    const size_t len = data[pos++];
    if (pos + len > data.size()) return false;
    out.assign(reinterpret_cast<const char*>(data.data() + pos), len);
    pos += len;
    return true;
}

void AppendUint256(std::vector<unsigned char>& out, const uint256& v)
{
    out.insert(out.end(), v.begin(), v.end());
}

bool ReadUint256(const std::vector<unsigned char>& data, size_t& pos, uint256& out)
{
    if (pos + 32 > data.size()) return false;
    std::memcpy(out.begin(), data.data() + pos, 32);
    pos += 32;
    return true;
}

} // namespace

bool IsValidAssetName(const std::string& name)
{
    if (name.size() < ASSET_NAME_MIN_LEN || name.size() > ASSET_NAME_MAX_LEN) {
        return false;
    }
    bool has_non_space = false;
    for (unsigned char c : name) {
        if (c == 0x00 || (c < 0x20 && c != '\t')) {
            return false;
        }
        if (c != ' ' && c != '\t') {
            has_non_space = true;
        }
    }
    return has_non_space;
}

bool IsValidAssetText(const std::string& text, size_t max_len)
{
    if (text.size() > max_len) {
        return false;
    }
    for (unsigned char c : text) {
        if (c == 0x00) {
            return false;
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
    AppendString8(data, normalized_handle);
    return CScript() << OP_RETURN << data;
}

CScript BuildCollectionCreateOpReturn(const std::string& name, const std::string& description, uint32_t max_supply)
{
    std::vector<unsigned char> data;
    data.reserve(12 + name.size() + description.size());
    data.insert(data.end(), ASSET_MAGIC, ASSET_MAGIC + 4);
    data.push_back(ASSET_PROTOCOL_VERSION);
    data.push_back(static_cast<uint8_t>(AssetOpCode::COLLECTION_CREATE));
    AppendString8(data, name);
    AppendString8(data, description);
    AppendUint32LE(data, max_supply);
    return CScript() << OP_RETURN << data;
}

CScript BuildNftMintOpReturn(bool has_collection,
                             const uint256& collection_id,
                             const std::string& name,
                             const std::string& description,
                             const std::string& uri,
                             const uint256& content_hash)
{
    std::vector<unsigned char> data;
    data.reserve(74 + name.size() + description.size() + uri.size());
    data.insert(data.end(), ASSET_MAGIC, ASSET_MAGIC + 4);
    data.push_back(ASSET_PROTOCOL_VERSION);
    data.push_back(static_cast<uint8_t>(AssetOpCode::NFT_MINT));
    data.push_back(has_collection ? 1 : 0);
    if (has_collection) {
        AppendUint256(data, collection_id);
    }
    AppendString8(data, name);
    AppendString8(data, description);
    AppendString8(data, uri);
    AppendUint256(data, content_hash);
    return CScript() << OP_RETURN << data;
}

CScript BuildNftTransferOpReturn(const uint256& nft_id)
{
    std::vector<unsigned char> data;
    data.reserve(38);
    data.insert(data.end(), ASSET_MAGIC, ASSET_MAGIC + 4);
    data.push_back(ASSET_PROTOCOL_VERSION);
    data.push_back(static_cast<uint8_t>(AssetOpCode::NFT_TRANSFER));
    AppendUint256(data, nft_id);
    return CScript() << OP_RETURN << data;
}

CScript BuildNftBurnOpReturn(const uint256& nft_id)
{
    std::vector<unsigned char> data;
    data.reserve(38);
    data.insert(data.end(), ASSET_MAGIC, ASSET_MAGIC + 4);
    data.push_back(ASSET_PROTOCOL_VERSION);
    data.push_back(static_cast<uint8_t>(AssetOpCode::NFT_BURN));
    AppendUint256(data, nft_id);
    return CScript() << OP_RETURN << data;
}

CScript BuildNftUpdateUriOpReturn(const uint256& nft_id, const std::string& new_uri)
{
    std::vector<unsigned char> data;
    data.reserve(39 + new_uri.size());
    data.insert(data.end(), ASSET_MAGIC, ASSET_MAGIC + 4);
    data.push_back(ASSET_PROTOCOL_VERSION);
    data.push_back(static_cast<uint8_t>(AssetOpCode::NFT_UPDATE_URI));
    AppendUint256(data, nft_id);
    AppendString8(data, new_uri);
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

    out = AssetPayload{};
    out.version = data[4];
    if (out.version != ASSET_PROTOCOL_VERSION) {
        err = "unsupported asset protocol version";
        return ParseStatus::INVALID;
    }

    out.opcode = static_cast<AssetOpCode>(data[5]);
    size_t pos = 6;
    switch (out.opcode) {
        case AssetOpCode::HANDLE_REGISTER:
        case AssetOpCode::HANDLE_TRANSFER:
        case AssetOpCode::HANDLE_BURN:
        case AssetOpCode::HANDLE_ACCEPT:
        case AssetOpCode::HANDLE_REJECT:
        case AssetOpCode::HANDLE_CANCEL: {
            if (!ReadString8(data, pos, out.handle) || pos != data.size()) {
                err = "handle length mismatch";
                return ParseStatus::INVALID;
            }
            if (!IsValidHandle(out.handle)) {
                err = "invalid handle format";
                return ParseStatus::INVALID;
            }
            return ParseStatus::OK;
        }
        case AssetOpCode::COLLECTION_CREATE: {
            if (!ReadString8(data, pos, out.name) ||
                !ReadString8(data, pos, out.description) ||
                !ReadUint32LE(data, pos, out.max_supply) ||
                pos != data.size()) {
                err = "malformed collection payload";
                return ParseStatus::INVALID;
            }
            if (!IsValidAssetName(out.name)) {
                err = "invalid collection name";
                return ParseStatus::INVALID;
            }
            if (!IsValidAssetText(out.description, ASSET_DESC_MAX_LEN)) {
                err = "invalid collection description";
                return ParseStatus::INVALID;
            }
            return ParseStatus::OK;
        }
        case AssetOpCode::NFT_MINT: {
            if (pos + 1 > data.size()) {
                err = "truncated nft mint payload";
                return ParseStatus::INVALID;
            }
            const uint8_t flag = data[pos++];
            if (flag != 0 && flag != 1) {
                err = "invalid collection flag in nft mint";
                return ParseStatus::INVALID;
            }
            out.has_collection = (flag == 1);
            if (out.has_collection) {
                if (!ReadUint256(data, pos, out.collection_id) || out.collection_id.IsNull()) {
                    err = "invalid collection_id in nft mint";
                    return ParseStatus::INVALID;
                }
            }
            if (!ReadString8(data, pos, out.name) ||
                !ReadString8(data, pos, out.description) ||
                !ReadString8(data, pos, out.uri) ||
                !ReadUint256(data, pos, out.content_hash) ||
                pos != data.size()) {
                err = "malformed nft mint payload";
                return ParseStatus::INVALID;
            }
            if (!IsValidAssetName(out.name)) {
                err = "invalid nft name";
                return ParseStatus::INVALID;
            }
            if (!IsValidAssetText(out.description, ASSET_DESC_MAX_LEN)) {
                err = "invalid nft description";
                return ParseStatus::INVALID;
            }
            if (out.uri.empty() || !IsValidAssetText(out.uri, ASSET_URI_MAX_LEN)) {
                err = "invalid or empty nft uri";
                return ParseStatus::INVALID;
            }
            if (out.content_hash.IsNull()) {
                err = "missing required content_hash";
                return ParseStatus::INVALID;
            }
            return ParseStatus::OK;
        }
        case AssetOpCode::NFT_TRANSFER:
        case AssetOpCode::NFT_BURN: {
            if (!ReadUint256(data, pos, out.nft_id) || out.nft_id.IsNull() || pos != data.size()) {
                err = "invalid nft_id payload";
                return ParseStatus::INVALID;
            }
            return ParseStatus::OK;
        }
        case AssetOpCode::NFT_UPDATE_URI: {
            if (!ReadUint256(data, pos, out.nft_id) || out.nft_id.IsNull() ||
                !ReadString8(data, pos, out.uri) || pos != data.size()) {
                err = "malformed nft update_uri payload";
                return ParseStatus::INVALID;
            }
            if (out.uri.empty() || !IsValidAssetText(out.uri, ASSET_URI_MAX_LEN)) {
                err = "invalid or empty nft uri";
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
