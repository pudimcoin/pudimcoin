#include <assets/assetdb.h>

#include <util/system.h>

#include <map>
#include <set>
#include <utility>

namespace assets {

static constexpr char DB_OUTPOINT = 'u';
static constexpr char DB_HANDLE = 'n';
static constexpr char DB_OWNER = 'o';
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
    std::map<COutPoint, std::pair<bool, OutPointAsset>> m_orig_outpoints;
    std::map<std::string, std::pair<bool, HandleRecord>> m_orig_handles;
    std::map<CScript, std::pair<bool, std::string>> m_orig_owners;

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

        if (!m_orig_outpoints.empty() || !m_orig_handles.empty() || !m_orig_owners.empty()) {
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
            batch.Write(std::make_pair(DB_UNDO, blockHash), undo);
        }
    }
};

bool ValidateAndApplyTx(const CTransaction& tx, int nHeight, AssetOverlay& overlay, std::string& strError)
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

bool CAssetDB::CheckTransaction(const CTransaction& tx, std::string& strError) const
{
    LOCK(cs_assets);
    AssetOverlay overlay(db);
    return ValidateAndApplyTx(tx, 0, overlay, strError);
}

bool CAssetDB::ConnectBlock(const CBlock& block, const uint256& blockHash, int nHeight, bool fJustCheck, std::string& strError)
{
    LOCK(cs_assets);
    AssetOverlay overlay(db);
    for (const auto& tx : block.vtx) {
        if (!ValidateAndApplyTx(*tx, nHeight, overlay, strError)) {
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
