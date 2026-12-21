#include <assets/assetdb.h>

#include <util/system.h>

#include <map>
#include <set>
#include <utility>

namespace assets {

static constexpr char DB_OUTPOINT = 'u';
static constexpr char DB_NICKNAME = 'n';
static constexpr char DB_UNDO = 'r';

std::unique_ptr<CAssetDB> g_assetdb;

namespace {

// Overlay em memoria sobre CAssetDB para validar blocos/transacoes atomicamente antes de gravar no LevelDB.
class AssetOverlay {
private:
    const CDBWrapper& m_db;
    std::map<COutPoint, std::pair<bool, OutPointAsset>> m_outpoints;
    std::map<std::string, std::pair<bool, NicknameRecord>> m_nicknames;
    std::map<COutPoint, std::pair<bool, OutPointAsset>> m_orig_outpoints;
    std::map<std::string, std::pair<bool, NicknameRecord>> m_orig_nicknames;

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

    bool GetNickname(const std::string& nickname, NicknameRecord& out) const
    {
        auto it = m_nicknames.find(nickname);
        if (it != m_nicknames.end()) {
            if (!it->second.first) return false;
            out = it->second.second;
            return true;
        }
        return m_db.Read(std::make_pair(DB_NICKNAME, nickname), out);
    }

    void SnapshotOutPoint(const COutPoint& outpoint)
    {
        if (m_orig_outpoints.count(outpoint) == 0) {
            OutPointAsset prev;
            bool exists = m_db.Read(std::make_pair(DB_OUTPOINT, outpoint), prev);
            m_orig_outpoints[outpoint] = std::make_pair(exists, prev);
        }
    }

