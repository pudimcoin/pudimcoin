#include <assets/assetdb.h>
#include <assets/protocol.h>
#include <core_io.h>
#include <key_io.h>
#include <rpc/server.h>
#include <rpc/util.h>
#include <script/standard.h>
#include <util/moneystr.h>

#include <univalue.h>

namespace {

std::string ScriptToAddressString(const CScript& script)
{
    CTxDestination dest;
    if (ExtractDestination(script, dest)) {
        return EncodeDestination(dest);
    }
    return "";
}

UniValue HandleRecordToJSON(const assets::HandleRecord& rec)
{
    UniValue obj(UniValue::VOBJ);
    obj.pushKV("handle", "@" + rec.handle);
    obj.pushKV("name", rec.handle);
    obj.pushKV("address", ScriptToAddressString(rec.owner_script));
    obj.pushKV("txid", rec.outpoint.hash.GetHex());
    obj.pushKV("vout", static_cast<int>(rec.outpoint.n));
    obj.pushKV("registered_height", rec.registered_height);
    obj.pushKV("updated_height", rec.updated_height);
    obj.pushKV("active", rec.active);
    return obj;
}

UniValue CollectionRecordToJSON(const assets::CollectionRecord& rec)
{
    UniValue obj(UniValue::VOBJ);
    obj.pushKV("collection_id", rec.collection_id.GetHex());
    obj.pushKV("name", rec.name);
    obj.pushKV("description", rec.description);
    obj.pushKV("creator_address", ScriptToAddressString(rec.creator_script));
    obj.pushKV("max_supply", static_cast<int64_t>(rec.max_supply));
    obj.pushKV("minted_count", static_cast<int64_t>(rec.minted_count));
    obj.pushKV("txid", rec.outpoint.hash.GetHex());
    obj.pushKV("vout", static_cast<int>(rec.outpoint.n));
    obj.pushKV("created_height", rec.created_height);
    obj.pushKV("active", rec.active);
    return obj;
}

UniValue NftRecordToJSON(const assets::NftRecord& rec)
{
    UniValue obj(UniValue::VOBJ);
    obj.pushKV("nft_id", rec.nft_id.GetHex());
    obj.pushKV("collection_id", rec.collection_id.IsNull() ? "" : rec.collection_id.GetHex());
    obj.pushKV("name", rec.name);
    obj.pushKV("description", rec.description);
    obj.pushKV("uri", rec.uri);
    obj.pushKV("content_hash", rec.content_hash.IsNull() ? "" : rec.content_hash.GetHex());
    obj.pushKV("owner_address", ScriptToAddressString(rec.owner_script));
    obj.pushKV("creator_address", ScriptToAddressString(rec.creator_script));
    std::string owner_handle, creator_handle;
    if (assets::g_assetdb) {
        assets::g_assetdb->OwnerHasHandle(rec.owner_script, owner_handle);
        assets::g_assetdb->OwnerHasHandle(rec.creator_script, creator_handle);
    }
    obj.pushKV("owner_handle", owner_handle.empty() ? "" : "@" + owner_handle);
    obj.pushKV("creator_handle", creator_handle.empty() ? "" : "@" + creator_handle);
    assets::ListingRecord lst;
    obj.pushKV("listed", assets::g_assetdb && assets::g_assetdb->GetListing(rec.nft_id, lst));
    obj.pushKV("txid", rec.outpoint.hash.GetHex());
    obj.pushKV("vout", static_cast<int>(rec.outpoint.n));
    obj.pushKV("minted_height", rec.minted_height);
    obj.pushKV("updated_height", rec.updated_height);
    obj.pushKV("active", rec.active);
    return obj;
}

UniValue ListingRecordToJSON(const assets::ListingRecord& rec)
{
    UniValue obj(UniValue::VOBJ);
    obj.pushKV("nft_id", rec.nft_id.GetHex());
    obj.pushKV("seller_address", ScriptToAddressString(rec.seller_script));
    std::string seller_handle;
    if (assets::g_assetdb) {
        assets::g_assetdb->OwnerHasHandle(rec.seller_script, seller_handle);
    }
    obj.pushKV("seller_handle", seller_handle.empty() ? "" : "@" + seller_handle);
    obj.pushKV("price", ValueFromAmount(rec.price));
    obj.pushKV("listed_height", rec.listed_height);
    obj.pushKV("restricted", !rec.allowed_buyers.empty());

    UniValue buyers(UniValue::VARR);
    for (const CScript& s : rec.allowed_buyers) {
        UniValue b(UniValue::VOBJ);
        b.pushKV("address", ScriptToAddressString(s));
        std::string h;
        if (assets::g_assetdb) assets::g_assetdb->OwnerHasHandle(s, h);
        b.pushKV("handle", h.empty() ? "" : "@" + h);
        buyers.push_back(std::move(b));
    }
    obj.pushKV("allowed_buyers", std::move(buyers));

    assets::NftRecord nft;
    if (assets::g_assetdb && assets::g_assetdb->GetNft(rec.nft_id, nft)) {
        obj.pushKV("name", nft.name);
        obj.pushKV("description", nft.description);
        obj.pushKV("uri", nft.uri);
        obj.pushKV("content_hash", nft.content_hash.GetHex());
        obj.pushKV("collection_id", nft.collection_id.IsNull() ? "" : nft.collection_id.GetHex());
        std::string col_name;
        if (!nft.collection_id.IsNull()) {
            assets::CollectionRecord col;
            if (assets::g_assetdb->GetCollection(nft.collection_id, col)) col_name = col.name;
        }
        obj.pushKV("collection_name", col_name);
        obj.pushKV("creator_address", ScriptToAddressString(nft.creator_script));
        std::string creator_handle;
        assets::g_assetdb->OwnerHasHandle(nft.creator_script, creator_handle);
        obj.pushKV("creator_handle", creator_handle.empty() ? "" : "@" + creator_handle);
    }
    return obj;
}

} // namespace

