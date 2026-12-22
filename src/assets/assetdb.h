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

#include <functional>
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

struct HandleRecord {
    std::string handle;
    COutPoint outpoint;
    CScript owner_script;
    int32_t registered_height{0};
    int32_t updated_height{0};
    bool active{false};
    bool has_offer{false};
    COutPoint offer_outpoint;
    CScript pending_target;

    SERIALIZE_METHODS(HandleRecord, obj)
    {
        READWRITE(obj.handle, obj.outpoint, obj.owner_script, obj.registered_height, obj.updated_height, obj.active,
                  obj.has_offer, obj.offer_outpoint, obj.pending_target);
    }
};

struct CollectionRecord {
    uint256 collection_id;
    COutPoint outpoint;
    CScript creator_script;
    std::string name;
    std::string description;
    uint32_t max_supply{0};
    uint32_t minted_count{0};
    int32_t created_height{0};
    bool active{false};

    SERIALIZE_METHODS(CollectionRecord, obj)
    {
        READWRITE(obj.collection_id, obj.outpoint, obj.creator_script, obj.name, obj.description,
                  obj.max_supply, obj.minted_count, obj.created_height, obj.active);
    }
};

struct NftRecord {
    uint256 nft_id;
    uint256 collection_id;
    COutPoint outpoint;
    CScript owner_script;
    CScript creator_script;
    std::string name;
    std::string description;
    std::string uri;
    uint256 content_hash;
    int32_t minted_height{0};
    int32_t updated_height{0};
    bool active{false};

    SERIALIZE_METHODS(NftRecord, obj)
    {
        READWRITE(obj.nft_id, obj.collection_id, obj.outpoint, obj.owner_script, obj.creator_script,
                  obj.name, obj.description, obj.uri, obj.content_hash, obj.minted_height, obj.updated_height, obj.active);
    }
};

struct ListingRecord {
    uint256 nft_id;
    COutPoint seller_outpoint;
    COutPoint buy_ticket_outpoint;
    CScript seller_script;
    CAmount price{0};
    std::vector<CScript> allowed_buyers;
    int32_t listed_height{0};
    bool active{false};

    SERIALIZE_METHODS(ListingRecord, obj)
    {
        READWRITE(obj.nft_id, obj.seller_outpoint, obj.buy_ticket_outpoint, obj.seller_script,
                  obj.price, obj.allowed_buyers, obj.listed_height, obj.active);
    }
};

struct ProfileRecord {
    CScript owner_script;
    std::string bio;
    int32_t updated_height{0};

    SERIALIZE_METHODS(ProfileRecord, obj)
    {
        READWRITE(obj.owner_script, obj.bio, obj.updated_height);
    }
};

struct OutPointUndoEntry {
    COutPoint outpoint;
    bool had_prev{false};
    OutPointAsset prev;

    SERIALIZE_METHODS(OutPointUndoEntry, obj) { READWRITE(obj.outpoint, obj.had_prev, obj.prev); }
};

struct HandleUndoEntry {
    std::string handle;
    bool had_prev{false};
    HandleRecord prev;

    SERIALIZE_METHODS(HandleUndoEntry, obj) { READWRITE(obj.handle, obj.had_prev, obj.prev); }
};

struct OwnerUndoEntry {
    CScript owner_script;
    bool had_prev{false};
    std::string prev;

    SERIALIZE_METHODS(OwnerUndoEntry, obj) { READWRITE(obj.owner_script, obj.had_prev, obj.prev); }
};

struct CollectionUndoEntry {
    uint256 collection_id;
    bool had_prev{false};
    CollectionRecord prev;

    SERIALIZE_METHODS(CollectionUndoEntry, obj) { READWRITE(obj.collection_id, obj.had_prev, obj.prev); }
};

struct NftUndoEntry {
    uint256 nft_id;
    bool had_prev{false};
    NftRecord prev;

    SERIALIZE_METHODS(NftUndoEntry, obj) { READWRITE(obj.nft_id, obj.had_prev, obj.prev); }
};

struct ListingUndoEntry {
    uint256 nft_id;
    bool had_prev{false};
    ListingRecord prev;

