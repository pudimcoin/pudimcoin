#ifndef PUDIMCOIN_ASSETS_ASSETDB_H
#define PUDIMCOIN_ASSETS_ASSETDB_H

#include <assets/protocol.h>
#include <dbwrapper.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <serialize.h>
#include <sync.h>
#include <uint256.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace assets {

struct OutPointAsset {
    uint8_t type{static_cast<uint8_t>(AssetType::NONE)};
    std::string id;

    bool IsNull() const { return type == static_cast<uint8_t>(AssetType::NONE); }

    SERIALIZE_METHODS(OutPointAsset, obj) { READWRITE(obj.type, obj.id); }
};

struct NicknameRecord {
    std::string nickname;
    COutPoint outpoint;
    CScript owner_script;
    int32_t registered_height{0};
    int32_t updated_height{0};
    bool active{false};

    SERIALIZE_METHODS(NicknameRecord, obj)
    {
        READWRITE(obj.nickname, obj.outpoint, obj.owner_script, obj.registered_height, obj.updated_height, obj.active);
    }
};

struct OutPointUndoEntry {
    COutPoint outpoint;
    bool had_prev{false};
    OutPointAsset prev;

    SERIALIZE_METHODS(OutPointUndoEntry, obj) { READWRITE(obj.outpoint, obj.had_prev, obj.prev); }
};

struct NicknameUndoEntry {
    std::string nickname;
    bool had_prev{false};
    NicknameRecord prev;

    SERIALIZE_METHODS(NicknameUndoEntry, obj) { READWRITE(obj.nickname, obj.had_prev, obj.prev); }
};

struct BlockAssetUndo {
    std::vector<OutPointUndoEntry> outpoints;
    std::vector<NicknameUndoEntry> nicknames;

    SERIALIZE_METHODS(BlockAssetUndo, obj) { READWRITE(obj.outpoints, obj.nicknames); }
};

class CAssetDB {
private:
    mutable RecursiveMutex cs_assets;
    mutable CDBWrapper db;

    bool ReadOutPointLocked(const COutPoint& outpoint, OutPointAsset& out) const;
    bool ReadNicknameLocked(const std::string& nickname, NicknameRecord& out) const;

public:
    explicit CAssetDB(size_t nCacheSize, bool fMemory = false, bool fWipe = false);

    bool IsAssetOutPoint(const COutPoint& outpoint) const;
    bool GetAssetByOutPoint(const COutPoint& outpoint, OutPointAsset& out) const;
    bool GetNickname(const std::string& nickname, NicknameRecord& out) const;
    bool NicknameExists(const std::string& nickname) const;
    std::vector<NicknameRecord> ListNicknames(size_t count = 100, size_t skip = 0) const;
    std::vector<NicknameRecord> ListNicknamesByOwner(const CScript& owner_script) const;

    bool CheckTransaction(const CTransaction& tx, std::string& strError) const;
    bool ConnectBlock(const CBlock& block, const uint256& blockHash, int nHeight, bool fJustCheck, std::string& strError);
    bool DisconnectBlock(const uint256& blockHash, std::string& strError);
};

extern std::unique_ptr<CAssetDB> g_assetdb;

} // namespace assets

#endif // PUDIMCOIN_ASSETS_ASSETDB_H