static RPCHelpMan checkhandle()
{
    return RPCHelpMan{"checkhandle",
        "\nCheck whether a Pudimcoin @handle is valid and available for registration.\n",
        {
            {"handle", RPCArg::Type::STR, RPCArg::Optional::NO, "The handle to check (with or without leading '@')."},
        },
        RPCResult{
            RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::STR, "normalized", "Normalized lowercase handle without '@'"},
                {RPCResult::Type::BOOL, "valid", "Whether the handle syntax is valid"},
                {RPCResult::Type::BOOL, "available", "Whether the handle is available for registration"},
                {RPCResult::Type::STR_AMOUNT, "burn_fee", "Required burn fee in PUDIM to register"},
            }
        },
        RPCExamples{
            HelpExampleCli("checkhandle", "\"@rafael\"")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            const std::string norm = assets::NormalizeHandle(request.params[0].get_str());
            const bool valid = assets::IsValidHandle(norm);
            const bool available = valid && !assets::g_assetdb->HandleExists(norm);

            UniValue res(UniValue::VOBJ);
            res.pushKV("normalized", norm);
            res.pushKV("valid", valid);
            res.pushKV("available", available);
            res.pushKV("burn_fee", ValueFromAmount(assets::HANDLE_BURN_FEE));
            return res;
        },
    };
}

static RPCHelpMan gethandle()
{
    return RPCHelpMan{"gethandle",
        "\nResolve an active Pudimcoin @handle to its current owner address and UTXO.\n",
        {
            {"handle", RPCArg::Type::STR, RPCArg::Optional::NO, "The handle to query (with or without leading '@')."},
        },
        RPCResult{
            RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::STR, "handle", "Formatted @handle"},
                {RPCResult::Type::STR, "name", "Normalized handle"},
                {RPCResult::Type::STR, "address", "Current owner address"},
                {RPCResult::Type::STR_HEX, "txid", "Current asset UTXO txid"},
                {RPCResult::Type::NUM, "vout", "Current asset UTXO output index"},
                {RPCResult::Type::NUM, "registered_height", "Block height when first registered"},
                {RPCResult::Type::NUM, "updated_height", "Block height of latest update/transfer"},
                {RPCResult::Type::BOOL, "active", "Whether the handle is active"},
            }
        },
        RPCExamples{
            HelpExampleCli("gethandle", "\"@rafael\"")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            const std::string norm = assets::NormalizeHandle(request.params[0].get_str());
            assets::HandleRecord rec;
            if (!assets::g_assetdb->GetHandle(norm, rec)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Handle not found or inactive");
            }
            return HandleRecordToJSON(rec);
        },
    };
}

