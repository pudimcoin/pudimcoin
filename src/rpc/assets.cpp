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
            const std::string norm = assets::NormalizeHandle(request.params[0].get_str());
            const bool valid = assets::IsValidHandle(norm);
            const bool available = valid && assets::g_assetdb && !assets::g_assetdb->HandleExists(norm);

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

static const CRPCCommand commands[] =
{
    { "assets", "checkhandle", &checkhandle, {"handle"} },
    { "assets", "gethandle",   &gethandle,   {"handle"} },
    { "assets", "listhandles", &listhandles, {"count", "skip"} },
};

void RegisterAssetRPCCommands(CRPCTable& t)
{
    for (unsigned int vcidx = 0; vcidx < ARRAYLEN(commands); vcidx++) {
        t.appendCommand(commands[vcidx].name, &commands[vcidx]);
    }
}