    SERIALIZE_METHODS(ListingUndoEntry, obj) { READWRITE(obj.nft_id, obj.had_prev, obj.prev); }
};

struct ProfileUndoEntry {
    CScript owner_script;
    bool had_prev{false};
    ProfileRecord prev;

    SERIALIZE_METHODS(ProfileUndoEntry, obj) { READWRITE(obj.owner_script, obj.had_prev, obj.prev); }
};

struct BlockAssetUndo {
    std::vector<OutPointUndoEntry> outpoints;
    std::vector<HandleUndoEntry> handles;
    std::vector<OwnerUndoEntry> owners;
    std::vector<CollectionUndoEntry> collections;
    std::vector<NftUndoEntry> nfts;
    std::vector<ListingUndoEntry> listings;
    std::vector<ProfileUndoEntry> profiles;

    SERIALIZE_METHODS(BlockAssetUndo, obj) { READWRITE(obj.outpoints, obj.handles, obj.owners, obj.collections, obj.nfts, obj.listings, obj.profiles); }
};

class CAssetDB {
private:
    mutable RecursiveMutex cs_assets;
    mutable CDBWrapper db;

    bool ReadOutPointLocked(const COutPoint& outpoint, OutPointAsset& out) const;
    bool ReadHandleLocked(const std::string& handle, HandleRecord& out) const;
    bool ReadCollectionLocked(const uint256& collection_id, CollectionRecord& out) const;
    bool ReadNftLocked(const uint256& nft_id, NftRecord& out) const;
    bool ReadListingLocked(const uint256& nft_id, ListingRecord& out) const;
    bool ReadProfileLocked(const CScript& owner_script, ProfileRecord& out) const;

public:
    using PrevScriptLookup = std::function<bool(size_t tx_idx, size_t vin_idx, CScript& out_script)>;

    explicit CAssetDB(size_t nCacheSize, bool fMemory = false, bool fWipe = false);

    bool IsAssetOutPoint(const COutPoint& outpoint) const;
    bool GetAssetByOutPoint(const COutPoint& outpoint, OutPointAsset& out) const;
    bool GetHandle(const std::string& handle, HandleRecord& out) const;
    bool HandleExists(const std::string& handle) const;
    bool OwnerHasHandle(const CScript& owner_script, std::string& out_handle) const;
    std::vector<HandleRecord> ListHandles(size_t count = 100, size_t skip = 0) const;
    std::vector<HandleRecord> ListHandlesByOwner(const CScript& owner_script) const;
    std::vector<HandleRecord> ListPendingOffers() const;

    bool GetCollection(const uint256& collection_id, CollectionRecord& out) const;
    std::vector<CollectionRecord> ListCollections(size_t count = 100, size_t skip = 0) const;
    bool GetNft(const uint256& nft_id, NftRecord& out) const;
    std::vector<NftRecord> ListNfts(size_t count = 100, size_t skip = 0, const uint256& collection_filter = uint256()) const;
    bool GetListing(const uint256& nft_id, ListingRecord& out) const;
    std::vector<ListingRecord> ListListings(size_t count = 100, size_t skip = 0) const;
    bool GetProfile(const CScript& owner_script, ProfileRecord& out) const;
    std::vector<HandleRecord> SearchHandles(const std::string& query, size_t count = 20) const;

    bool CheckTransaction(const CTransaction& tx, std::string& strError, const PrevScriptLookup& prev_script = nullptr) const;
    bool ConnectBlock(const CBlock& block, const uint256& blockHash, int nHeight, bool fJustCheck, std::string& strError, const PrevScriptLookup& prev_script = nullptr);
    bool DisconnectBlock(const uint256& blockHash, std::string& strError);
    bool ReconcileWithChain(int chainHeight,
                            const std::function<uint256(int)>& getBlockHash,
                            const std::function<bool(int, CBlock&)>& readBlock,
                            std::string& strError);
};

extern std::unique_ptr<CAssetDB> g_assetdb;

} // namespace assets

#endif // PUDIMCOIN_ASSETS_ASSETDB_H
