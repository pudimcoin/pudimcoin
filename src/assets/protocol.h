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
static constexpr CAmount NICKNAME_BURN_FEE = 50 * COIN;

static constexpr size_t NICKNAME_MIN_LEN = 3;
static constexpr size_t NICKNAME_MAX_LEN = 30;

enum class AssetOpCode : uint8_t {
    NONE = 0x00,
    NICK_REGISTER = 0x01,
    NICK_TRANSFER = 0x02,
    NICK_BURN = 0x03,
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
    NICKNAME = 1,
    NFT = 2,
};

enum class ParseStatus {
    NOT_ASSET,
    OK,
    INVALID,
};

struct AssetPayload {
    uint8_t version{0};
    AssetOpCode opcode{AssetOpCode::NONE};
    std::string nickname;
};

std::string NormalizeNickname(const std::string& input);
bool IsValidNickname(const std::string& normalized);

CScript BuildNicknameOpReturn(AssetOpCode opcode, const std::string& normalized_nick);
ParseStatus ParseAssetOpReturn(const CScript& script, AssetPayload& out, std::string& err);
ParseStatus FindAssetOpReturn(const CTransaction& tx, int& out_index, AssetPayload& out, std::string& err);

} // namespace assets

#endif // PUDIMCOIN_ASSETS_PROTOCOL_H
