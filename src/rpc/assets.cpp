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

UniValue NicknameRecordToJSON(const assets::NicknameRecord& rec)
{
    UniValue obj(UniValue::VOBJ);
    obj.pushKV("nickname", "@" + rec.nickname);
    obj.pushKV("name", rec.nickname);
    obj.pushKV("address", ScriptToAddressString(rec.owner_script));
    obj.pushKV("txid", rec.outpoint.hash.GetHex());
    obj.pushKV("vout", static_cast<int>(rec.outpoint.n));
    obj.pushKV("registered_height", rec.registered_height);
    obj.pushKV("updated_height", rec.updated_height);
    obj.pushKV("active", rec.active);
    return obj;
}

} // namespace

static RPCHelpMan checknickname()
{
    return RPCHelpMan{"checknickname",
        "\nCheck whether a Pudimcoin @nickname is valid and available for registration.\n",
        {
            {"nickname", RPCArg::Type::STR, RPCArg::Optional::NO, "The nickname to check (with or without leading '@')."},
        },
        RPCResult{
            RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::STR, "normalized", "Normalized lowercase nickname without '@'"},
                {RPCResult::Type::BOOL, "valid", "Whether the nickname syntax is valid"},
                {RPCResult::Type::BOOL, "available", "Whether the nickname is available for registration"},
                {RPCResult::Type::STR_AMOUNT, "burn_fee", "Required burn fee in PUDIM to register"},
            }
        },
        RPCExamples{
            HelpExampleCli("checknickname", "\"@rafael\"")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            const std::string norm = assets::NormalizeNickname(request.params[0].get_str());
            const bool valid = assets::IsValidNickname(norm);
            const bool available = valid && assets::g_assetdb && !assets::g_assetdb->NicknameExists(norm);

            UniValue res(UniValue::VOBJ);
            res.pushKV("normalized", norm);
            res.pushKV("valid", valid);
            res.pushKV("available", available);
            res.pushKV("burn_fee", ValueFromAmount(assets::NICKNAME_BURN_FEE));
            return res;
        },
    };
}

static RPCHelpMan getnickname()
{
    return RPCHelpMan{"getnickname",
        "\nResolve an active Pudimcoin @nickname to its current owner address and UTXO.\n",
        {
            {"nickname", RPCArg::Type::STR, RPCArg::Optional::NO, "The nickname to query (with or without leading '@')."},
        },
        RPCResult{
            RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::STR, "nickname", "Formatted @nickname"},
                {RPCResult::Type::STR, "name", "Normalized nickname"},
                {RPCResult::Type::STR, "address", "Current owner address"},
                {RPCResult::Type::STR_HEX, "txid", "Current asset UTXO txid"},
                {RPCResult::Type::NUM, "vout", "Current asset UTXO output index"},
                {RPCResult::Type::NUM, "registered_height", "Block height when first registered"},
                {RPCResult::Type::NUM, "updated_height", "Block height of latest update/transfer"},
                {RPCResult::Type::BOOL, "active", "Whether the nickname is active"},
            }
        },
        RPCExamples{
            HelpExampleCli("getnickname", "\"@rafael\"")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            const std::string norm = assets::NormalizeNickname(request.params[0].get_str());
            assets::NicknameRecord rec;
            if (!assets::g_assetdb->GetNickname(norm, rec)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Nickname not found or inactive");
            }
            return NicknameRecordToJSON(rec);
        },
    };
}

static RPCHelpMan listnicknames()
{
    return RPCHelpMan{"listnicknames",
        "\nList active registered Pudimcoin @nicknames.\n",
        {
            {"count", RPCArg::Type::NUM, /* default */ "100", "Maximum number of nicknames to return."},
            {"skip", RPCArg::Type::NUM, /* default */ "0", "Number of nicknames to skip."},
        },
        RPCResult{
            RPCResult::Type::ARR, "", "",
            {
                {RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::STR, "nickname", "Formatted @nickname"},
                        {RPCResult::Type::STR, "name", "Normalized nickname"},
                        {RPCResult::Type::STR, "address", "Current owner address"},
                        {RPCResult::Type::STR_HEX, "txid", "Current asset UTXO txid"},
                        {RPCResult::Type::NUM, "vout", "Current asset UTXO output index"},
                        {RPCResult::Type::NUM, "registered_height", "Block height when first registered"},
                        {RPCResult::Type::NUM, "updated_height", "Block height of latest update/transfer"},
                        {RPCResult::Type::BOOL, "active", "Whether the nickname is active"},
                    }
                }
            }
        },
        RPCExamples{
            HelpExampleCli("listnicknames", "50 0")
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
            for (const auto& rec : assets::g_assetdb->ListNicknames(static_cast<size_t>(count), static_cast<size_t>(skip))) {
                arr.push_back(NicknameRecordToJSON(rec));
            }
            return arr;
        },
    };
}

static const CRPCCommand commands[] =
{
    { "assets", "checknickname", &checknickname, {"nickname"} },
    { "assets", "getnickname",   &getnickname,   {"nickname"} },
    { "assets", "listnicknames", &listnicknames, {"count", "skip"} },
};

void RegisterAssetRPCCommands(CRPCTable& t)
{
    for (unsigned int vcidx = 0; vcidx < ARRAYLEN(commands); vcidx++) {
        t.appendCommand(commands[vcidx].name, &commands[vcidx]);
    }
}