static RPCHelpMan listhandles()
{
    return RPCHelpMan{"listhandles",
        "\nList active registered Pudimcoin @handles.\n",
        {
            {"count", RPCArg::Type::NUM, /* default */ "100", "Maximum number of handles to return."},
            {"skip", RPCArg::Type::NUM, /* default */ "0", "Number of handles to skip."},
        },
        RPCResult{
            RPCResult::Type::ARR, "", "",
            {
                {RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::STR, "handle", "Formatted @handle"},
                        {RPCResult::Type::STR, "name", "Normalized handle"},
                        {RPCResult::Type::STR, "address", "Current owner address"},
                        {RPCResult::Type::STR_HEX, "txid", "Current asset UTXO txid"},
                        {RPCResult::Type::NUM, "vout", "Current asset UTXO output index"},
                        {RPCResult::Type::NUM, "registered_height", "Block height when first registered"},
                        {RPCResult::Type::NUM, "updated_height", "Block height of latest update/transfer"},
                        {RPCResult::Type::BOOL, "active", "Whether the handle is active"},
                    }
                }
            }
        },
        RPCExamples{
            HelpExampleCli("listhandles", "50 0")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            const int64_t count = request.params[0].isNull() ? 100 : request.params[0].get_int64();
            const int64_t skip = request.params[1].isNull() ? 0 : request.params[1].get_int64();
            if (count < 0 || skip < 0) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Negative count or skip");
            }

            UniValue arr(UniValue::VARR);
            for (const auto& rec : assets::g_assetdb->ListHandles(static_cast<size_t>(count), static_cast<size_t>(skip))) {
                arr.push_back(HandleRecordToJSON(rec));
            }
            return arr;
        },
    };
}

static RPCHelpMan getcollection()
{
    return RPCHelpMan{"getcollection",
        "\nQuery details of an active Pudimcoin NFT collection.\n",
        {
            {"collection_id", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The collection ID (creation txid)."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("getcollection", "\"<collection_id>\"")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            const uint256 id = ParseHashV(request.params[0], "collection_id");
            assets::CollectionRecord rec;
            if (!assets::g_assetdb->GetCollection(id, rec)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Collection not found");
            }
            return CollectionRecordToJSON(rec);
        },
    };
}

static RPCHelpMan listcollections()
{
    return RPCHelpMan{"listcollections",
        "\nList active Pudimcoin NFT collections.\n",
        {
            {"count", RPCArg::Type::NUM, /* default */ "100", "Maximum number of collections to return."},
            {"skip", RPCArg::Type::NUM, /* default */ "0", "Number of collections to skip."},
        },
        RPCResult{RPCResult::Type::ARR, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("listcollections", "50 0")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            const int64_t count = request.params[0].isNull() ? 100 : request.params[0].get_int64();
            const int64_t skip = request.params[1].isNull() ? 0 : request.params[1].get_int64();
            if (count < 0 || skip < 0) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Negative count or skip");
            }
            UniValue arr(UniValue::VARR);
            for (const auto& rec : assets::g_assetdb->ListCollections(static_cast<size_t>(count), static_cast<size_t>(skip))) {
                arr.push_back(CollectionRecordToJSON(rec));
            }
            return arr;
        },
    };
}

static RPCHelpMan getnft()
{
    return RPCHelpMan{"getnft",
        "\nQuery details of an active Pudimcoin NFT.\n",
        {
            {"nft_id", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The NFT ID (mint txid)."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("getnft", "\"<nft_id>\"")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            const uint256 id = ParseHashV(request.params[0], "nft_id");
            assets::NftRecord rec;
            if (!assets::g_assetdb->GetNft(id, rec)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "NFT not found or burned");
            }
            return NftRecordToJSON(rec);
        },
    };
}

static RPCHelpMan listnfts()
{
    return RPCHelpMan{"listnfts",
        "\nList active Pudimcoin NFTs, optionally filtered by collection_id.\n",
        {
            {"count", RPCArg::Type::NUM, /* default */ "100", "Maximum number of NFTs to return."},
            {"skip", RPCArg::Type::NUM, /* default */ "0", "Number of NFTs to skip."},
            {"collection_id", RPCArg::Type::STR_HEX, RPCArg::Optional::OMITTED, "Optional collection ID filter."},
        },
        RPCResult{RPCResult::Type::ARR, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("listnfts", "50 0")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            const int64_t count = request.params[0].isNull() ? 100 : request.params[0].get_int64();
            const int64_t skip = request.params[1].isNull() ? 0 : request.params[1].get_int64();
            if (count < 0 || skip < 0) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Negative count or skip");
            }
            uint256 col_filter;
            if (!request.params[2].isNull() && !request.params[2].get_str().empty()) {
                col_filter = ParseHashV(request.params[2], "collection_id");
            }
            UniValue arr(UniValue::VARR);
            for (const auto& rec : assets::g_assetdb->ListNfts(static_cast<size_t>(count), static_cast<size_t>(skip), col_filter)) {
                arr.push_back(NftRecordToJSON(rec));
            }
            return arr;
        },
    };
}