    void SnapshotNickname(const std::string& nickname)
    {
        if (m_orig_nicknames.count(nickname) == 0) {
            NicknameRecord prev;
            bool exists = m_db.Read(std::make_pair(DB_NICKNAME, nickname), prev);
            m_orig_nicknames[nickname] = std::make_pair(exists, prev);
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

    void SetNickname(const std::string& nickname, const NicknameRecord& rec)
    {
        SnapshotNickname(nickname);
        m_nicknames[nickname] = std::make_pair(true, rec);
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
        for (const auto& kv : m_nicknames) {
            if (kv.second.first) {
                batch.Write(std::make_pair(DB_NICKNAME, kv.first), kv.second.second);
            } else {
                batch.Erase(std::make_pair(DB_NICKNAME, kv.first));
            }
        }

        if (!m_orig_outpoints.empty() || !m_orig_nicknames.empty()) {
            BlockAssetUndo undo;
            undo.outpoints.reserve(m_orig_outpoints.size());
            for (const auto& kv : m_orig_outpoints) {
                OutPointUndoEntry entry;
                entry.outpoint = kv.first;
                entry.had_prev = kv.second.first;
                entry.prev = kv.second.second;
                undo.outpoints.push_back(std::move(entry));
            }
            undo.nicknames.reserve(m_orig_nicknames.size());
            for (const auto& kv : m_orig_nicknames) {
                NicknameUndoEntry entry;
                entry.nickname = kv.first;
                entry.had_prev = kv.second.first;
                entry.prev = kv.second.second;
                undo.nicknames.push_back(std::move(entry));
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
        case AssetOpCode::NICK_REGISTER: {
            if (!spent_assets.empty()) {
                strError = "bad-nick-register: cannot spend existing asset UTXO";
                return false;
            }
            if (tx.vout.size() < 2) {
                strError = "bad-nick-register: missing owner asset output";
                return false;
            }
            if (tx.vout[0].nValue < NICKNAME_BURN_FEE) {
                strError = "bad-nick-register: insufficient burn fee";
                return false;
            }
            if (tx.vout[1].nValue != ASSET_UTXO_VALUE || tx.vout[1].scriptPubKey.IsUnspendable()) {
                strError = "bad-nick-register: invalid asset output value or script";
                return false;
            }

            NicknameRecord existing;
            if (overlay.GetNickname(payload.nickname, existing) && existing.active) {
                strError = "bad-nick-register: nickname already registered";
                return false;
            }

            COutPoint new_outpoint(tx.GetHash(), 1);
            OutPointAsset new_asset;
            new_asset.type = static_cast<uint8_t>(AssetType::NICKNAME);
            new_asset.id = payload.nickname;

            NicknameRecord rec;
            rec.nickname = payload.nickname;
            rec.outpoint = new_outpoint;
            rec.owner_script = tx.vout[1].scriptPubKey;
            rec.registered_height = nHeight;
            rec.updated_height = nHeight;
            rec.active = true;

            overlay.SetOutPoint(new_outpoint, new_asset);
            overlay.SetNickname(payload.nickname, rec);
            return true;
        }

        case AssetOpCode::NICK_TRANSFER: {
            if (spent_assets.size() != 1 ||
                spent_assets[0].second.type != static_cast<uint8_t>(AssetType::NICKNAME) ||
                spent_assets[0].second.id != payload.nickname) {
                strError = "bad-nick-transfer: must spend exact nickname UTXO";
                return false;
            }
            if (tx.vout.size() < 2) {
                strError = "bad-nick-transfer: missing destination asset output";
                return false;
            }
            if (tx.vout[1].nValue != ASSET_UTXO_VALUE || tx.vout[1].scriptPubKey.IsUnspendable()) {
                strError = "bad-nick-transfer: invalid destination output value or script";
                return false;
            }

            NicknameRecord rec;
            if (!overlay.GetNickname(payload.nickname, rec) || !rec.active || rec.outpoint != spent_assets[0].first) {
                strError = "bad-nick-transfer: nickname state mismatch";
                return false;
            }

            COutPoint new_outpoint(tx.GetHash(), 1);
            overlay.EraseOutPoint(spent_assets[0].first);
            overlay.SetOutPoint(new_outpoint, spent_assets[0].second);

            rec.outpoint = new_outpoint;
            rec.owner_script = tx.vout[1].scriptPubKey;
            rec.updated_height = nHeight;
            overlay.SetNickname(payload.nickname, rec);
            return true;
        }

        case AssetOpCode::NICK_BURN: {
            if (spent_assets.size() != 1 ||
                spent_assets[0].second.type != static_cast<uint8_t>(AssetType::NICKNAME) ||
                spent_assets[0].second.id != payload.nickname) {
                strError = "bad-nick-burn: must spend exact nickname UTXO";
                return false;
            }

            NicknameRecord rec;
            if (!overlay.GetNickname(payload.nickname, rec) || !rec.active || rec.outpoint != spent_assets[0].first) {
                strError = "bad-nick-burn: nickname state mismatch";
                return false;
            }

            overlay.EraseOutPoint(spent_assets[0].first);
            rec.outpoint.SetNull();
            rec.owner_script.clear();
            rec.updated_height = nHeight;
            rec.active = false;
            overlay.SetNickname(payload.nickname, rec);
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

bool CAssetDB::ReadNicknameLocked(const std::string& nickname, NicknameRecord& out) const
{
    return db.Read(std::make_pair(DB_NICKNAME, nickname), out);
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

bool CAssetDB::GetNickname(const std::string& nickname, NicknameRecord& out) const
{
    LOCK(cs_assets);
    const std::string norm = NormalizeNickname(nickname);
    return ReadNicknameLocked(norm, out) && out.active;
}

bool CAssetDB::NicknameExists(const std::string& nickname) const
{
    NicknameRecord rec;
    return GetNickname(nickname, rec);
}

std::vector<NicknameRecord> CAssetDB::ListNicknames(size_t count, size_t skip) const
{
    LOCK(cs_assets);
    std::vector<NicknameRecord> result;
    std::unique_ptr<CDBIterator> pcursor(db.NewIterator());
    pcursor->Seek(std::make_pair(DB_NICKNAME, std::string()));
    size_t seen = 0;
    while (pcursor->Valid()) {
        std::pair<char, std::string> key;
        if (!pcursor->GetKey(key) || key.first != DB_NICKNAME) {
            break;
        }
        NicknameRecord rec;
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

std::vector<NicknameRecord> CAssetDB::ListNicknamesByOwner(const CScript& owner_script) const
{
    LOCK(cs_assets);
    std::vector<NicknameRecord> result;
    std::unique_ptr<CDBIterator> pcursor(db.NewIterator());
    pcursor->Seek(std::make_pair(DB_NICKNAME, std::string()));
    while (pcursor->Valid()) {
        std::pair<char, std::string> key;
        if (!pcursor->GetKey(key) || key.first != DB_NICKNAME) {
            break;
        }
        NicknameRecord rec;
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
    if (!db.Read(std::make_pair(DB_UNDO, blockHash), undo)) {
        return true;
    }
    CDBBatch batch(db);
    for (const auto& entry : undo.outpoints) {
        if (entry.had_prev) {
            batch.Write(std::make_pair(DB_OUTPOINT, entry.outpoint), entry.prev);
        } else {
            batch.Erase(std::make_pair(DB_OUTPOINT, entry.outpoint));
        }
    }
    for (const auto& entry : undo.nicknames) {
        if (entry.had_prev) {
            batch.Write(std::make_pair(DB_NICKNAME, entry.nickname), entry.prev);
        } else {
            batch.Erase(std::make_pair(DB_NICKNAME, entry.nickname));
        }
    }
    batch.Erase(std::make_pair(DB_UNDO, blockHash));
    if (!db.WriteBatch(batch, true)) {
        strError = "assetdb-disconnect-failed";
        return false;
    }
    return true;
}

} // namespace assets
