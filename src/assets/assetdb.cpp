#include <assets/assetdb.h>

#include <util/system.h>

#include <map>
#include <set>
#include <utility>

namespace assets {

static constexpr char DB_OUTPOINT = 'u';
static constexpr char DB_HANDLE = 'n';
static constexpr char DB_OWNER = 'o';
static constexpr char DB_COLLECTION = 'c';
static constexpr char DB_NFT = 'a';
static constexpr char DB_LISTING = 'm';
static constexpr char DB_PROFILE = 'p';
static constexpr char DB_UNDO = 'r';
static constexpr char DB_BEST_HEIGHT = 'B';
static constexpr char DB_HEIGHT_HASH = 'H';

std::unique_ptr<CAssetDB> g_assetdb;

namespace {

// Overlay em memoria sobre CAssetDB para validar blocos/transacoes atomicamente antes de gravar no LevelDB.
class AssetOverlay {
private:
    const CDBWrapper& m_db;
    std::map<COutPoint, std::pair<bool, OutPointAsset>> m_outpoints;
    std::map<std::string, std::pair<bool, HandleRecord>> m_handles;
    std::map<CScript, std::pair<bool, std::string>> m_owners;
    std::map<uint256, std::pair<bool, CollectionRecord>> m_collections;
    std::map<uint256, std::pair<bool, NftRecord>> m_nfts;
    std::map<uint256, std::pair<bool, ListingRecord>> m_listings;
    std::map<CScript, std::pair<bool, ProfileRecord>> m_profiles;
    std::map<COutPoint, std::pair<bool, OutPointAsset>> m_orig_outpoints;
    std::map<std::string, std::pair<bool, HandleRecord>> m_orig_handles;
    std::map<CScript, std::pair<bool, std::string>> m_orig_owners;
    std::map<uint256, std::pair<bool, CollectionRecord>> m_orig_collections;
    std::map<uint256, std::pair<bool, NftRecord>> m_orig_nfts;
    std::map<uint256, std::pair<bool, ListingRecord>> m_orig_listings;
    std::map<CScript, std::pair<bool, ProfileRecord>> m_orig_profiles;

public:
    explicit AssetOverlay(const CDBWrapper& db) : m_db(db) {}

    bool GetOutPoint(const COutPoint& outpoint, OutPointAsset& out) const
    {
        auto it = m_outpoints.find(outpoint);
        if (it != m_outpoints.end()) {
            if (!it->second.first) return false;
            out = it->second.second;
            return true;
        }
        return m_db.Read(std::make_pair(DB_OUTPOINT, outpoint), out);
    }

    bool GetHandle(const std::string& handle, HandleRecord& out) const
    {
        auto it = m_handles.find(handle);
        if (it != m_handles.end()) {
            if (!it->second.first) return false;
            out = it->second.second;
            return true;
        }
        return m_db.Read(std::make_pair(DB_HANDLE, handle), out);
    }

    bool GetOwnerHandle(const CScript& owner_script, std::string& out) const
    {
        auto it = m_owners.find(owner_script);
        if (it != m_owners.end()) {
            if (!it->second.first) return false;
            out = it->second.second;
            return true;
        }
        return m_db.Read(std::make_pair(DB_OWNER, owner_script), out);
    }

    bool GetCollection(const uint256& collection_id, CollectionRecord& out) const
    {
        auto it = m_collections.find(collection_id);
        if (it != m_collections.end()) {
            if (!it->second.first) return false;
            out = it->second.second;
            return true;
        }
        return m_db.Read(std::make_pair(DB_COLLECTION, collection_id), out);
    }

    bool GetNft(const uint256& nft_id, NftRecord& out) const
    {
        auto it = m_nfts.find(nft_id);
        if (it != m_nfts.end()) {
            if (!it->second.first) return false;
            out = it->second.second;
            return true;
        }
        return m_db.Read(std::make_pair(DB_NFT, nft_id), out);
    }

    bool GetListing(const uint256& nft_id, ListingRecord& out) const
    {
        auto it = m_listings.find(nft_id);
        if (it != m_listings.end()) {
            if (!it->second.first) return false;
            out = it->second.second;
            return true;
        }
        return m_db.Read(std::make_pair(DB_LISTING, nft_id), out);
    }

    void SnapshotOutPoint(const COutPoint& outpoint)
    {
        if (m_orig_outpoints.count(outpoint) == 0) {
            OutPointAsset prev;
            bool exists = m_db.Read(std::make_pair(DB_OUTPOINT, outpoint), prev);
            m_orig_outpoints[outpoint] = std::make_pair(exists, prev);
        }
    }

    void SnapshotHandle(const std::string& handle)
    {
        if (m_orig_handles.count(handle) == 0) {
            HandleRecord prev;
            bool exists = m_db.Read(std::make_pair(DB_HANDLE, handle), prev);
            m_orig_handles[handle] = std::make_pair(exists, prev);
        }
    }

    void SnapshotOwner(const CScript& owner_script)
    {
        if (m_orig_owners.count(owner_script) == 0) {
            std::string prev;
            bool exists = m_db.Read(std::make_pair(DB_OWNER, owner_script), prev);
            m_orig_owners[owner_script] = std::make_pair(exists, prev);
        }
    }

    void SnapshotCollection(const uint256& collection_id)
    {
        if (m_orig_collections.count(collection_id) == 0) {
            CollectionRecord prev;
            bool exists = m_db.Read(std::make_pair(DB_COLLECTION, collection_id), prev);
            m_orig_collections[collection_id] = std::make_pair(exists, prev);
        }
    }

    void SnapshotNft(const uint256& nft_id)
    {
        if (m_orig_nfts.count(nft_id) == 0) {
            NftRecord prev;
            bool exists = m_db.Read(std::make_pair(DB_NFT, nft_id), prev);
            m_orig_nfts[nft_id] = std::make_pair(exists, prev);
        }
    }

    void SnapshotListing(const uint256& nft_id)
    {
        if (m_orig_listings.count(nft_id) == 0) {
            ListingRecord prev;
            bool exists = m_db.Read(std::make_pair(DB_LISTING, nft_id), prev);
            m_orig_listings[nft_id] = std::make_pair(exists, prev);
        }
    }

    void SnapshotProfile(const CScript& owner_script)
    {
        if (m_orig_profiles.count(owner_script) == 0) {
            ProfileRecord prev;
            bool exists = m_db.Read(std::make_pair(DB_PROFILE, owner_script), prev);
            m_orig_profiles[owner_script] = std::make_pair(exists, prev);
        }
    }

    void SetOutPoint(const COutPoint& outpoint, const OutPointAsset& asset)
    {
        SnapshotOutPoint(outpoint);
        m_outpoints[outpoint] = std::make_pair(true, asset);
    }

    void EraseOutPoint(const COutPoint& outpoint)
    {
        SnapshotOutPoint(outpoint);
        m_outpoints[outpoint] = std::make_pair(false, OutPointAsset());
    }

    void SetHandle(const std::string& handle, const HandleRecord& rec)
    {
        SnapshotHandle(handle);
        m_handles[handle] = std::make_pair(true, rec);
    }

    void SetOwnerHandle(const CScript& owner_script, const std::string& handle)
    {
        SnapshotOwner(owner_script);
        m_owners[owner_script] = std::make_pair(true, handle);
    }

