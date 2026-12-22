#ifndef PUDIMCOIN_ASSETS_PROTOCOL_H
#define PUDIMCOIN_ASSETS_PROTOCOL_H

#include <amount.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <uint256.h>

#include <cstdint>
#include <string>
#include <vector>

namespace assets {

static constexpr uint8_t ASSET_MAGIC[4] = {'P', 'D', 'M', '\0'};
static constexpr uint8_t ASSET_PROTOCOL_VERSION = 0x01;
static constexpr CAmount ASSET_UTXO_VALUE = 10000;
static constexpr CAmount HANDLE_BURN_FEE = 50 * COIN;
static constexpr CAmount COLLECTION_BURN_FEE = 25 * COIN;
static constexpr CAmount NFT_MINT_BURN_FEE = 10 * COIN;

static constexpr size_t HANDLE_MIN_LEN = 3;
static constexpr size_t HANDLE_MAX_LEN = 30;
static constexpr size_t ASSET_NAME_MIN_LEN = 1;
static constexpr size_t ASSET_NAME_MAX_LEN = 64;
static constexpr size_t ASSET_DESC_MAX_LEN = 160;
static constexpr size_t ASSET_URI_MAX_LEN = 180;
static constexpr size_t MARKET_MAX_ALLOWED_BUYERS = 5;
static constexpr size_t TRADE_MAX_NFTS = 10;
static constexpr size_t PROFILE_BIO_MAX_LEN = 250;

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
    NFT_UPDATE_URI = 0x14,
    MARKET_LIST = 0x20,
    MARKET_CANCEL = 0x21,
    ASSET_TRADE = 0x22,
    MARKET_BUY = 0x23,
    PROFILE_SET_BIO = 0x30,
};

enum class AssetType : uint8_t {
    NONE = 0,
    HANDLE = 1,
    NFT = 2,
    HANDLE_OFFER = 3,
    COLLECTION = 4,
    MARKET_LISTING = 5,
    MARKET_BUY_TICKET = 6,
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
    uint256 collection_id;
    uint256 nft_id;
    bool has_collection{false};
    std::string name;
    std::string description;
    std::string uri;
    uint256 content_hash;
    uint32_t max_supply{0};
    CAmount price{0};
    std::vector<CScript> allowed_buyers;
    std::vector<uint256> trade_nft_ids;
};

std::string NormalizeHandle(const std::string& input);
bool IsValidHandle(const std::string& normalized);
bool IsValidAssetName(const std::string& name);
bool IsValidAssetText(const std::string& text, size_t max_len);

CScript GetMarketBuyTicketRedeemScript();
CScript GetMarketBuyTicketScriptPubKey();
CScript GetMarketBuyTicketScriptSig();

CScript BuildHandleOpReturn(AssetOpCode opcode, const std::string& normalized_handle);
CScript BuildCollectionCreateOpReturn(const std::string& name, const std::string& description, uint32_t max_supply);
CScript BuildNftMintOpReturn(bool has_collection,
                             const uint256& collection_id,
                             const std::string& name,
                             const std::string& description,
                             const std::string& uri,
                             const uint256& content_hash);
CScript BuildNftTransferOpReturn(const uint256& nft_id);
CScript BuildNftBurnOpReturn(const uint256& nft_id);
CScript BuildNftUpdateUriOpReturn(const uint256& nft_id, const std::string& new_uri);
CScript BuildMarketListOpReturn(const uint256& nft_id, CAmount price, const std::vector<CScript>& allowed_buyers);
CScript BuildMarketCancelOpReturn(const uint256& nft_id);
CScript BuildMarketBuyOpReturn(const uint256& nft_id);
CScript BuildAssetTradeOpReturn(const std::vector<uint256>& nft_ids);
CScript BuildProfileSetBioOpReturn(const std::string& bio);
ParseStatus ParseAssetOpReturn(const CScript& script, AssetPayload& out, std::string& err);
ParseStatus FindAssetOpReturn(const CTransaction& tx, int& out_index, AssetPayload& out, std::string& err);

} // namespace assets

#endif // PUDIMCOIN_ASSETS_PROTOCOL_H
