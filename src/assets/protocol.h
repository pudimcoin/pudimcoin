#ifndef PUDIMCOIN_ASSETS_PROTOCOL_H
#define PUDIMCOIN_ASSETS_PROTOCOL_H

#include <amount.h>
#include <primitives/transaction.h>
#include <script/script.h>

#include <cstdint>
#include <string>
#include <vector>

namespace assets {

static constexpr uint8_t ASSET_MAGIC[4] = {'P', 'D', 'M', '\0'};
static constexpr uint8_t ASSET_PROTOCOL_VERSION = 0x01;
static constexpr CAmount ASSET_UTXO_VALUE = 10000;
static constexpr CAmount HANDLE_BURN_FEE = 50 * COIN;

static constexpr size_t HANDLE_MIN_LEN = 3;
static constexpr size_t HANDLE_MAX_LEN = 30;

enum class AssetOpCode : uint8_t {
    NONE = 0x00,
    HANDLE_REGISTER = 0x01,
    HANDLE_TRANSFER = 0x02,
    HANDLE_BURN = 0x03,
    HANDLE_ACCEPT = 0x04,
    HANDLE_REJECT = 0x05,
    HANDLE_CANCEL = 0x06,
    COLLECTION_CREATE = 0x10,
    NFT_MINT = 0x11,
    NFT_TRANSFER = 0x12,
    NFT_BURN = 0x13,
    MARKET_LIST = 0x20,
    MARKET_CANCEL = 0x21,
    ASSET_TRADE = 0x22,
};

enum class AssetType : uint8_t {
    NONE = 0,
    HANDLE = 1,
    NFT = 2,
    HANDLE_OFFER = 3,
};

enum class ParseStatus {
    NOT_ASSET,
    OK,
    INVALID,
};

struct AssetPayload {
    uint8_t version{0};
    AssetOpCode opcode{AssetOpCode::NONE};
    std::string handle;
};

std::string NormalizeHandle(const std::string& input);
bool IsValidHandle(const std::string& normalized);

CScript BuildHandleOpReturn(AssetOpCode opcode, const std::string& normalized_handle);
ParseStatus ParseAssetOpReturn(const CScript& script, AssetPayload& out, std::string& err);
ParseStatus FindAssetOpReturn(const CTransaction& tx, int& out_index, AssetPayload& out, std::string& err);

} // namespace assets

#endif // PUDIMCOIN_ASSETS_PROTOCOL_H