    void EraseOwnerHandle(const CScript& owner_script)
    {
        SnapshotOwner(owner_script);
        m_owners[owner_script] = std::make_pair(false, std::string());
    }

    void SetCollection(const uint256& collection_id, const CollectionRecord& rec)
    {
        SnapshotCollection(collection_id);
        m_collections[collection_id] = std::make_pair(true, rec);
    }

    void SetNft(const uint256& nft_id, const NftRecord& rec)
    {
        SnapshotNft(nft_id);
        m_nfts[nft_id] = std::make_pair(true, rec);
    }

    void SetListing(const uint256& nft_id, const ListingRecord& rec)
    {
        SnapshotListing(nft_id);
        m_listings[nft_id] = std::make_pair(true, rec);
    }

    void SetProfile(const CScript& owner_script, const ProfileRecord& rec)
    {
        SnapshotProfile(owner_script);
        m_profiles[owner_script] = std::make_pair(true, rec);
    }

    void EraseProfile(const CScript& owner_script)
    {
        SnapshotProfile(owner_script);
        m_profiles[owner_script] = std::make_pair(false, ProfileRecord());
    }

    void WriteToBatch(CDBBatch& batch, const uint256& blockHash) const
    {
        for (const auto& kv : m_outpoints) {
            if (kv.second.first) {
                batch.Write(std::make_pair(DB_OUTPOINT, kv.first), kv.second.second);
            } else {
                batch.Erase(std::make_pair(DB_OUTPOINT, kv.first));
            }
        }
        for (const auto& kv : m_handles) {
            if (kv.second.first) {
                batch.Write(std::make_pair(DB_HANDLE, kv.first), kv.second.second);
            } else {
                batch.Erase(std::make_pair(DB_HANDLE, kv.first));
            }
        }
        for (const auto& kv : m_owners) {
            if (kv.second.first) {
                batch.Write(std::make_pair(DB_OWNER, kv.first), kv.second.second);
            } else {
                batch.Erase(std::make_pair(DB_OWNER, kv.first));
            }
        }
        for (const auto& kv : m_collections) {
            if (kv.second.first) {
                batch.Write(std::make_pair(DB_COLLECTION, kv.first), kv.second.second);
            } else {
                batch.Erase(std::make_pair(DB_COLLECTION, kv.first));
            }
        }
        for (const auto& kv : m_nfts) {
            if (kv.second.first) {
                batch.Write(std::make_pair(DB_NFT, kv.first), kv.second.second);
            } else {
                batch.Erase(std::make_pair(DB_NFT, kv.first));
            }
        }
        for (const auto& kv : m_listings) {
            if (kv.second.first) {
                batch.Write(std::make_pair(DB_LISTING, kv.first), kv.second.second);
            } else {
                batch.Erase(std::make_pair(DB_LISTING, kv.first));
            }
        }
        for (const auto& kv : m_profiles) {
            if (kv.second.first) {
                batch.Write(std::make_pair(DB_PROFILE, kv.first), kv.second.second);
            } else {
                batch.Erase(std::make_pair(DB_PROFILE, kv.first));
            }
        }

        if (!m_orig_outpoints.empty() || !m_orig_handles.empty() || !m_orig_owners.empty() ||
            !m_orig_collections.empty() || !m_orig_nfts.empty() || !m_orig_listings.empty() ||
            !m_orig_profiles.empty()) {
            BlockAssetUndo undo;
            undo.outpoints.reserve(m_orig_outpoints.size());
            for (const auto& kv : m_orig_outpoints) {
                OutPointUndoEntry entry;
                entry.outpoint = kv.first;
                entry.had_prev = kv.second.first;
                entry.prev = kv.second.second;
                undo.outpoints.push_back(std::move(entry));
            }
            undo.handles.reserve(m_orig_handles.size());
            for (const auto& kv : m_orig_handles) {
                HandleUndoEntry entry;
                entry.handle = kv.first;
                entry.had_prev = kv.second.first;
                entry.prev = kv.second.second;
                undo.handles.push_back(std::move(entry));
            }
            undo.owners.reserve(m_orig_owners.size());
            for (const auto& kv : m_orig_owners) {
                OwnerUndoEntry entry;
                entry.owner_script = kv.first;
                entry.had_prev = kv.second.first;
                entry.prev = kv.second.second;
                undo.owners.push_back(std::move(entry));
            }
            undo.collections.reserve(m_orig_collections.size());
            for (const auto& kv : m_orig_collections) {
                CollectionUndoEntry entry;
                entry.collection_id = kv.first;
                entry.had_prev = kv.second.first;
                entry.prev = kv.second.second;
                undo.collections.push_back(std::move(entry));
            }
            undo.nfts.reserve(m_orig_nfts.size());
            for (const auto& kv : m_orig_nfts) {
                NftUndoEntry entry;
                entry.nft_id = kv.first;
                entry.had_prev = kv.second.first;
                entry.prev = kv.second.second;
                undo.nfts.push_back(std::move(entry));
            }
            undo.listings.reserve(m_orig_listings.size());
            for (const auto& kv : m_orig_listings) {
                ListingUndoEntry entry;
                entry.nft_id = kv.first;
                entry.had_prev = kv.second.first;
                entry.prev = kv.second.second;
                undo.listings.push_back(std::move(entry));
            }
            undo.profiles.reserve(m_orig_profiles.size());
            for (const auto& kv : m_orig_profiles) {
                ProfileUndoEntry entry;
                entry.owner_script = kv.first;
                entry.had_prev = kv.second.first;
                entry.prev = kv.second.second;
                undo.profiles.push_back(std::move(entry));
            }
            batch.Write(std::make_pair(DB_UNDO, blockHash), undo);
        }
    }
};

bool ValidateAndApplyTx(const CTransaction& tx, size_t tx_idx, int nHeight, AssetOverlay& overlay, std::string& strError, const CAssetDB::PrevScriptLookup& prev_script)
{
    if (tx.IsCoinBase()) {
        return true;
    }

    std::vector<std::pair<COutPoint, OutPointAsset>> spent_assets;
    for (const CTxIn& txin : tx.vin) {
        OutPointAsset asset;
        if (overlay.GetOutPoint(txin.prevout, asset) && !asset.IsNull()) {
            spent_assets.emplace_back(txin.prevout, asset);
        }
    }

    int op_index = -1;
    AssetPayload payload;
    std::string parse_err;
    ParseStatus st = FindAssetOpReturn(tx, op_index, payload, parse_err);
    if (st == ParseStatus::INVALID) {
        strError = "bad-asset-payload: " + parse_err;
        return false;
    }

    if (st == ParseStatus::NOT_ASSET) {
        if (!spent_assets.empty()) {
            strError = "bad-asset-spend: cannot spend asset UTXO without valid asset OP_RETURN";
            return false;
        }
        return true;
    }

    if (op_index != 0) {
        strError = "bad-asset-opreturn-position: asset OP_RETURN must be output 0";
        return false;
    }

    switch (payload.opcode) {
        case AssetOpCode::HANDLE_REGISTER: {
            if (!spent_assets.empty()) {
                strError = "bad-handle-register: cannot spend existing asset UTXO";
                return false;
            }
            if (tx.vout.size() < 2) {
                strError = "bad-handle-register: missing owner asset output";
                return false;
            }
            if (tx.vout[0].nValue < HANDLE_BURN_FEE) {
                strError = "bad-handle-register: insufficient burn fee";
                return false;
            }
            if (tx.vout[1].nValue != ASSET_UTXO_VALUE || tx.vout[1].scriptPubKey.IsUnspendable()) {
                strError = "bad-handle-register: invalid asset output value or script";
                return false;
            }

            HandleRecord existing;
            if (overlay.GetHandle(payload.handle, existing) && existing.active) {
                strError = "bad-handle-register: handle already registered";
                return false;
            }
            std::string existing_for_owner;
            if (overlay.GetOwnerHandle(tx.vout[1].scriptPubKey, existing_for_owner) && !existing_for_owner.empty()) {
                strError = "bad-handle-register: address already owns a handle";
                return false;
            }

            COutPoint new_outpoint(tx.GetHash(), 1);
            OutPointAsset new_asset;
            new_asset.type = static_cast<uint8_t>(AssetType::HANDLE);
            new_asset.id = payload.handle;

            HandleRecord rec;
            rec.handle = payload.handle;
            rec.outpoint = new_outpoint;
            rec.owner_script = tx.vout[1].scriptPubKey;
            rec.registered_height = nHeight;
            rec.updated_height = nHeight;
            rec.active = true;
            rec.has_offer = false;

            overlay.SetOutPoint(new_outpoint, new_asset);
            overlay.SetHandle(payload.handle, rec);
            overlay.SetOwnerHandle(rec.owner_script, payload.handle);
            return true;
        }

        case AssetOpCode::HANDLE_TRANSFER: {
            if (spent_assets.size() != 1 ||
                spent_assets[0].second.type != static_cast<uint8_t>(AssetType::HANDLE) ||
                spent_assets[0].second.id != payload.handle) {
                strError = "bad-handle-transfer: must spend exact handle UTXO";
                return false;
            }
            if (tx.vout.size() < 3) {
                strError = "bad-handle-transfer: missing owner and recipient offer outputs";
                return false;
            }
            if (tx.vout[1].nValue != ASSET_UTXO_VALUE || tx.vout[1].scriptPubKey.IsUnspendable() ||
                tx.vout[2].nValue != ASSET_UTXO_VALUE || tx.vout[2].scriptPubKey.IsUnspendable()) {
                strError = "bad-handle-transfer: invalid offer output value or script";
                return false;
            }

            HandleRecord rec;
            if (!overlay.GetHandle(payload.handle, rec) || !rec.active || rec.outpoint != spent_assets[0].first) {
                strError = "bad-handle-transfer: handle state mismatch";
                return false;
            }
            if (rec.has_offer) {
                strError = "bad-handle-transfer: transfer offer already pending";
                return false;
            }
            if (tx.vout[1].scriptPubKey != rec.owner_script) {
                strError = "bad-handle-transfer: output 1 must remain with current owner";
                return false;
            }
            if (tx.vout[2].scriptPubKey == rec.owner_script) {
                strError = "bad-handle-transfer: cannot transfer handle to the same address";
                return false;
            }

            COutPoint new_owner_outpoint(tx.GetHash(), 1);
            COutPoint offer_outpoint(tx.GetHash(), 2);
            OutPointAsset offer_asset;
            offer_asset.type = static_cast<uint8_t>(AssetType::HANDLE_OFFER);
            offer_asset.id = payload.handle;

            overlay.EraseOutPoint(spent_assets[0].first);
            overlay.SetOutPoint(new_owner_outpoint, spent_assets[0].second);
            overlay.SetOutPoint(offer_outpoint, offer_asset);

            rec.outpoint = new_owner_outpoint;
            rec.has_offer = true;
            rec.offer_outpoint = offer_outpoint;
            rec.pending_target = tx.vout[2].scriptPubKey;
            rec.updated_height = nHeight;
            overlay.SetHandle(payload.handle, rec);
            return true;
        }

        case AssetOpCode::HANDLE_ACCEPT: {
            if (spent_assets.size() != 1 ||
                spent_assets[0].second.type != static_cast<uint8_t>(AssetType::HANDLE_OFFER) ||
                spent_assets[0].second.id != payload.handle) {
                strError = "bad-handle-accept: must spend exact handle offer UTXO";
                return false;
            }
            if (tx.vout.size() < 2) {
                strError = "bad-handle-accept: missing new owner output";
                return false;
            }
            if (tx.vout[1].nValue != ASSET_UTXO_VALUE || tx.vout[1].scriptPubKey.IsUnspendable()) {
                strError = "bad-handle-accept: invalid output value or script";
                return false;
            }

            HandleRecord rec;
            if (!overlay.GetHandle(payload.handle, rec) || !rec.active || !rec.has_offer ||
                rec.offer_outpoint != spent_assets[0].first) {
                strError = "bad-handle-accept: handle offer state mismatch";
                return false;
            }

            std::string existing_for_new_owner;
            if (tx.vout[1].scriptPubKey != rec.owner_script &&
                overlay.GetOwnerHandle(tx.vout[1].scriptPubKey, existing_for_new_owner) && !existing_for_new_owner.empty()) {
                strError = "bad-handle-accept: destination address already owns a handle";
                return false;
            }

            COutPoint new_outpoint(tx.GetHash(), 1);
            OutPointAsset new_asset;
            new_asset.type = static_cast<uint8_t>(AssetType::HANDLE);
            new_asset.id = payload.handle;

            overlay.EraseOutPoint(rec.outpoint);
            overlay.EraseOutPoint(rec.offer_outpoint);
            overlay.EraseOwnerHandle(rec.owner_script);

            overlay.SetOutPoint(new_outpoint, new_asset);
            overlay.SetOwnerHandle(tx.vout[1].scriptPubKey, payload.handle);

            rec.outpoint = new_outpoint;
            rec.owner_script = tx.vout[1].scriptPubKey;
            rec.has_offer = false;
            rec.offer_outpoint.SetNull();
            rec.pending_target.clear();
            rec.updated_height = nHeight;
            overlay.SetHandle(payload.handle, rec);
            return true;
        }

        case AssetOpCode::HANDLE_REJECT: {
            if (spent_assets.size() != 1 ||
                spent_assets[0].second.type != static_cast<uint8_t>(AssetType::HANDLE_OFFER) ||
                spent_assets[0].second.id != payload.handle) {
                strError = "bad-handle-reject: must spend exact handle offer UTXO";
                return false;
            }

            HandleRecord rec;
            if (!overlay.GetHandle(payload.handle, rec) || !rec.active || !rec.has_offer ||
                rec.offer_outpoint != spent_assets[0].first) {
                strError = "bad-handle-reject: handle offer state mismatch";
                return false;
            }

            overlay.EraseOutPoint(rec.offer_outpoint);
            rec.has_offer = false;
            rec.offer_outpoint.SetNull();
            rec.pending_target.clear();
            rec.updated_height = nHeight;
            overlay.SetHandle(payload.handle, rec);
            return true;
        }

        case AssetOpCode::HANDLE_CANCEL: {
            if (spent_assets.size() != 1 ||
                spent_assets[0].second.type != static_cast<uint8_t>(AssetType::HANDLE) ||
                spent_assets[0].second.id != payload.handle) {
                strError = "bad-handle-cancel: must spend exact handle UTXO";
                return false;
            }
            if (tx.vout.size() < 2) {
                strError = "bad-handle-cancel: missing owner output";
                return false;
            }
            if (tx.vout[1].nValue != ASSET_UTXO_VALUE || tx.vout[1].scriptPubKey.IsUnspendable()) {
                strError = "bad-handle-cancel: invalid owner output value or script";
                return false;
            }

            HandleRecord rec;
            if (!overlay.GetHandle(payload.handle, rec) || !rec.active || !rec.has_offer ||
                rec.outpoint != spent_assets[0].first) {
                strError = "bad-handle-cancel: handle offer state mismatch";
                return false;
            }
            if (tx.vout[1].scriptPubKey != rec.owner_script) {
                strError = "bad-handle-cancel: output 1 must remain with current owner";
                return false;
            }

            COutPoint new_outpoint(tx.GetHash(), 1);
            overlay.EraseOutPoint(rec.outpoint);
            overlay.EraseOutPoint(rec.offer_outpoint);
            overlay.SetOutPoint(new_outpoint, spent_assets[0].second);

            rec.outpoint = new_outpoint;
            rec.has_offer = false;
            rec.offer_outpoint.SetNull();
            rec.pending_target.clear();
            rec.updated_height = nHeight;
            overlay.SetHandle(payload.handle, rec);
            return true;
        }

        case AssetOpCode::HANDLE_BURN: {
            if (spent_assets.size() != 1 ||
                spent_assets[0].second.type != static_cast<uint8_t>(AssetType::HANDLE) ||
                spent_assets[0].second.id != payload.handle) {
                strError = "bad-handle-burn: must spend exact handle UTXO";
                return false;
            }

            HandleRecord rec;
            if (!overlay.GetHandle(payload.handle, rec) || !rec.active || rec.outpoint != spent_assets[0].first) {
                strError = "bad-handle-burn: handle state mismatch";
                return false;
            }
            if (rec.has_offer) {
                strError = "bad-handle-burn: cancel pending transfer offer first";
                return false;
            }

            overlay.EraseOutPoint(spent_assets[0].first);
            overlay.EraseOwnerHandle(rec.owner_script);
            rec.outpoint.SetNull();
            rec.owner_script.clear();
            rec.has_offer = false;
            rec.offer_outpoint.SetNull();
            rec.pending_target.clear();
            rec.updated_height = nHeight;
            rec.active = false;
            overlay.SetHandle(payload.handle, rec);
            return true;
        }

        case AssetOpCode::COLLECTION_CREATE: {
            if (!spent_assets.empty()) {
                strError = "bad-collection-create: cannot spend existing asset UTXO";
                return false;
            }
            if (tx.vout.size() < 2) {
                strError = "bad-collection-create: missing authority asset output";
                return false;
            }
            if (tx.vout[0].nValue < COLLECTION_BURN_FEE) {
                strError = "bad-collection-create: insufficient burn fee";
                return false;
            }
            if (tx.vout[1].nValue != ASSET_UTXO_VALUE || tx.vout[1].scriptPubKey.IsUnspendable()) {
                strError = "bad-collection-create: invalid authority output value or script";
                return false;
            }

            const uint256 collection_id = tx.GetHash();
            CollectionRecord existing;
            if (overlay.GetCollection(collection_id, existing)) {
                strError = "bad-collection-create: collection already exists";
                return false;
            }

            COutPoint new_outpoint(collection_id, 1);
            OutPointAsset new_asset;
            new_asset.type = static_cast<uint8_t>(AssetType::COLLECTION);
            new_asset.id = collection_id.GetHex();

            CollectionRecord rec;
            rec.collection_id = collection_id;
            rec.outpoint = new_outpoint;
            rec.creator_script = tx.vout[1].scriptPubKey;
            rec.name = payload.name;
            rec.description = payload.description;
            rec.max_supply = payload.max_supply;
            rec.minted_count = 0;
            rec.created_height = nHeight;
            rec.active = true;

            overlay.SetOutPoint(new_outpoint, new_asset);
            overlay.SetCollection(collection_id, rec);
            return true;
        }

        case AssetOpCode::NFT_MINT: {
            const uint256 nft_id = tx.GetHash();
            NftRecord existing_nft;
            if (overlay.GetNft(nft_id, existing_nft)) {
                strError = "bad-nft-mint: nft already exists";
                return false;
            }
            if (tx.vout[0].nValue < NFT_MINT_BURN_FEE) {
                strError = "bad-nft-mint: insufficient burn fee";
                return false;
            }
            const size_t min_vouts = payload.has_collection ? 3 : 2;
            if (tx.vout.size() < min_vouts) {
                strError = "bad-nft-mint: missing required outputs";
                return false;
            }
            if (tx.vout[1].nValue != ASSET_UTXO_VALUE || tx.vout[1].scriptPubKey.IsUnspendable()) {
                strError = "bad-nft-mint: invalid nft owner output value or script";
                return false;
            }

            CScript creator_script = tx.vout[1].scriptPubKey;
            if (payload.has_collection) {
                if (spent_assets.size() != 1 ||
                    spent_assets[0].second.type != static_cast<uint8_t>(AssetType::COLLECTION) ||
                    spent_assets[0].second.id != payload.collection_id.GetHex()) {
                    strError = "bad-nft-mint: must spend exact collection authority UTXO";
                    return false;
                }
                if (tx.vout[2].nValue != ASSET_UTXO_VALUE || tx.vout[2].scriptPubKey.IsUnspendable()) {
                    strError = "bad-nft-mint: invalid collection authority output value or script";
                    return false;
                }
                CollectionRecord col;
                if (!overlay.GetCollection(payload.collection_id, col) || !col.active || col.outpoint != spent_assets[0].first) {
                    strError = "bad-nft-mint: collection state mismatch";
                    return false;
                }
                if (col.max_supply > 0 && col.minted_count >= col.max_supply) {
                    strError = "bad-nft-mint: collection max supply reached";
                    return false;
                }
                if (tx.vout[2].scriptPubKey != col.creator_script) {
                    strError = "bad-nft-mint: output 2 must remain with collection creator";
                    return false;
                }

                COutPoint new_col_outpoint(nft_id, 2);
                overlay.EraseOutPoint(spent_assets[0].first);
                overlay.SetOutPoint(new_col_outpoint, spent_assets[0].second);
                col.outpoint = new_col_outpoint;
                col.minted_count++;
                overlay.SetCollection(payload.collection_id, col);
                creator_script = col.creator_script;
            } else {
                if (!spent_assets.empty()) {
                    strError = "bad-nft-mint: standalone nft cannot spend existing asset UTXO";
                    return false;
                }
            }

            COutPoint new_nft_outpoint(nft_id, 1);
            OutPointAsset nft_asset;
            nft_asset.type = static_cast<uint8_t>(AssetType::NFT);
            nft_asset.id = nft_id.GetHex();

            NftRecord rec;
            rec.nft_id = nft_id;
            rec.collection_id = payload.has_collection ? payload.collection_id : uint256();
            rec.outpoint = new_nft_outpoint;
            rec.owner_script = tx.vout[1].scriptPubKey;
            rec.creator_script = creator_script;
            rec.name = payload.name;
            rec.description = payload.description;
            rec.uri = payload.uri;
            rec.content_hash = payload.content_hash;
            rec.minted_height = nHeight;
            rec.updated_height = nHeight;
            rec.active = true;

            overlay.SetOutPoint(new_nft_outpoint, nft_asset);
            overlay.SetNft(nft_id, rec);
            return true;
        }

        case AssetOpCode::NFT_TRANSFER: {
            if (spent_assets.size() != 1 ||
                spent_assets[0].second.type != static_cast<uint8_t>(AssetType::NFT) ||
                spent_assets[0].second.id != payload.nft_id.GetHex()) {
                strError = "bad-nft-transfer: must spend exact nft UTXO";
                return false;
            }
            if (tx.vout.size() < 2) {
                strError = "bad-nft-transfer: missing recipient output";
                return false;
            }
            if (tx.vout[1].nValue != ASSET_UTXO_VALUE || tx.vout[1].scriptPubKey.IsUnspendable()) {
                strError = "bad-nft-transfer: invalid recipient output value or script";
                return false;
            }

            NftRecord rec;
            if (!overlay.GetNft(payload.nft_id, rec) || !rec.active || rec.outpoint != spent_assets[0].first) {
                strError = "bad-nft-transfer: nft state mismatch";
                return false;
            }

            COutPoint new_outpoint(tx.GetHash(), 1);
            overlay.EraseOutPoint(spent_assets[0].first);
            overlay.SetOutPoint(new_outpoint, spent_assets[0].second);

            rec.outpoint = new_outpoint;
            rec.owner_script = tx.vout[1].scriptPubKey;
            rec.updated_height = nHeight;
            overlay.SetNft(payload.nft_id, rec);
            return true;
        }

        case AssetOpCode::NFT_BURN: {
            if (spent_assets.size() != 1 ||
                spent_assets[0].second.type != static_cast<uint8_t>(AssetType::NFT) ||
                spent_assets[0].second.id != payload.nft_id.GetHex()) {
                strError = "bad-nft-burn: must spend exact nft UTXO";
                return false;
            }

            NftRecord rec;
            if (!overlay.GetNft(payload.nft_id, rec) || !rec.active || rec.outpoint != spent_assets[0].first) {
                strError = "bad-nft-burn: nft state mismatch";
                return false;
            }

            overlay.EraseOutPoint(spent_assets[0].first);
            rec.outpoint.SetNull();
            rec.owner_script.clear();
            rec.updated_height = nHeight;
            rec.active = false;
            overlay.SetNft(payload.nft_id, rec);
            return true;
        }

        case AssetOpCode::NFT_UPDATE_URI: {
            if (spent_assets.size() != 1 ||
                spent_assets[0].second.type != static_cast<uint8_t>(AssetType::NFT) ||
                spent_assets[0].second.id != payload.nft_id.GetHex()) {
                strError = "bad-nft-update-uri: must spend exact nft UTXO";
                return false;
            }
            if (tx.vout.size() < 2) {
                strError = "bad-nft-update-uri: missing owner output";
                return false;
            }
            if (tx.vout[1].nValue != ASSET_UTXO_VALUE || tx.vout[1].scriptPubKey.IsUnspendable()) {
                strError = "bad-nft-update-uri: invalid owner output value or script";
                return false;
            }

            NftRecord rec;
            if (!overlay.GetNft(payload.nft_id, rec) || !rec.active || rec.outpoint != spent_assets[0].first) {
                strError = "bad-nft-update-uri: nft state mismatch";
                return false;
            }
            if (tx.vout[1].scriptPubKey != rec.owner_script) {
                strError = "bad-nft-update-uri: output 1 must remain with current owner";
                return false;
            }

            COutPoint new_outpoint(tx.GetHash(), 1);
            overlay.EraseOutPoint(spent_assets[0].first);
            overlay.SetOutPoint(new_outpoint, spent_assets[0].second);

            rec.outpoint = new_outpoint;
            rec.uri = payload.uri;
            rec.updated_height = nHeight;
            overlay.SetNft(payload.nft_id, rec);
            return true;
        }

        case AssetOpCode::MARKET_LIST: {
            if (spent_assets.size() != 1 ||
                spent_assets[0].second.type != static_cast<uint8_t>(AssetType::NFT) ||
                spent_assets[0].second.id != payload.nft_id.GetHex()) {
                strError = "bad-market-list: must spend exact nft UTXO";
                return false;
            }
            if (tx.vout.size() < 3) {
                strError = "bad-market-list: missing seller and buy ticket outputs";
                return false;
            }
            NftRecord rec;
            if (!overlay.GetNft(payload.nft_id, rec) || !rec.active || rec.outpoint != spent_assets[0].first) {
                strError = "bad-market-list: nft state mismatch";
                return false;
            }
            ListingRecord existing_listing;
            if (overlay.GetListing(payload.nft_id, existing_listing) && existing_listing.active) {
                strError = "bad-market-list: nft already listed";
                return false;
            }
            if (tx.vout[1].nValue != ASSET_UTXO_VALUE || tx.vout[1].scriptPubKey != rec.owner_script) {
                strError = "bad-market-list: output 1 must remain with seller";
                return false;
            }
            if (tx.vout[2].nValue != ASSET_UTXO_VALUE || tx.vout[2].scriptPubKey != GetMarketBuyTicketScriptPubKey()) {
                strError = "bad-market-list: output 2 must be valid market buy ticket";
                return false;
            }

            COutPoint seller_op(tx.GetHash(), 1);
            COutPoint ticket_op(tx.GetHash(), 2);
            OutPointAsset seller_asset{static_cast<uint8_t>(AssetType::MARKET_LISTING), payload.nft_id.GetHex()};
            OutPointAsset ticket_asset{static_cast<uint8_t>(AssetType::MARKET_BUY_TICKET), payload.nft_id.GetHex()};

            overlay.EraseOutPoint(spent_assets[0].first);
            overlay.SetOutPoint(seller_op, seller_asset);
            overlay.SetOutPoint(ticket_op, ticket_asset);

            ListingRecord listing;
            listing.nft_id = payload.nft_id;
            listing.seller_outpoint = seller_op;
            listing.buy_ticket_outpoint = ticket_op;
            listing.seller_script = rec.owner_script;
            listing.price = payload.price;
            listing.allowed_buyers = payload.allowed_buyers;
            listing.listed_height = nHeight;
            listing.active = true;
            overlay.SetListing(payload.nft_id, listing);

            rec.outpoint = seller_op;
            rec.updated_height = nHeight;
            overlay.SetNft(payload.nft_id, rec);
            return true;
        }

        case AssetOpCode::MARKET_CANCEL: {
            if (spent_assets.size() != 1 ||
                spent_assets[0].second.type != static_cast<uint8_t>(AssetType::MARKET_LISTING) ||
                spent_assets[0].second.id != payload.nft_id.GetHex()) {
                strError = "bad-market-cancel: must spend exact seller listing UTXO";
                return false;
            }
            if (tx.vout.size() < 2) {
                strError = "bad-market-cancel: missing nft return output";
                return false;
            }
            ListingRecord listing;
            if (!overlay.GetListing(payload.nft_id, listing) || !listing.active ||
                listing.seller_outpoint != spent_assets[0].first) {
                strError = "bad-market-cancel: listing state mismatch";
                return false;
            }
            if (tx.vout[1].nValue != ASSET_UTXO_VALUE || tx.vout[1].scriptPubKey != listing.seller_script) {
                strError = "bad-market-cancel: output 1 must return nft to seller";
                return false;
            }
            NftRecord rec;
            if (!overlay.GetNft(payload.nft_id, rec) || !rec.active) {
                strError = "bad-market-cancel: nft missing";
                return false;
            }

            COutPoint restored_op(tx.GetHash(), 1);
            OutPointAsset nft_asset{static_cast<uint8_t>(AssetType::NFT), payload.nft_id.GetHex()};
            overlay.EraseOutPoint(listing.seller_outpoint);
            overlay.EraseOutPoint(listing.buy_ticket_outpoint);
            overlay.SetOutPoint(restored_op, nft_asset);

            listing.active = false;
            listing.seller_outpoint.SetNull();
            listing.buy_ticket_outpoint.SetNull();
            overlay.SetListing(payload.nft_id, listing);

            rec.outpoint = restored_op;
            rec.updated_height = nHeight;
            overlay.SetNft(payload.nft_id, rec);
            return true;
        }

        case AssetOpCode::MARKET_BUY: {
            if (spent_assets.size() != 1 ||
                spent_assets[0].second.type != static_cast<uint8_t>(AssetType::MARKET_BUY_TICKET) ||
                spent_assets[0].second.id != payload.nft_id.GetHex()) {
                strError = "bad-market-buy: must spend exact market buy ticket UTXO";
                return false;
            }
            if (tx.vout.size() < 3) {
                strError = "bad-market-buy: missing buyer nft output and seller payment output";
                return false;
            }
            ListingRecord listing;
            if (!overlay.GetListing(payload.nft_id, listing) || !listing.active ||
                listing.buy_ticket_outpoint != spent_assets[0].first) {
                strError = "bad-market-buy: listing state mismatch";
                return false;
            }
            if (tx.vout[1].nValue != ASSET_UTXO_VALUE || tx.vout[1].scriptPubKey.IsUnspendable()) {
                strError = "bad-market-buy: invalid buyer nft output";
                return false;
            }
            if (!listing.allowed_buyers.empty()) {
                bool allowed = false;
                for (const CScript& s : listing.allowed_buyers) {
                    if (s == tx.vout[1].scriptPubKey) {
                        allowed = true;
                        break;
                    }
                }
                if (!allowed) {
                    strError = "bad-market-buy: buyer is not in allowed buyers list";
                    return false;
                }
            }
            if (tx.vout[2].scriptPubKey != listing.seller_script || tx.vout[2].nValue < listing.price) {
                strError = "bad-market-buy: output 2 must pay full listing price to seller";
                return false;
            }
            NftRecord rec;
            if (!overlay.GetNft(payload.nft_id, rec) || !rec.active) {
                strError = "bad-market-buy: nft missing";
                return false;
            }

            COutPoint buyer_op(tx.GetHash(), 1);
            OutPointAsset nft_asset{static_cast<uint8_t>(AssetType::NFT), payload.nft_id.GetHex()};
            overlay.EraseOutPoint(listing.seller_outpoint);
            overlay.EraseOutPoint(listing.buy_ticket_outpoint);
            overlay.SetOutPoint(buyer_op, nft_asset);

            listing.active = false;
            listing.seller_outpoint.SetNull();
            listing.buy_ticket_outpoint.SetNull();
            overlay.SetListing(payload.nft_id, listing);

            rec.outpoint = buyer_op;
            rec.owner_script = tx.vout[1].scriptPubKey;
            rec.updated_height = nHeight;
            overlay.SetNft(payload.nft_id, rec);
            return true;
        }

        case AssetOpCode::ASSET_TRADE: {
            const size_t cnt = payload.trade_nft_ids.size();
            if (spent_assets.size() != cnt) {
                strError = "bad-asset-trade: spent asset count mismatch";
                return false;
            }
            if (tx.vout.size() < 1 + cnt) {
                strError = "bad-asset-trade: missing nft outputs";
                return false;
            }
            std::map<std::string, COutPoint> spent_by_id;
            for (const auto& sp : spent_assets) {
                if (sp.second.type != static_cast<uint8_t>(AssetType::NFT)) {
                    strError = "bad-asset-trade: only unlisted nft UTXOs can be traded";
                    return false;
                }
                spent_by_id[sp.second.id] = sp.first;
            }
            for (size_t i = 0; i < cnt; ++i) {
                const uint256& id = payload.trade_nft_ids[i];
                const std::string hex_id = id.GetHex();
                auto it = spent_by_id.find(hex_id);
                if (it == spent_by_id.end()) {
                    strError = "bad-asset-trade: missing nft UTXO input";
                    return false;
                }
                if (tx.vout[1 + i].nValue != ASSET_UTXO_VALUE || tx.vout[1 + i].scriptPubKey.IsUnspendable()) {
                    strError = "bad-asset-trade: invalid nft output value or script";
                    return false;
                }
                NftRecord rec;
                if (!overlay.GetNft(id, rec) || !rec.active || rec.outpoint != it->second) {
                    strError = "bad-asset-trade: nft state mismatch";
                    return false;
                }
                COutPoint new_op(tx.GetHash(), static_cast<uint32_t>(1 + i));
                OutPointAsset nft_asset{static_cast<uint8_t>(AssetType::NFT), hex_id};
                overlay.EraseOutPoint(it->second);
                overlay.SetOutPoint(new_op, nft_asset);

                rec.outpoint = new_op;
                rec.owner_script = tx.vout[1 + i].scriptPubKey;
                rec.updated_height = nHeight;
                overlay.SetNft(id, rec);
            }
            return true;
        }

        case AssetOpCode::PROFILE_SET_BIO: {
            if (!spent_assets.empty()) {
                strError = "bad-profile-set-bio: cannot spend existing asset UTXO";
                return false;
            }
            if (tx.vout.size() < 2) {
                strError = "bad-profile-set-bio: missing target address output";
                return false;
            }
            if (tx.vout[1].nValue < ASSET_UTXO_VALUE || tx.vout[1].scriptPubKey.IsUnspendable()) {
                strError = "bad-profile-set-bio: invalid target address output";
                return false;
            }

            const CScript& owner_script = tx.vout[1].scriptPubKey;
            if (prev_script) {
                bool signed_by_owner = false;
                for (size_t vin_idx = 0; vin_idx < tx.vin.size(); ++vin_idx) {
                    CScript in_script;
                    if (prev_script(tx_idx, vin_idx, in_script) && in_script == owner_script) {
                        signed_by_owner = true;
                        break;
                    }
                }
                if (!signed_by_owner) {
                    strError = "bad-profile-set-bio: transaction must spend at least one input owned by target address";
                    return false;
                }
            }

            if (payload.description.empty()) {
                overlay.EraseProfile(owner_script);
            } else {
                ProfileRecord prof;
                prof.owner_script = owner_script;
                prof.bio = payload.description;
                prof.updated_height = nHeight;
                overlay.SetProfile(owner_script, prof);
            }
            return true;
        }

        default:
            strError = "bad-asset-opcode: unsupported operation";
            return false;
    }
}

} // namespace

CAssetDB::CAssetDB(size_t nCacheSize, bool fMemory, bool fWipe)
    : db(GetDataDir() / "assets", nCacheSize, fMemory, fWipe)
{
}

bool CAssetDB::ReadOutPointLocked(const COutPoint& outpoint, OutPointAsset& out) const
{
    return db.Read(std::make_pair(DB_OUTPOINT, outpoint), out);
}

bool CAssetDB::ReadHandleLocked(const std::string& handle, HandleRecord& out) const
{
    return db.Read(std::make_pair(DB_HANDLE, handle), out);
}

bool CAssetDB::ReadCollectionLocked(const uint256& collection_id, CollectionRecord& out) const
{
    return db.Read(std::make_pair(DB_COLLECTION, collection_id), out);
}

bool CAssetDB::ReadNftLocked(const uint256& nft_id, NftRecord& out) const
{
    return db.Read(std::make_pair(DB_NFT, nft_id), out);
}

bool CAssetDB::ReadListingLocked(const uint256& nft_id, ListingRecord& out) const
{
    return db.Read(std::make_pair(DB_LISTING, nft_id), out);
}

bool CAssetDB::ReadProfileLocked(const CScript& owner_script, ProfileRecord& out) const
{
    return db.Read(std::make_pair(DB_PROFILE, owner_script), out);
}

bool CAssetDB::IsAssetOutPoint(const COutPoint& outpoint) const
{
    LOCK(cs_assets);
    OutPointAsset asset;
    return ReadOutPointLocked(outpoint, asset) && !asset.IsNull();
}

bool CAssetDB::GetAssetByOutPoint(const COutPoint& outpoint, OutPointAsset& out) const
{
    LOCK(cs_assets);
    return ReadOutPointLocked(outpoint, out) && !out.IsNull();
}

bool CAssetDB::GetHandle(const std::string& handle, HandleRecord& out) const
{
    LOCK(cs_assets);
    const std::string norm = NormalizeHandle(handle);
    return ReadHandleLocked(norm, out) && out.active;
}

bool CAssetDB::HandleExists(const std::string& handle) const
{
    HandleRecord rec;
    return GetHandle(handle, rec);
}

bool CAssetDB::OwnerHasHandle(const CScript& owner_script, std::string& out_handle) const
{
    LOCK(cs_assets);
    return db.Read(std::make_pair(DB_OWNER, owner_script), out_handle) && !out_handle.empty();
}

std::vector<HandleRecord> CAssetDB::ListPendingOffers() const
{
    LOCK(cs_assets);
    std::vector<HandleRecord> result;
    std::unique_ptr<CDBIterator> pcursor(db.NewIterator());
    pcursor->Seek(std::make_pair(DB_HANDLE, std::string()));
    while (pcursor->Valid()) {
        std::pair<char, std::string> key;
        if (!pcursor->GetKey(key) || key.first != DB_HANDLE) {
            break;
        }
        HandleRecord rec;
        if (pcursor->GetValue(rec) && rec.active && rec.has_offer) {
            result.push_back(std::move(rec));
        }
        pcursor->Next();
    }
    return result;
}

std::vector<HandleRecord> CAssetDB::ListHandles(size_t count, size_t skip) const
{
    LOCK(cs_assets);
    std::vector<HandleRecord> result;
    std::unique_ptr<CDBIterator> pcursor(db.NewIterator());
    pcursor->Seek(std::make_pair(DB_HANDLE, std::string()));
    size_t seen = 0;
    while (pcursor->Valid()) {
        std::pair<char, std::string> key;
        if (!pcursor->GetKey(key) || key.first != DB_HANDLE) {
            break;
        }
        HandleRecord rec;
        if (pcursor->GetValue(rec) && rec.active) {
            if (seen >= skip) {
                result.push_back(std::move(rec));
                if (result.size() >= count) {
                    break;
                }
            }
            seen++;
        }
        pcursor->Next();
    }
    return result;
}

std::vector<HandleRecord> CAssetDB::ListHandlesByOwner(const CScript& owner_script) const
{
    LOCK(cs_assets);
    std::vector<HandleRecord> result;
    std::unique_ptr<CDBIterator> pcursor(db.NewIterator());
    pcursor->Seek(std::make_pair(DB_HANDLE, std::string()));
    while (pcursor->Valid()) {
        std::pair<char, std::string> key;
        if (!pcursor->GetKey(key) || key.first != DB_HANDLE) {
            break;
        }
        HandleRecord rec;
        if (pcursor->GetValue(rec) && rec.active && rec.owner_script == owner_script) {
            result.push_back(std::move(rec));
        }
        pcursor->Next();
    }
    return result;
}

bool CAssetDB::GetCollection(const uint256& collection_id, CollectionRecord& out) const
{
    LOCK(cs_assets);
    return ReadCollectionLocked(collection_id, out) && out.active;
}

std::vector<CollectionRecord> CAssetDB::ListCollections(size_t count, size_t skip) const
{
    LOCK(cs_assets);
    std::vector<CollectionRecord> result;
    std::unique_ptr<CDBIterator> pcursor(db.NewIterator());
    pcursor->Seek(std::make_pair(DB_COLLECTION, uint256()));
    size_t seen = 0;
    while (pcursor->Valid()) {
        std::pair<char, uint256> key;
        if (!pcursor->GetKey(key) || key.first != DB_COLLECTION) {
            break;
        }
        CollectionRecord rec;
        if (pcursor->GetValue(rec) && rec.active) {
            if (seen >= skip) {
                result.push_back(std::move(rec));
                if (result.size() >= count) {
                    break;
                }
            }
            seen++;
        }
        pcursor->Next();
    }
    return result;
}

bool CAssetDB::GetNft(const uint256& nft_id, NftRecord& out) const
{
    LOCK(cs_assets);
    return ReadNftLocked(nft_id, out) && out.active;
}

std::vector<NftRecord> CAssetDB::ListNfts(size_t count, size_t skip, const uint256& collection_filter) const
{
    LOCK(cs_assets);
    std::vector<NftRecord> result;
    std::unique_ptr<CDBIterator> pcursor(db.NewIterator());
    pcursor->Seek(std::make_pair(DB_NFT, uint256()));
    size_t seen = 0;
    while (pcursor->Valid()) {
        std::pair<char, uint256> key;
        if (!pcursor->GetKey(key) || key.first != DB_NFT) {
            break;
        }
        NftRecord rec;
        if (pcursor->GetValue(rec) && rec.active) {
            if (!collection_filter.IsNull() && rec.collection_id != collection_filter) {
                pcursor->Next();
                continue;
            }
            if (seen >= skip) {
                result.push_back(std::move(rec));
                if (result.size() >= count) {
                    break;
                }
            }
            seen++;
        }
        pcursor->Next();
    }
    return result;
}

bool CAssetDB::GetListing(const uint256& nft_id, ListingRecord& out) const
{
    LOCK(cs_assets);
    return ReadListingLocked(nft_id, out) && out.active;
}

std::vector<ListingRecord> CAssetDB::ListListings(size_t count, size_t skip) const
{
    LOCK(cs_assets);
    std::vector<ListingRecord> result;
    std::unique_ptr<CDBIterator> pcursor(db.NewIterator());
    pcursor->Seek(std::make_pair(DB_LISTING, uint256()));
    size_t seen = 0;
    while (pcursor->Valid()) {
        std::pair<char, uint256> key;
        if (!pcursor->GetKey(key) || key.first != DB_LISTING) {
            break;
        }
        ListingRecord rec;
        if (pcursor->GetValue(rec) && rec.active) {
            if (seen >= skip) {
                result.push_back(std::move(rec));
                if (result.size() >= count) {
                    break;
                }
            }
            seen++;
        }
        pcursor->Next();
    }
    return result;
}

bool CAssetDB::GetProfile(const CScript& owner_script, ProfileRecord& out) const
{
    LOCK(cs_assets);
    return ReadProfileLocked(owner_script, out);
}

std::vector<HandleRecord> CAssetDB::SearchHandles(const std::string& query, size_t count) const
{
    LOCK(cs_assets);
    const std::string needle = NormalizeHandle(query);
    std::vector<HandleRecord> result;
    std::unique_ptr<CDBIterator> pcursor(db.NewIterator());
    pcursor->Seek(std::make_pair(DB_HANDLE, std::string()));
    while (pcursor->Valid()) {
        std::pair<char, std::string> key;
        if (!pcursor->GetKey(key) || key.first != DB_HANDLE) {
            break;
        }
        HandleRecord rec;
        if (pcursor->GetValue(rec) && rec.active) {
            if (needle.empty() || rec.handle.find(needle) != std::string::npos) {
                result.push_back(std::move(rec));
                if (result.size() >= count) {
                    break;
                }
            }
        }
        pcursor->Next();
    }
    return result;
}

bool CAssetDB::CheckTransaction(const CTransaction& tx, std::string& strError, const PrevScriptLookup& prev_script) const
{
    LOCK(cs_assets);
    AssetOverlay overlay(db);
    return ValidateAndApplyTx(tx, 0, 0, overlay, strError, prev_script);
}

bool CAssetDB::ConnectBlock(const CBlock& block, const uint256& blockHash, int nHeight, bool fJustCheck, std::string& strError, const PrevScriptLookup& prev_script)
{
    LOCK(cs_assets);
    AssetOverlay overlay(db);
    for (size_t i = 0; i < block.vtx.size(); ++i) {
        if (!ValidateAndApplyTx(*block.vtx[i], i, nHeight, overlay, strError, prev_script)) {
            return false;
        }
    }
    if (fJustCheck) {
        return true;
    }
    CDBBatch batch(db);
    overlay.WriteToBatch(batch, blockHash);
    batch.Write(std::make_pair(DB_HEIGHT_HASH, static_cast<int32_t>(nHeight)), blockHash);
    batch.Write(DB_BEST_HEIGHT, static_cast<int32_t>(nHeight));
    if (!db.WriteBatch(batch, true)) {
        strError = "assetdb-write-failed";
        return false;
    }
    return true;
}

bool CAssetDB::DisconnectBlock(const uint256& blockHash, std::string& strError)
{
    LOCK(cs_assets);
    BlockAssetUndo undo;
    const bool has_undo = db.Read(std::make_pair(DB_UNDO, blockHash), undo);

    int32_t best_height = -1;
    uint256 tip_hash;
    const bool update_tip = db.Read(DB_BEST_HEIGHT, best_height) && best_height >= 0 &&
                            db.Read(std::make_pair(DB_HEIGHT_HASH, best_height), tip_hash) &&
                            tip_hash == blockHash;

    if (!has_undo && !update_tip) {
        return true;
    }

    CDBBatch batch(db);
    if (has_undo) {
        for (const auto& entry : undo.outpoints) {
            if (entry.had_prev) {
                batch.Write(std::make_pair(DB_OUTPOINT, entry.outpoint), entry.prev);
            } else {
                batch.Erase(std::make_pair(DB_OUTPOINT, entry.outpoint));
            }
        }
        for (const auto& entry : undo.handles) {
            if (entry.had_prev) {
                batch.Write(std::make_pair(DB_HANDLE, entry.handle), entry.prev);
            } else {
                batch.Erase(std::make_pair(DB_HANDLE, entry.handle));
            }
        }
        for (const auto& entry : undo.owners) {
            if (entry.had_prev) {
                batch.Write(std::make_pair(DB_OWNER, entry.owner_script), entry.prev);
            } else {
                batch.Erase(std::make_pair(DB_OWNER, entry.owner_script));
            }
        }
        for (const auto& entry : undo.collections) {
            if (entry.had_prev) {
                batch.Write(std::make_pair(DB_COLLECTION, entry.collection_id), entry.prev);
            } else {
                batch.Erase(std::make_pair(DB_COLLECTION, entry.collection_id));
            }
        }
        for (const auto& entry : undo.nfts) {
            if (entry.had_prev) {
                batch.Write(std::make_pair(DB_NFT, entry.nft_id), entry.prev);
            } else {
                batch.Erase(std::make_pair(DB_NFT, entry.nft_id));
            }
        }
        for (const auto& entry : undo.listings) {
            if (entry.had_prev) {
                batch.Write(std::make_pair(DB_LISTING, entry.nft_id), entry.prev);
            } else {
                batch.Erase(std::make_pair(DB_LISTING, entry.nft_id));
            }
        }
        for (const auto& entry : undo.profiles) {
            if (entry.had_prev) {
                batch.Write(std::make_pair(DB_PROFILE, entry.owner_script), entry.prev);
            } else {
                batch.Erase(std::make_pair(DB_PROFILE, entry.owner_script));
            }
        }
        batch.Erase(std::make_pair(DB_UNDO, blockHash));
    }
    if (update_tip) {
        batch.Erase(std::make_pair(DB_HEIGHT_HASH, best_height));
        batch.Write(DB_BEST_HEIGHT, static_cast<int32_t>(best_height - 1));
    }
    if (!db.WriteBatch(batch, true)) {
        strError = "assetdb-disconnect-failed";
        return false;
    }
    return true;
}

bool CAssetDB::ReconcileWithChain(int chainHeight,
                                  const std::function<uint256(int)>& getBlockHash,
                                  const std::function<bool(int, CBlock&)>& readBlock,
                                  std::string& strError)
{
    LOCK(cs_assets);
    int32_t best_height = -1;
    if (!db.Read(DB_BEST_HEIGHT, best_height)) {
        CDBBatch batch(db);
        for (int h = 0; h <= chainHeight; ++h) {
            batch.Write(std::make_pair(DB_HEIGHT_HASH, static_cast<int32_t>(h)), getBlockHash(h));
        }
        batch.Write(DB_BEST_HEIGHT, static_cast<int32_t>(chainHeight));
        return db.WriteBatch(batch, true);
    }

    while (best_height > chainHeight ||
           (best_height >= 0 && [&]() {
               uint256 stored;
               return db.Read(std::make_pair(DB_HEIGHT_HASH, best_height), stored) && stored != getBlockHash(best_height);
           }())) {
        uint256 stored;
        if (db.Read(std::make_pair(DB_HEIGHT_HASH, best_height), stored)) {
            if (!DisconnectBlock(stored, strError)) {
                return false;
            }
        } else {
            CDBBatch batch(db);
            batch.Write(DB_BEST_HEIGHT, static_cast<int32_t>(best_height - 1));
            if (!db.WriteBatch(batch, true)) return false;
        }
        best_height--;
    }

    for (int h = best_height + 1; h <= chainHeight; ++h) {
        CBlock block;
        if (!readBlock(h, block)) {
            strError = "assetdb-reconcile-read-block-failed";
            return false;
        }
        if (!ConnectBlock(block, getBlockHash(h), h, false, strError)) {
            return false;
        }
    }
    return true;
}

} // namespace assets