static RPCHelpMan getlisting()
{
    return RPCHelpMan{"getlisting",
        "\nQuery details of an active NFT marketplace listing.\n",
        {
            {"nft_id", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The NFT ID."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("getlisting", "\"<nft_id>\"")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            const uint256 id = ParseHashV(request.params[0], "nft_id");
            assets::ListingRecord rec;
            if (!assets::g_assetdb->GetListing(id, rec)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "NFT is not listed for sale");
            }
            return ListingRecordToJSON(rec);
        },
    };
}

static RPCHelpMan listlistings()
{
    return RPCHelpMan{"listlistings",
        "\nList all active NFT marketplace listings on-chain.\n",
        {
            {"count", RPCArg::Type::NUM, /* default */ "100", "Maximum number of listings to return."},
            {"skip", RPCArg::Type::NUM, /* default */ "0", "Number of listings to skip."},
        },
        RPCResult{RPCResult::Type::ARR, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("listlistings", "50 0")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            const int64_t count = request.params[0].isNull() ? 100 : request.params[0].get_int64();
            const int64_t skip = request.params[1].isNull() ? 0 : request.params[1].get_int64();
            if (count < 0 || skip < 0) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Negative count or skip");
            }
            UniValue arr(UniValue::VARR);
            for (const auto& rec : assets::g_assetdb->ListListings(static_cast<size_t>(count), static_cast<size_t>(skip))) {
                arr.push_back(ListingRecordToJSON(rec));
            }
            return arr;
        },
    };
}

static RPCHelpMan getprofile()
{
    return RPCHelpMan{"getprofile",
        "\nQuery a Pudimcoin user profile by @handle or address, including bio, owned NFTs, and collections.\n",
        {
            {"query", RPCArg::Type::STR, RPCArg::Optional::NO, "The user's @handle or Pudimcoin address."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("getprofile", "\"@alice\"")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            const std::string query = request.params[0].get_str();
            if (query.empty()) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Query cannot be empty");
            }

            CScript owner_script;
            std::string address;
            std::string handle;
            bool has_handle = false;

            if (query[0] == '@') {
                assets::HandleRecord hrec;
                if (!assets::g_assetdb->GetHandle(query, hrec)) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Handle not found: " + query);
                }
                owner_script = hrec.owner_script;
                address = ScriptToAddressString(owner_script);
                handle = hrec.handle;
                has_handle = true;
            } else {
                CTxDestination dest = DecodeDestination(query);
                if (IsValidDestination(dest)) {
                    owner_script = GetScriptForDestination(dest);
                    address = EncodeDestination(dest);
                    if (assets::g_assetdb->OwnerHasHandle(owner_script, handle) && !handle.empty()) {
                        has_handle = true;
                    }
                } else {
                    assets::HandleRecord hrec;
                    if (!assets::g_assetdb->GetHandle(query, hrec)) {
                        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "User not found (invalid address or unknown handle): " + query);
                    }
                    owner_script = hrec.owner_script;
                    address = ScriptToAddressString(owner_script);
                    handle = hrec.handle;
                    has_handle = true;
                }
            }

            std::string bio;
            int32_t bio_updated_height = 0;
            assets::ProfileRecord prof;
            if (assets::g_assetdb->GetProfile(owner_script, prof)) {
                bio = prof.bio;
                bio_updated_height = prof.updated_height;
            }

            UniValue nfts(UniValue::VARR);
            for (const auto& rec : assets::g_assetdb->ListNfts(10000, 0)) {
                if (rec.owner_script != owner_script) continue;
                UniValue item = NftRecordToJSON(rec);
                if (!rec.collection_id.IsNull()) {
                    assets::CollectionRecord col;
                    if (assets::g_assetdb->GetCollection(rec.collection_id, col)) {
                        item.pushKV("collection_name", col.name);
                    }
                }
                assets::ListingRecord lst;
                if (assets::g_assetdb->GetListing(rec.nft_id, lst)) {
                    item.pushKV("listing_price", ValueFromAmount(lst.price));
                    item.pushKV("listing_restricted", !lst.allowed_buyers.empty());
                }
                nfts.push_back(std::move(item));
            }

            UniValue collections(UniValue::VARR);
            for (const auto& col : assets::g_assetdb->ListCollections(10000, 0)) {
                if (col.creator_script != owner_script) continue;
                collections.push_back(CollectionRecordToJSON(col));
            }

            UniValue res(UniValue::VOBJ);
            res.pushKV("address", address);
            res.pushKV("handle", has_handle ? "@" + handle : "");
            res.pushKV("has_handle", has_handle);
            res.pushKV("bio", bio);
            res.pushKV("bio_updated_height", bio_updated_height);
            res.pushKV("nft_count", static_cast<int64_t>(nfts.size()));
            res.pushKV("nfts", std::move(nfts));
            res.pushKV("collections", std::move(collections));
            return res;
        },
    };
}

static RPCHelpMan searchusers()
{
    return RPCHelpMan{"searchusers",
        "\nSearch Pudimcoin users by @handle substring or exact address.\n",
        {
            {"query", RPCArg::Type::STR, /* default */ "\"\"", "Optional handle substring or Pudimcoin address."},
            {"count", RPCArg::Type::NUM, /* default */ "30", "Maximum number of results to return."},
        },
        RPCResult{RPCResult::Type::ARR, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("searchusers", "\"ali\" 20")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            const std::string query = request.params[0].isNull() ? "" : request.params[0].get_str();
            const int64_t count = request.params[1].isNull() ? 30 : request.params[1].get_int64();
            if (count < 0) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Negative count");
            }

            const auto all_nfts = assets::g_assetdb->ListNfts(10000, 0);
            std::map<CScript, int64_t> nft_counts;
            for (const auto& nft : all_nfts) {
                nft_counts[nft.owner_script]++;
            }

            UniValue arr(UniValue::VARR);
            if (!query.empty() && query[0] != '@') {
                CTxDestination dest = DecodeDestination(query);
                if (IsValidDestination(dest)) {
                    const CScript script = GetScriptForDestination(dest);
                    std::string h;
                    const bool has_h = assets::g_assetdb->OwnerHasHandle(script, h) && !h.empty();
                    std::string bio;
                    assets::ProfileRecord prof;
                    if (assets::g_assetdb->GetProfile(script, prof)) bio = prof.bio;
                    UniValue obj(UniValue::VOBJ);
                    obj.pushKV("handle", has_h ? "@" + h : "");
                    obj.pushKV("address", EncodeDestination(dest));
                    obj.pushKV("bio", bio);
                    obj.pushKV("nft_count", nft_counts[script]);
                    arr.push_back(std::move(obj));
                    return arr;
                }
            }

            for (const auto& rec : assets::g_assetdb->SearchHandles(query, static_cast<size_t>(count))) {
                std::string bio;
                assets::ProfileRecord prof;
                if (assets::g_assetdb->GetProfile(rec.owner_script, prof)) {
                    bio = prof.bio;
                }
                UniValue obj(UniValue::VOBJ);
                obj.pushKV("handle", "@" + rec.handle);
                obj.pushKV("address", ScriptToAddressString(rec.owner_script));
                obj.pushKV("bio", bio);
                obj.pushKV("nft_count", nft_counts[rec.owner_script]);
                arr.push_back(std::move(obj));
            }
            return arr;
        },
    };
}

static const CRPCCommand commands[] =
{
    { "assets", "checkhandle",     &checkhandle,     {"handle"} },
    { "assets", "gethandle",       &gethandle,       {"handle"} },
    { "assets", "listhandles",     &listhandles,     {"count", "skip"} },
    { "assets", "getcollection",   &getcollection,   {"collection_id"} },
    { "assets", "listcollections", &listcollections, {"count", "skip"} },
    { "assets", "getnft",          &getnft,          {"nft_id"} },
    { "assets", "listnfts",        &listnfts,        {"count", "skip", "collection_id"} },
    { "assets", "getlisting",      &getlisting,      {"nft_id"} },
    { "assets", "listlistings",    &listlistings,    {"count", "skip"} },
    { "assets", "getprofile",      &getprofile,      {"query"} },
    { "assets", "searchusers",     &searchusers,     {"query", "count"} },
};

void RegisterAssetRPCCommands(CRPCTable& t)
{
    for (unsigned int vcidx = 0; vcidx < ARRAYLEN(commands); vcidx++) {
        t.appendCommand(commands[vcidx].name, &commands[vcidx]);
    }
}
