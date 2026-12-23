// Copyright (c) 2010 Satoshi Nakamoto
// Copyright (c) 2009-2020 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <amount.h>
#include <assets/assetdb.h>
#include <assets/protocol.h>
#include <core_io.h>
#include <interfaces/chain.h>
#include <key_io.h>
#include <node/context.h>
#include <optional.h>
#include <outputtype.h>
#include <policy/feerate.h>
#include <policy/fees.h>
#include <policy/policy.h>
#include <policy/rbf.h>
#include <rpc/rawtransaction_util.h>
#include <rpc/server.h>
#include <rpc/util.h>
#include <script/descriptor.h>
#include <script/sign.h>
#include <util/bip32.h>
#include <util/fees.h>
#include <util/message.h> // For MessageSign()
#include <util/moneystr.h>
#include <util/ref.h>
#include <util/string.h>
#include <util/system.h>
#include <util/translation.h>
#include <util/url.h>
#include <util/vector.h>
#include <wallet/coincontrol.h>
#include <wallet/context.h>
#include <wallet/feebumper.h>
#include <wallet/load.h>
#include <wallet/rpcwallet.h>
#include <wallet/txlist.h>
#include <wallet/wallet.h>
#include <wallet/walletdb.h>
#include <wallet/walletutil.h>

#include <stdint.h>

#include <univalue.h>


using interfaces::FoundBlock;

static const std::string WALLET_ENDPOINT_BASE = "/wallet/";
static const std::string HELP_REQUIRING_PASSPHRASE{"\nRequires wallet passphrase to be set with walletpassphrase call if wallet is encrypted.\n"};

static inline bool GetAvoidReuseFlag(const CWallet* const pwallet, const UniValue& param) {
    bool can_avoid_reuse = pwallet->IsWalletFlagSet(WALLET_FLAG_AVOID_REUSE);
    bool avoid_reuse = param.isNull() ? can_avoid_reuse : param.get_bool();

    if (avoid_reuse && !can_avoid_reuse) {
        throw JSONRPCError(RPC_WALLET_ERROR, "wallet does not have the \"avoid reuse\" feature enabled");
    }

    return avoid_reuse;
}


/** Used by RPC commands that have an include_watchonly parameter.
 *  We default to true for watchonly wallets if include_watchonly isn't
 *  explicitly set.
 */
static bool ParseIncludeWatchonly(const UniValue& include_watchonly, const CWallet& pwallet)
{
    if (include_watchonly.isNull()) {
        // if include_watchonly isn't explicitly set, then check if we have a watchonly wallet
        return pwallet.IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS);
    }

    // otherwise return whatever include_watchonly was set to
    return include_watchonly.get_bool();
}


/** Checks if a CKey is in the given CWallet compressed or otherwise*/
bool HaveKey(const SigningProvider& wallet, const CKey& key)
{
    CKey key2;
    key2.Set(key.begin(), key.end(), !key.IsCompressed());
    return wallet.HaveKey(key.GetPubKey().GetID()) || wallet.HaveKey(key2.GetPubKey().GetID());
}

bool GetWalletNameFromJSONRPCRequest(const JSONRPCRequest& request, std::string& wallet_name)
{
    if (URL_DECODE && request.URI.substr(0, WALLET_ENDPOINT_BASE.size()) == WALLET_ENDPOINT_BASE) {
        // wallet endpoint was used
        wallet_name = URL_DECODE(request.URI.substr(WALLET_ENDPOINT_BASE.size()));
        return true;
    }
    return false;
}

std::shared_ptr<CWallet> GetWalletForJSONRPCRequest(const JSONRPCRequest& request)
{
    CHECK_NONFATAL(!request.fHelp);
    std::string wallet_name;
    if (GetWalletNameFromJSONRPCRequest(request, wallet_name)) {
        std::shared_ptr<CWallet> pwallet = GetWallet(wallet_name);
        if (!pwallet) throw JSONRPCError(RPC_WALLET_NOT_FOUND, "Requested wallet does not exist or is not loaded");
        return pwallet;
    }

    std::vector<std::shared_ptr<CWallet>> wallets = GetWallets();
    if (wallets.size() == 1) {
        return wallets[0];
    }

    if (wallets.empty()) {
        throw JSONRPCError(
            RPC_WALLET_NOT_FOUND, "No wallet is loaded. Load a wallet using loadwallet or create a new one with createwallet. (Note: A default wallet is no longer automatically created)");
    }
    throw JSONRPCError(RPC_WALLET_NOT_SPECIFIED,
        "Wallet file not specified (must request wallet RPC through /wallet/<filename> uri-path).");
}

void EnsureWalletIsUnlocked(const CWallet* pwallet)
{
    if (pwallet->IsLocked()) {
        throw JSONRPCError(RPC_WALLET_UNLOCK_NEEDED, "Error: Please enter the wallet passphrase with walletpassphrase first.");
    }
}

WalletContext& EnsureWalletContext(const util::Ref& context)
{
    if (!context.Has<WalletContext>()) {
        throw JSONRPCError(RPC_INTERNAL_ERROR, "Wallet context not found");
    }
    return context.Get<WalletContext>();
}

// also_create should only be set to true only when the RPC is expected to add things to a blank wallet and make it no longer blank
LegacyScriptPubKeyMan& EnsureLegacyScriptPubKeyMan(CWallet& wallet, bool also_create)
{
    LegacyScriptPubKeyMan* spk_man = wallet.GetLegacyScriptPubKeyMan();
    if (!spk_man && also_create) {
        spk_man = wallet.GetOrCreateLegacyScriptPubKeyMan();
    }
    if (!spk_man) {
        throw JSONRPCError(RPC_WALLET_ERROR, "This type of wallet does not support this command");
    }
    return *spk_man;
}

static void WalletTxToJSON(interfaces::Chain& chain, const CWalletTx& wtx, UniValue& entry)
{
    int confirms = wtx.GetDepthInMainChain();
    entry.pushKV("confirmations", confirms);
    if (wtx.IsCoinBase())
        entry.pushKV("generated", true);
    if (confirms > 0)
    {
        entry.pushKV("blockhash", wtx.m_confirm.hashBlock.GetHex());
        entry.pushKV("blockheight", wtx.m_confirm.block_height);
        entry.pushKV("blockindex", wtx.m_confirm.nIndex);
        int64_t block_time;
        CHECK_NONFATAL(chain.findBlock(wtx.m_confirm.hashBlock, FoundBlock().time(block_time)));
        entry.pushKV("blocktime", block_time);
    } else {
        entry.pushKV("trusted", wtx.IsTrusted());
    }
    uint256 hash = wtx.GetHash();
    entry.pushKV("txid", hash.GetHex());
    UniValue conflicts(UniValue::VARR);
    for (const uint256& conflict : wtx.GetConflicts())
        conflicts.push_back(conflict.GetHex());
    entry.pushKV("walletconflicts", conflicts);
    entry.pushKV("time", wtx.GetTxTime());
    entry.pushKV("timereceived", (int64_t)wtx.nTimeReceived);
    
    if (wtx.mweb_wtx_info) {
        UniValue partial_mweb(UniValue::VOBJ);

        if (wtx.mweb_wtx_info->received_coin) {
            UniValue received_entry(UniValue::VOBJ);
            const mw::Coin& received = *wtx.mweb_wtx_info->received_coin;
            received_entry.pushKV("output_id", received.output_id.ToHex());
            received_entry.pushKV("amount", received.amount);
            partial_mweb.pushKV("received", received_entry);
        }

        if (wtx.mweb_wtx_info->spent_input) {
            UniValue spent_entry(UniValue::VOBJ);
            spent_entry.pushKV("output_id", wtx.mweb_wtx_info->spent_input->ToHex());
            partial_mweb.pushKV("spent", spent_entry);
        }

        entry.pushKV("partial_mweb", partial_mweb);
    }

    // Add opt-in RBF status
    std::string rbfStatus = "no";
    if (confirms <= 0) {
        RBFTransactionState rbfState = chain.isRBFOptIn(*wtx.tx);
        if (rbfState == RBFTransactionState::UNKNOWN)
            rbfStatus = "unknown";
        else if (rbfState == RBFTransactionState::REPLACEABLE_BIP125)
            rbfStatus = "yes";
    }
    entry.pushKV("bip125-replaceable", rbfStatus);

    for (const std::pair<const std::string, std::string>& item : wtx.mapValue)
        entry.pushKV(item.first, item.second);
}

static std::string LabelFromValue(const UniValue& value)
{
    std::string label = value.get_str();
    if (label == "*")
        throw JSONRPCError(RPC_WALLET_INVALID_LABEL_NAME, "Invalid label name");
    return label;
}

/**
 * Update coin control with fee estimation based on the given parameters
 *
 * @param[in]     wallet            Wallet reference
 * @param[in,out] cc                Coin control to be updated
 * @param[in]     conf_target       UniValue integer; confirmation target in blocks, values between 1 and 1008 are valid per policy/fees.h;
 * @param[in]     estimate_mode     UniValue string; fee estimation mode, valid values are "unset", "economical" or "conservative";
 * @param[in]     fee_rate          UniValue real; fee rate in sat/vB;
 *                                      if present, both conf_target and estimate_mode must either be null, or "unset"
 * @param[in]     override_min_fee  bool; whether to set fOverrideFeeRate to true to disable minimum fee rate checks and instead
 *                                      verify only that fee_rate is greater than 0
 * @throws a JSONRPCError if conf_target, estimate_mode, or fee_rate contain invalid values or are in conflict
 */
static void SetFeeEstimateMode(const CWallet& wallet, CCoinControl& cc, const UniValue& conf_target, const UniValue& estimate_mode, const UniValue& fee_rate, bool override_min_fee)
{
    if (!fee_rate.isNull()) {
        if (!conf_target.isNull()) {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Cannot specify both conf_target and fee_rate. Please provide either a confirmation target in blocks for automatic fee estimation, or an explicit fee rate.");
        }
        if (!estimate_mode.isNull() && estimate_mode.get_str() != "unset") {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Cannot specify both estimate_mode and fee_rate");
        }
        cc.m_feerate = CFeeRate(AmountFromValue(fee_rate), COIN, 0);
        if (override_min_fee) cc.fOverrideFeeRate = true;
        // Default RBF to true for explicit fee_rate, if unset.
        if (cc.m_signal_bip125_rbf == nullopt) cc.m_signal_bip125_rbf = true;
        return;
    }
    if (!estimate_mode.isNull() && !FeeModeFromString(estimate_mode.get_str(), cc.m_fee_mode)) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, InvalidEstimateModeErrorMessage());
    }
    if (!conf_target.isNull()) {
        cc.m_confirm_target = ParseConfirmTarget(conf_target, wallet.chain().estimateMaxBlocks());
    }
}

static RPCHelpMan getnewaddress()
{
    return RPCHelpMan{"getnewaddress",
                "\nReturns a new Litecoin address for receiving payments.\n"
                "If 'label' is specified, it is added to the address book \n"
                "so payments received with the address will be associated with 'label'.\n",
                {
                    {"label", RPCArg::Type::STR, /* default */ "\"\"", "The label name for the address to be linked to. It can also be set to the empty string \"\" to represent the default label. The label does not need to exist, it will be created if there is no label by the given name."},
                    {"address_type", RPCArg::Type::STR, /* default */ "set by -addresstype", "The address type to use. Options are \"legacy\", \"p2sh-segwit\", and \"bech32\", and \"mweb\"."},
                },
                RPCResult{
                    RPCResult::Type::STR, "address", "The new litecoin address"
                },
                RPCExamples{
                    HelpExampleCli("getnewaddress", "")
            + HelpExampleRpc("getnewaddress", "")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    LOCK(pwallet->cs_wallet);

    if (!pwallet->CanGetAddresses()) {
        throw JSONRPCError(RPC_WALLET_ERROR, "Error: This wallet has no available keys");
    }

    // Parse the label first so we don't generate a key if there's an error
    std::string label;
    if (!request.params[0].isNull())
        label = LabelFromValue(request.params[0]);

    OutputType output_type = pwallet->m_default_address_type;
    if (!request.params[1].isNull()) {
        if (!ParseOutputType(request.params[1].get_str(), output_type)) {
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, strprintf("Unknown address type '%s'", request.params[1].get_str()));
        }
    }

    if (output_type == OutputType::MWEB) {
        EnsureWalletIsUnlocked(pwallet);

        // MW: TODO - Handle non-HD
    }

    CTxDestination dest;
    std::string error;
    if (!pwallet->GetNewDestination(output_type, label, dest, error)) {
        throw JSONRPCError(RPC_WALLET_KEYPOOL_RAN_OUT, error);
    }

    return EncodeDestination(dest);
},
    };
}

static RPCHelpMan getrawchangeaddress()
{
    return RPCHelpMan{"getrawchangeaddress",
                "\nReturns a new Litecoin address, for receiving change.\n"
                "This is for use with raw transactions, NOT normal use.\n",
                {
                    {"address_type", RPCArg::Type::STR, /* default */ "set by -changetype", "The address type to use. Options are \"legacy\", \"p2sh-segwit\", and \"bech32\"."},
                },
                RPCResult{
                    RPCResult::Type::STR, "address", "The address"
                },
                RPCExamples{
                    HelpExampleCli("getrawchangeaddress", "")
            + HelpExampleRpc("getrawchangeaddress", "")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    LOCK(pwallet->cs_wallet);

    if (!pwallet->CanGetAddresses(true)) {
        throw JSONRPCError(RPC_WALLET_ERROR, "Error: This wallet has no available keys");
    }

    OutputType output_type = pwallet->m_default_change_type.get_value_or(pwallet->m_default_address_type);
    if (!request.params[0].isNull()) {
        if (!ParseOutputType(request.params[0].get_str(), output_type)) {
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, strprintf("Unknown address type '%s'", request.params[0].get_str()));
        }
    }

    if (output_type == OutputType::MWEB) {
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "MWEB address type not yet supported for raw transactions");
    }

    CTxDestination dest;
    std::string error;
    if (!pwallet->GetNewChangeDestination(output_type, dest, error)) {
        throw JSONRPCError(RPC_WALLET_KEYPOOL_RAN_OUT, error);
    }
    return EncodeDestination(dest);
},
    };
}


static RPCHelpMan setlabel()
{
    return RPCHelpMan{"setlabel",
                "\nSets the label associated with the given address.\n",
                {
                    {"address", RPCArg::Type::STR, RPCArg::Optional::NO, "The litecoin address to be associated with a label."},
                    {"label", RPCArg::Type::STR, RPCArg::Optional::NO, "The label to assign to the address."},
                },
                RPCResult{RPCResult::Type::NONE, "", ""},
                RPCExamples{
                    HelpExampleCli("setlabel", "\"" + EXAMPLE_ADDRESS[0] + "\" \"tabby\"")
            + HelpExampleRpc("setlabel", "\"" + EXAMPLE_ADDRESS[0] + "\", \"tabby\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    LOCK(pwallet->cs_wallet);

    CTxDestination dest = DecodeDestination(request.params[0].get_str());
    if (!IsValidDestination(dest)) {
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid Litecoin address");
    }

    std::string label = LabelFromValue(request.params[1]);

    if (pwallet->IsMine(dest)) {
        pwallet->SetAddressBook(dest, label, "receive");
    } else {
        pwallet->SetAddressBook(dest, label, "send");
    }

    return NullUniValue;
},
    };
}

void ParseRecipients(const UniValue& address_amounts, const UniValue& subtract_fee_outputs, std::vector<CRecipient> &recipients) {
    std::set<CTxDestination> destinations;
    int i = 0;
    for (const std::string& address: address_amounts.getKeys()) {
        CTxDestination dest;
        if (!address.empty() && address[0] == '@') {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            assets::HandleRecord rec;
            if (!assets::g_assetdb->GetHandle(address, rec) || !ExtractDestination(rec.owner_script, dest)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, std::string("Handle not found: ") + address);
            }
        } else {
            dest = DecodeDestination(address);
        }
        if (!IsValidDestination(dest)) {
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, std::string("Invalid Pudimcoin address: ") + address);
        }

        if (destinations.count(dest)) {
            throw JSONRPCError(RPC_INVALID_PARAMETER, std::string("Invalid parameter, duplicated address: ") + address);
        }
        destinations.insert(dest);

        DestinationAddr recipient_addr(dest);
        CAmount amount = AmountFromValue(address_amounts[i++]);

        bool subtract_fee = false;
        for (unsigned int idx = 0; idx < subtract_fee_outputs.size(); idx++) {
            const UniValue& addr = subtract_fee_outputs[idx];
            if (addr.get_str() == address) {
                subtract_fee = true;
            }
        }

        CRecipient recipient = {recipient_addr, amount, subtract_fee};
        recipients.push_back(recipient);
    }
}

UniValue SendMoney(CWallet* const pwallet, const CCoinControl &coin_control, std::vector<CRecipient> &recipients, mapValue_t map_value, bool verbose)
{
    EnsureWalletIsUnlocked(pwallet);

    // This function is only used by sendtoaddress and sendmany.
    // This should always try to sign, if we don't have private keys, don't try to do anything here.
    if (pwallet->IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS)) {
        throw JSONRPCError(RPC_WALLET_ERROR, "Error: Private keys are disabled for this wallet");
    }

    // Shuffle recipient list
    std::shuffle(recipients.begin(), recipients.end(), FastRandomContext());

    // Send
    CAmount nFeeRequired = 0;
    int nChangePosRet = -1;
    bilingual_str error;
    CTransactionRef tx;
    FeeCalculation fee_calc_out;
    const bool fCreated = pwallet->CreateTransaction(recipients, tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, true);
    if (!fCreated) {
        throw JSONRPCError(RPC_WALLET_INSUFFICIENT_FUNDS, error.original);
    }
    pwallet->CommitTransaction(tx, std::move(map_value), {} /* orderForm */);
    if (verbose) {
        UniValue entry(UniValue::VOBJ);
        entry.pushKV("txid", tx->GetHash().GetHex());
        entry.pushKV("fee_reason", StringForFeeReason(fee_calc_out.reason));
        return entry;
    }
    return tx->GetHash().GetHex();
}

static RPCHelpMan sendtoaddress()
{
    return RPCHelpMan{"sendtoaddress",
                "\nSend an amount to a given address." +
        HELP_REQUIRING_PASSPHRASE,
                {
                    {"address", RPCArg::Type::STR, RPCArg::Optional::NO, "The litecoin address to send to."},
                    {"amount", RPCArg::Type::AMOUNT, RPCArg::Optional::NO, "The amount in " + CURRENCY_UNIT + " to send. eg 0.1"},
                    {"comment", RPCArg::Type::STR, RPCArg::Optional::OMITTED_NAMED_ARG, "A comment used to store what the transaction is for.\n"
                                         "This is not part of the transaction, just kept in your wallet."},
                    {"comment_to", RPCArg::Type::STR, RPCArg::Optional::OMITTED_NAMED_ARG, "A comment to store the name of the person or organization\n"
                                         "to which you're sending the transaction. This is not part of the \n"
                                         "transaction, just kept in your wallet."},
                    {"subtractfeefromamount", RPCArg::Type::BOOL, /* default */ "false", "The fee will be deducted from the amount being sent.\n"
                                         "The recipient will receive less bitcoins than you enter in the amount field."},
                    {"replaceable", RPCArg::Type::BOOL, /* default */ "wallet default", "Allow this transaction to be replaced by a transaction with higher fees via BIP 125"},
                    {"conf_target", RPCArg::Type::NUM, /* default */ "wallet -txconfirmtarget", "Confirmation target in blocks"},
                    {"estimate_mode", RPCArg::Type::STR, /* default */ "unset", std::string() + "The fee estimate mode, must be one of (case insensitive):\n"
            "       \"" + FeeModes("\"\n\"") + "\""},
                    {"avoid_reuse", RPCArg::Type::BOOL, /* default */ "true", "(only available if avoid_reuse wallet flag is set) Avoid spending from dirty addresses; addresses are considered\n"
                                         "dirty if they have previously been used in a transaction."},
                    {"fee_rate", RPCArg::Type::AMOUNT, /* default */ "not set, fall back to wallet fee estimation", "Specify a fee rate in " + CURRENCY_ATOM + "/vB."},
                    {"verbose", RPCArg::Type::BOOL, /* default */ "false", "If true, return extra information about the transaction."},
                },
                {
                    RPCResult{"if verbose is not set or set to false",
                        RPCResult::Type::STR_HEX, "txid", "The transaction id."
                    },
                    RPCResult{"if verbose is set to true",
                        RPCResult::Type::OBJ, "", "",
                        {
                            {RPCResult::Type::STR_HEX, "txid", "The transaction id."},
                            {RPCResult::Type::STR, "fee reason", "The transaction fee reason."}
                        },
                    },
                },
                RPCExamples{
                    "\nSend 0.1 BTC\n"
                    + HelpExampleCli("sendtoaddress", "\"" + EXAMPLE_ADDRESS[0] + "\" 0.1") +
                    "\nSend 0.1 BTC with a confirmation target of 6 blocks in economical fee estimate mode using positional arguments\n"
                    + HelpExampleCli("sendtoaddress", "\"" + EXAMPLE_ADDRESS[0] + "\" 0.1 \"donation\" \"sean's outpost\" false true 6 economical") +
                    "\nSend 0.1 BTC with a fee rate of 1.1 " + CURRENCY_ATOM + "/vB, subtract fee from amount, BIP125-replaceable, using positional arguments\n"
                    + HelpExampleCli("sendtoaddress", "\"" + EXAMPLE_ADDRESS[0] + "\" 0.1 \"drinks\" \"room77\" true true null \"unset\" null 1.1") +
                    "\nSend 0.2 BTC with a confirmation target of 6 blocks in economical fee estimate mode using named arguments\n"
                    + HelpExampleCli("-named sendtoaddress", "address=\"" + EXAMPLE_ADDRESS[0] + "\" amount=0.2 conf_target=6 estimate_mode=\"economical\"") +
                    "\nSend 0.5 BTC with a fee rate of 25 " + CURRENCY_ATOM + "/vB using named arguments\n"
                    + HelpExampleCli("-named sendtoaddress", "address=\"" + EXAMPLE_ADDRESS[0] + "\" amount=0.5 fee_rate=25")
                    + HelpExampleCli("-named sendtoaddress", "address=\"" + EXAMPLE_ADDRESS[0] + "\" amount=0.5 fee_rate=25 subtractfeefromamount=false replaceable=true avoid_reuse=true comment=\"2 pizzas\" comment_to=\"jeremy\" verbose=true")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    LOCK(pwallet->cs_wallet);

    // Wallet comments
    mapValue_t mapValue;
    if (!request.params[2].isNull() && !request.params[2].get_str().empty())
        mapValue["comment"] = request.params[2].get_str();
    if (!request.params[3].isNull() && !request.params[3].get_str().empty())
        mapValue["to"] = request.params[3].get_str();

    bool fSubtractFeeFromAmount = false;
    if (!request.params[4].isNull()) {
        fSubtractFeeFromAmount = request.params[4].get_bool();
    }

    CCoinControl coin_control;
    if (!request.params[5].isNull()) {
        coin_control.m_signal_bip125_rbf = request.params[5].get_bool();
    }

    coin_control.m_avoid_address_reuse = GetAvoidReuseFlag(pwallet, request.params[8]);
    // We also enable partial spend avoidance if reuse avoidance is set.
    coin_control.m_avoid_partial_spends |= coin_control.m_avoid_address_reuse;

    SetFeeEstimateMode(*pwallet, coin_control, /* conf_target */ request.params[6], /* estimate_mode */ request.params[7], /* fee_rate */ request.params[9], /* override_min_fee */ false);

    EnsureWalletIsUnlocked(pwallet);

    UniValue address_amounts(UniValue::VOBJ);
    const std::string address = request.params[0].get_str();
    address_amounts.pushKV(address, request.params[1]);
    UniValue subtractFeeFromAmount(UniValue::VARR);
    if (fSubtractFeeFromAmount) {
        subtractFeeFromAmount.push_back(address);
    }

    std::vector<CRecipient> recipients;
    ParseRecipients(address_amounts, subtractFeeFromAmount, recipients);
    const bool verbose{request.params[10].isNull() ? false : request.params[10].get_bool()};

    return SendMoney(pwallet, coin_control, recipients, mapValue, verbose);
},
    };
}

static RPCHelpMan listaddressgroupings()
{
    return RPCHelpMan{"listaddressgroupings",
                "\nLists groups of addresses which have had their common ownership\n"
                "made public by common use as inputs or as the resulting change\n"
                "in past transactions\n",
                {},
                RPCResult{
                    RPCResult::Type::ARR, "", "",
                    {
                        {RPCResult::Type::ARR, "", "",
                        {
                            {RPCResult::Type::ARR, "", "",
                            {
                                {RPCResult::Type::STR, "address", "The litecoin address"},
                                {RPCResult::Type::STR_AMOUNT, "amount", "The amount in " + CURRENCY_UNIT},
                                {RPCResult::Type::STR, "label", /* optional */ true, "The label"},
                            }},
                        }},
                    }
                },
                RPCExamples{
                    HelpExampleCli("listaddressgroupings", "")
            + HelpExampleRpc("listaddressgroupings", "")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    LOCK(pwallet->cs_wallet);

    UniValue jsonGroupings(UniValue::VARR);
    std::map<CTxDestination, CAmount> balances = pwallet->GetAddressBalances();
    for (const std::set<CTxDestination>& grouping : pwallet->GetAddressGroupings()) {
        UniValue jsonGrouping(UniValue::VARR);
        for (const CTxDestination& address : grouping)
        {
            UniValue addressInfo(UniValue::VARR);
            addressInfo.push_back(EncodeDestination(address));
            addressInfo.push_back(ValueFromAmount(balances[address]));
            {
                const auto* address_book_entry = pwallet->FindAddressBookEntry(address);
                if (address_book_entry) {
                    addressInfo.push_back(address_book_entry->GetLabel());
                }
            }
            jsonGrouping.push_back(addressInfo);
        }
        jsonGroupings.push_back(jsonGrouping);
    }
    return jsonGroupings;
},
    };
}

static RPCHelpMan signmessage()
{
    return RPCHelpMan{"signmessage",
                "\nSign a message with the private key of an address" +
        HELP_REQUIRING_PASSPHRASE,
                {
                    {"address", RPCArg::Type::STR, RPCArg::Optional::NO, "The litecoin address to use for the private key."},
                    {"message", RPCArg::Type::STR, RPCArg::Optional::NO, "The message to create a signature of."},
                },
                RPCResult{
                    RPCResult::Type::STR, "signature", "The signature of the message encoded in base 64"
                },
                RPCExamples{
            "\nUnlock the wallet for 30 seconds\n"
            + HelpExampleCli("walletpassphrase", "\"mypassphrase\" 30") +
            "\nCreate the signature\n"
            + HelpExampleCli("signmessage", "\"1D1ZrZNe3JUo7ZycKEYQQiQAWd9y54F4XX\" \"my message\"") +
            "\nVerify the signature\n"
            + HelpExampleCli("verifymessage", "\"1D1ZrZNe3JUo7ZycKEYQQiQAWd9y54F4XX\" \"signature\" \"my message\"") +
            "\nAs a JSON-RPC call\n"
            + HelpExampleRpc("signmessage", "\"1D1ZrZNe3JUo7ZycKEYQQiQAWd9y54F4XX\", \"my message\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    LOCK(pwallet->cs_wallet);

    EnsureWalletIsUnlocked(pwallet);

    std::string strAddress = request.params[0].get_str();
    std::string strMessage = request.params[1].get_str();

    CTxDestination dest = DecodeDestination(strAddress);
    if (!IsValidDestination(dest)) {
        throw JSONRPCError(RPC_TYPE_ERROR, "Invalid address");
    }

    const PKHash *pkhash = boost::get<PKHash>(&dest);
    if (!pkhash) {
        throw JSONRPCError(RPC_TYPE_ERROR, "Address does not refer to key");
    }

    std::string signature;
    SigningResult err = pwallet->SignMessage(strMessage, *pkhash, signature);
    if (err == SigningResult::SIGNING_FAILED) {
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, SigningResultString(err));
    } else if (err != SigningResult::OK){
        throw JSONRPCError(RPC_WALLET_ERROR, SigningResultString(err));
    }

    return signature;
},
    };
}

static CAmount GetReceived(const CWallet& wallet, const UniValue& params, bool by_label) EXCLUSIVE_LOCKS_REQUIRED(wallet.cs_wallet)
{
    std::set<CTxDestination> address_set;

    if (by_label) {
        // Get the set of addresses assigned to label
        std::string label = LabelFromValue(params[0]);
        address_set = wallet.GetLabelAddresses(label);
    } else {
        // Get the address
        CTxDestination dest = DecodeDestination(params[0].get_str());
        if (!IsValidDestination(dest)) {
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid Litecoin address");
        }
        if (!wallet.IsMine(dest)) {
            throw JSONRPCError(RPC_WALLET_ERROR, "Address not found in wallet");
        }
        address_set.insert(dest);
    }

    // Minimum confirmations
    int min_depth = 1;
    if (!params[1].isNull())
        min_depth = params[1].get_int();

    // Tally
    CAmount amount = 0;
    for (const std::pair<const uint256, CWalletTx>& wtx_pair : wallet.mapWallet) {
        const CWalletTx& wtx = wtx_pair.second;
        if (wtx.IsCoinBase() || !wallet.chain().checkFinalTx(*wtx.tx) || wtx.GetDepthInMainChain() < min_depth) {
            continue;
        }

        for (const CTxOut& txout : wtx.tx->vout) {
            CTxDestination address;
            if (ExtractDestination(txout.scriptPubKey, address) && wallet.IsMine(address) && address_set.count(address)) {
                amount += txout.nValue;
            }
        }
    }

    return amount;
}


static RPCHelpMan getreceivedbyaddress()
{
    return RPCHelpMan{"getreceivedbyaddress",
                "\nReturns the total amount received by the given address in transactions with at least minconf confirmations.\n",
                {
                    {"address", RPCArg::Type::STR, RPCArg::Optional::NO, "The litecoin address for transactions."},
                    {"minconf", RPCArg::Type::NUM, /* default */ "1", "Only include transactions confirmed at least this many times."},
                },
                RPCResult{
                    RPCResult::Type::STR_AMOUNT, "amount", "The total amount in " + CURRENCY_UNIT + " received at this address."
                },
                RPCExamples{
            "\nThe amount from transactions with at least 1 confirmation\n"
            + HelpExampleCli("getreceivedbyaddress", "\"" + EXAMPLE_ADDRESS[0] + "\"") +
            "\nThe amount including unconfirmed transactions, zero confirmations\n"
            + HelpExampleCli("getreceivedbyaddress", "\"" + EXAMPLE_ADDRESS[0] + "\" 0") +
            "\nThe amount with at least 6 confirmations\n"
            + HelpExampleCli("getreceivedbyaddress", "\"" + EXAMPLE_ADDRESS[0] + "\" 6") +
            "\nAs a JSON-RPC call\n"
            + HelpExampleRpc("getreceivedbyaddress", "\"" + EXAMPLE_ADDRESS[0] + "\", 6")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    LOCK(pwallet->cs_wallet);

    return ValueFromAmount(GetReceived(*pwallet, request.params, /* by_label */ false));
},
    };
}


static RPCHelpMan getreceivedbylabel()
{
    return RPCHelpMan{"getreceivedbylabel",
                "\nReturns the total amount received by addresses with <label> in transactions with at least [minconf] confirmations.\n",
                {
                    {"label", RPCArg::Type::STR, RPCArg::Optional::NO, "The selected label, may be the default label using \"\"."},
                    {"minconf", RPCArg::Type::NUM, /* default */ "1", "Only include transactions confirmed at least this many times."},
                },
                RPCResult{
                    RPCResult::Type::STR_AMOUNT, "amount", "The total amount in " + CURRENCY_UNIT + " received for this label."
                },
                RPCExamples{
            "\nAmount received by the default label with at least 1 confirmation\n"
            + HelpExampleCli("getreceivedbylabel", "\"\"") +
            "\nAmount received at the tabby label including unconfirmed amounts with zero confirmations\n"
            + HelpExampleCli("getreceivedbylabel", "\"tabby\" 0") +
            "\nThe amount with at least 6 confirmations\n"
            + HelpExampleCli("getreceivedbylabel", "\"tabby\" 6") +
            "\nAs a JSON-RPC call\n"
            + HelpExampleRpc("getreceivedbylabel", "\"tabby\", 6")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    LOCK(pwallet->cs_wallet);

    return ValueFromAmount(GetReceived(*pwallet, request.params, /* by_label */ true));
},
    };
}


static RPCHelpMan getbalance()
{
    return RPCHelpMan{"getbalance",
                "\nReturns the total available balance.\n"
                "The available balance is what the wallet considers currently spendable, and is\n"
                "thus affected by options which limit spendability such as -spendzeroconfchange.\n",
                {
                    {"dummy", RPCArg::Type::STR, RPCArg::Optional::OMITTED_NAMED_ARG, "Remains for backward compatibility. Must be excluded or set to \"*\"."},
                    {"minconf", RPCArg::Type::NUM, /* default */ "0", "Only include transactions confirmed at least this many times."},
                    {"include_watchonly", RPCArg::Type::BOOL, /* default */ "true for watch-only wallets, otherwise false", "Also include balance in watch-only addresses (see 'importaddress')"},
                    {"avoid_reuse", RPCArg::Type::BOOL, /* default */ "true", "(only available if avoid_reuse wallet flag is set) Do not include balance in dirty outputs; addresses are considered dirty if they have previously been used in a transaction."},
                },
                RPCResult{
                    RPCResult::Type::STR_AMOUNT, "amount", "The total amount in " + CURRENCY_UNIT + " received for this wallet."
                },
                RPCExamples{
            "\nThe total amount in the wallet with 0 or more confirmations\n"
            + HelpExampleCli("getbalance", "") +
            "\nThe total amount in the wallet with at least 6 confirmations\n"
            + HelpExampleCli("getbalance", "\"*\" 6") +
            "\nAs a JSON-RPC call\n"
            + HelpExampleRpc("getbalance", "\"*\", 6")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    LOCK(pwallet->cs_wallet);

    const UniValue& dummy_value = request.params[0];
    if (!dummy_value.isNull() && dummy_value.get_str() != "*") {
        throw JSONRPCError(RPC_METHOD_DEPRECATED, "dummy first argument must be excluded or set to \"*\".");
    }

    int min_depth = 0;
    if (!request.params[1].isNull()) {
        min_depth = request.params[1].get_int();
    }

    bool include_watchonly = ParseIncludeWatchonly(request.params[2], *pwallet);

    bool avoid_reuse = GetAvoidReuseFlag(pwallet, request.params[3]);

    const auto bal = pwallet->GetBalance(min_depth, avoid_reuse);

    return ValueFromAmount(bal.m_mine_trusted + (include_watchonly ? bal.m_watchonly_trusted : 0));
},
    };
}

static RPCHelpMan getunconfirmedbalance()
{
    return RPCHelpMan{"getunconfirmedbalance",
                "DEPRECATED\nIdentical to getbalances().mine.untrusted_pending\n",
                {},
                RPCResult{RPCResult::Type::NUM, "", "The balance"},
                RPCExamples{""},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    LOCK(pwallet->cs_wallet);

    return ValueFromAmount(pwallet->GetBalance().m_mine_untrusted_pending);
},
    };
}


static RPCHelpMan sendmany()
{
    return RPCHelpMan{"sendmany",
                "\nSend multiple times. Amounts are double-precision floating point numbers." +
        HELP_REQUIRING_PASSPHRASE,
                {
                    {"dummy", RPCArg::Type::STR, RPCArg::Optional::NO, "Must be set to \"\" for backwards compatibility.", "\"\""},
                    {"amounts", RPCArg::Type::OBJ, RPCArg::Optional::NO, "The addresses and amounts",
                        {
                            {"address", RPCArg::Type::AMOUNT, RPCArg::Optional::NO, "The litecoin address is the key, the numeric amount (can be string) in " + CURRENCY_UNIT + " is the value"},
                        },
                    },
                    {"minconf", RPCArg::Type::NUM, RPCArg::Optional::OMITTED_NAMED_ARG, "Ignored dummy value"},
                    {"comment", RPCArg::Type::STR, RPCArg::Optional::OMITTED_NAMED_ARG, "A comment"},
                    {"subtractfeefrom", RPCArg::Type::ARR, RPCArg::Optional::OMITTED_NAMED_ARG, "The addresses.\n"
                                       "The fee will be equally deducted from the amount of each selected address.\n"
                                       "Those recipients will receive less bitcoins than you enter in their corresponding amount field.\n"
                                       "If no addresses are specified here, the sender pays the fee.",
                        {
                            {"address", RPCArg::Type::STR, RPCArg::Optional::OMITTED, "Subtract fee from this address"},
                        },
                    },
                    {"replaceable", RPCArg::Type::BOOL, /* default */ "wallet default", "Allow this transaction to be replaced by a transaction with higher fees via BIP 125"},
                    {"conf_target", RPCArg::Type::NUM, /* default */ "wallet -txconfirmtarget", "Confirmation target in blocks"},
                    {"estimate_mode", RPCArg::Type::STR, /* default */ "unset", std::string() + "The fee estimate mode, must be one of (case insensitive):\n"
            "       \"" + FeeModes("\"\n\"") + "\""},
                    {"fee_rate", RPCArg::Type::AMOUNT, /* default */ "not set, fall back to wallet fee estimation", "Specify a fee rate in " + CURRENCY_ATOM + "/vB."},
                    {"verbose", RPCArg::Type::BOOL, /* default */ "false", "If true, return extra infomration about the transaction."},
                },
                {
                    RPCResult{"if verbose is not set or set to false",
                        RPCResult::Type::STR_HEX, "txid", "The transaction id for the send. Only 1 transaction is created regardless of\n"
                "the number of addresses."
                    },
                    RPCResult{"if verbose is set to true",
                        RPCResult::Type::OBJ, "", "",
                        {
                            {RPCResult::Type::STR_HEX, "txid", "The transaction id for the send. Only 1 transaction is created regardless of\n"
                "the number of addresses."},
                            {RPCResult::Type::STR, "fee reason", "The transaction fee reason."}
                        },
                    },
                },
                RPCExamples{
            "\nSend two amounts to two different addresses:\n"
            + HelpExampleCli("sendmany", "\"\" \"{\\\"" + EXAMPLE_ADDRESS[0] + "\\\":0.01,\\\"" + EXAMPLE_ADDRESS[1] + "\\\":0.02}\"") +
            "\nSend two amounts to two different addresses setting the confirmation and comment:\n"
            + HelpExampleCli("sendmany", "\"\" \"{\\\"" + EXAMPLE_ADDRESS[0] + "\\\":0.01,\\\"" + EXAMPLE_ADDRESS[1] + "\\\":0.02}\" 6 \"testing\"") +
            "\nSend two amounts to two different addresses, subtract fee from amount:\n"
            + HelpExampleCli("sendmany", "\"\" \"{\\\"" + EXAMPLE_ADDRESS[0] + "\\\":0.01,\\\"" + EXAMPLE_ADDRESS[1] + "\\\":0.02}\" 1 \"\" \"[\\\"" + EXAMPLE_ADDRESS[0] + "\\\",\\\"" + EXAMPLE_ADDRESS[1] + "\\\"]\"") +
            "\nAs a JSON-RPC call\n"
            + HelpExampleRpc("sendmany", "\"\", {\"" + EXAMPLE_ADDRESS[0] + "\":0.01,\"" + EXAMPLE_ADDRESS[1] + "\":0.02}, 6, \"testing\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    LOCK(pwallet->cs_wallet);

    if (!request.params[0].isNull() && !request.params[0].get_str().empty()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Dummy value must be set to \"\"");
    }
    UniValue sendTo = request.params[1].get_obj();

    mapValue_t mapValue;
    if (!request.params[3].isNull() && !request.params[3].get_str().empty())
        mapValue["comment"] = request.params[3].get_str();

    UniValue subtractFeeFromAmount(UniValue::VARR);
    if (!request.params[4].isNull())
        subtractFeeFromAmount = request.params[4].get_array();

    CCoinControl coin_control;
    if (!request.params[5].isNull()) {
        coin_control.m_signal_bip125_rbf = request.params[5].get_bool();
    }

    SetFeeEstimateMode(*pwallet, coin_control, /* conf_target */ request.params[6], /* estimate_mode */ request.params[7], /* fee_rate */ request.params[8], /* override_min_fee */ false);

    std::vector<CRecipient> recipients;
    ParseRecipients(sendTo, subtractFeeFromAmount, recipients);
    const bool verbose{request.params[9].isNull() ? false : request.params[9].get_bool()};

    return SendMoney(pwallet, coin_control, recipients, std::move(mapValue), verbose);
},
    };
}


static RPCHelpMan addmultisigaddress()
{
    return RPCHelpMan{"addmultisigaddress",
                "\nAdd an nrequired-to-sign multisignature address to the wallet. Requires a new wallet backup.\n"
                "Each key is a Litecoin address or hex-encoded public key.\n"
                "This functionality is only intended for use with non-watchonly addresses.\n"
                "See `importaddress` for watchonly p2sh address support.\n"
                "If 'label' is specified, assign address to that label.\n",
                {
                    {"nrequired", RPCArg::Type::NUM, RPCArg::Optional::NO, "The number of required signatures out of the n keys or addresses."},
                    {"keys", RPCArg::Type::ARR, RPCArg::Optional::NO, "The litecoin addresses or hex-encoded public keys",
                        {
                            {"key", RPCArg::Type::STR, RPCArg::Optional::OMITTED, "litecoin address or hex-encoded public key"},
                        },
                        },
                    {"label", RPCArg::Type::STR, RPCArg::Optional::OMITTED_NAMED_ARG, "A label to assign the addresses to."},
                    {"address_type", RPCArg::Type::STR, /* default */ "set by -addresstype", "The address type to use. Options are \"legacy\", \"p2sh-segwit\", and \"bech32\"."},
                },
                RPCResult{
                    RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::STR, "address", "The value of the new multisig address"},
                        {RPCResult::Type::STR_HEX, "redeemScript", "The string value of the hex-encoded redemption script"},
                        {RPCResult::Type::STR, "descriptor", "The descriptor for this multisig"},
                    }
                },
                RPCExamples{
            "\nAdd a multisig address from 2 addresses\n"
            + HelpExampleCli("addmultisigaddress", "2 \"[\\\"" + EXAMPLE_ADDRESS[0] + "\\\",\\\"" + EXAMPLE_ADDRESS[1] + "\\\"]\"") +
            "\nAs a JSON-RPC call\n"
            + HelpExampleRpc("addmultisigaddress", "2, \"[\\\"" + EXAMPLE_ADDRESS[0] + "\\\",\\\"" + EXAMPLE_ADDRESS[1] + "\\\"]\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    LegacyScriptPubKeyMan& spk_man = EnsureLegacyScriptPubKeyMan(*pwallet);

    LOCK2(pwallet->cs_wallet, spk_man.cs_KeyStore);

    std::string label;
    if (!request.params[2].isNull())
        label = LabelFromValue(request.params[2]);

    int required = request.params[0].get_int();

    // Get the public keys
    const UniValue& keys_or_addrs = request.params[1].get_array();
    std::vector<CPubKey> pubkeys;
    for (unsigned int i = 0; i < keys_or_addrs.size(); ++i) {
        if (IsHex(keys_or_addrs[i].get_str()) && (keys_or_addrs[i].get_str().length() == 66 || keys_or_addrs[i].get_str().length() == 130)) {
            pubkeys.push_back(HexToPubKey(keys_or_addrs[i].get_str()));
        } else {
            pubkeys.push_back(AddrToPubKey(spk_man, keys_or_addrs[i].get_str()));
        }
    }

    OutputType output_type = pwallet->m_default_address_type;
    if (!request.params[3].isNull()) {
        if (!ParseOutputType(request.params[3].get_str(), output_type)) {
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, strprintf("Unknown address type '%s'", request.params[3].get_str()));
        }
    }

    // Construct using pay-to-script-hash:
    CScript inner;
    CTxDestination dest = AddAndGetMultisigDestination(required, pubkeys, output_type, spk_man, inner);
    pwallet->SetAddressBook(dest, label, "send");

    // Make the descriptor
    std::unique_ptr<Descriptor> descriptor = InferDescriptor(DestinationAddr(dest), spk_man);

    UniValue result(UniValue::VOBJ);
    result.pushKV("address", EncodeDestination(dest));
    result.pushKV("redeemScript", HexStr(inner));
    result.pushKV("descriptor", descriptor->ToString());
    return result;
},
    };
}

struct tallyitem
{
    CAmount nAmount{0};
    int nConf{std::numeric_limits<int>::max()};
    std::vector<uint256> txids;
    bool fIsWatchonly{false};
    tallyitem()
    {
    }
};

static UniValue ListReceived(const CWallet* const pwallet, const UniValue& params, bool by_label) EXCLUSIVE_LOCKS_REQUIRED(pwallet->cs_wallet)
{
    // Minimum confirmations
    int nMinDepth = 1;
    if (!params[0].isNull())
        nMinDepth = params[0].get_int();

    // Whether to include empty labels
    bool fIncludeEmpty = false;
    if (!params[1].isNull())
        fIncludeEmpty = params[1].get_bool();

    isminefilter filter = ISMINE_SPENDABLE;

    if (ParseIncludeWatchonly(params[2], *pwallet)) {
        filter |= ISMINE_WATCH_ONLY;
    }

    bool has_filtered_address = false;
    CTxDestination filtered_address = CNoDestination();
    if (!by_label && params.size() > 3) {
        if (!IsValidDestinationString(params[3].get_str())) {
            throw JSONRPCError(RPC_WALLET_ERROR, "address_filter parameter was invalid");
        }
        filtered_address = DecodeDestination(params[3].get_str());
        has_filtered_address = true;
    }

    // Tally
    std::map<CTxDestination, tallyitem> mapTally;
    for (const std::pair<const uint256, CWalletTx>& pairWtx : pwallet->mapWallet) {
        const CWalletTx& wtx = pairWtx.second;

        if (wtx.IsCoinBase() || !pwallet->chain().checkFinalTx(*wtx.tx)) {
            continue;
        }

        int nDepth = wtx.GetDepthInMainChain();
        if (nDepth < nMinDepth)
            continue;

        std::vector<CTxOutput> outputs = wtx.tx->GetOutputs();
        for (size_t i = 0; i < outputs.size(); i++)
        {
            const CTxOutput& txout = outputs[i];
            CTxDestination address;
            if (!pwallet->ExtractOutputDestination(txout, address))
                continue;

            if (has_filtered_address && !(filtered_address == address)) {
                continue;
            }

            isminefilter mine = pwallet->IsMine(address);
            if(!(mine & filter))
                continue;

            
            // Skip displaying hog-ex outputs when we have the MWEB transaction that contains the pegout.
            // The original MWEB transaction will be displayed instead.
            if (wtx.IsHogEx() && wtx.pegout_indices.size() > i) {
                mw::Hash kernel_id = wtx.pegout_indices[i].first;
                if (pwallet->FindWalletTxByKernelId(kernel_id) != nullptr) {
                    continue;
                }
            }

            tallyitem& item = mapTally[address];
            item.nAmount += pwallet->GetValue(txout);
            item.nConf = std::min(item.nConf, nDepth);
            item.txids.push_back(wtx.GetHash());
            if (mine & ISMINE_WATCH_ONLY)
                item.fIsWatchonly = true;
        }

        for (const PegOutCoin& pegout : wtx.tx->mweb_tx.GetPegOuts())
        {
            CTxDestination address;
            if (!::ExtractDestination(pegout.GetScriptPubKey(), address))
                continue;

            if (has_filtered_address && !(filtered_address == address)) {
                continue;
            }

            isminefilter mine = pwallet->IsMine(address);
            if(!(mine & filter))
                continue;

            tallyitem& item = mapTally[address];
            item.nAmount += pegout.GetAmount();
            item.nConf = std::min(item.nConf, nDepth);
            item.txids.push_back(wtx.GetHash());
            if (mine & ISMINE_WATCH_ONLY)
                item.fIsWatchonly = true;
        }
    }

    // Reply
    UniValue ret(UniValue::VARR);
    std::map<std::string, tallyitem> label_tally;

    // Create m_address_book iterator
    // If we aren't filtering, go from begin() to end()
    auto start = pwallet->m_address_book.begin();
    auto end = pwallet->m_address_book.end();
    // If we are filtering, find() the applicable entry
    if (has_filtered_address) {
        start = pwallet->m_address_book.find(filtered_address);
        if (start != end) {
            end = std::next(start);
        }
    }

    for (auto item_it = start; item_it != end; ++item_it)
    {
        if (item_it->second.IsChange()) continue;
        const CTxDestination& address = item_it->first;
        const std::string& label = item_it->second.GetLabel();
        auto it = mapTally.find(address);
        if (it == mapTally.end() && !fIncludeEmpty)
            continue;

        CAmount nAmount = 0;
        int nConf = std::numeric_limits<int>::max();
        bool fIsWatchonly = false;
        if (it != mapTally.end())
        {
            nAmount = (*it).second.nAmount;
            nConf = (*it).second.nConf;
            fIsWatchonly = (*it).second.fIsWatchonly;
        }

        if (by_label)
        {
            tallyitem& _item = label_tally[label];
            _item.nAmount += nAmount;
            _item.nConf = std::min(_item.nConf, nConf);
            _item.fIsWatchonly = fIsWatchonly;
        }
        else
        {
            UniValue obj(UniValue::VOBJ);
            if(fIsWatchonly)
                obj.pushKV("involvesWatchonly", true);
            obj.pushKV("address",       EncodeDestination(address));
            obj.pushKV("amount",        ValueFromAmount(nAmount));
            obj.pushKV("confirmations", (nConf == std::numeric_limits<int>::max() ? 0 : nConf));
            obj.pushKV("label", label);
            UniValue transactions(UniValue::VARR);
            if (it != mapTally.end())
            {
                for (const uint256& _item : (*it).second.txids)
                {
                    transactions.push_back(_item.GetHex());
                }
            }
            obj.pushKV("txids", transactions);
            ret.push_back(obj);
        }
    }

    if (by_label)
    {
        for (const auto& entry : label_tally)
        {
            CAmount nAmount = entry.second.nAmount;
            int nConf = entry.second.nConf;
            UniValue obj(UniValue::VOBJ);
            if (entry.second.fIsWatchonly)
                obj.pushKV("involvesWatchonly", true);
            obj.pushKV("amount",        ValueFromAmount(nAmount));
            obj.pushKV("confirmations", (nConf == std::numeric_limits<int>::max() ? 0 : nConf));
            obj.pushKV("label",         entry.first);
            ret.push_back(obj);
        }
    }

    return ret;
}

static RPCHelpMan listreceivedbyaddress()
{
    return RPCHelpMan{"listreceivedbyaddress",
                "\nList balances by receiving address.\n",
                {
                    {"minconf", RPCArg::Type::NUM, /* default */ "1", "The minimum number of confirmations before payments are included."},
                    {"include_empty", RPCArg::Type::BOOL, /* default */ "false", "Whether to include addresses that haven't received any payments."},
                    {"include_watchonly", RPCArg::Type::BOOL, /* default */ "true for watch-only wallets, otherwise false", "Whether to include watch-only addresses (see 'importaddress')"},
                    {"address_filter", RPCArg::Type::STR, RPCArg::Optional::OMITTED_NAMED_ARG, "If present, only return information on this address."},
                },
                RPCResult{
                    RPCResult::Type::ARR, "", "",
                    {
                        {RPCResult::Type::OBJ, "", "",
                        {
                            {RPCResult::Type::BOOL, "involvesWatchonly", "Only returns true if imported addresses were involved in transaction"},
                            {RPCResult::Type::STR, "address", "The receiving address"},
                            {RPCResult::Type::STR_AMOUNT, "amount", "The total amount in " + CURRENCY_UNIT + " received by the address"},
                            {RPCResult::Type::NUM, "confirmations", "The number of confirmations of the most recent transaction included"},
                            {RPCResult::Type::STR, "label", "The label of the receiving address. The default label is \"\""},
                            {RPCResult::Type::ARR, "txids", "",
                            {
                                {RPCResult::Type::STR_HEX, "txid", "The ids of transactions received with the address"},
                            }},
                        }},
                    }
                },
                RPCExamples{
                    HelpExampleCli("listreceivedbyaddress", "")
            + HelpExampleCli("listreceivedbyaddress", "6 true")
            + HelpExampleRpc("listreceivedbyaddress", "6, true, true")
            + HelpExampleRpc("listreceivedbyaddress", "6, true, true, \"" + EXAMPLE_ADDRESS[0] + "\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    LOCK(pwallet->cs_wallet);

    return ListReceived(pwallet, request.params, false);
},
    };
}

static RPCHelpMan listreceivedbylabel()
{
    return RPCHelpMan{"listreceivedbylabel",
                "\nList received transactions by label.\n",
                {
                    {"minconf", RPCArg::Type::NUM, /* default */ "1", "The minimum number of confirmations before payments are included."},
                    {"include_empty", RPCArg::Type::BOOL, /* default */ "false", "Whether to include labels that haven't received any payments."},
                    {"include_watchonly", RPCArg::Type::BOOL, /* default */ "true for watch-only wallets, otherwise false", "Whether to include watch-only addresses (see 'importaddress')"},
                },
                RPCResult{
                    RPCResult::Type::ARR, "", "",
                    {
                        {RPCResult::Type::OBJ, "", "",
                        {
                            {RPCResult::Type::BOOL, "involvesWatchonly", "Only returns true if imported addresses were involved in transaction"},
                            {RPCResult::Type::STR_AMOUNT, "amount", "The total amount received by addresses with this label"},
                            {RPCResult::Type::NUM, "confirmations", "The number of confirmations of the most recent transaction included"},
                            {RPCResult::Type::STR, "label", "The label of the receiving address. The default label is \"\""},
                        }},
                    }
                },
                RPCExamples{
                    HelpExampleCli("listreceivedbylabel", "")
            + HelpExampleCli("listreceivedbylabel", "6 true")
            + HelpExampleRpc("listreceivedbylabel", "6, true, true")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    LOCK(pwallet->cs_wallet);

    return ListReceived(pwallet, request.params, true);
},
    };
}

static void MaybePushAddress(UniValue & entry, const CTxDestination &dest)
{
    if (IsValidDestination(dest)) {
        entry.pushKV("address", EncodeDestination(dest));
    }
}

/**
 * List transactions based on the given criteria.
 *
 * @param  pwallet        The wallet.
 * @param  wtx            The wallet transaction.
 * @param  nMinDepth      The minimum confirmation depth.
 * @param  fLong          Whether to include the JSON version of the transaction.
 * @param  ret            The UniValue into which the result is stored.
 * @param  filter_ismine  The "is mine" filter flags.
 * @param  filter_label   Optional label string to filter incoming transactions.
 */
static void ListTransactions(const CWallet* const pwallet, const CWalletTx& wtx, int nMinDepth, bool fLong, UniValue& ret, const isminefilter& filter_ismine, const std::string* filter_label) EXCLUSIVE_LOCKS_REQUIRED(pwallet->cs_wallet)
{
    CAmount nFee;
    std::list<COutputEntry> listReceived;
    std::list<COutputEntry> listSent;

    wtx.GetAmounts(listReceived, listSent, nFee, filter_ismine);

    bool involvesWatchonly = wtx.IsFromMe(ISMINE_WATCH_ONLY);

    // Sent
    if (!filter_label)
    {
        for (const COutputEntry& s : listSent)
        {
            UniValue entry(UniValue::VOBJ);
            if (involvesWatchonly || (pwallet->IsMine(s.destination) & ISMINE_WATCH_ONLY)) {
                entry.pushKV("involvesWatchonly", true);
            }
            MaybePushAddress(entry, s.destination);
            entry.pushKV("category", "send");
            entry.pushKV("amount", ValueFromAmount(-s.amount));
            const auto* address_book_entry = pwallet->FindAddressBookEntry(s.destination);
            if (address_book_entry) {
                entry.pushKV("label", address_book_entry->GetLabel());
            }

            if (s.index.type() == typeid(COutPoint)) {
                entry.pushKV("vout", (int)boost::get<COutPoint>(s.index).n);
            } else if (!boost::get<mw::Hash>(s.index).IsZero()) {
                entry.pushKV("mweb_out", boost::get<mw::Hash>(s.index).ToHex());
            }

            entry.pushKV("fee", ValueFromAmount(-nFee));
            if (fLong)
                WalletTxToJSON(pwallet->chain(), wtx, entry);
            entry.pushKV("abandoned", wtx.isAbandoned());
            ret.push_back(entry);
        }
    }

    // Received
    if (listReceived.size() > 0 && wtx.GetDepthInMainChain() >= nMinDepth) {
        for (const COutputEntry& r : listReceived)
        {
            std::string label;
            const auto* address_book_entry = pwallet->FindAddressBookEntry(r.destination);
            if (address_book_entry) {
                label = address_book_entry->GetLabel();
            }
            if (filter_label && label != *filter_label) {
                continue;
            }
            UniValue entry(UniValue::VOBJ);
            if (involvesWatchonly || (pwallet->IsMine(r.destination) & ISMINE_WATCH_ONLY)) {
                entry.pushKV("involvesWatchonly", true);
            }
            MaybePushAddress(entry, r.destination);
            if (wtx.IsCoinBase() || wtx.IsHogEx())
            {
                if (wtx.GetDepthInMainChain() < 1)
                    entry.pushKV("category", "orphan");
                else if (wtx.IsImmature())
                    entry.pushKV("category", "immature");
                else if (wtx.IsCoinBase())
                    entry.pushKV("category", "generate");
                else
                    entry.pushKV("category", "hogex");
            }
            else
            {
                entry.pushKV("category", "receive");
            }
            entry.pushKV("amount", ValueFromAmount(r.amount));
            if (address_book_entry) {
                entry.pushKV("label", label);
            }

            if (r.index.type() == typeid(COutPoint)) {
                entry.pushKV("vout", (int)boost::get<COutPoint>(r.index).n);
            } else {
                entry.pushKV("mweb_out", boost::get<mw::Hash>(r.index).ToHex());
            }

            if (fLong)
                WalletTxToJSON(pwallet->chain(), wtx, entry);
            ret.push_back(entry);
        }
    }
}

static const std::vector<RPCResult> TransactionDescriptionString()
{
    return{{RPCResult::Type::NUM, "confirmations", "The number of confirmations for the transaction. Negative confirmations means the\n"
               "transaction conflicted that many blocks ago."},
           {RPCResult::Type::BOOL, "generated", "Only present if transaction only input is a coinbase one."},
           {RPCResult::Type::BOOL, "trusted", "Only present if we consider transaction to be trusted and so safe to spend from."},
           {RPCResult::Type::STR_HEX, "blockhash", "The block hash containing the transaction."},
           {RPCResult::Type::NUM, "blockheight", "The block height containing the transaction."},
           {RPCResult::Type::NUM, "blockindex", "The index of the transaction in the block that includes it."},
           {RPCResult::Type::NUM_TIME, "blocktime", "The block time expressed in " + UNIX_EPOCH_TIME + "."},
           {RPCResult::Type::STR_HEX, "txid", "The transaction id."},
           {RPCResult::Type::ARR, "walletconflicts", "Conflicting transaction ids.",
           {
               {RPCResult::Type::STR_HEX, "txid", "The transaction id."},
           }},
           {RPCResult::Type::NUM_TIME, "time", "The transaction time expressed in " + UNIX_EPOCH_TIME + "."},
           {RPCResult::Type::NUM_TIME, "timereceived", "The time received expressed in " + UNIX_EPOCH_TIME + "."},
           {RPCResult::Type::STR, "comment", "If a comment is associated with the transaction, only present if not empty."},
           {RPCResult::Type::STR, "bip125-replaceable", "(\"yes|no|unknown\") Whether this transaction could be replaced due to BIP125 (replace-by-fee);\n"
               "may be unknown for unconfirmed transactions not in the mempool"}};
}

static RPCHelpMan listtransactions()
{
    return RPCHelpMan{"listtransactions",
                "\nIf a label name is provided, this will return only incoming transactions paying to addresses with the specified label.\n"
                "\nReturns up to 'count' most recent transactions skipping the first 'from' transactions.\n",
                {
                    {"label|dummy", RPCArg::Type::STR, RPCArg::Optional::OMITTED_NAMED_ARG, "If set, should be a valid label name to return only incoming transactions\n"
                          "with the specified label, or \"*\" to disable filtering and return all transactions."},
                    {"count", RPCArg::Type::NUM, /* default */ "10", "The number of transactions to return"},
                    {"skip", RPCArg::Type::NUM, /* default */ "0", "The number of transactions to skip"},
                    {"include_watchonly", RPCArg::Type::BOOL, /* default */ "true for watch-only wallets, otherwise false", "Include transactions to watch-only addresses (see 'importaddress')"},
                },
                RPCResult{
                    RPCResult::Type::ARR, "", "",
                    {
                        {RPCResult::Type::OBJ, "", "", Cat(Cat<std::vector<RPCResult>>(
                        {
                            {RPCResult::Type::BOOL, "involvesWatchonly", "Only returns true if imported addresses were involved in transaction."},
                            {RPCResult::Type::STR, "address", "The litecoin address of the transaction."},
                            {RPCResult::Type::STR, "category", "The transaction category.\n"
                                "\"send\"                  Transactions sent.\n"
                                "\"receive\"               Non-coinbase transactions received.\n"
                                "\"generate\"              Coinbase transactions received with more than 100 confirmations.\n"
                                "\"immature\"              Coinbase transactions received with 100 or fewer confirmations.\n"
                                "\"orphan\"                Orphaned coinbase transactions received."},
                            {RPCResult::Type::STR_AMOUNT, "amount", "The amount in " + CURRENCY_UNIT + ". This is negative for the 'send' category, and is positive\n"
                                "for all other categories"},
                            {RPCResult::Type::STR, "label", "A comment for the address/transaction, if any"},
                            {RPCResult::Type::NUM, "vout", "the vout value"},
                            {RPCResult::Type::STR_AMOUNT, "fee", "The amount of the fee in " + CURRENCY_UNIT + ". This is negative and only available for the\n"
                                 "'send' category of transactions."},
                        },
                        TransactionDescriptionString()),
                        {
                            {RPCResult::Type::BOOL, "abandoned", "'true' if the transaction has been abandoned (inputs are respendable). Only available for the \n"
                                 "'send' category of transactions."},
                        })},
                    }
                },
                RPCExamples{
            "\nList the most recent 10 transactions in the systems\n"
            + HelpExampleCli("listtransactions", "") +
            "\nList transactions 100 to 120\n"
            + HelpExampleCli("listtransactions", "\"*\" 20 100") +
            "\nAs a JSON-RPC call\n"
            + HelpExampleRpc("listtransactions", "\"*\", 20, 100")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    const std::string* filter_label = nullptr;
    if (!request.params[0].isNull() && request.params[0].get_str() != "*") {
        filter_label = &request.params[0].get_str();
        if (filter_label->empty()) {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Label argument must be a valid label name or \"*\".");
        }
    }
    int nCount = 10;
    if (!request.params[1].isNull())
        nCount = request.params[1].get_int();
    int nFrom = 0;
    if (!request.params[2].isNull())
        nFrom = request.params[2].get_int();
    isminefilter filter = ISMINE_SPENDABLE;

    if (ParseIncludeWatchonly(request.params[3], *pwallet)) {
        filter |= ISMINE_WATCH_ONLY;
    }

    if (nCount < 0)
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Negative count");
    if (nFrom < 0)
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Negative from");

    UniValue ret(UniValue::VARR);

    {
        LOCK(pwallet->cs_wallet);

        const CWallet::TxItems & txOrdered = pwallet->wtxOrdered;

        // iterate backwards until we have nCount items to return:
        for (CWallet::TxItems::const_reverse_iterator it = txOrdered.rbegin(); it != txOrdered.rend(); ++it)
        {
            CWalletTx *const pwtx = (*it).second;
            ListTransactions(pwallet, *pwtx, 0, true, ret, filter, filter_label);
            if ((int)ret.size() >= (nCount+nFrom)) break;
        }
    }

    // ret is newest to oldest

    if (nFrom > (int)ret.size())
        nFrom = ret.size();
    if ((nFrom + nCount) > (int)ret.size())
        nCount = ret.size() - nFrom;

    const std::vector<UniValue>& txs = ret.getValues();
    UniValue result{UniValue::VARR};
    result.push_backV({ txs.rend() - nFrom - nCount, txs.rend() - nFrom }); // Return oldest to newest
    return result;
},
    };
}

static RPCHelpMan listwallettransactions()
{
    return RPCHelpMan{"listwallettransactions",
                "\nIf a label name is provided, this will return only incoming transactions paying to addresses with the specified label.\n"
                "\nReturns the list of transactions as they would be displayed in the GUI.\n",
                {
                    {"txid", RPCArg::Type::STR, RPCArg::Optional::OMITTED_NAMED_ARG, "The transaction id"},
                },
                RPCResult{
                    RPCResult::Type::ARR, "", "",
                    {
                        {RPCResult::Type::OBJ, "", "", Cat(Cat<std::vector<RPCResult>>(
                        {
                            {RPCResult::Type::BOOL, "involvesWatchonly", "Only returns true if imported addresses were involved in transaction."},
                            {RPCResult::Type::STR, "address", "The litecoin address of the transaction."},
                            {RPCResult::Type::STR, "category", "The transaction category.\n"
                                "\"send\"                  Transactions sent.\n"
                                "\"receive\"               Non-coinbase transactions received.\n"
                                "\"generate\"              Coinbase transactions received with more than 100 confirmations.\n"
                                "\"immature\"              Coinbase transactions received with 100 or fewer confirmations.\n"
                                "\"orphan\"                Orphaned coinbase transactions received."},
                            {RPCResult::Type::STR_AMOUNT, "amount", "The amount in " + CURRENCY_UNIT + ". This is negative for the 'send' category, and is positive\n"
                                "for all other categories"},
                            {RPCResult::Type::STR, "label", "A comment for the address/transaction, if any"},
                            {RPCResult::Type::NUM, "vout", "the vout value"},
                            {RPCResult::Type::STR_AMOUNT, "fee", "The amount of the fee in " + CURRENCY_UNIT + ". This is negative and only available for the\n"
                                 "'send' category of transactions."},
                        },
                        TransactionDescriptionString()),
                        {
                            {RPCResult::Type::BOOL, "abandoned", "'true' if the transaction has been abandoned (inputs are respendable). Only available for the \n"
                                 "'send' category of transactions."},
                        })},
                    }
                },
                RPCExamples{
            "\nList the wallet's transaction records\n"
            + HelpExampleCli("listwallettransactions", "") +
            "\nAs a JSON-RPC call\n"
            + HelpExampleRpc("listwallettransactions", "")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    UniValue ret(UniValue::VARR);

    {
        LOCK(pwallet->cs_wallet);

        std::vector<WalletTxRecord> tx_records;
        if (request.params[0].isNull()) {
            tx_records = TxList(*pwallet).ListAll(ISMINE_ALL);
        } else {
            uint256 hash(ParseHashV(request.params[0], "txid"));
            auto iter = pwallet->mapWallet.find(hash);
            if (iter == pwallet->mapWallet.end()) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid or non-wallet transaction id");
            }
            
            tx_records = TxList(*pwallet).List(iter->second, ISMINE_ALL, boost::none, boost::none);
        }

        for (WalletTxRecord& tx_record : tx_records) {
            tx_record.UpdateStatusIfNeeded(pwallet->GetLastBlockHash());
        }

        std::sort(tx_records.begin(), tx_records.end(), [](const WalletTxRecord& a, const WalletTxRecord& b) {
            return a.status.sortKey > b.status.sortKey;
        });

        
        for (WalletTxRecord& tx_record : tx_records) {
            UniValue entry = tx_record.ToUniValue();
            WalletTxToJSON(pwallet->chain(), tx_record.GetWTX(), entry);
            ret.push_back(entry);
        }
    }

    return ret;
},
    };
}

static RPCHelpMan listsinceblock()
{
    return RPCHelpMan{"listsinceblock",
                "\nGet all transactions in blocks since block [blockhash], or all transactions if omitted.\n"
                "If \"blockhash\" is no longer a part of the main chain, transactions from the fork point onward are included.\n"
                "Additionally, if include_removed is set, transactions affecting the wallet which were removed are returned in the \"removed\" array.\n",
                {
                    {"blockhash", RPCArg::Type::STR, RPCArg::Optional::OMITTED_NAMED_ARG, "If set, the block hash to list transactions since, otherwise list all transactions."},
                    {"target_confirmations", RPCArg::Type::NUM, /* default */ "1", "Return the nth block hash from the main chain. e.g. 1 would mean the best block hash. Note: this is not used as a filter, but only affects [lastblock] in the return value"},
                    {"include_watchonly", RPCArg::Type::BOOL, /* default */ "true for watch-only wallets, otherwise false", "Include transactions to watch-only addresses (see 'importaddress')"},
                    {"include_removed", RPCArg::Type::BOOL, /* default */ "true", "Show transactions that were removed due to a reorg in the \"removed\" array\n"
                                                                       "(not guaranteed to work on pruned nodes)"},
                },
                RPCResult{
                    RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::ARR, "transactions", "",
                        {
                            {RPCResult::Type::OBJ, "", "", Cat(Cat<std::vector<RPCResult>>(
                            {
                                {RPCResult::Type::BOOL, "involvesWatchonly", "Only returns true if imported addresses were involved in transaction."},
                                {RPCResult::Type::STR, "address", "The litecoin address of the transaction."},
                                {RPCResult::Type::STR, "category", "The transaction category.\n"
                                    "\"send\"                  Transactions sent.\n"
                                    "\"receive\"               Non-coinbase transactions received.\n"
                                    "\"generate\"              Coinbase transactions received with more than 100 confirmations.\n"
                                    "\"immature\"              Coinbase transactions received with 100 or fewer confirmations.\n"
                                    "\"orphan\"                Orphaned coinbase transactions received."},
                                {RPCResult::Type::STR_AMOUNT, "amount", "The amount in " + CURRENCY_UNIT + ". This is negative for the 'send' category, and is positive\n"
                                    "for all other categories"},
                                {RPCResult::Type::NUM, "vout", "the vout value"},
                                {RPCResult::Type::STR_AMOUNT, "fee", "The amount of the fee in " + CURRENCY_UNIT + ". This is negative and only available for the\n"
                                     "'send' category of transactions."},
                            },
                            TransactionDescriptionString()),
                            {
                                {RPCResult::Type::BOOL, "abandoned", "'true' if the transaction has been abandoned (inputs are respendable). Only available for the \n"
                                     "'send' category of transactions."},
                                {RPCResult::Type::STR, "label", "A comment for the address/transaction, if any"},
                                {RPCResult::Type::STR, "to", "If a comment to is associated with the transaction."},
                            })},
                        }},
                        {RPCResult::Type::ARR, "removed", "<structure is the same as \"transactions\" above, only present if include_removed=true>\n"
                            "Note: transactions that were re-added in the active chain will appear as-is in this array, and may thus have a positive confirmation count."
                        , {{RPCResult::Type::ELISION, "", ""},}},
                        {RPCResult::Type::STR_HEX, "lastblock", "The hash of the block (target_confirmations-1) from the best block on the main chain, or the genesis hash if the referenced block does not exist yet. This is typically used to feed back into listsinceblock the next time you call it. So you would generally use a target_confirmations of say 6, so you will be continually re-notified of transactions until they've reached 6 confirmations plus any new ones"},
                    }
                },
                RPCExamples{
                    HelpExampleCli("listsinceblock", "")
            + HelpExampleCli("listsinceblock", "\"000000000000000bacf66f7497b7dc45ef753ee9a7d38571037cdb1a57f663ad\" 6")
            + HelpExampleRpc("listsinceblock", "\"000000000000000bacf66f7497b7dc45ef753ee9a7d38571037cdb1a57f663ad\", 6")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const pwallet = GetWalletForJSONRPCRequest(request);
    if (!pwallet) return NullUniValue;

    const CWallet& wallet = *pwallet;
    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    wallet.BlockUntilSyncedToCurrentChain();

    LOCK(wallet.cs_wallet);

    // The way the 'height' is initialized is just a workaround for the gcc bug #47679 since version 4.6.0.
    Optional<int> height = MakeOptional(false, int()); // Height of the specified block or the common ancestor, if the block provided was in a deactivated chain.
    Optional<int> altheight; // Height of the specified block, even if it's in a deactivated chain.
    int target_confirms = 1;
    isminefilter filter = ISMINE_SPENDABLE;

    uint256 blockId;
    if (!request.params[0].isNull() && !request.params[0].get_str().empty()) {
        blockId = ParseHashV(request.params[0], "blockhash");
        height = int{};
        altheight = int{};
        if (!wallet.chain().findCommonAncestor(blockId, wallet.GetLastBlockHash(), /* ancestor out */ FoundBlock().height(*height), /* blockId out */ FoundBlock().height(*altheight))) {
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Block not found");
        }
    }

    if (!request.params[1].isNull()) {
        target_confirms = request.params[1].get_int();

        if (target_confirms < 1) {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter");
        }
    }

    if (ParseIncludeWatchonly(request.params[2], wallet)) {
        filter |= ISMINE_WATCH_ONLY;
    }

    bool include_removed = (request.params[3].isNull() || request.params[3].get_bool());

    int depth = height ? wallet.GetLastBlockHeight() + 1 - *height : -1;

    UniValue transactions(UniValue::VARR);

    for (const std::pair<const uint256, CWalletTx>& pairWtx : wallet.mapWallet) {
        const CWalletTx& tx = pairWtx.second;

        if (depth == -1 || abs(tx.GetDepthInMainChain()) < depth) {
            ListTransactions(&wallet, tx, 0, true, transactions, filter, nullptr /* filter_label */);
        }
    }

    // when a reorg'd block is requested, we also list any relevant transactions
    // in the blocks of the chain that was detached
    UniValue removed(UniValue::VARR);
    while (include_removed && altheight && *altheight > *height) {
        CBlock block;
        if (!wallet.chain().findBlock(blockId, FoundBlock().data(block)) || block.IsNull()) {
            throw JSONRPCError(RPC_INTERNAL_ERROR, "Can't read block from disk");
        }
        for (const CTransactionRef& tx : block.vtx) {
            auto it = wallet.mapWallet.find(tx->GetHash());
            if (it != wallet.mapWallet.end()) {
                // We want all transactions regardless of confirmation count to appear here,
                // even negative confirmation ones, hence the big negative.
                ListTransactions(&wallet, it->second, -100000000, true, removed, filter, nullptr /* filter_label */);
            }
        }
        blockId = block.hashPrevBlock;
        --*altheight;
    }

    uint256 lastblock;
    target_confirms = std::min(target_confirms, wallet.GetLastBlockHeight() + 1);
    CHECK_NONFATAL(wallet.chain().findAncestorByHeight(wallet.GetLastBlockHash(), wallet.GetLastBlockHeight() + 1 - target_confirms, FoundBlock().hash(lastblock)));

    UniValue ret(UniValue::VOBJ);
    ret.pushKV("transactions", transactions);
    if (include_removed) ret.pushKV("removed", removed);
    ret.pushKV("lastblock", lastblock.GetHex());

    return ret;
},
    };
}

static RPCHelpMan gettransaction()
{
    return RPCHelpMan{"gettransaction",
                "\nGet detailed information about in-wallet transaction <txid>\n",
                {
                    {"txid", RPCArg::Type::STR, RPCArg::Optional::NO, "The transaction id"},
                    {"include_watchonly", RPCArg::Type::BOOL, /* default */ "true for watch-only wallets, otherwise false",
                            "Whether to include watch-only addresses in balance calculation and details[]"},
                    {"verbose", RPCArg::Type::BOOL, /* default */ "false",
                            "Whether to include a `decoded` field containing the decoded transaction (equivalent to RPC decoderawtransaction)"},
                },
                RPCResult{
                    RPCResult::Type::OBJ, "", "", Cat(Cat<std::vector<RPCResult>>(
                    {
                        {RPCResult::Type::STR_AMOUNT, "amount", "The amount in " + CURRENCY_UNIT},
                        {RPCResult::Type::STR_AMOUNT, "fee", "The amount of the fee in " + CURRENCY_UNIT + ". This is negative and only available for the\n"
                                     "'send' category of transactions."},
                    },
                    TransactionDescriptionString()),
                    {
                        {RPCResult::Type::ARR, "details", "",
                        {
                            {RPCResult::Type::OBJ, "", "",
                            {
                                {RPCResult::Type::BOOL, "involvesWatchonly", "Only returns true if imported addresses were involved in transaction."},
                                {RPCResult::Type::STR, "address", "The litecoin address involved in the transaction."},
                                {RPCResult::Type::STR, "category", "The transaction category.\n"
                                    "\"send\"                  Transactions sent.\n"
                                    "\"receive\"               Non-coinbase transactions received.\n"
                                    "\"generate\"              Coinbase transactions received with more than 100 confirmations.\n"
                                    "\"immature\"              Coinbase transactions received with 100 or fewer confirmations.\n"
                                    "\"orphan\"                Orphaned coinbase transactions received."},
                                {RPCResult::Type::STR_AMOUNT, "amount", "The amount in " + CURRENCY_UNIT},
                                {RPCResult::Type::STR, "label", "A comment for the address/transaction, if any"},
                                {RPCResult::Type::NUM, "vout", "the vout value"},
                                {RPCResult::Type::STR_AMOUNT, "fee", "The amount of the fee in " + CURRENCY_UNIT + ". This is negative and only available for the \n"
                                    "'send' category of transactions."},
                                {RPCResult::Type::BOOL, "abandoned", "'true' if the transaction has been abandoned (inputs are respendable). Only available for the \n"
                                     "'send' category of transactions."},
                            }},
                        }},
                        {RPCResult::Type::STR_HEX, "hex", "Raw data for transaction"},
                        {RPCResult::Type::OBJ, "decoded", "Optional, the decoded transaction (only present when `verbose` is passed)",
                        {
                            {RPCResult::Type::ELISION, "", "Equivalent to the RPC decoderawtransaction method, or the RPC getrawtransaction method when `verbose` is passed."},
                        }},
                    })
                },
                RPCExamples{
                    HelpExampleCli("gettransaction", "\"1075db55d416d3ca199f55b6084e2115b9345e16c5cf302fc80e9d5fbf5d48d\"")
            + HelpExampleCli("gettransaction", "\"1075db55d416d3ca199f55b6084e2115b9345e16c5cf302fc80e9d5fbf5d48d\" true")
            + HelpExampleCli("gettransaction", "\"1075db55d416d3ca199f55b6084e2115b9345e16c5cf302fc80e9d5fbf5d48d\" false true")
            + HelpExampleRpc("gettransaction", "\"1075db55d416d3ca199f55b6084e2115b9345e16c5cf302fc80e9d5fbf5d48d\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    LOCK(pwallet->cs_wallet);

    uint256 hash(ParseHashV(request.params[0], "txid"));

    isminefilter filter = ISMINE_SPENDABLE;

    if (ParseIncludeWatchonly(request.params[1], *pwallet)) {
        filter |= ISMINE_WATCH_ONLY;
    }

    bool verbose = request.params[2].isNull() ? false : request.params[2].get_bool();

    UniValue entry(UniValue::VOBJ);
    auto it = pwallet->mapWallet.find(hash);
    if (it == pwallet->mapWallet.end()) {
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid or non-wallet transaction id");
    }
    const CWalletTx& wtx = it->second;

    CAmount nCredit = wtx.GetCredit(filter);
    CAmount nDebit = wtx.GetDebit(filter);
    CAmount nNet = nCredit - nDebit;
    CAmount nFee = -wtx.GetFee(filter);

    entry.pushKV("amount", ValueFromAmount(nNet - nFee));
    if (wtx.IsFromMe(filter))
        entry.pushKV("fee", ValueFromAmount(nFee));

    WalletTxToJSON(pwallet->chain(), wtx, entry);

    UniValue details(UniValue::VARR);
    ListTransactions(pwallet, wtx, 0, false, details, filter, nullptr /* filter_label */);
    entry.pushKV("details", details);

    std::string strHex = EncodeHexTx(*wtx.tx, pwallet->chain().rpcSerializationFlags());
    entry.pushKV("hex", strHex);

    if (verbose) {
        UniValue decoded(UniValue::VOBJ);
        TxToUniv(*wtx.tx, uint256(), decoded, false);
        entry.pushKV("decoded", decoded);
    }

    return entry;
},
    };
}

static RPCHelpMan abandontransaction()
{
    return RPCHelpMan{"abandontransaction",
                "\nMark in-wallet transaction <txid> as abandoned\n"
                "This will mark this transaction and all its in-wallet descendants as abandoned which will allow\n"
                "for their inputs to be respent.  It can be used to replace \"stuck\" or evicted transactions.\n"
                "It only works on transactions which are not included in a block and are not currently in the mempool.\n"
                "It has no effect on transactions which are already abandoned.\n",
                {
                    {"txid", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The transaction id"},
                },
                RPCResult{RPCResult::Type::NONE, "", ""},
                RPCExamples{
                    HelpExampleCli("abandontransaction", "\"1075db55d416d3ca199f55b6084e2115b9345e16c5cf302fc80e9d5fbf5d48d\"")
            + HelpExampleRpc("abandontransaction", "\"1075db55d416d3ca199f55b6084e2115b9345e16c5cf302fc80e9d5fbf5d48d\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    LOCK(pwallet->cs_wallet);

    uint256 hash(ParseHashV(request.params[0], "txid"));

    if (!pwallet->mapWallet.count(hash)) {
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid or non-wallet transaction id");
    }
    if (!pwallet->AbandonTransaction(hash)) {
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Transaction not eligible for abandonment");
    }

    return NullUniValue;
},
    };
}


static RPCHelpMan backupwallet()
{
    return RPCHelpMan{"backupwallet",
                "\nSafely copies current wallet file to destination, which can be a directory or a path with filename.\n",
                {
                    {"destination", RPCArg::Type::STR, RPCArg::Optional::NO, "The destination directory or file"},
                },
                RPCResult{RPCResult::Type::NONE, "", ""},
                RPCExamples{
                    HelpExampleCli("backupwallet", "\"backup.dat\"")
            + HelpExampleRpc("backupwallet", "\"backup.dat\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    LOCK(pwallet->cs_wallet);

    std::string strDest = request.params[0].get_str();
    if (!pwallet->BackupWallet(strDest)) {
        throw JSONRPCError(RPC_WALLET_ERROR, "Error: Wallet backup failed!");
    }

    return NullUniValue;
},
    };
}


static RPCHelpMan keypoolrefill()
{
    return RPCHelpMan{"keypoolrefill",
                "\nFills the keypool."+
        HELP_REQUIRING_PASSPHRASE,
                {
                    {"newsize", RPCArg::Type::NUM, /* default */ "100", "The new keypool size"},
                },
                RPCResult{RPCResult::Type::NONE, "", ""},
                RPCExamples{
                    HelpExampleCli("keypoolrefill", "")
            + HelpExampleRpc("keypoolrefill", "")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    if (pwallet->IsLegacy() && pwallet->IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS)) {
        throw JSONRPCError(RPC_WALLET_ERROR, "Error: Private keys are disabled for this wallet");
    }

    LOCK(pwallet->cs_wallet);

    // 0 is interpreted by TopUpKeyPool() as the default keypool size given by -keypool
    unsigned int kpSize = 0;
    if (!request.params[0].isNull()) {
        if (request.params[0].get_int() < 0)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, expected valid size.");
        kpSize = (unsigned int)request.params[0].get_int();
    }

    EnsureWalletIsUnlocked(pwallet);
    pwallet->TopUpKeyPool(kpSize);

    if (pwallet->GetKeyPoolSize() < kpSize) {
        throw JSONRPCError(RPC_WALLET_ERROR, "Error refreshing keypool.");
    }

    return NullUniValue;
},
    };
}


static RPCHelpMan walletpassphrase()
{
    return RPCHelpMan{"walletpassphrase",
                "\nStores the wallet decryption key in memory for 'timeout' seconds.\n"
                "This is needed prior to performing transactions related to private keys such as sending litecoins\n"
            "\nNote:\n"
            "Issuing the walletpassphrase command while the wallet is already unlocked will set a new unlock\n"
            "time that overrides the old one.\n",
                {
                    {"passphrase", RPCArg::Type::STR, RPCArg::Optional::NO, "The wallet passphrase"},
                    {"timeout", RPCArg::Type::NUM, RPCArg::Optional::NO, "The time to keep the decryption key in seconds; capped at 100000000 (~3 years)."},
                },
                RPCResult{RPCResult::Type::NONE, "", ""},
                RPCExamples{
            "\nUnlock the wallet for 60 seconds\n"
            + HelpExampleCli("walletpassphrase", "\"my pass phrase\" 60") +
            "\nLock the wallet again (before 60 seconds)\n"
            + HelpExampleCli("walletlock", "") +
            "\nAs a JSON-RPC call\n"
            + HelpExampleRpc("walletpassphrase", "\"my pass phrase\", 60")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    int64_t nSleepTime;
    int64_t relock_time;
    // Prevent concurrent calls to walletpassphrase with the same wallet.
    LOCK(pwallet->m_unlock_mutex);
    {
        LOCK(pwallet->cs_wallet);

        if (!pwallet->IsCrypted()) {
            throw JSONRPCError(RPC_WALLET_WRONG_ENC_STATE, "Error: running with an unencrypted wallet, but walletpassphrase was called.");
        }

        // Note that the walletpassphrase is stored in request.params[0] which is not mlock()ed
        SecureString strWalletPass;
        strWalletPass.reserve(100);
        // TODO: get rid of this .c_str() by implementing SecureString::operator=(std::string)
        // Alternately, find a way to make request.params[0] mlock()'d to begin with.
        strWalletPass = request.params[0].get_str().c_str();

        // Get the timeout
        nSleepTime = request.params[1].get_int64();
        // Timeout cannot be negative, otherwise it will relock immediately
        if (nSleepTime < 0) {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Timeout cannot be negative.");
        }
        // Clamp timeout
        constexpr int64_t MAX_SLEEP_TIME = 100000000; // larger values trigger a macos/libevent bug?
        if (nSleepTime > MAX_SLEEP_TIME) {
            nSleepTime = MAX_SLEEP_TIME;
        }

        if (strWalletPass.empty()) {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "passphrase can not be empty");
        }

        if (!pwallet->Unlock(strWalletPass)) {
            throw JSONRPCError(RPC_WALLET_PASSPHRASE_INCORRECT, "Error: The wallet passphrase entered was incorrect.");
        }

        pwallet->TopUpKeyPool();

        pwallet->nRelockTime = GetTime() + nSleepTime;
        relock_time = pwallet->nRelockTime;
    }

    // rpcRunLater must be called without cs_wallet held otherwise a deadlock
    // can occur. The deadlock would happen when RPCRunLater removes the
    // previous timer (and waits for the callback to finish if already running)
    // and the callback locks cs_wallet.
    AssertLockNotHeld(wallet->cs_wallet);
    // Keep a weak pointer to the wallet so that it is possible to unload the
    // wallet before the following callback is called. If a valid shared pointer
    // is acquired in the callback then the wallet is still loaded.
    std::weak_ptr<CWallet> weak_wallet = wallet;
    pwallet->chain().rpcRunLater(strprintf("lockwallet(%s)", pwallet->GetName()), [weak_wallet, relock_time] {
        if (auto shared_wallet = weak_wallet.lock()) {
            LOCK(shared_wallet->cs_wallet);
            // Skip if this is not the most recent rpcRunLater callback.
            if (shared_wallet->nRelockTime != relock_time) return;
            shared_wallet->Lock();
            shared_wallet->nRelockTime = 0;
        }
    }, nSleepTime);

    return NullUniValue;
},
    };
}


static RPCHelpMan walletpassphrasechange()
{
    return RPCHelpMan{"walletpassphrasechange",
                "\nChanges the wallet passphrase from 'oldpassphrase' to 'newpassphrase'.\n",
                {
                    {"oldpassphrase", RPCArg::Type::STR, RPCArg::Optional::NO, "The current passphrase"},
                    {"newpassphrase", RPCArg::Type::STR, RPCArg::Optional::NO, "The new passphrase"},
                },
                RPCResult{RPCResult::Type::NONE, "", ""},
                RPCExamples{
                    HelpExampleCli("walletpassphrasechange", "\"old one\" \"new one\"")
            + HelpExampleRpc("walletpassphrasechange", "\"old one\", \"new one\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    LOCK(pwallet->cs_wallet);

    if (!pwallet->IsCrypted()) {
        throw JSONRPCError(RPC_WALLET_WRONG_ENC_STATE, "Error: running with an unencrypted wallet, but walletpassphrasechange was called.");
    }

    // TODO: get rid of these .c_str() calls by implementing SecureString::operator=(std::string)
    // Alternately, find a way to make request.params[0] mlock()'d to begin with.
    SecureString strOldWalletPass;
    strOldWalletPass.reserve(100);
    strOldWalletPass = request.params[0].get_str().c_str();

    SecureString strNewWalletPass;
    strNewWalletPass.reserve(100);
    strNewWalletPass = request.params[1].get_str().c_str();

    if (strOldWalletPass.empty() || strNewWalletPass.empty()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "passphrase can not be empty");
    }

    if (!pwallet->ChangeWalletPassphrase(strOldWalletPass, strNewWalletPass)) {
        throw JSONRPCError(RPC_WALLET_PASSPHRASE_INCORRECT, "Error: The wallet passphrase entered was incorrect.");
    }

    return NullUniValue;
},
    };
}


static RPCHelpMan walletlock()
{
    return RPCHelpMan{"walletlock",
                "\nRemoves the wallet encryption key from memory, locking the wallet.\n"
                "After calling this method, you will need to call walletpassphrase again\n"
                "before being able to call any methods which require the wallet to be unlocked.\n",
                {},
                RPCResult{RPCResult::Type::NONE, "", ""},
                RPCExamples{
            "\nSet the passphrase for 2 minutes to perform a transaction\n"
            + HelpExampleCli("walletpassphrase", "\"my pass phrase\" 120") +
            "\nPerform a send (requires passphrase set)\n"
            + HelpExampleCli("sendtoaddress", "\"" + EXAMPLE_ADDRESS[0] + "\" 1.0") +
            "\nClear the passphrase since we are done before 2 minutes is up\n"
            + HelpExampleCli("walletlock", "") +
            "\nAs a JSON-RPC call\n"
            + HelpExampleRpc("walletlock", "")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    LOCK(pwallet->cs_wallet);

    if (!pwallet->IsCrypted()) {
        throw JSONRPCError(RPC_WALLET_WRONG_ENC_STATE, "Error: running with an unencrypted wallet, but walletlock was called.");
    }

    pwallet->Lock();
    pwallet->nRelockTime = 0;

    return NullUniValue;
},
    };
}


static RPCHelpMan encryptwallet()
{
    return RPCHelpMan{"encryptwallet",
                "\nEncrypts the wallet with 'passphrase'. This is for first time encryption.\n"
                "After this, any calls that interact with private keys such as sending or signing \n"
                "will require the passphrase to be set prior the making these calls.\n"
                "Use the walletpassphrase call for this, and then walletlock call.\n"
                "If the wallet is already encrypted, use the walletpassphrasechange call.\n",
                {
                    {"passphrase", RPCArg::Type::STR, RPCArg::Optional::NO, "The pass phrase to encrypt the wallet with. It must be at least 1 character, but should be long."},
                },
                RPCResult{RPCResult::Type::STR, "", "A string with further instructions"},
                RPCExamples{
            "\nEncrypt your wallet\n"
            + HelpExampleCli("encryptwallet", "\"my pass phrase\"") +
            "\nNow set the passphrase to use the wallet, such as for signing or sending litecoin\n"
            + HelpExampleCli("walletpassphrase", "\"my pass phrase\"") +
            "\nNow we can do something like sign\n"
            + HelpExampleCli("signmessage", "\"address\" \"test message\"") +
            "\nNow lock the wallet again by removing the passphrase\n"
            + HelpExampleCli("walletlock", "") +
            "\nAs a JSON-RPC call\n"
            + HelpExampleRpc("encryptwallet", "\"my pass phrase\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    LOCK(pwallet->cs_wallet);

    if (pwallet->IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS)) {
        throw JSONRPCError(RPC_WALLET_ENCRYPTION_FAILED, "Error: wallet does not contain private keys, nothing to encrypt.");
    }

    if (pwallet->IsCrypted()) {
        throw JSONRPCError(RPC_WALLET_WRONG_ENC_STATE, "Error: running with an encrypted wallet, but encryptwallet was called.");
    }

    // TODO: get rid of this .c_str() by implementing SecureString::operator=(std::string)
    // Alternately, find a way to make request.params[0] mlock()'d to begin with.
    SecureString strWalletPass;
    strWalletPass.reserve(100);
    strWalletPass = request.params[0].get_str().c_str();

    if (strWalletPass.empty()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "passphrase can not be empty");
    }

    if (!pwallet->EncryptWallet(strWalletPass)) {
        throw JSONRPCError(RPC_WALLET_ENCRYPTION_FAILED, "Error: Failed to encrypt the wallet.");
    }

    return "wallet encrypted; The keypool has been flushed and a new HD seed was generated (if you are using HD). You need to make a new backup.";
},
    };
}

static RPCHelpMan lockunspent()
{
    return RPCHelpMan{"lockunspent",
                "\nUpdates list of temporarily unspendable outputs.\n"
                "Temporarily lock (unlock=false) or unlock (unlock=true) specified transaction outputs.\n"
                "If no transaction outputs are specified when unlocking then all current locked transaction outputs are unlocked.\n"
                "A locked transaction output will not be chosen by automatic coin selection, when spending litecoins.\n"
                "Manually selected coins are automatically unlocked.\n"
                "Locks are stored in memory only. Nodes start with zero locked outputs, and the locked output list\n"
                "is always cleared (by virtue of process exit) when a node stops or fails.\n"
                "Also see the listunspent call\n",
                {
                    {"unlock", RPCArg::Type::BOOL, RPCArg::Optional::NO, "Whether to unlock (true) or lock (false) the specified transactions"},
                    {"transactions", RPCArg::Type::ARR, /* default */ "empty array", "The transaction outputs and within each, the txid (string) vout (numeric).",
                        {
                            {"", RPCArg::Type::OBJ, RPCArg::Optional::OMITTED, "",
                                {
                                    {"txid", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The transaction id"},
                                    {"vout", RPCArg::Type::NUM, RPCArg::Optional::NO, "The output number"},
                                },
                            },
                        },
                    },
                },
                RPCResult{
                    RPCResult::Type::BOOL, "", "Whether the command was successful or not"
                },
                RPCExamples{
            "\nList the unspent transactions\n"
            + HelpExampleCli("listunspent", "") +
            "\nLock an unspent transaction\n"
            + HelpExampleCli("lockunspent", "false \"[{\\\"txid\\\":\\\"a08e6907dbbd3d809776dbfc5d82e371b764ed838b5655e72f463568df1aadf0\\\",\\\"vout\\\":1}]\"") +
            "\nList the locked transactions\n"
            + HelpExampleCli("listlockunspent", "") +
            "\nUnlock the transaction again\n"
            + HelpExampleCli("lockunspent", "true \"[{\\\"txid\\\":\\\"a08e6907dbbd3d809776dbfc5d82e371b764ed838b5655e72f463568df1aadf0\\\",\\\"vout\\\":1}]\"") +
            "\nAs a JSON-RPC call\n"
            + HelpExampleRpc("lockunspent", "false, \"[{\\\"txid\\\":\\\"a08e6907dbbd3d809776dbfc5d82e371b764ed838b5655e72f463568df1aadf0\\\",\\\"vout\\\":1}]\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    LOCK(pwallet->cs_wallet);

    RPCTypeCheckArgument(request.params[0], UniValue::VBOOL);

    bool fUnlock = request.params[0].get_bool();

    if (request.params[1].isNull()) {
        if (fUnlock)
            pwallet->UnlockAllCoins();
        return true;
    }

    RPCTypeCheckArgument(request.params[1], UniValue::VARR);

    const UniValue& output_params = request.params[1];

    // Create and validate the COutPoints first.

    std::vector<COutPoint> outputs;
    outputs.reserve(output_params.size());

    for (unsigned int idx = 0; idx < output_params.size(); idx++) {
        const UniValue& o = output_params[idx].get_obj();

        // MW: TODO - Support locking MWEB output IDs
        RPCTypeCheckObj(o,
            {
                {"txid", UniValueType(UniValue::VSTR)},
                {"vout", UniValueType(UniValue::VNUM)},
            });

        const uint256 txid(ParseHashO(o, "txid"));
        const int nOutput = find_value(o, "vout").get_int();
        if (nOutput < 0) {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, vout cannot be negative");
        }

        const COutPoint outpt(txid, nOutput);

        const auto it = pwallet->mapWallet.find(outpt.hash);
        if (it == pwallet->mapWallet.end()) {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, unknown transaction");
        }

        const CWalletTx& trans = it->second;

        if (outpt.n >= trans.tx->vout.size()) {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, vout index out of bounds");
        }

        if (pwallet->IsSpent(COutPoint(outpt.hash, outpt.n))) {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, expected unspent output");
        }

        const bool is_locked = pwallet->IsLockedCoin(outpt);

        if (fUnlock && !is_locked) {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, expected locked output");
        }

        if (!fUnlock && is_locked) {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, output already locked");
        }

        outputs.push_back(outpt);
    }

    // Atomically set (un)locked status for the outputs.
    for (const COutPoint& outpt : outputs) {
        if (fUnlock) pwallet->UnlockCoin(outpt);
        else pwallet->LockCoin(outpt);
    }

    return true;
},
    };
}

static RPCHelpMan listlockunspent()
{
    return RPCHelpMan{"listlockunspent",
                "\nReturns list of temporarily unspendable outputs.\n"
                "See the lockunspent call to lock and unlock transactions for spending.\n",
                {},
                RPCResult{
                    RPCResult::Type::ARR, "", "",
                    {
                        {RPCResult::Type::OBJ, "", "",
                        {
                            {RPCResult::Type::STR_HEX, "txid", "The transaction id locked"},
                            {RPCResult::Type::NUM, "vout", "The vout value"},
                        }},
                    }
                },
                RPCExamples{
            "\nList the unspent transactions\n"
            + HelpExampleCli("listunspent", "") +
            "\nLock an unspent transaction\n"
            + HelpExampleCli("lockunspent", "false \"[{\\\"txid\\\":\\\"a08e6907dbbd3d809776dbfc5d82e371b764ed838b5655e72f463568df1aadf0\\\",\\\"vout\\\":1}]\"") +
            "\nList the locked transactions\n"
            + HelpExampleCli("listlockunspent", "") +
            "\nUnlock the transaction again\n"
            + HelpExampleCli("lockunspent", "true \"[{\\\"txid\\\":\\\"a08e6907dbbd3d809776dbfc5d82e371b764ed838b5655e72f463568df1aadf0\\\",\\\"vout\\\":1}]\"") +
            "\nAs a JSON-RPC call\n"
            + HelpExampleRpc("listlockunspent", "")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    LOCK(pwallet->cs_wallet);

    std::vector<OutputIndex> vOutpts;
    pwallet->ListLockedCoins(vOutpts);

    UniValue ret(UniValue::VARR);

    for (const OutputIndex& output : vOutpts) {
        UniValue o(UniValue::VOBJ);

        if (output.type() == typeid(COutPoint)) {
            const COutPoint& outpt = boost::get<COutPoint>(output);
            o.pushKV("txid", outpt.hash.GetHex());
            o.pushKV("vout", (int)outpt.n);
        } else {
            o.pushKV("mweb_out", boost::get<mw::Hash>(output).ToHex());
        }

        ret.push_back(o);
    }

    return ret;
},
    };
}

static RPCHelpMan settxfee()
{
    return RPCHelpMan{"settxfee",
                "\nSet the transaction fee per kB for this wallet. Overrides the global -paytxfee command line parameter.\n"
                "Can be deactivated by passing 0 as the fee. In that case automatic fee selection will be used by default.\n",
                {
                    {"amount", RPCArg::Type::AMOUNT, RPCArg::Optional::NO, "The transaction fee in " + CURRENCY_UNIT + "/kvB"},
                },
                RPCResult{
                    RPCResult::Type::BOOL, "", "Returns true if successful"
                },
                RPCExamples{
                    HelpExampleCli("settxfee", "0.00001")
            + HelpExampleRpc("settxfee", "0.00001")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    LOCK(pwallet->cs_wallet);

    CAmount nAmount = AmountFromValue(request.params[0]);
    CFeeRate tx_fee_rate(nAmount, 1000, 0);
    CFeeRate max_tx_fee_rate(pwallet->m_default_max_tx_fee, 1000, 0);
    if (tx_fee_rate == CFeeRate(0)) {
        // automatic selection
    } else if (tx_fee_rate < pwallet->chain().relayMinFee()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("txfee cannot be less than min relay tx fee (%s)", pwallet->chain().relayMinFee().ToString()));
    } else if (tx_fee_rate < pwallet->m_min_fee) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("txfee cannot be less than wallet min fee (%s)", pwallet->m_min_fee.ToString()));
    } else if (tx_fee_rate > max_tx_fee_rate) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("txfee cannot be more than wallet max tx fee (%s)", max_tx_fee_rate.ToString()));
    }

    pwallet->m_pay_tx_fee = tx_fee_rate;
    return true;
},
    };
}

static RPCHelpMan getbalances()
{
    return RPCHelpMan{
        "getbalances",
        "Returns an object with all balances in " + CURRENCY_UNIT + ".\n",
        {},
        RPCResult{
            RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::OBJ, "mine", "balances from outputs that the wallet can sign",
                {
                    {RPCResult::Type::STR_AMOUNT, "trusted", "trusted balance (outputs created by the wallet or confirmed outputs)"},
                    {RPCResult::Type::STR_AMOUNT, "untrusted_pending", "untrusted pending balance (outputs created by others that are in the mempool)"},
                    {RPCResult::Type::STR_AMOUNT, "immature", "balance from immature coinbase outputs"},
                    {RPCResult::Type::STR_AMOUNT, "used", "(only present if avoid_reuse is set) balance from coins sent to addresses that were previously spent from (potentially privacy violating)"},
                }},
                {RPCResult::Type::OBJ, "watchonly", "watchonly balances (not present if wallet does not watch anything)",
                {
                    {RPCResult::Type::STR_AMOUNT, "trusted", "trusted balance (outputs created by the wallet or confirmed outputs)"},
                    {RPCResult::Type::STR_AMOUNT, "untrusted_pending", "untrusted pending balance (outputs created by others that are in the mempool)"},
                    {RPCResult::Type::STR_AMOUNT, "immature", "balance from immature coinbase outputs"},
                }},
            }
            },
        RPCExamples{
            HelpExampleCli("getbalances", "") +
            HelpExampleRpc("getbalances", "")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const rpc_wallet = GetWalletForJSONRPCRequest(request);
    if (!rpc_wallet) return NullUniValue;
    CWallet& wallet = *rpc_wallet;

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    wallet.BlockUntilSyncedToCurrentChain();

    LOCK(wallet.cs_wallet);

    const auto bal = wallet.GetBalance();
    UniValue balances{UniValue::VOBJ};
    {
        UniValue balances_mine{UniValue::VOBJ};
        balances_mine.pushKV("trusted", ValueFromAmount(bal.m_mine_trusted));
        balances_mine.pushKV("untrusted_pending", ValueFromAmount(bal.m_mine_untrusted_pending));
        balances_mine.pushKV("immature", ValueFromAmount(bal.m_mine_immature));
        if (wallet.IsWalletFlagSet(WALLET_FLAG_AVOID_REUSE)) {
            // If the AVOID_REUSE flag is set, bal has been set to just the un-reused address balance. Get
            // the total balance, and then subtract bal to get the reused address balance.
            const auto full_bal = wallet.GetBalance(0, false);
            balances_mine.pushKV("used", ValueFromAmount(full_bal.m_mine_trusted + full_bal.m_mine_untrusted_pending - bal.m_mine_trusted - bal.m_mine_untrusted_pending));
        }
        balances.pushKV("mine", balances_mine);
    }
    auto spk_man = wallet.GetLegacyScriptPubKeyMan();
    if (spk_man && spk_man->HaveWatchOnly()) {
        UniValue balances_watchonly{UniValue::VOBJ};
        balances_watchonly.pushKV("trusted", ValueFromAmount(bal.m_watchonly_trusted));
        balances_watchonly.pushKV("untrusted_pending", ValueFromAmount(bal.m_watchonly_untrusted_pending));
        balances_watchonly.pushKV("immature", ValueFromAmount(bal.m_watchonly_immature));
        balances.pushKV("watchonly", balances_watchonly);
    }
    return balances;
},
    };
}

static RPCHelpMan getwalletinfo()
{
    return RPCHelpMan{"getwalletinfo",
                "Returns an object containing various wallet state info.\n",
                {},
                RPCResult{
                    RPCResult::Type::OBJ, "", "",
                    {
                        {
                        {RPCResult::Type::STR, "walletname", "the wallet name"},
                        {RPCResult::Type::NUM, "walletversion", "the wallet version"},
                        {RPCResult::Type::STR, "format", "the database format (bdb or sqlite)"},
                        {RPCResult::Type::STR_AMOUNT, "balance", "DEPRECATED. Identical to getbalances().mine.trusted"},
                        {RPCResult::Type::STR_AMOUNT, "unconfirmed_balance", "DEPRECATED. Identical to getbalances().mine.untrusted_pending"},
                        {RPCResult::Type::STR_AMOUNT, "immature_balance", "DEPRECATED. Identical to getbalances().mine.immature"},
                        {RPCResult::Type::NUM, "txcount", "the total number of transactions in the wallet"},
                        {RPCResult::Type::NUM_TIME, "keypoololdest", "the " + UNIX_EPOCH_TIME + " of the oldest pre-generated key in the key pool. Legacy wallets only."},
                        {RPCResult::Type::NUM, "keypoolsize", "how many new keys are pre-generated (only counts external keys)"},
                        {RPCResult::Type::NUM, "keypoolsize_hd_internal", "how many new keys are pre-generated for internal use (used for change outputs, only appears if the wallet is using this feature, otherwise external keys are used)"},
                        {RPCResult::Type::NUM_TIME, "unlocked_until", /* optional */ true, "the " + UNIX_EPOCH_TIME + " until which the wallet is unlocked for transfers, or 0 if the wallet is locked (only present for passphrase-encrypted wallets)"},
                        {RPCResult::Type::STR_AMOUNT, "paytxfee", "the transaction fee configuration, set in " + CURRENCY_UNIT + "/kvB"},
                        {RPCResult::Type::STR_HEX, "hdseedid", /* optional */ true, "the Hash160 of the HD seed (only present when HD is enabled)"},
                        {RPCResult::Type::BOOL, "private_keys_enabled", "false if privatekeys are disabled for this wallet (enforced watch-only wallet)"},
                        {RPCResult::Type::BOOL, "avoid_reuse", "whether this wallet tracks clean/dirty coins in terms of reuse"},
                        {RPCResult::Type::OBJ, "scanning", "current scanning details, or false if no scan is in progress",
                        {
                            {RPCResult::Type::NUM, "duration", "elapsed seconds since scan start"},
                            {RPCResult::Type::NUM, "progress", "scanning progress percentage [0.0, 1.0]"},
                        }},
                        {RPCResult::Type::BOOL, "descriptors", "whether this wallet uses descriptors for scriptPubKey management"},
                    }},
                },
                RPCExamples{
                    HelpExampleCli("getwalletinfo", "")
            + HelpExampleRpc("getwalletinfo", "")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    LOCK(pwallet->cs_wallet);

    UniValue obj(UniValue::VOBJ);

    size_t kpExternalSize = pwallet->KeypoolCountExternalKeys();
    const auto bal = pwallet->GetBalance();
    int64_t kp_oldest = pwallet->GetOldestKeyPoolTime();
    obj.pushKV("walletname", pwallet->GetName());
    obj.pushKV("walletversion", pwallet->GetVersion());
    obj.pushKV("format", pwallet->GetDatabase().Format());
    obj.pushKV("balance", ValueFromAmount(bal.m_mine_trusted));
    obj.pushKV("unconfirmed_balance", ValueFromAmount(bal.m_mine_untrusted_pending));
    obj.pushKV("immature_balance", ValueFromAmount(bal.m_mine_immature));
    obj.pushKV("txcount",       (int)pwallet->mapWallet.size());
    if (kp_oldest > 0) {
        obj.pushKV("keypoololdest", kp_oldest);
    }
    obj.pushKV("keypoolsize", (int64_t)kpExternalSize);

    LegacyScriptPubKeyMan* spk_man = pwallet->GetLegacyScriptPubKeyMan();
    if (spk_man) {
        CKeyID seed_id = spk_man->GetHDChain().seed_id;
        if (!seed_id.IsNull()) {
            obj.pushKV("hdseedid", seed_id.GetHex());
        }
    }

    if (pwallet->CanSupportFeature(FEATURE_HD_SPLIT)) {
        obj.pushKV("keypoolsize_hd_internal",   (int64_t)(pwallet->GetKeyPoolSize() - kpExternalSize));
    }
    if (pwallet->IsCrypted()) {
        obj.pushKV("unlocked_until", pwallet->nRelockTime);
    }
    obj.pushKV("paytxfee", ValueFromAmount(pwallet->m_pay_tx_fee.GetFeePerK()));
    obj.pushKV("private_keys_enabled", !pwallet->IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS));
    obj.pushKV("avoid_reuse", pwallet->IsWalletFlagSet(WALLET_FLAG_AVOID_REUSE));
    if (pwallet->IsScanning()) {
        UniValue scanning(UniValue::VOBJ);
        scanning.pushKV("duration", pwallet->ScanningDuration() / 1000);
        scanning.pushKV("progress", pwallet->ScanningProgress());
        obj.pushKV("scanning", scanning);
    } else {
        obj.pushKV("scanning", false);
    }
    obj.pushKV("descriptors", pwallet->IsWalletFlagSet(WALLET_FLAG_DESCRIPTORS));
    return obj;
},
    };
}

static RPCHelpMan listwalletdir()
{
    return RPCHelpMan{"listwalletdir",
                "Returns a list of wallets in the wallet directory.\n",
                {},
                RPCResult{
                    RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::ARR, "wallets", "",
                        {
                            {RPCResult::Type::OBJ, "", "",
                            {
                                {RPCResult::Type::STR, "name", "The wallet name"},
                            }},
                        }},
                    }
                },
                RPCExamples{
                    HelpExampleCli("listwalletdir", "")
            + HelpExampleRpc("listwalletdir", "")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    UniValue wallets(UniValue::VARR);
    for (const auto& path : ListWalletDir()) {
        UniValue wallet(UniValue::VOBJ);
        wallet.pushKV("name", path.string());
        wallets.push_back(wallet);
    }

    UniValue result(UniValue::VOBJ);
    result.pushKV("wallets", wallets);
    return result;
},
    };
}

static RPCHelpMan listwallets()
{
    return RPCHelpMan{"listwallets",
                "Returns a list of currently loaded wallets.\n"
                "For full information on the wallet, use \"getwalletinfo\"\n",
                {},
                RPCResult{
                    RPCResult::Type::ARR, "", "",
                    {
                        {RPCResult::Type::STR, "walletname", "the wallet name"},
                    }
                },
                RPCExamples{
                    HelpExampleCli("listwallets", "")
            + HelpExampleRpc("listwallets", "")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    UniValue obj(UniValue::VARR);

    for (const std::shared_ptr<CWallet>& wallet : GetWallets()) {
        LOCK(wallet->cs_wallet);
        obj.push_back(wallet->GetName());
    }

    return obj;
},
    };
}

static RPCHelpMan loadwallet()
{
    return RPCHelpMan{"loadwallet",
                "\nLoads a wallet from a wallet file or directory."
                "\nNote that all wallet command-line options used when starting litecoind will be"
                "\napplied to the new wallet (eg -rescan, etc).\n",
                {
                    {"filename", RPCArg::Type::STR, RPCArg::Optional::NO, "The wallet directory or .dat file."},
                    {"load_on_startup", RPCArg::Type::BOOL, /* default */ "null", "Save wallet name to persistent settings and load on startup. True to add wallet to startup list, false to remove, null to leave unchanged."},
                },
                RPCResult{
                    RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::STR, "name", "The wallet name if loaded successfully."},
                        {RPCResult::Type::STR, "warning", "Warning message if wallet was not loaded cleanly."},
                    }
                },
                RPCExamples{
                    HelpExampleCli("loadwallet", "\"test.dat\"")
            + HelpExampleRpc("loadwallet", "\"test.dat\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    WalletContext& context = EnsureWalletContext(request.context);
    const std::string name(request.params[0].get_str());

    DatabaseOptions options;
    DatabaseStatus status;
    options.require_existing = true;
    bilingual_str error;
    std::vector<bilingual_str> warnings;
    Optional<bool> load_on_start = request.params[1].isNull() ? nullopt : Optional<bool>(request.params[1].get_bool());
    std::shared_ptr<CWallet> const wallet = LoadWallet(*context.chain, name, load_on_start, options, status, error, warnings);
    if (!wallet) {
        // Map bad format to not found, since bad format is returned when the
        // wallet directory exists, but doesn't contain a data file.
        RPCErrorCode code = status == DatabaseStatus::FAILED_NOT_FOUND || status == DatabaseStatus::FAILED_BAD_FORMAT ? RPC_WALLET_NOT_FOUND : RPC_WALLET_ERROR;
        throw JSONRPCError(code, error.original);
    }

    UniValue obj(UniValue::VOBJ);
    obj.pushKV("name", wallet->GetName());
    obj.pushKV("warning", Join(warnings, Untranslated("\n")).original);

    return obj;
},
    };
}

static RPCHelpMan setwalletflag()
{
            std::string flags = "";
            for (auto& it : WALLET_FLAG_MAP)
                if (it.second & MUTABLE_WALLET_FLAGS)
                    flags += (flags == "" ? "" : ", ") + it.first;

    return RPCHelpMan{"setwalletflag",
                "\nChange the state of the given wallet flag for a wallet.\n",
                {
                    {"flag", RPCArg::Type::STR, RPCArg::Optional::NO, "The name of the flag to change. Current available flags: " + flags},
                    {"value", RPCArg::Type::BOOL, /* default */ "true", "The new state."},
                },
                RPCResult{
                    RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::STR, "flag_name", "The name of the flag that was modified"},
                        {RPCResult::Type::BOOL, "flag_state", "The new state of the flag"},
                        {RPCResult::Type::STR, "warnings", "Any warnings associated with the change"},
                    }
                },
                RPCExamples{
                    HelpExampleCli("setwalletflag", "avoid_reuse")
                  + HelpExampleRpc("setwalletflag", "\"avoid_reuse\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    std::string flag_str = request.params[0].get_str();
    bool value = request.params[1].isNull() || request.params[1].get_bool();

    if (!WALLET_FLAG_MAP.count(flag_str)) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Unknown wallet flag: %s", flag_str));
    }

    auto flag = WALLET_FLAG_MAP.at(flag_str);

    if (!(flag & MUTABLE_WALLET_FLAGS)) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Wallet flag is immutable: %s", flag_str));
    }

    UniValue res(UniValue::VOBJ);

    if (pwallet->IsWalletFlagSet(flag) == value) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Wallet flag is already set to %s: %s", value ? "true" : "false", flag_str));
    }

    res.pushKV("flag_name", flag_str);
    res.pushKV("flag_state", value);

    if (value) {
        pwallet->SetWalletFlag(flag);
    } else {
        pwallet->UnsetWalletFlag(flag);
    }

    if (flag && value && WALLET_FLAG_CAVEATS.count(flag)) {
        res.pushKV("warnings", WALLET_FLAG_CAVEATS.at(flag));
    }

    return res;
},
    };
}

static RPCHelpMan createwallet()
{
    return RPCHelpMan{
        "createwallet",
        "\nCreates and loads a new wallet.\n",
        {
            {"wallet_name", RPCArg::Type::STR, RPCArg::Optional::NO, "The name for the new wallet. If this is a path, the wallet will be created at the path location."},
            {"disable_private_keys", RPCArg::Type::BOOL, /* default */ "false", "Disable the possibility of private keys (only watchonlys are possible in this mode)."},
            {"blank", RPCArg::Type::BOOL, /* default */ "false", "Create a blank wallet. A blank wallet has no keys or HD seed. One can be set using sethdseed."},
            {"passphrase", RPCArg::Type::STR, RPCArg::Optional::OMITTED, "Encrypt the wallet with this passphrase."},
            {"avoid_reuse", RPCArg::Type::BOOL, /* default */ "false", "Keep track of coin reuse, and treat dirty and clean coins differently with privacy considerations in mind."},
            {"descriptors", RPCArg::Type::BOOL, /* default */ "false", "Create a native descriptor wallet. The wallet will use descriptors internally to handle address creation"},
            {"load_on_startup", RPCArg::Type::BOOL, /* default */ "null", "Save wallet name to persistent settings and load on startup. True to add wallet to startup list, false to remove, null to leave unchanged."},
        },
        RPCResult{
            RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::STR, "name", "The wallet name if created successfully. If the wallet was created using a full path, the wallet_name will be the full path."},
                {RPCResult::Type::STR, "warning", "Warning message if wallet was not loaded cleanly."},
            }
        },
        RPCExamples{
            HelpExampleCli("createwallet", "\"testwallet\"")
            + HelpExampleRpc("createwallet", "\"testwallet\"")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    WalletContext& context = EnsureWalletContext(request.context);
    uint64_t flags = 0;
    if (!request.params[1].isNull() && request.params[1].get_bool()) {
        flags |= WALLET_FLAG_DISABLE_PRIVATE_KEYS;
    }

    if (!request.params[2].isNull() && request.params[2].get_bool()) {
        flags |= WALLET_FLAG_BLANK_WALLET;
    }
    SecureString passphrase;
    passphrase.reserve(100);
    std::vector<bilingual_str> warnings;
    if (!request.params[3].isNull()) {
        passphrase = request.params[3].get_str().c_str();
        if (passphrase.empty()) {
            // Empty string means unencrypted
            warnings.emplace_back(Untranslated("Empty string given as passphrase, wallet will not be encrypted."));
        }
    }

    if (!request.params[4].isNull() && request.params[4].get_bool()) {
        flags |= WALLET_FLAG_AVOID_REUSE;
    }
    if (!request.params[5].isNull() && request.params[5].get_bool()) {
#ifndef USE_SQLITE
        throw JSONRPCError(RPC_WALLET_ERROR, "Compiled without sqlite support (required for descriptor wallets)");
#endif
        flags |= WALLET_FLAG_DESCRIPTORS;
        warnings.emplace_back(Untranslated("Wallet is an experimental descriptor wallet"));
    }

    DatabaseOptions options;
    DatabaseStatus status;
    options.require_create = true;
    options.create_flags = flags;
    options.create_passphrase = passphrase;
    bilingual_str error;
    Optional<bool> load_on_start = request.params[6].isNull() ? nullopt : Optional<bool>(request.params[6].get_bool());
    std::shared_ptr<CWallet> wallet = CreateWallet(*context.chain, request.params[0].get_str(), load_on_start, options, status, error, warnings);
    if (!wallet) {
        RPCErrorCode code = status == DatabaseStatus::FAILED_ENCRYPT ? RPC_WALLET_ENCRYPTION_FAILED : RPC_WALLET_ERROR;
        throw JSONRPCError(code, error.original);
    }

    UniValue obj(UniValue::VOBJ);
    obj.pushKV("name", wallet->GetName());
    obj.pushKV("warning", Join(warnings, Untranslated("\n")).original);

    return obj;
},
    };
}

static RPCHelpMan unloadwallet()
{
    return RPCHelpMan{"unloadwallet",
                "Unloads the wallet referenced by the request endpoint otherwise unloads the wallet specified in the argument.\n"
                "Specifying the wallet name on a wallet endpoint is invalid.",
                {
                    {"wallet_name", RPCArg::Type::STR, /* default */ "the wallet name from the RPC endpoint", "The name of the wallet to unload. Must be provided in the RPC endpoint or this parameter (but not both)."},
                    {"load_on_startup", RPCArg::Type::BOOL, /* default */ "null", "Save wallet name to persistent settings and load on startup. True to add wallet to startup list, false to remove, null to leave unchanged."},
                },
                RPCResult{RPCResult::Type::OBJ, "", "", {
                    {RPCResult::Type::STR, "warning", "Warning message if wallet was not unloaded cleanly."},
                }},
                RPCExamples{
                    HelpExampleCli("unloadwallet", "wallet_name")
            + HelpExampleRpc("unloadwallet", "wallet_name")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::string wallet_name;
    if (GetWalletNameFromJSONRPCRequest(request, wallet_name)) {
        if (!request.params[0].isNull()) {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Both the RPC endpoint wallet and wallet_name parameter were provided (only one allowed)");
        }
    } else {
        wallet_name = request.params[0].get_str();
    }

    std::shared_ptr<CWallet> wallet = GetWallet(wallet_name);
    if (!wallet) {
        throw JSONRPCError(RPC_WALLET_NOT_FOUND, "Requested wallet does not exist or is not loaded");
    }

    // Release the "main" shared pointer and prevent further notifications.
    // Note that any attempt to load the same wallet would fail until the wallet
    // is destroyed (see CheckUniqueFileid).
    std::vector<bilingual_str> warnings;
    Optional<bool> load_on_start = request.params[1].isNull() ? nullopt : Optional<bool>(request.params[1].get_bool());
    if (!RemoveWallet(wallet, load_on_start, warnings)) {
        throw JSONRPCError(RPC_MISC_ERROR, "Requested wallet already unloaded");
    }

    UnloadWallet(std::move(wallet));

    UniValue result(UniValue::VOBJ);
    result.pushKV("warning", Join(warnings, Untranslated("\n")).original);
    return result;
},
    };
}

static RPCHelpMan listunspent()
{
    return RPCHelpMan{
                "listunspent",
                "\nReturns array of unspent transaction outputs\n"
                "with between minconf and maxconf (inclusive) confirmations.\n"
                "Optionally filter to only include txouts paid to specified addresses.\n",
                {
                    {"minconf", RPCArg::Type::NUM, /* default */ "1", "The minimum confirmations to filter"},
                    {"maxconf", RPCArg::Type::NUM, /* default */ "9999999", "The maximum confirmations to filter"},
                    {"addresses", RPCArg::Type::ARR, /* default */ "empty array", "The litecoin addresses to filter",
                        {
                            {"address", RPCArg::Type::STR, RPCArg::Optional::OMITTED, "litecoin address"},
                        },
                    },
                    {"include_unsafe", RPCArg::Type::BOOL, /* default */ "true", "Include outputs that are not safe to spend\n"
                              "See description of \"safe\" attribute below."},
                    {"query_options", RPCArg::Type::OBJ, RPCArg::Optional::OMITTED_NAMED_ARG, "JSON with query options",
                        {
                            {"minimumAmount", RPCArg::Type::AMOUNT, /* default */ "0", "Minimum value of each UTXO in " + CURRENCY_UNIT + ""},
                            {"maximumAmount", RPCArg::Type::AMOUNT, /* default */ "unlimited", "Maximum value of each UTXO in " + CURRENCY_UNIT + ""},
                            {"maximumCount", RPCArg::Type::NUM, /* default */ "unlimited", "Maximum number of UTXOs"},
                            {"minimumSumAmount", RPCArg::Type::AMOUNT, /* default */ "unlimited", "Minimum sum value of all UTXOs in " + CURRENCY_UNIT + ""},
                        },
                        "query_options"},
                },
                RPCResult{
                    RPCResult::Type::ARR, "", "",
                    {
                        {RPCResult::Type::OBJ, "", "",
                        {
                            {RPCResult::Type::STR_HEX, "txid", "the transaction id"},
                            {RPCResult::Type::NUM, "vout", "the vout value"},
                            {RPCResult::Type::STR, "address", "the litecoin address"},
                            {RPCResult::Type::STR, "label", "The associated label, or \"\" for the default label"},
                            {RPCResult::Type::STR, "scriptPubKey", "the script key"},
                            {RPCResult::Type::STR_AMOUNT, "amount", "the transaction output amount in " + CURRENCY_UNIT},
                            {RPCResult::Type::NUM, "confirmations", "The number of confirmations"},
                            {RPCResult::Type::STR_HEX, "redeemScript", "The redeemScript if scriptPubKey is P2SH"},
                            {RPCResult::Type::STR, "witnessScript", "witnessScript if the scriptPubKey is P2WSH or P2SH-P2WSH"},
                            {RPCResult::Type::BOOL, "spendable", "Whether we have the private keys to spend this output"},
                            {RPCResult::Type::BOOL, "solvable", "Whether we know how to spend this output, ignoring the lack of keys"},
                            {RPCResult::Type::BOOL, "reused", "(only present if avoid_reuse is set) Whether this output is reused/dirty (sent to an address that was previously spent from)"},
                            {RPCResult::Type::STR, "desc", "(only when solvable) A descriptor for spending this output"},
                            {RPCResult::Type::BOOL, "safe", "Whether this output is considered safe to spend. Unconfirmed transactions\n"
                                                            "from outside keys and unconfirmed replacement transactions are considered unsafe\n"
                                                            "and are not eligible for spending by fundrawtransaction and sendtoaddress."},
                        }},
                    }
                },
                RPCExamples{
                    HelpExampleCli("listunspent", "")
            + HelpExampleCli("listunspent", "6 9999999 \"[\\\"" + EXAMPLE_ADDRESS[0] + "\\\",\\\"" + EXAMPLE_ADDRESS[1] + "\\\"]\"")
            + HelpExampleRpc("listunspent", "6, 9999999 \"[\\\"" + EXAMPLE_ADDRESS[0] + "\\\",\\\"" + EXAMPLE_ADDRESS[1] + "\\\"]\"")
            + HelpExampleCli("listunspent", "6 9999999 '[]' true '{ \"minimumAmount\": 0.005 }'")
            + HelpExampleRpc("listunspent", "6, 9999999, [] , true, { \"minimumAmount\": 0.005 } ")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    int nMinDepth = 1;
    if (!request.params[0].isNull()) {
        RPCTypeCheckArgument(request.params[0], UniValue::VNUM);
        nMinDepth = request.params[0].get_int();
    }

    int nMaxDepth = 9999999;
    if (!request.params[1].isNull()) {
        RPCTypeCheckArgument(request.params[1], UniValue::VNUM);
        nMaxDepth = request.params[1].get_int();
    }

    std::set<CTxDestination> destinations;
    if (!request.params[2].isNull()) {
        RPCTypeCheckArgument(request.params[2], UniValue::VARR);
        UniValue inputs = request.params[2].get_array();
        for (unsigned int idx = 0; idx < inputs.size(); idx++) {
            const UniValue& input = inputs[idx];
            CTxDestination dest = DecodeDestination(input.get_str());
            if (!IsValidDestination(dest)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, std::string("Invalid Litecoin address: ") + input.get_str());
            }
            if (!destinations.insert(dest).second) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, std::string("Invalid parameter, duplicated address: ") + input.get_str());
            }
        }
    }

    bool include_unsafe = true;
    if (!request.params[3].isNull()) {
        RPCTypeCheckArgument(request.params[3], UniValue::VBOOL);
        include_unsafe = request.params[3].get_bool();
    }

    CAmount nMinimumAmount = 0;
    CAmount nMaximumAmount = MAX_MONEY;
    CAmount nMinimumSumAmount = MAX_MONEY;
    uint64_t nMaximumCount = 0;

    if (!request.params[4].isNull()) {
        const UniValue& options = request.params[4].get_obj();

        RPCTypeCheckObj(options,
            {
                {"minimumAmount", UniValueType()},
                {"maximumAmount", UniValueType()},
                {"minimumSumAmount", UniValueType()},
                {"maximumCount", UniValueType(UniValue::VNUM)},
            },
            true, true);

        if (options.exists("minimumAmount"))
            nMinimumAmount = AmountFromValue(options["minimumAmount"]);

        if (options.exists("maximumAmount"))
            nMaximumAmount = AmountFromValue(options["maximumAmount"]);

        if (options.exists("minimumSumAmount"))
            nMinimumSumAmount = AmountFromValue(options["minimumSumAmount"]);

        if (options.exists("maximumCount"))
            nMaximumCount = options["maximumCount"].get_int64();
    }

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    UniValue results(UniValue::VARR);
    std::vector<COutputCoin> vecOutputs;
    {
        CCoinControl cctl;
        cctl.m_avoid_address_reuse = false;
        cctl.m_min_depth = nMinDepth;
        cctl.m_max_depth = nMaxDepth;
        LOCK(pwallet->cs_wallet);
        pwallet->AvailableCoins(vecOutputs, !include_unsafe, &cctl, nMinimumAmount, nMaximumAmount, nMinimumSumAmount, nMaximumCount);
    }

    LOCK(pwallet->cs_wallet);

    const bool avoid_reuse = pwallet->IsWalletFlagSet(WALLET_FLAG_AVOID_REUSE);

    for (const COutputCoin& output_coin : vecOutputs) {
        CTxDestination address;
        bool fValidAddress = output_coin.GetDestination(address);

        if (destinations.size() && (!fValidAddress || !destinations.count(address)))
            continue;

        UniValue entry(UniValue::VOBJ);
        entry.pushKV("txid", output_coin.GetWalletTx()->GetHash().GetHex());
        entry.pushKV("amount", ValueFromAmount(output_coin.GetValue()));
        entry.pushKV("confirmations", output_coin.GetDepth());
        entry.pushKV("spendable", output_coin.IsSpendable());
        if (fValidAddress) {
            entry.pushKV("address", EncodeDestination(address));

            const auto* address_book_entry = pwallet->FindAddressBookEntry(address);
            if (address_book_entry) {
                entry.pushKV("label", address_book_entry->GetLabel());
            }
        }

        if (output_coin.IsMWEB()) {
            results.push_back(entry);
            continue;
        }

        const COutput& out = boost::get<COutput>(output_coin.m_output);
        const CScript& scriptPubKey = out.tx->tx->vout[out.i].scriptPubKey;

        entry.pushKV("vout", out.i);
        entry.pushKV("scriptPubKey", HexStr(scriptPubKey));
        entry.pushKV("solvable", out.fSolvable);
        if (out.fSolvable) {
            std::unique_ptr<SigningProvider> provider = pwallet->GetSolvingProvider(scriptPubKey);
            if (provider) {
                auto descriptor = InferDescriptor(scriptPubKey, *provider);
                entry.pushKV("desc", descriptor->ToString());
            }
        }

        if (avoid_reuse) entry.pushKV("reused", pwallet->IsSpentKey(out.tx->tx->GetOutput(output_coin.GetIndex())));
        entry.pushKV("safe", out.fSafe);
        if (fValidAddress) {
            std::unique_ptr<SigningProvider> provider = pwallet->GetSolvingProvider(scriptPubKey);
            if (provider) {
                if (scriptPubKey.IsPayToScriptHash()) {
                    const CScriptID& hash = CScriptID(boost::get<ScriptHash>(address));
                    CScript redeemScript;
                    if (provider->GetCScript(hash, redeemScript)) {
                        entry.pushKV("redeemScript", HexStr(redeemScript));
                        // Now check if the redeemScript is actually a P2WSH script
                        CTxDestination witness_destination;
                        if (redeemScript.IsPayToWitnessScriptHash()) {
                            bool extracted = ExtractDestination(redeemScript, witness_destination);
                            CHECK_NONFATAL(extracted);
                            // Also return the witness script
                            const WitnessV0ScriptHash& whash = boost::get<WitnessV0ScriptHash>(witness_destination);
                            CScriptID id;
                            CRIPEMD160().Write(whash.begin(), whash.size()).Finalize(id.begin());
                            CScript witnessScript;
                            if (provider->GetCScript(id, witnessScript)) {
                                entry.pushKV("witnessScript", HexStr(witnessScript));
                            }
                        }
                    }
                } else if (scriptPubKey.IsPayToWitnessScriptHash()) {
                    const WitnessV0ScriptHash& whash = boost::get<WitnessV0ScriptHash>(address);
                    CScriptID id;
                    CRIPEMD160().Write(whash.begin(), whash.size()).Finalize(id.begin());
                    CScript witnessScript;
                    if (provider->GetCScript(id, witnessScript)) {
                        entry.pushKV("witnessScript", HexStr(witnessScript));
                    }
                }
            }
        }

        results.push_back(entry);
    }

    return results;
},
    };
}

void FundTransaction(CWallet* const pwallet, CMutableTransaction& tx, CAmount& fee_out, int& change_position, const UniValue& options, CCoinControl& coinControl, bool override_min_fee)
{
    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    change_position = -1;
    bool lockUnspents = false;
    UniValue subtractFeeFromOutputs;
    std::set<int> setSubtractFeeFromOutputs;

    if (!options.isNull()) {
      if (options.type() == UniValue::VBOOL) {
        // backward compatibility bool only fallback
        coinControl.fAllowWatchOnly = options.get_bool();
      }
      else {
        RPCTypeCheckArgument(options, UniValue::VOBJ);
        RPCTypeCheckObj(options,
            {
                {"add_inputs", UniValueType(UniValue::VBOOL)},
                {"add_to_wallet", UniValueType(UniValue::VBOOL)},
                {"changeAddress", UniValueType(UniValue::VSTR)},
                {"change_address", UniValueType(UniValue::VSTR)},
                {"changePosition", UniValueType(UniValue::VNUM)},
                {"change_position", UniValueType(UniValue::VNUM)},
                {"change_type", UniValueType(UniValue::VSTR)},
                {"includeWatching", UniValueType(UniValue::VBOOL)},
                {"include_watching", UniValueType(UniValue::VBOOL)},
                {"inputs", UniValueType(UniValue::VARR)},
                {"lockUnspents", UniValueType(UniValue::VBOOL)},
                {"lock_unspents", UniValueType(UniValue::VBOOL)},
                {"locktime", UniValueType(UniValue::VNUM)},
                {"fee_rate", UniValueType()}, // will be checked by AmountFromValue() in SetFeeEstimateMode()
                {"feeRate", UniValueType()}, // will be checked by AmountFromValue() below
                {"psbt", UniValueType(UniValue::VBOOL)},
                {"subtractFeeFromOutputs", UniValueType(UniValue::VARR)},
                {"subtract_fee_from_outputs", UniValueType(UniValue::VARR)},
                {"replaceable", UniValueType(UniValue::VBOOL)},
                {"conf_target", UniValueType(UniValue::VNUM)},
                {"estimate_mode", UniValueType(UniValue::VSTR)},
            },
            true, true);

        if (options.exists("add_inputs") ) {
            coinControl.m_add_inputs = options["add_inputs"].get_bool();
        }

        if (options.exists("changeAddress") || options.exists("change_address")) {
            const std::string change_address_str = (options.exists("change_address") ? options["change_address"] : options["changeAddress"]).get_str();
            CTxDestination dest = DecodeDestination(change_address_str);

            if (!IsValidDestination(dest)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Change address must be a valid litecoin address");
            }

            coinControl.destChange = dest;
        }

        if (options.exists("changePosition") || options.exists("change_position")) {
            change_position = (options.exists("change_position") ? options["change_position"] : options["changePosition"]).get_int();
        }

        if (options.exists("change_type")) {
            if (options.exists("changeAddress") || options.exists("change_address")) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Cannot specify both change address and address type options");
            }
            OutputType out_type;
            if (!ParseOutputType(options["change_type"].get_str(), out_type)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, strprintf("Unknown change type '%s'", options["change_type"].get_str()));
            }
            coinControl.m_change_type.emplace(out_type);
        }

        const UniValue include_watching_option = options.exists("include_watching") ? options["include_watching"] : options["includeWatching"];
        coinControl.fAllowWatchOnly = ParseIncludeWatchonly(include_watching_option, *pwallet);

        if (options.exists("lockUnspents") || options.exists("lock_unspents")) {
            lockUnspents = (options.exists("lock_unspents") ? options["lock_unspents"] : options["lockUnspents"]).get_bool();
        }

        if (options.exists("feeRate")) {
            if (options.exists("fee_rate")) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Cannot specify both fee_rate (" + CURRENCY_ATOM + "/vB) and feeRate (" + CURRENCY_UNIT + "/kvB)");
            }
            if (options.exists("conf_target")) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Cannot specify both conf_target and feeRate. Please provide either a confirmation target in blocks for automatic fee estimation, or an explicit fee rate.");
            }
            if (options.exists("estimate_mode")) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Cannot specify both estimate_mode and feeRate");
            }
            coinControl.m_feerate = CFeeRate(AmountFromValue(options["feeRate"]));
            coinControl.fOverrideFeeRate = true;
        }

        if (options.exists("subtractFeeFromOutputs") || options.exists("subtract_fee_from_outputs") )
            subtractFeeFromOutputs = (options.exists("subtract_fee_from_outputs") ? options["subtract_fee_from_outputs"] : options["subtractFeeFromOutputs"]).get_array();

        if (options.exists("replaceable")) {
            coinControl.m_signal_bip125_rbf = options["replaceable"].get_bool();
        }
        SetFeeEstimateMode(*pwallet, coinControl, options["conf_target"], options["estimate_mode"], options["fee_rate"], override_min_fee);
      }
    } else {
        // if options is null and not a bool
        coinControl.fAllowWatchOnly = ParseIncludeWatchonly(NullUniValue, *pwallet);
    }

    if (tx.vout.size() == 0)
        throw JSONRPCError(RPC_INVALID_PARAMETER, "TX must have at least one output");

    if (change_position != -1 && (change_position < 0 || (unsigned int)change_position > tx.vout.size()))
        throw JSONRPCError(RPC_INVALID_PARAMETER, "changePosition out of bounds");

    for (unsigned int idx = 0; idx < subtractFeeFromOutputs.size(); idx++) {
        int pos = subtractFeeFromOutputs[idx].get_int();
        if (setSubtractFeeFromOutputs.count(pos))
            throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Invalid parameter, duplicated position: %d", pos));
        if (pos < 0)
            throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Invalid parameter, negative position: %d", pos));
        if (pos >= int(tx.vout.size()))
            throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Invalid parameter, position too large: %d", pos));
        setSubtractFeeFromOutputs.insert(pos);
    }

    bilingual_str error;

    if (!pwallet->FundTransaction(tx, fee_out, change_position, error, lockUnspents, setSubtractFeeFromOutputs, coinControl)) {
        throw JSONRPCError(RPC_WALLET_ERROR, error.original);
    }
}

static RPCHelpMan fundrawtransaction()
{
    return RPCHelpMan{"fundrawtransaction",
                "\nIf the transaction has no inputs, they will be automatically selected to meet its out value.\n"
                "It will add at most one change output to the outputs.\n"
                "No existing outputs will be modified unless \"subtractFeeFromOutputs\" is specified.\n"
                "Note that inputs which were signed may need to be resigned after completion since in/outputs have been added.\n"
                "The inputs added will not be signed, use signrawtransactionwithkey\n"
                " or signrawtransactionwithwallet for that.\n"
                "Note that all existing inputs must have their previous output transaction be in the wallet.\n"
                "Note that all inputs selected must be of standard form and P2SH scripts must be\n"
                "in the wallet using importaddress or addmultisigaddress (to calculate fees).\n"
                "You can see whether this is the case by checking the \"solvable\" field in the listunspent output.\n"
                "Only pay-to-pubkey, multisig, and P2SH versions thereof are currently supported for watch-only\n",
                {
                    {"hexstring", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The hex string of the raw transaction"},
                    {"options", RPCArg::Type::OBJ, RPCArg::Optional::OMITTED_NAMED_ARG, "for backward compatibility: passing in a true instead of an object will result in {\"includeWatching\":true}",
                        {
                            {"add_inputs", RPCArg::Type::BOOL, /* default */ "true", "For a transaction with existing inputs, automatically include more if they are not enough."},
                            {"changeAddress", RPCArg::Type::STR, /* default */ "pool address", "The litecoin address to receive the change"},
                            {"changePosition", RPCArg::Type::NUM, /* default */ "random", "The index of the change output"},
                            {"change_type", RPCArg::Type::STR, /* default */ "set by -changetype", "The output type to use. Only valid if changeAddress is not specified. Options are \"legacy\", \"p2sh-segwit\", and \"bech32\"."},
                            {"includeWatching", RPCArg::Type::BOOL, /* default */ "true for watch-only wallets, otherwise false", "Also select inputs which are watch only.\n"
                                                          "Only solvable inputs can be used. Watch-only destinations are solvable if the public key and/or output script was imported,\n"
                                                          "e.g. with 'importpubkey' or 'importmulti' with the 'pubkeys' or 'desc' field."},
                            {"lockUnspents", RPCArg::Type::BOOL, /* default */ "false", "Lock selected unspent outputs"},
                            {"fee_rate", RPCArg::Type::AMOUNT, /* default */ "not set, fall back to wallet fee estimation", "Specify a fee rate in " + CURRENCY_ATOM + "/vB."},
                            {"feeRate", RPCArg::Type::AMOUNT, /* default */ "not set, fall back to wallet fee estimation", "Specify a fee rate in " + CURRENCY_UNIT + "/kvB."},
                            {"subtractFeeFromOutputs", RPCArg::Type::ARR, /* default */ "empty array", "The integers.\n"
                                                          "The fee will be equally deducted from the amount of each specified output.\n"
                                                          "Those recipients will receive less litecoins than you enter in their corresponding amount field.\n"
                                                          "If no outputs are specified here, the sender pays the fee.",
                                {
                                    {"vout_index", RPCArg::Type::NUM, RPCArg::Optional::OMITTED, "The zero-based output index, before a change output is added."},
                                },
                            },
                            {"replaceable", RPCArg::Type::BOOL, /* default */ "wallet default", "Marks this transaction as BIP125 replaceable.\n"
                                                          "Allows this transaction to be replaced by a transaction with higher fees"},
                            {"conf_target", RPCArg::Type::NUM, /* default */ "wallet -txconfirmtarget", "Confirmation target in blocks"},
                            {"estimate_mode", RPCArg::Type::STR, /* default */ "unset", std::string() + "The fee estimate mode, must be one of (case insensitive):\n"
                            "       \"" + FeeModes("\"\n\"") + "\""},
                        },
                        "options"},
                    {"iswitness", RPCArg::Type::BOOL, /* default */ "depends on heuristic tests", "Whether the transaction hex is a serialized witness transaction.\n"
                        "If iswitness is not present, heuristic tests will be used in decoding.\n"
                        "If true, only witness deserialization will be tried.\n"
                        "If false, only non-witness deserialization will be tried.\n"
                        "This boolean should reflect whether the transaction has inputs\n"
                        "(e.g. fully valid, or on-chain transactions), if known by the caller."
                    },
                },
                RPCResult{
                    RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::STR_HEX, "hex", "The resulting raw transaction (hex-encoded string)"},
                        {RPCResult::Type::STR_AMOUNT, "fee", "Fee in " + CURRENCY_UNIT + " the resulting transaction pays"},
                        {RPCResult::Type::NUM, "changepos", "The position of the added change output, or -1"},
                    }
                                },
                                RPCExamples{
                            "\nCreate a transaction with no inputs\n"
                            + HelpExampleCli("createrawtransaction", "\"[]\" \"{\\\"myaddress\\\":0.01}\"") +
                            "\nAdd sufficient unsigned inputs to meet the output value\n"
                            + HelpExampleCli("fundrawtransaction", "\"rawtransactionhex\"") +
                            "\nSign the transaction\n"
                            + HelpExampleCli("signrawtransactionwithwallet", "\"fundedtransactionhex\"") +
                            "\nSend the transaction\n"
                            + HelpExampleCli("sendrawtransaction", "\"signedtransactionhex\"")
                                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    RPCTypeCheck(request.params, {UniValue::VSTR, UniValueType(), UniValue::VBOOL});

    // parse hex string from parameter
    CMutableTransaction tx;
    bool try_witness = request.params[2].isNull() ? true : request.params[2].get_bool();
    bool try_no_witness = request.params[2].isNull() ? true : !request.params[2].get_bool();
    if (!DecodeHexTx(tx, request.params[0].get_str(), try_no_witness, try_witness)) {
        throw JSONRPCError(RPC_DESERIALIZATION_ERROR, "TX decode failed");
    }

    CAmount fee;
    int change_position;
    CCoinControl coin_control;
    // Automatically select (additional) coins. Can be overridden by options.add_inputs.
    coin_control.m_add_inputs = true;
    FundTransaction(pwallet, tx, fee, change_position, request.params[1], coin_control, /* override_min_fee */ true);

    UniValue result(UniValue::VOBJ);
    result.pushKV("hex", EncodeHexTx(CTransaction(tx)));
    result.pushKV("fee", ValueFromAmount(fee));
    result.pushKV("changepos", change_position);

    return result;
},
    };
}

RPCHelpMan signrawtransactionwithwallet()
{
    return RPCHelpMan{"signrawtransactionwithwallet",
                "\nSign inputs for raw transaction (serialized, hex-encoded).\n"
                "The second optional argument (may be null) is an array of previous transaction outputs that\n"
                "this transaction depends on but may not yet be in the block chain." +
        HELP_REQUIRING_PASSPHRASE,
                {
                    {"hexstring", RPCArg::Type::STR, RPCArg::Optional::NO, "The transaction hex string"},
                    {"prevtxs", RPCArg::Type::ARR, RPCArg::Optional::OMITTED_NAMED_ARG, "The previous dependent transaction outputs",
                        {
                            {"", RPCArg::Type::OBJ, RPCArg::Optional::OMITTED, "",
                                {
                                    {"txid", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The transaction id"},
                                    {"vout", RPCArg::Type::NUM, RPCArg::Optional::NO, "The output number"},
                                    {"scriptPubKey", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "script key"},
                                    {"redeemScript", RPCArg::Type::STR_HEX, RPCArg::Optional::OMITTED, "(required for P2SH) redeem script"},
                                    {"witnessScript", RPCArg::Type::STR_HEX, RPCArg::Optional::OMITTED, "(required for P2WSH or P2SH-P2WSH) witness script"},
                                    {"amount", RPCArg::Type::AMOUNT, RPCArg::Optional::OMITTED, "(required for Segwit inputs) the amount spent"},
                                },
                            },
                        },
                    },
                    {"sighashtype", RPCArg::Type::STR, /* default */ "ALL", "The signature hash type. Must be one of\n"
            "       \"ALL\"\n"
            "       \"NONE\"\n"
            "       \"SINGLE\"\n"
            "       \"ALL|ANYONECANPAY\"\n"
            "       \"NONE|ANYONECANPAY\"\n"
            "       \"SINGLE|ANYONECANPAY\""},
                },
                RPCResult{
                    RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::STR_HEX, "hex", "The hex-encoded raw transaction with signature(s)"},
                        {RPCResult::Type::BOOL, "complete", "If the transaction has a complete set of signatures"},
                        {RPCResult::Type::ARR, "errors", /* optional */ true, "Script verification errors (if there are any)",
                        {
                            {RPCResult::Type::OBJ, "", "",
                            {
                                {RPCResult::Type::STR_HEX, "txid", "The hash of the referenced, previous transaction"},
                                {RPCResult::Type::NUM, "vout", "The index of the output to spent and used as input"},
                                {RPCResult::Type::STR_HEX, "scriptSig", "The hex-encoded signature script"},
                                {RPCResult::Type::NUM, "sequence", "Script sequence number"},
                                {RPCResult::Type::STR, "error", "Verification or signing error related to the input"},
                            }},
                        }},
                    }
                },
                RPCExamples{
                    HelpExampleCli("signrawtransactionwithwallet", "\"myhex\"")
            + HelpExampleRpc("signrawtransactionwithwallet", "\"myhex\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    RPCTypeCheck(request.params, {UniValue::VSTR, UniValue::VARR, UniValue::VSTR}, true);

    CMutableTransaction mtx;
    if (!DecodeHexTx(mtx, request.params[0].get_str())) {
        throw JSONRPCError(RPC_DESERIALIZATION_ERROR, "TX decode failed. Make sure the tx has at least one input.");
    }

    // Sign the transaction
    LOCK(pwallet->cs_wallet);
    EnsureWalletIsUnlocked(pwallet);

    // Fetch previous transactions (inputs):
    std::map<COutPoint, Coin> coins;
    for (const CTxIn& txin : mtx.vin) {
        coins[txin.prevout]; // Create empty map entry keyed by prevout.
    }
    pwallet->chain().findCoins(coins);

    // Parse the prevtxs array
    ParsePrevouts(request.params[1], nullptr, coins);

    int nHashType = ParseSighashString(request.params[2]);

    // Script verification errors
    std::map<int, std::string> input_errors;

    bool complete = pwallet->SignTransaction(mtx, coins, nHashType, input_errors);
    UniValue result(UniValue::VOBJ);
    SignTransactionResultToJSON(mtx, complete, coins, input_errors, result);
    return result;
},
    };
}

static RPCHelpMan bumpfee_helper(std::string method_name)
{
    bool want_psbt = method_name == "psbtbumpfee";
    const std::string incremental_fee{CFeeRate(DEFAULT_INCREMENTAL_RELAY_FEE).ToString(FeeEstimateMode::SAT_VB)};

    return RPCHelpMan{method_name,
        "\nBumps the fee of an opt-in-RBF transaction T, replacing it with a new transaction B.\n"
        + std::string(want_psbt ? "Returns a PSBT instead of creating and signing a new transaction.\n" : "") +
        "An opt-in RBF transaction with the given txid must be in the wallet.\n"
        "The command will pay the additional fee by reducing change outputs or adding inputs when necessary.\n"
        "It may add a new change output if one does not already exist.\n"
        "All inputs in the original transaction will be included in the replacement transaction.\n"
        "The command will fail if the wallet or mempool contains a transaction that spends one of T's outputs.\n"
        "By default, the new fee will be calculated automatically using the estimatesmartfee RPC.\n"
        "The user can specify a confirmation target for estimatesmartfee.\n"
        "Alternatively, the user can specify a fee rate in " + CURRENCY_ATOM + "/vB for the new transaction.\n"
        "At a minimum, the new fee rate must be high enough to pay an additional new relay fee (incrementalfee\n"
        "returned by getnetworkinfo) to enter the node's mempool.\n"
        "* WARNING: before version 0.21, fee_rate was in " + CURRENCY_UNIT + "/kvB. As of 0.21, fee_rate is in " + CURRENCY_ATOM + "/vB. *\n",
        {
            {"txid", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The txid to be bumped"},
            {"options", RPCArg::Type::OBJ, RPCArg::Optional::OMITTED_NAMED_ARG, "",
                {
                    {"conf_target", RPCArg::Type::NUM, /* default */ "wallet -txconfirmtarget", "Confirmation target in blocks\n"},
                    {"fee_rate", RPCArg::Type::AMOUNT, /* default */ "not set, fall back to wallet fee estimation",
                             "\nSpecify a fee rate in " + CURRENCY_ATOM + "/vB instead of relying on the built-in fee estimator.\n"
                             "Must be at least " + incremental_fee + " higher than the current transaction fee rate.\n"
                             "WARNING: before version 0.21, fee_rate was in " + CURRENCY_UNIT + "/kvB. As of 0.21, fee_rate is in " + CURRENCY_ATOM + "/vB.\n"},
                    {"replaceable", RPCArg::Type::BOOL, /* default */ "true", "Whether the new transaction should still be\n"
                             "marked bip-125 replaceable. If true, the sequence numbers in the transaction will\n"
                             "be left unchanged from the original. If false, any input sequence numbers in the\n"
                             "original transaction that were less than 0xfffffffe will be increased to 0xfffffffe\n"
                             "so the new transaction will not be explicitly bip-125 replaceable (though it may\n"
                             "still be replaceable in practice, for example if it has unconfirmed ancestors which\n"
                             "are replaceable).\n"},
                    {"estimate_mode", RPCArg::Type::STR, /* default */ "unset", std::string() + "The fee estimate mode, must be one of (case insensitive):\n"
    "         \"" + FeeModes("\"\n\"") + "\""},
                },
                "options"},
        },
        RPCResult{
            RPCResult::Type::OBJ, "", "", Cat(Cat<std::vector<RPCResult>>(
            {
                {RPCResult::Type::STR, "psbt", "The base64-encoded unsigned PSBT of the new transaction." + std::string(want_psbt ? "" : " Only returned when wallet private keys are disabled. (DEPRECATED)")},
            },
            want_psbt ? std::vector<RPCResult>{} : std::vector<RPCResult>{{RPCResult::Type::STR_HEX, "txid", "The id of the new transaction. Only returned when wallet private keys are enabled."}}
            ),
            {
                {RPCResult::Type::STR_AMOUNT, "origfee", "The fee of the replaced transaction."},
                {RPCResult::Type::STR_AMOUNT, "fee", "The fee of the new transaction."},
                {RPCResult::Type::ARR, "errors", "Errors encountered during processing (may be empty).",
                {
                    {RPCResult::Type::STR, "", ""},
                }},
            })
        },
        RPCExamples{
    "\nBump the fee, get the new transaction\'s" + std::string(want_psbt ? "psbt" : "txid") + "\n" +
            HelpExampleCli(method_name, "<txid>")
        },
        [want_psbt](const RPCHelpMan& self, const JSONRPCRequest& request) mutable -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    if (pwallet->IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS) && !want_psbt) {
        if (!pwallet->chain().rpcEnableDeprecated("bumpfee")) {
            throw JSONRPCError(RPC_METHOD_DEPRECATED, "Using bumpfee with wallets that have private keys disabled is deprecated. Use psbtbumpfee instead or restart litecoind with -deprecatedrpc=bumpfee. This functionality will be removed in 0.22");
        }
        want_psbt = true;
    }

    RPCTypeCheck(request.params, {UniValue::VSTR, UniValue::VOBJ});
    uint256 hash(ParseHashV(request.params[0], "txid"));

    CCoinControl coin_control;
    coin_control.fAllowWatchOnly = pwallet->IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS);
    // optional parameters
    coin_control.m_signal_bip125_rbf = true;

    if (!request.params[1].isNull()) {
        UniValue options = request.params[1];
        RPCTypeCheckObj(options,
            {
                {"confTarget", UniValueType(UniValue::VNUM)},
                {"conf_target", UniValueType(UniValue::VNUM)},
                {"fee_rate", UniValueType()}, // will be checked by AmountFromValue() in SetFeeEstimateMode()
                {"replaceable", UniValueType(UniValue::VBOOL)},
                {"estimate_mode", UniValueType(UniValue::VSTR)},
            },
            true, true);

        if (options.exists("confTarget") && options.exists("conf_target")) {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "confTarget and conf_target options should not both be set. Use conf_target (confTarget is deprecated).");
        }

        auto conf_target = options.exists("confTarget") ? options["confTarget"] : options["conf_target"];

        if (options.exists("replaceable")) {
            coin_control.m_signal_bip125_rbf = options["replaceable"].get_bool();
        }
        SetFeeEstimateMode(*pwallet, coin_control, conf_target, options["estimate_mode"], options["fee_rate"], /* override_min_fee */ false);
    }

    // Make sure the results are valid at least up to the most recent block
    // the user could have gotten from another RPC command prior to now
    pwallet->BlockUntilSyncedToCurrentChain();

    LOCK(pwallet->cs_wallet);
    EnsureWalletIsUnlocked(pwallet);


    std::vector<bilingual_str> errors;
    CAmount old_fee;
    CAmount new_fee;
    CMutableTransaction mtx;
    feebumper::Result res;
    // Targeting feerate bump.
    res = feebumper::CreateRateBumpTransaction(*pwallet, hash, coin_control, errors, old_fee, new_fee, mtx);
    if (res != feebumper::Result::OK) {
        switch(res) {
            case feebumper::Result::INVALID_ADDRESS_OR_KEY:
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, errors[0].original);
                break;
            case feebumper::Result::INVALID_REQUEST:
                throw JSONRPCError(RPC_INVALID_REQUEST, errors[0].original);
                break;
            case feebumper::Result::INVALID_PARAMETER:
                throw JSONRPCError(RPC_INVALID_PARAMETER, errors[0].original);
                break;
            case feebumper::Result::WALLET_ERROR:
                throw JSONRPCError(RPC_WALLET_ERROR, errors[0].original);
                break;
            default:
                throw JSONRPCError(RPC_MISC_ERROR, errors[0].original);
                break;
        }
    }

    UniValue result(UniValue::VOBJ);

    // If wallet private keys are enabled, return the new transaction id,
    // otherwise return the base64-encoded unsigned PSBT of the new transaction.
    if (!want_psbt) {
        if (!feebumper::SignTransaction(*pwallet, mtx)) {
            throw JSONRPCError(RPC_WALLET_ERROR, "Can't sign transaction.");
        }

        uint256 txid;
        if (feebumper::CommitTransaction(*pwallet, hash, std::move(mtx), errors, txid) != feebumper::Result::OK) {
            throw JSONRPCError(RPC_WALLET_ERROR, errors[0].original);
        }

        result.pushKV("txid", txid.GetHex());
    } else {
        PartiallySignedTransaction psbtx(mtx);
        bool complete = false;
        const TransactionError err = pwallet->FillPSBT(psbtx, complete, SIGHASH_ALL, false /* sign */, true /* bip32derivs */);
        CHECK_NONFATAL(err == TransactionError::OK);
        CHECK_NONFATAL(!complete);
        CDataStream ssTx(SER_NETWORK, PROTOCOL_VERSION);
        ssTx << psbtx;
        result.pushKV("psbt", EncodeBase64(ssTx.str()));
    }

    result.pushKV("origfee", ValueFromAmount(old_fee));
    result.pushKV("fee", ValueFromAmount(new_fee));
    UniValue result_errors(UniValue::VARR);
    for (const bilingual_str& error : errors) {
        result_errors.push_back(error.original);
    }
    result.pushKV("errors", result_errors);

    return result;
},
    };
}

static RPCHelpMan bumpfee() { return bumpfee_helper("bumpfee"); }
static RPCHelpMan psbtbumpfee() { return bumpfee_helper("psbtbumpfee"); }

static RPCHelpMan rescanblockchain()
{
    return RPCHelpMan{"rescanblockchain",
                "\nRescan the local blockchain for wallet related transactions.\n"
                "Note: Use \"getwalletinfo\" to query the scanning progress.\n",
                {
                    {"start_height", RPCArg::Type::NUM, /* default */ "0", "block height where the rescan should start"},
                    {"stop_height", RPCArg::Type::NUM, RPCArg::Optional::OMITTED_NAMED_ARG, "the last block height that should be scanned. If none is provided it will rescan up to the tip at return time of this call."},
                },
                RPCResult{
                    RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::NUM, "start_height", "The block height where the rescan started (the requested height or 0)"},
                        {RPCResult::Type::NUM, "stop_height", "The height of the last rescanned block. May be null in rare cases if there was a reorg and the call didn't scan any blocks because they were already scanned in the background."},
                    }
                },
                RPCExamples{
                    HelpExampleCli("rescanblockchain", "100000 120000")
            + HelpExampleRpc("rescanblockchain", "100000, 120000")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    WalletRescanReserver reserver(*pwallet);
    if (!reserver.reserve()) {
        throw JSONRPCError(RPC_WALLET_ERROR, "Wallet is currently rescanning. Abort existing rescan or wait.");
    }

    int start_height = 0;
    Optional<int> stop_height = MakeOptional(false, int());
    uint256 start_block;
    {
        LOCK(pwallet->cs_wallet);
        int tip_height = pwallet->GetLastBlockHeight();

        if (!request.params[0].isNull()) {
            start_height = request.params[0].get_int();
            if (start_height < 0 || start_height > tip_height) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid start_height");
            }
        }

        if (!request.params[1].isNull()) {
            stop_height = request.params[1].get_int();
            if (*stop_height < 0 || *stop_height > tip_height) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid stop_height");
            } else if (*stop_height < start_height) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "stop_height must be greater than start_height");
            }
        }

        // We can't rescan beyond non-pruned blocks, stop and throw an error
        if (!pwallet->chain().hasBlocks(pwallet->GetLastBlockHash(), start_height, stop_height)) {
            throw JSONRPCError(RPC_MISC_ERROR, "Can't rescan beyond pruned data. Use RPC call getblockchaininfo to determine your pruned height.");
        }

        CHECK_NONFATAL(pwallet->chain().findAncestorByHeight(pwallet->GetLastBlockHash(), start_height, FoundBlock().hash(start_block)));
    }

    CWallet::ScanResult result =
        pwallet->ScanForWalletTransactions(start_block, start_height, stop_height, reserver, true /* fUpdate */);
    switch (result.status) {
    case CWallet::ScanResult::SUCCESS:
        break;
    case CWallet::ScanResult::FAILURE:
        throw JSONRPCError(RPC_MISC_ERROR, "Rescan failed. Potentially corrupted data files.");
    case CWallet::ScanResult::USER_ABORT:
        throw JSONRPCError(RPC_MISC_ERROR, "Rescan aborted.");
        // no default case, so the compiler can warn about missing cases
    }
    UniValue response(UniValue::VOBJ);
    response.pushKV("start_height", start_height);
    response.pushKV("stop_height", result.last_scanned_height ? *result.last_scanned_height : UniValue());
    return response;
},
    };
}

class DescribeWalletAddressVisitor : public boost::static_visitor<UniValue>
{
public:
    const SigningProvider * const provider;

    void ProcessSubScript(const CScript& subscript, UniValue& obj) const
    {
        // Always present: script type and redeemscript
        std::vector<std::vector<unsigned char>> solutions_data;
        TxoutType which_type = Solver(subscript, solutions_data);
        obj.pushKV("script", GetTxnOutputType(which_type));
        obj.pushKV("hex", HexStr(subscript));

        CTxDestination embedded;
        if (ExtractDestination(subscript, embedded)) {
            // Only when the script corresponds to an address.
            UniValue subobj(UniValue::VOBJ);
            UniValue detail = DescribeAddress(embedded);
            subobj.pushKVs(detail);
            UniValue wallet_detail = boost::apply_visitor(*this, embedded);
            subobj.pushKVs(wallet_detail);
            subobj.pushKV("address", EncodeDestination(embedded));
            subobj.pushKV("scriptPubKey", HexStr(subscript));
            // Always report the pubkey at the top level, so that `getnewaddress()['pubkey']` always works.
            if (subobj.exists("pubkey")) obj.pushKV("pubkey", subobj["pubkey"]);
            obj.pushKV("embedded", std::move(subobj));
        } else if (which_type == TxoutType::MULTISIG) {
            // Also report some information on multisig scripts (which do not have a corresponding address).
            // TODO: abstract out the common functionality between this logic and ExtractDestinations.
            obj.pushKV("sigsrequired", solutions_data[0][0]);
            UniValue pubkeys(UniValue::VARR);
            for (size_t i = 1; i < solutions_data.size() - 1; ++i) {
                CPubKey key(solutions_data[i].begin(), solutions_data[i].end());
                pubkeys.push_back(HexStr(key));
            }
            obj.pushKV("pubkeys", std::move(pubkeys));
        }
    }

    explicit DescribeWalletAddressVisitor(const SigningProvider* _provider) : provider(_provider) {}

    UniValue operator()(const CNoDestination& dest) const { return UniValue(UniValue::VOBJ); }

    UniValue operator()(const PKHash& pkhash) const
    {
        CKeyID keyID{ToKeyID(pkhash)};
        UniValue obj(UniValue::VOBJ);
        CPubKey vchPubKey;
        if (provider && provider->GetPubKey(keyID, vchPubKey)) {
            obj.pushKV("pubkey", HexStr(vchPubKey));
            obj.pushKV("iscompressed", vchPubKey.IsCompressed());
        }
        return obj;
    }

    UniValue operator()(const ScriptHash& scripthash) const
    {
        CScriptID scriptID(scripthash);
        UniValue obj(UniValue::VOBJ);
        CScript subscript;
        if (provider && provider->GetCScript(scriptID, subscript)) {
            ProcessSubScript(subscript, obj);
        }
        return obj;
    }

    UniValue operator()(const WitnessV0KeyHash& id) const
    {
        UniValue obj(UniValue::VOBJ);
        CPubKey pubkey;
        if (provider && provider->GetPubKey(ToKeyID(id), pubkey)) {
            obj.pushKV("pubkey", HexStr(pubkey));
        }
        return obj;
    }

    UniValue operator()(const WitnessV0ScriptHash& id) const
    {
        UniValue obj(UniValue::VOBJ);
        CScript subscript;
        CRIPEMD160 hasher;
        uint160 hash;
        hasher.Write(id.begin(), 32).Finalize(hash.begin());
        if (provider && provider->GetCScript(CScriptID(hash), subscript)) {
            ProcessSubScript(subscript, obj);
        }
        return obj;
    }

    UniValue operator()(const StealthAddress& id) const
    {
        UniValue obj(UniValue::VOBJ);
        obj.pushKV("scan_pubkey", id.GetScanPubKey().ToHex());
        obj.pushKV("spend_pubkey", id.GetSpendPubKey().ToHex());
        return obj;
    }

    UniValue operator()(const WitnessUnknown& id) const { return UniValue(UniValue::VOBJ); }
};

static UniValue DescribeWalletAddress(const CWallet* const pwallet, const CTxDestination& dest)
{
    UniValue ret(UniValue::VOBJ);
    UniValue detail = DescribeAddress(dest);
    CScript script = GetScriptForDestination(dest);
    std::unique_ptr<SigningProvider> provider = nullptr;
    if (pwallet) {
        provider = pwallet->GetSolvingProvider(script);
    }
    ret.pushKVs(detail);
    ret.pushKVs(boost::apply_visitor(DescribeWalletAddressVisitor(provider.get()), dest));
    return ret;
}

/** Convert CAddressBookData to JSON record.  */
static UniValue AddressBookDataToJSON(const CAddressBookData& data, const bool verbose)
{
    UniValue ret(UniValue::VOBJ);
    if (verbose) {
        ret.pushKV("name", data.GetLabel());
    }
    ret.pushKV("purpose", data.purpose);
    return ret;
}

RPCHelpMan getaddressinfo()
{
    return RPCHelpMan{"getaddressinfo",
                "\nReturn information about the given litecoin address.\n"
                "Some of the information will only be present if the address is in the active wallet.\n",
                {
                    {"address", RPCArg::Type::STR, RPCArg::Optional::NO, "The litecoin address for which to get information."},
                },
                RPCResult{
                    RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::STR, "address", "The litecoin address validated."},
                        {RPCResult::Type::STR_HEX, "scriptPubKey", "The hex-encoded scriptPubKey generated by the address."},
                        {RPCResult::Type::BOOL, "ismine", "If the address is yours."},
                        {RPCResult::Type::BOOL, "iswatchonly", "If the address is watchonly."},
                        {RPCResult::Type::BOOL, "solvable", "If we know how to spend coins sent to this address, ignoring the possible lack of private keys."},
                        {RPCResult::Type::STR, "desc", /* optional */ true, "A descriptor for spending coins sent to this address (only when solvable)."},
                        {RPCResult::Type::BOOL, "isscript", "If the key is a script."},
                        {RPCResult::Type::BOOL, "ischange", "If the address was used for change output."},
                        {RPCResult::Type::BOOL, "iswitness", "If the address is a witness address."},
                        {RPCResult::Type::NUM, "witness_version", /* optional */ true, "The version number of the witness program."},
                        {RPCResult::Type::STR_HEX, "witness_program", /* optional */ true, "The hex value of the witness program."},
                        {RPCResult::Type::STR, "script", /* optional */ true, "The output script type. Only if isscript is true and the redeemscript is known. Possible\n"
                                                                     "types: nonstandard, pubkey, pubkeyhash, scripthash, multisig, nulldata, witness_v0_keyhash,\n"
                            "witness_v0_scripthash, witness_unknown."},
                        {RPCResult::Type::STR_HEX, "hex", /* optional */ true, "The redeemscript for the p2sh address."},
                        {RPCResult::Type::ARR, "pubkeys", /* optional */ true, "Array of pubkeys associated with the known redeemscript (only if script is multisig).",
                        {
                            {RPCResult::Type::STR, "pubkey", ""},
                        }},
                        {RPCResult::Type::NUM, "sigsrequired", /* optional */ true, "The number of signatures required to spend multisig output (only if script is multisig)."},
                        {RPCResult::Type::STR_HEX, "pubkey", /* optional */ true, "The hex value of the raw public key for single-key addresses (possibly embedded in P2SH or P2WSH)."},
                        {RPCResult::Type::OBJ, "embedded", /* optional */ true, "Information about the address embedded in P2SH or P2WSH, if relevant and known.",
                        {
                            {RPCResult::Type::ELISION, "", "Includes all getaddressinfo output fields for the embedded address, excluding metadata (timestamp, hdkeypath, hdseedid)\n"
                            "and relation to the wallet (ismine, iswatchonly)."},
                        }},
                        {RPCResult::Type::BOOL, "iscompressed", /* optional */ true, "If the pubkey is compressed."},
                        {RPCResult::Type::NUM_TIME, "timestamp", /* optional */ true, "The creation time of the key, if available, expressed in " + UNIX_EPOCH_TIME + "."},
                        {RPCResult::Type::STR, "hdkeypath", /* optional */ true, "The HD keypath, if the key is HD and available."},
                        {RPCResult::Type::STR_HEX, "hdseedid", /* optional */ true, "The Hash160 of the HD seed."},
                        {RPCResult::Type::STR_HEX, "hdmasterfingerprint", /* optional */ true, "The fingerprint of the master key."},
                        {RPCResult::Type::ARR, "labels", "Array of labels associated with the address. Currently limited to one label but returned\n"
                            "as an array to keep the API stable if multiple labels are enabled in the future.",
                        {
                            {RPCResult::Type::STR, "label name", "Label name (defaults to \"\")."},
                        }},
                    }
                },
                RPCExamples{
                    HelpExampleCli("getaddressinfo", "\"" + EXAMPLE_ADDRESS[0] + "\"") +
                    HelpExampleRpc("getaddressinfo", "\"" + EXAMPLE_ADDRESS[0] + "\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    LOCK(pwallet->cs_wallet);

    UniValue ret(UniValue::VOBJ);
    CTxDestination dest = DecodeDestination(request.params[0].get_str());
    // Make sure the destination is valid
    if (!IsValidDestination(dest)) {
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid address");
    }

    std::string currentAddress = EncodeDestination(dest);
    ret.pushKV("address", currentAddress);

    DestinationAddr dest_addr(dest);

    if (!dest_addr.IsMWEB()) {
        ret.pushKV("scriptPubKey", HexStr(dest_addr.GetScript()));
    }

    std::unique_ptr<SigningProvider> provider = pwallet->GetSolvingProvider(dest_addr);

    isminetype mine = pwallet->IsMine(dest);
    ret.pushKV("ismine", bool(mine & ISMINE_SPENDABLE));

    bool solvable = provider && IsSolvable(*provider, dest_addr);
    ret.pushKV("solvable", solvable);

    if (solvable) {
       ret.pushKV("desc", InferDescriptor(dest_addr, *provider)->ToString());
    }

    ret.pushKV("iswatchonly", bool(mine & ISMINE_WATCH_ONLY));

    UniValue detail = DescribeWalletAddress(pwallet, dest);
    ret.pushKVs(detail);

    ret.pushKV("ischange", pwallet->IsChange(dest_addr));

    ScriptPubKeyMan* spk_man = pwallet->GetScriptPubKeyMan(dest_addr);
    if (spk_man) {
        if (const std::unique_ptr<CKeyMetadata> meta = spk_man->GetMetadata(dest)) {
            ret.pushKV("timestamp", meta->nCreateTime);
            if (meta->has_key_origin) {
                if (!!meta->mweb_index) {
                    ret.pushKV("hdkeypath", meta->hdKeypath);
                } else {
                    ret.pushKV("hdkeypath", WriteHDKeypath(meta->key_origin.path));
                }

                ret.pushKV("hdseedid", meta->hd_seed_id.GetHex());
                ret.pushKV("hdmasterfingerprint", HexStr(meta->key_origin.fingerprint));
            }
        }
    }

    // Return a `labels` array containing the label associated with the address,
    // equivalent to the `label` field above. Currently only one label can be
    // associated with an address, but we return an array so the API remains
    // stable if we allow multiple labels to be associated with an address in
    // the future.
    UniValue labels(UniValue::VARR);
    const auto* address_book_entry = pwallet->FindAddressBookEntry(dest);
    if (address_book_entry) {
        labels.push_back(address_book_entry->GetLabel());
    }
    ret.pushKV("labels", std::move(labels));

    return ret;
},
    };
}

static RPCHelpMan getaddressesbylabel()
{
    return RPCHelpMan{"getaddressesbylabel",
                "\nReturns the list of addresses assigned the specified label.\n",
                {
                    {"label", RPCArg::Type::STR, RPCArg::Optional::NO, "The label."},
                },
                RPCResult{
                    RPCResult::Type::OBJ_DYN, "", "json object with addresses as keys",
                    {
                        {RPCResult::Type::OBJ, "address", "json object with information about address",
                        {
                            {RPCResult::Type::STR, "purpose", "Purpose of address (\"send\" for sending address, \"receive\" for receiving address)"},
                        }},
                    }
                },
                RPCExamples{
                    HelpExampleCli("getaddressesbylabel", "\"tabby\"")
            + HelpExampleRpc("getaddressesbylabel", "\"tabby\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    LOCK(pwallet->cs_wallet);

    std::string label = LabelFromValue(request.params[0]);

    // Find all addresses that have the given label
    UniValue ret(UniValue::VOBJ);
    std::set<std::string> addresses;
    for (const std::pair<const CTxDestination, CAddressBookData>& item : pwallet->m_address_book) {
        if (item.second.IsChange()) continue;
        if (item.second.GetLabel() == label) {
            std::string address = EncodeDestination(item.first);
            // CWallet::m_address_book is not expected to contain duplicate
            // address strings, but build a separate set as a precaution just in
            // case it does.
            bool unique = addresses.emplace(address).second;
            CHECK_NONFATAL(unique);
            // UniValue::pushKV checks if the key exists in O(N)
            // and since duplicate addresses are unexpected (checked with
            // std::set in O(log(N))), UniValue::__pushKV is used instead,
            // which currently is O(1).
            ret.__pushKV(address, AddressBookDataToJSON(item.second, false));
        }
    }

    if (ret.empty()) {
        throw JSONRPCError(RPC_WALLET_INVALID_LABEL_NAME, std::string("No addresses with label " + label));
    }

    return ret;
},
    };
}

static RPCHelpMan listlabels()
{
    return RPCHelpMan{"listlabels",
                "\nReturns the list of all labels, or labels that are assigned to addresses with a specific purpose.\n",
                {
                    {"purpose", RPCArg::Type::STR, RPCArg::Optional::OMITTED_NAMED_ARG, "Address purpose to list labels for ('send','receive'). An empty string is the same as not providing this argument."},
                },
                RPCResult{
                    RPCResult::Type::ARR, "", "",
                    {
                        {RPCResult::Type::STR, "label", "Label name"},
                    }
                },
                RPCExamples{
            "\nList all labels\n"
            + HelpExampleCli("listlabels", "") +
            "\nList labels that have receiving addresses\n"
            + HelpExampleCli("listlabels", "receive") +
            "\nList labels that have sending addresses\n"
            + HelpExampleCli("listlabels", "send") +
            "\nAs a JSON-RPC call\n"
            + HelpExampleRpc("listlabels", "receive")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    LOCK(pwallet->cs_wallet);

    std::string purpose;
    if (!request.params[0].isNull()) {
        purpose = request.params[0].get_str();
    }

    // Add to a set to sort by label name, then insert into Univalue array
    std::set<std::string> label_set;
    for (const std::pair<const CTxDestination, CAddressBookData>& entry : pwallet->m_address_book) {
        if (entry.second.IsChange()) continue;
        if (purpose.empty() || entry.second.purpose == purpose) {
            label_set.insert(entry.second.GetLabel());
        }
    }

    UniValue ret(UniValue::VARR);
    for (const std::string& name : label_set) {
        ret.push_back(name);
    }

    return ret;
},
    };
}

static RPCHelpMan send()
{
    return RPCHelpMan{"send",
        "\nEXPERIMENTAL warning: this call may be changed in future releases.\n"
        "\nSend a transaction.\n",
        {
            {"outputs", RPCArg::Type::ARR, RPCArg::Optional::NO, "The outputs (key-value pairs), where none of the keys are duplicated.\n"
                    "That is, each address can only appear once and there can only be one 'data' object.\n"
                    "For convenience, a dictionary, which holds the key-value pairs directly, is also accepted.",
                {
                    {"", RPCArg::Type::OBJ, RPCArg::Optional::OMITTED, "",
                        {
                            {"address", RPCArg::Type::AMOUNT, RPCArg::Optional::NO, "A key-value pair. The key (string) is the litecoin address, the value (float or string) is the amount in " + CURRENCY_UNIT + ""},
                        },
                        },
                    {"", RPCArg::Type::OBJ, RPCArg::Optional::OMITTED, "",
                        {
                            {"data", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "A key-value pair. The key must be \"data\", the value is hex-encoded data"},
                        },
                    },
                },
            },
            {"conf_target", RPCArg::Type::NUM, /* default */ "wallet -txconfirmtarget", "Confirmation target in blocks"},
            {"estimate_mode", RPCArg::Type::STR, /* default */ "unset", std::string() + "The fee estimate mode, must be one of (case insensitive):\n"
                        "       \"" + FeeModes("\"\n\"") + "\""},
            {"fee_rate", RPCArg::Type::AMOUNT, /* default */ "not set, fall back to wallet fee estimation", "Specify a fee rate in " + CURRENCY_ATOM + "/vB."},
            {"options", RPCArg::Type::OBJ, RPCArg::Optional::OMITTED_NAMED_ARG, "",
                {
                    {"add_inputs", RPCArg::Type::BOOL, /* default */ "false", "If inputs are specified, automatically include more if they are not enough."},
                    {"add_to_wallet", RPCArg::Type::BOOL, /* default */ "true", "When false, returns a serialized transaction which will not be added to the wallet or broadcast"},
                    {"change_address", RPCArg::Type::STR_HEX, /* default */ "pool address", "The litecoin address to receive the change"},
                    {"change_position", RPCArg::Type::NUM, /* default */ "random", "The index of the change output"},
                    {"change_type", RPCArg::Type::STR, /* default */ "set by -changetype", "The output type to use. Only valid if change_address is not specified. Options are \"legacy\", \"p2sh-segwit\", and \"bech32\"."},
                    {"conf_target", RPCArg::Type::NUM, /* default */ "wallet -txconfirmtarget", "Confirmation target in blocks"},
                    {"estimate_mode", RPCArg::Type::STR, /* default */ "unset", std::string() + "The fee estimate mode, must be one of (case insensitive):\n"
            "       \"" + FeeModes("\"\n\"") + "\""},
                    {"fee_rate", RPCArg::Type::AMOUNT, /* default */ "not set, fall back to wallet fee estimation", "Specify a fee rate in " + CURRENCY_ATOM + "/vB."},
                    {"include_watching", RPCArg::Type::BOOL, /* default */ "true for watch-only wallets, otherwise false", "Also select inputs which are watch only.\n"
                                          "Only solvable inputs can be used. Watch-only destinations are solvable if the public key and/or output script was imported,\n"
                                          "e.g. with 'importpubkey' or 'importmulti' with the 'pubkeys' or 'desc' field."},
                    {"inputs", RPCArg::Type::ARR, /* default */ "empty array", "Specify inputs instead of adding them automatically. A JSON array of JSON objects",
                        {
                            {"txid", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The transaction id"},
                            {"vout", RPCArg::Type::NUM, RPCArg::Optional::NO, "The output number"},
                            {"sequence", RPCArg::Type::NUM, RPCArg::Optional::NO, "The sequence number"},
                        },
                    },
                    {"locktime", RPCArg::Type::NUM, /* default */ "0", "Raw locktime. Non-0 value also locktime-activates inputs"},
                    {"lock_unspents", RPCArg::Type::BOOL, /* default */ "false", "Lock selected unspent outputs"},
                    {"psbt", RPCArg::Type::BOOL,  /* default */ "automatic", "Always return a PSBT, implies add_to_wallet=false."},
                    {"subtract_fee_from_outputs", RPCArg::Type::ARR, /* default */ "empty array", "Outputs to subtract the fee from, specified as integer indices.\n"
                    "The fee will be equally deducted from the amount of each specified output.\n"
                    "Those recipients will receive less litecoins than you enter in their corresponding amount field.\n"
                    "If no outputs are specified here, the sender pays the fee.",
                        {
                            {"vout_index", RPCArg::Type::NUM, RPCArg::Optional::OMITTED, "The zero-based output index, before a change output is added."},
                        },
                    },
                    {"replaceable", RPCArg::Type::BOOL, /* default */ "wallet default", "Marks this transaction as BIP125 replaceable.\n"
                                                  "Allows this transaction to be replaced by a transaction with higher fees"},
                },
                "options"},
        },
        RPCResult{
            RPCResult::Type::OBJ, "", "",
                {
                    {RPCResult::Type::BOOL, "complete", "If the transaction has a complete set of signatures"},
                    {RPCResult::Type::STR_HEX, "txid", "The transaction id for the send. Only 1 transaction is created regardless of the number of addresses."},
                    {RPCResult::Type::STR_HEX, "hex", "If add_to_wallet is false, the hex-encoded raw transaction with signature(s)"},
                    {RPCResult::Type::STR, "psbt", "If more signatures are needed, or if add_to_wallet is false, the base64-encoded (partially) signed transaction"}
                }
        },
        RPCExamples{""
        "\nSend 0.1 BTC with a confirmation target of 6 blocks in economical fee estimate mode\n"
        + HelpExampleCli("send", "'{\"" + EXAMPLE_ADDRESS[0] + "\": 0.1}' 6 economical\n") +
        "Send 0.2 BTC with a fee rate of 1.1 " + CURRENCY_ATOM + "/vB using positional arguments\n"
        + HelpExampleCli("send", "'{\"" + EXAMPLE_ADDRESS[0] + "\": 0.2}' null \"unset\" 1.1\n") +
        "Send 0.2 BTC with a fee rate of 1 " + CURRENCY_ATOM + "/vB using the options argument\n"
        + HelpExampleCli("send", "'{\"" + EXAMPLE_ADDRESS[0] + "\": 0.2}' null \"unset\" null '{\"fee_rate\": 1}'\n") +
        "Send 0.3 BTC with a fee rate of 25 " + CURRENCY_ATOM + "/vB using named arguments\n"
        + HelpExampleCli("-named send", "outputs='{\"" + EXAMPLE_ADDRESS[0] + "\": 0.3}' fee_rate=25\n") +
        "Create a transaction that should confirm the next block, with a specific input, and return result without adding to wallet or broadcasting to the network\n"
        + HelpExampleCli("send", "'{\"" + EXAMPLE_ADDRESS[0] + "\": 0.1}' 1 economical '{\"add_to_wallet\": false, \"inputs\": [{\"txid\":\"a08e6907dbbd3d809776dbfc5d82e371b764ed838b5655e72f463568df1aadf0\", \"vout\":1}]}'")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            RPCTypeCheck(request.params, {
                UniValueType(), // outputs (ARR or OBJ, checked later)
                UniValue::VNUM, // conf_target
                UniValue::VSTR, // estimate_mode
                UniValueType(), // fee_rate, will be checked by AmountFromValue() in SetFeeEstimateMode()
                UniValue::VOBJ, // options
                }, true
            );

            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();

            UniValue options{request.params[4].isNull() ? UniValue::VOBJ : request.params[4]};
            if (options.exists("conf_target") || options.exists("estimate_mode")) {
                if (!request.params[1].isNull() || !request.params[2].isNull()) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Pass conf_target and estimate_mode either as arguments or in the options object, but not both");
                }
            } else {
                options.pushKV("conf_target", request.params[1]);
                options.pushKV("estimate_mode", request.params[2]);
            }
            if (options.exists("fee_rate")) {
                if (!request.params[3].isNull()) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Pass the fee_rate either as an argument, or in the options object, but not both");
                }
            } else {
                options.pushKV("fee_rate", request.params[3]);
            }
            if (!options["conf_target"].isNull() && (options["estimate_mode"].isNull() || (options["estimate_mode"].get_str() == "unset"))) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Specify estimate_mode");
            }
            if (options.exists("feeRate")) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Use fee_rate (" + CURRENCY_ATOM + "/vB) instead of feeRate");
            }
            if (options.exists("changeAddress")) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Use change_address");
            }
            if (options.exists("changePosition")) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Use change_position");
            }
            if (options.exists("includeWatching")) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Use include_watching");
            }
            if (options.exists("lockUnspents")) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Use lock_unspents");
            }
            if (options.exists("subtractFeeFromOutputs")) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Use subtract_fee_from_outputs");
            }

            const bool psbt_opt_in = options.exists("psbt") && options["psbt"].get_bool();

            CAmount fee;
            int change_position;
            bool rbf = pwallet->m_signal_rbf;
            if (options.exists("replaceable")) {
                rbf = options["replaceable"].get_bool();
            }
            CMutableTransaction rawTx = ConstructTransaction(options["inputs"], request.params[0], options["locktime"], rbf);
            CCoinControl coin_control;
            // Automatically select coins, unless at least one is manually selected. Can
            // be overridden by options.add_inputs.
            coin_control.m_add_inputs = rawTx.vin.size() == 0;
            FundTransaction(pwallet, rawTx, fee, change_position, options, coin_control, /* override_min_fee */ false);

            bool add_to_wallet = true;
            if (options.exists("add_to_wallet")) {
                add_to_wallet = options["add_to_wallet"].get_bool();
            }

            // Make a blank psbt
            PartiallySignedTransaction psbtx(rawTx);

            // Fill transaction with our data and sign
            bool complete = true;
            const TransactionError err = pwallet->FillPSBT(psbtx, complete, SIGHASH_ALL, true, false);
            if (err != TransactionError::OK) {
                throw JSONRPCTransactionError(err);
            }

            CMutableTransaction mtx;
            complete = FinalizeAndExtractPSBT(psbtx, mtx);

            UniValue result(UniValue::VOBJ);

            if (psbt_opt_in || !complete || !add_to_wallet) {
                // Serialize the PSBT
                CDataStream ssTx(SER_NETWORK, PROTOCOL_VERSION);
                ssTx << psbtx;
                result.pushKV("psbt", EncodeBase64(ssTx.str()));
            }

            if (complete) {
                std::string err_string;
                std::string hex = EncodeHexTx(CTransaction(mtx));
                CTransactionRef tx(MakeTransactionRef(std::move(mtx)));
                result.pushKV("txid", tx->GetHash().GetHex());
                if (add_to_wallet && !psbt_opt_in) {
                    pwallet->CommitTransaction(tx, {}, {} /* orderForm */);
                } else {
                    result.pushKV("hex", hex);
                }
            }
            result.pushKV("complete", complete);

            return result;
        }
    };
}

static RPCHelpMan sethdseed()
{
    return RPCHelpMan{"sethdseed",
                "\nSet or generate a new HD wallet seed. Non-HD wallets will not be upgraded to being a HD wallet. Wallets that are already\n"
                "HD will have a new HD seed set so that new keys added to the keypool will be derived from this new seed.\n"
                "\nNote that you will need to MAKE A NEW BACKUP of your wallet after setting the HD wallet seed." +
        HELP_REQUIRING_PASSPHRASE,
                {
                    {"newkeypool", RPCArg::Type::BOOL, /* default */ "true", "Whether to flush old unused addresses, including change addresses, from the keypool and regenerate it.\n"
                                         "If true, the next address from getnewaddress and change address from getrawchangeaddress will be from this new seed.\n"
                                         "If false, addresses (including change addresses if the wallet already had HD Chain Split enabled) from the existing\n"
                                         "keypool will be used until it has been depleted."},
                    {"seed", RPCArg::Type::STR, /* default */ "random seed", "The WIF private key to use as the new HD seed.\n"
                                         "The seed value can be retrieved using the dumpwallet command. It is the private key marked hdseed=1"},
                },
                RPCResult{RPCResult::Type::NONE, "", ""},
                RPCExamples{
                    HelpExampleCli("sethdseed", "")
            + HelpExampleCli("sethdseed", "false")
            + HelpExampleCli("sethdseed", "true \"wifkey\"")
            + HelpExampleRpc("sethdseed", "true, \"wifkey\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    LegacyScriptPubKeyMan& spk_man = EnsureLegacyScriptPubKeyMan(*pwallet, true);

    if (pwallet->IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS)) {
        throw JSONRPCError(RPC_WALLET_ERROR, "Cannot set a HD seed to a wallet with private keys disabled");
    }

    LOCK2(pwallet->cs_wallet, spk_man.cs_KeyStore);

    // Do not do anything to non-HD wallets
    if (!pwallet->CanSupportFeature(FEATURE_HD)) {
        throw JSONRPCError(RPC_WALLET_ERROR, "Cannot set an HD seed on a non-HD wallet. Use the upgradewallet RPC in order to upgrade a non-HD wallet to HD");
    }

    EnsureWalletIsUnlocked(pwallet);

    bool flush_key_pool = true;
    if (!request.params[0].isNull()) {
        flush_key_pool = request.params[0].get_bool();
    }

    CPubKey master_pub_key;
    if (request.params[1].isNull()) {
        master_pub_key = spk_man.GenerateNewSeed();
    } else {
        CKey key = DecodeSecret(request.params[1].get_str());
        if (!key.IsValid()) {
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid private key");
        }

        if (HaveKey(spk_man, key)) {
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Already have this key (either as an HD seed or as a loose private key)");
        }

        master_pub_key = spk_man.DeriveNewSeed(key);
    }

    spk_man.SetHDSeed(master_pub_key);
    if (flush_key_pool) spk_man.NewKeyPool();

    return NullUniValue;
},
    };
}

static RPCHelpMan walletprocesspsbt()
{
    return RPCHelpMan{"walletprocesspsbt",
                "\nUpdate a PSBT with input information from our wallet and then sign inputs\n"
                "that we can sign for." +
        HELP_REQUIRING_PASSPHRASE,
                {
                    {"psbt", RPCArg::Type::STR, RPCArg::Optional::NO, "The transaction base64 string"},
                    {"sign", RPCArg::Type::BOOL, /* default */ "true", "Also sign the transaction when updating"},
                    {"sighashtype", RPCArg::Type::STR, /* default */ "ALL", "The signature hash type to sign with if not specified by the PSBT. Must be one of\n"
            "       \"ALL\"\n"
            "       \"NONE\"\n"
            "       \"SINGLE\"\n"
            "       \"ALL|ANYONECANPAY\"\n"
            "       \"NONE|ANYONECANPAY\"\n"
            "       \"SINGLE|ANYONECANPAY\""},
                    {"bip32derivs", RPCArg::Type::BOOL, /* default */ "true", "Include BIP 32 derivation paths for public keys if we know them"},
                },
                RPCResult{
                    RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::STR, "psbt", "The base64-encoded partially signed transaction"},
                        {RPCResult::Type::BOOL, "complete", "If the transaction has a complete set of signatures"},
                    }
                },
                RPCExamples{
                    HelpExampleCli("walletprocesspsbt", "\"psbt\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    const CWallet* const pwallet = wallet.get();

    RPCTypeCheck(request.params, {UniValue::VSTR, UniValue::VBOOL, UniValue::VSTR});

    // Unserialize the transaction
    PartiallySignedTransaction psbtx;
    std::string error;
    if (!DecodeBase64PSBT(psbtx, request.params[0].get_str(), error)) {
        throw JSONRPCError(RPC_DESERIALIZATION_ERROR, strprintf("TX decode failed %s", error));
    }

    // Get the sighash type
    int nHashType = ParseSighashString(request.params[2]);

    // Fill transaction with our data and also sign
    bool sign = request.params[1].isNull() ? true : request.params[1].get_bool();
    bool bip32derivs = request.params[3].isNull() ? true : request.params[3].get_bool();
    bool complete = true;
    const TransactionError err = pwallet->FillPSBT(psbtx, complete, nHashType, sign, bip32derivs);
    if (err != TransactionError::OK) {
        throw JSONRPCTransactionError(err);
    }

    UniValue result(UniValue::VOBJ);
    CDataStream ssTx(SER_NETWORK, PROTOCOL_VERSION);
    ssTx << psbtx;
    result.pushKV("psbt", EncodeBase64(ssTx.str()));
    result.pushKV("complete", complete);

    return result;
},
    };
}

static RPCHelpMan walletcreatefundedpsbt()
{
    return RPCHelpMan{"walletcreatefundedpsbt",
                "\nCreates and funds a transaction in the Partially Signed Transaction format.\n"
                "Implements the Creator and Updater roles.\n",
                {
                    {"inputs", RPCArg::Type::ARR, RPCArg::Optional::OMITTED_NAMED_ARG, "Leave empty to add inputs automatically. See add_inputs option.",
                        {
                            {"", RPCArg::Type::OBJ, RPCArg::Optional::OMITTED, "",
                                {
                                    {"txid", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The transaction id"},
                                    {"vout", RPCArg::Type::NUM, RPCArg::Optional::NO, "The output number"},
                                    {"sequence", RPCArg::Type::NUM, /* default */ "depends on the value of the 'locktime' and 'options.replaceable' arguments", "The sequence number"},
                                },
                            },
                        },
                        },
                    {"outputs", RPCArg::Type::ARR, RPCArg::Optional::NO, "The outputs (key-value pairs), where none of the keys are duplicated.\n"
                            "That is, each address can only appear once and there can only be one 'data' object.\n"
                            "For compatibility reasons, a dictionary, which holds the key-value pairs directly, is also\n"
                            "accepted as second parameter.",
                        {
                            {"", RPCArg::Type::OBJ, RPCArg::Optional::OMITTED, "",
                                {
                                    {"address", RPCArg::Type::AMOUNT, RPCArg::Optional::NO, "A key-value pair. The key (string) is the litecoin address, the value (float or string) is the amount in " + CURRENCY_UNIT + ""},
                                },
                                },
                            {"", RPCArg::Type::OBJ, RPCArg::Optional::OMITTED, "",
                                {
                                    {"data", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "A key-value pair. The key must be \"data\", the value is hex-encoded data"},
                                },
                            },
                        },
                    },
                    {"locktime", RPCArg::Type::NUM, /* default */ "0", "Raw locktime. Non-0 value also locktime-activates inputs"},
                    {"options", RPCArg::Type::OBJ, RPCArg::Optional::OMITTED_NAMED_ARG, "",
                        {
                            {"add_inputs", RPCArg::Type::BOOL, /* default */ "false", "If inputs are specified, automatically include more if they are not enough."},
                            {"changeAddress", RPCArg::Type::STR_HEX, /* default */ "pool address", "The litecoin address to receive the change"},
                            {"changePosition", RPCArg::Type::NUM, /* default */ "random", "The index of the change output"},
                            {"change_type", RPCArg::Type::STR, /* default */ "set by -changetype", "The output type to use. Only valid if changeAddress is not specified. Options are \"legacy\", \"p2sh-segwit\", and \"bech32\"."},
                            {"includeWatching", RPCArg::Type::BOOL, /* default */ "true for watch-only wallets, otherwise false", "Also select inputs which are watch only"},
                            {"lockUnspents", RPCArg::Type::BOOL, /* default */ "false", "Lock selected unspent outputs"},
                            {"fee_rate", RPCArg::Type::AMOUNT, /* default */ "not set, fall back to wallet fee estimation", "Specify a fee rate in " + CURRENCY_ATOM + "/vB."},
                            {"feeRate", RPCArg::Type::AMOUNT, /* default */ "not set, fall back to wallet fee estimation", "Specify a fee rate in " + CURRENCY_UNIT + "/kvB."},
                            {"subtractFeeFromOutputs", RPCArg::Type::ARR, /* default */ "empty array", "The outputs to subtract the fee from.\n"
                                                          "The fee will be equally deducted from the amount of each specified output.\n"
                                                          "Those recipients will receive less litecoins than you enter in their corresponding amount field.\n"
                                                          "If no outputs are specified here, the sender pays the fee.",
                                {
                                    {"vout_index", RPCArg::Type::NUM, RPCArg::Optional::OMITTED, "The zero-based output index, before a change output is added."},
                                },
                            },
                            {"replaceable", RPCArg::Type::BOOL, /* default */ "wallet default", "Marks this transaction as BIP125 replaceable.\n"
                                                          "Allows this transaction to be replaced by a transaction with higher fees"},
                            {"conf_target", RPCArg::Type::NUM, /* default */ "wallet -txconfirmtarget", "Confirmation target in blocks"},
                            {"estimate_mode", RPCArg::Type::STR, /* default */ "unset", std::string() + "The fee estimate mode, must be one of (case insensitive):\n"
                            "         \"" + FeeModes("\"\n\"") + "\""},
                        },
                        "options"},
                    {"bip32derivs", RPCArg::Type::BOOL, /* default */ "true", "Include BIP 32 derivation paths for public keys if we know them"},
                },
                RPCResult{
                    RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::STR, "psbt", "The resulting raw transaction (base64-encoded string)"},
                        {RPCResult::Type::STR_AMOUNT, "fee", "Fee in " + CURRENCY_UNIT + " the resulting transaction pays"},
                        {RPCResult::Type::NUM, "changepos", "The position of the added change output, or -1"},
                    }
                                },
                                RPCExamples{
                            "\nCreate a transaction with no inputs\n"
                            + HelpExampleCli("walletcreatefundedpsbt", "\"[{\\\"txid\\\":\\\"myid\\\",\\\"vout\\\":0}]\" \"[{\\\"data\\\":\\\"00010203\\\"}]\"")
                                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    RPCTypeCheck(request.params, {
        UniValue::VARR,
        UniValueType(), // ARR or OBJ, checked later
        UniValue::VNUM,
        UniValue::VOBJ,
        UniValue::VBOOL
        }, true
    );

    CAmount fee;
    int change_position;
    bool rbf = pwallet->m_signal_rbf;
    const UniValue &replaceable_arg = request.params[3]["replaceable"];
    if (!replaceable_arg.isNull()) {
        RPCTypeCheckArgument(replaceable_arg, UniValue::VBOOL);
        rbf = replaceable_arg.isTrue();
    }
    CMutableTransaction rawTx = ConstructTransaction(request.params[0], request.params[1], request.params[2], rbf);
    CCoinControl coin_control;
    // Automatically select coins, unless at least one is manually selected. Can
    // be overridden by options.add_inputs.
    coin_control.m_add_inputs = rawTx.vin.size() == 0;
    FundTransaction(pwallet, rawTx, fee, change_position, request.params[3], coin_control, /* override_min_fee */ true);

    // Make a blank psbt
    PartiallySignedTransaction psbtx(rawTx);

    // Fill transaction with out data but don't sign
    bool bip32derivs = request.params[4].isNull() ? true : request.params[4].get_bool();
    bool complete = true;
    const TransactionError err = pwallet->FillPSBT(psbtx, complete, 1, false, bip32derivs);
    if (err != TransactionError::OK) {
        throw JSONRPCTransactionError(err);
    }

    // Serialize the PSBT
    CDataStream ssTx(SER_NETWORK, PROTOCOL_VERSION);
    ssTx << psbtx;

    UniValue result(UniValue::VOBJ);
    result.pushKV("psbt", EncodeBase64(ssTx.str()));
    result.pushKV("fee", ValueFromAmount(fee));
    result.pushKV("changepos", change_position);
    return result;
},
    };
}

static RPCHelpMan upgradewallet()
{
    return RPCHelpMan{"upgradewallet",
        "\nUpgrade the wallet. Upgrades to the latest version if no version number is specified.\n"
        "New keys may be generated and a new wallet backup will need to be made.",
        {
            {"version", RPCArg::Type::NUM, /* default */ strprintf("%d", FEATURE_LATEST), "The version number to upgrade to. Default is the latest wallet version."}
        },
        RPCResult{
            RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::STR, "wallet_name", "Name of wallet this operation was performed on"},
                {RPCResult::Type::NUM, "previous_version", "Version of wallet before this operation"},
                {RPCResult::Type::NUM, "current_version", "Version of wallet after this operation"},
                {RPCResult::Type::STR, "result", /* optional */ true, "Description of result, if no error"},
                {RPCResult::Type::STR, "error", /* optional */ true, "Error message (if there is one)"}
            },
        },
        RPCExamples{
            HelpExampleCli("upgradewallet", "169900")
            + HelpExampleRpc("upgradewallet", "169900")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
    if (!wallet) return NullUniValue;
    CWallet* const pwallet = wallet.get();

    RPCTypeCheck(request.params, {UniValue::VNUM}, true);

    EnsureWalletIsUnlocked(pwallet);

    int version = 0;
    if (!request.params[0].isNull()) {
        version = request.params[0].get_int();
    }
    bilingual_str error;
    const int previous_version{pwallet->GetVersion()};
    const bool wallet_upgraded{pwallet->UpgradeWallet(version, error)};
    const int current_version{pwallet->GetVersion()};
    std::string result;

    if (wallet_upgraded) {
        if (previous_version == current_version) {
            result = "Already at latest version. Wallet version unchanged.";
        } else {
            result = strprintf("Wallet upgraded successfully from version %i to version %i.", previous_version, current_version);
        }
    }

    UniValue obj(UniValue::VOBJ);
    obj.pushKV("wallet_name", pwallet->GetName());
    obj.pushKV("previous_version", previous_version);
    obj.pushKV("current_version", current_version);
    if (!result.empty()) {
        obj.pushKV("result", result);
    } else {
        CHECK_NONFATAL(!error.empty());
        obj.pushKV("error", error.original);
    }
    return obj;
},
    };
}

RPCHelpMan abortrescan();
RPCHelpMan dumpprivkey();
RPCHelpMan importprivkey();
RPCHelpMan importaddress();
RPCHelpMan importpubkey();
RPCHelpMan dumpwallet();
RPCHelpMan importwallet();
RPCHelpMan importprunedfunds();
RPCHelpMan removeprunedfunds();
RPCHelpMan importmulti();
RPCHelpMan importdescriptors();

static void SetAssetChangeDest(const CWallet* pwallet, CCoinControl& cc, const CScript& script)
{
    if (script.empty()) return;
    CTxDestination dest;
    if (ExtractDestination(script, dest) && IsValidDestination(dest) &&
        pwallet->IsMine(DestinationAddr(script)) != ISMINE_NO) {
        cc.destChange = dest;
    }
}

static RPCHelpMan registerhandle()
{
    return RPCHelpMan{"registerhandle",
        "\nRegister a unique Pudimcoin @handle on-chain (burns 50 PUDIM).\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"handle", RPCArg::Type::STR, RPCArg::Optional::NO, "Handle to register (3-30 chars: a-z, 0-9, _, -, .)."},
            {"address", RPCArg::Type::STR, RPCArg::Optional::OMITTED, "Optional owner address (defaults to a new wallet address)."},
        },
        RPCResult{
            RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::STR, "handle", "Registered @handle"},
                {RPCResult::Type::STR, "address", "Owner address"},
                {RPCResult::Type::STR_HEX, "txid", "Transaction ID"},
                {RPCResult::Type::STR_AMOUNT, "burn_fee", "Amount burned in PUDIM"},
            }
        },
        RPCExamples{
            HelpExampleCli("registerhandle", "\"@rafael\"")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);
            if (pwallet->IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS)) {
                throw JSONRPCError(RPC_WALLET_ERROR, "Error: Private keys are disabled for this wallet");
            }

            const std::string norm = assets::NormalizeHandle(request.params[0].get_str());
            if (!assets::IsValidHandle(norm)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid handle format (3-30 chars: a-z, 0-9, _, -, .)");
            }
            if (assets::g_assetdb->HandleExists(norm)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Handle already registered");
            }
            for (const auto& entry : pwallet->mapWallet) {
                const CWalletTx& wtx = entry.second;
                if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                int op_idx = -1;
                assets::AssetPayload p;
                std::string perr;
                if (assets::FindAssetOpReturn(*wtx.tx, op_idx, p, perr) == assets::ParseStatus::OK &&
                    p.opcode == assets::AssetOpCode::HANDLE_REGISTER && p.handle == norm) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Handle registration is already pending confirmation");
                }
            }

            CTxDestination dest;
            if (!request.params[1].isNull() && !request.params[1].get_str().empty()) {
                dest = DecodeDestination(request.params[1].get_str());
                if (!IsValidDestination(dest)) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid Pudimcoin address");
                }
                const CScript dest_script = GetScriptForDestination(dest);
                std::string existing_handle;
                if (assets::g_assetdb->OwnerHasHandle(dest_script, existing_handle)) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Address already owns handle @" + existing_handle);
                }
                for (const auto& entry : pwallet->mapWallet) {
                    const CWalletTx& wtx = entry.second;
                    if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                    int op_idx = -1;
                    assets::AssetPayload p;
                    std::string perr;
                    if (assets::FindAssetOpReturn(*wtx.tx, op_idx, p, perr) == assets::ParseStatus::OK &&
                        (p.opcode == assets::AssetOpCode::HANDLE_REGISTER || p.opcode == assets::AssetOpCode::HANDLE_ACCEPT) &&
                        wtx.tx->vout.size() >= 2 && wtx.tx->vout[1].scriptPubKey == dest_script) {
                        throw JSONRPCError(RPC_INVALID_PARAMETER, "Address already has a pending handle confirmation");
                    }
                }
            } else {
                std::string err;
                if (!pwallet->GetNewDestination(pwallet->m_default_address_type, "@" + norm, dest, err)) {
                    throw JSONRPCError(RPC_WALLET_KEYPOOL_RAN_OUT, err);
                }
            }

            const CScript op_return = assets::BuildHandleOpReturn(assets::AssetOpCode::HANDLE_REGISTER, norm);
            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(op_return), assets::HANDLE_BURN_FEE, false});
            recipients.push_back({DestinationAddr(dest), assets::ASSET_UTXO_VALUE, false});

            CCoinControl coin_control;
            SetAssetChangeDest(pwallet, coin_control, GetScriptForDestination(dest));
            CAmount nFeeRequired = 0;
            int nChangePosRet = 2;
            bilingual_str error;
            CTransactionRef tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, true)) {
                throw JSONRPCError(RPC_WALLET_INSUFFICIENT_FUNDS, error.original);
            }
            mapValue_t map_value;
            map_value["comment"] = "Register @" + norm;
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            UniValue res(UniValue::VOBJ);
            res.pushKV("handle", "@" + norm);
            res.pushKV("address", EncodeDestination(dest));
            res.pushKV("txid", tx->GetHash().GetHex());
            res.pushKV("burn_fee", ValueFromAmount(assets::HANDLE_BURN_FEE));
            return res;
        },
    };
}

static RPCHelpMan transferhandle()
{
    return RPCHelpMan{"transferhandle",
        "\nTransfer ownership of a @handle you own to another address (or update your receiving address).\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"handle", RPCArg::Type::STR, RPCArg::Optional::NO, "The @handle to transfer."},
            {"address", RPCArg::Type::STR, RPCArg::Optional::NO, "Destination Pudimcoin address or @handle."},
        },
        RPCResult{
            RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::STR, "handle", "Transferred @handle"},
                {RPCResult::Type::STR, "address", "New owner address"},
                {RPCResult::Type::STR_HEX, "txid", "Transaction ID"},
            }
        },
        RPCExamples{
            HelpExampleCli("transferhandle", "\"@rafael\" \"" + EXAMPLE_ADDRESS[0] + "\"")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);

            const std::string norm = assets::NormalizeHandle(request.params[0].get_str());
            assets::HandleRecord rec;
            if (!assets::g_assetdb->GetHandle(norm, rec)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Handle not found or inactive");
            }
            if (rec.has_offer) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "A transfer offer is already pending for this handle; cancel it first");
            }
            for (const auto& entry : pwallet->mapWallet) {
                const CWalletTx& wtx = entry.second;
                if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                int op_idx = -1;
                assets::AssetPayload p;
                std::string perr;
                if (assets::FindAssetOpReturn(*wtx.tx, op_idx, p, perr) == assets::ParseStatus::OK && p.handle == norm) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Another operation for this handle is already pending confirmation");
                }
            }

            const std::string dest_str = request.params[1].get_str();
            CTxDestination dest;
            if (!dest_str.empty() && dest_str[0] == '@') {
                assets::HandleRecord dest_rec;
                if (!assets::g_assetdb->GetHandle(dest_str, dest_rec) || !ExtractDestination(dest_rec.owner_script, dest)) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Destination handle not found");
                }
            } else {
                dest = DecodeDestination(dest_str);
            }
            if (!IsValidDestination(dest)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid destination address");
            }
            if (GetScriptForDestination(dest) == rec.owner_script) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Destination address already owns this handle");
            }

            const CScript op_return = assets::BuildHandleOpReturn(assets::AssetOpCode::HANDLE_TRANSFER, norm);
            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(op_return), 0, false});
            recipients.push_back({DestinationAddr(rec.owner_script), assets::ASSET_UTXO_VALUE, false});
            recipients.push_back({DestinationAddr(dest), assets::ASSET_UTXO_VALUE, false});

            CCoinControl coin_control;
            coin_control.Select(rec.outpoint);
            coin_control.fAllowOtherInputs = true;
            SetAssetChangeDest(pwallet, coin_control, rec.owner_script);

            CAmount nFeeRequired = 0;
            int nChangePosRet = 3;
            bilingual_str error;
            CTransactionRef tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, true)) {
                throw JSONRPCError(RPC_WALLET_ERROR, error.original);
            }
            mapValue_t map_value;
            map_value["comment"] = "Transfer offer @" + norm;
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            UniValue res(UniValue::VOBJ);
            res.pushKV("handle", "@" + norm);
            res.pushKV("address", EncodeDestination(dest));
            res.pushKV("txid", tx->GetHash().GetHex());
            return res;
        },
    };
}

static RPCHelpMan burnhandle()
{
    return RPCHelpMan{"burnhandle",
        "\nPermanently burn a @handle you own.\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"handle", RPCArg::Type::STR, RPCArg::Optional::NO, "The @handle to burn."},
        },
        RPCResult{
            RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::STR, "handle", "Burned @handle"},
                {RPCResult::Type::STR_HEX, "txid", "Transaction ID"},
            }
        },
        RPCExamples{
            HelpExampleCli("burnhandle", "\"@rafael\"")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);

            const std::string norm = assets::NormalizeHandle(request.params[0].get_str());
            assets::HandleRecord rec;
            if (!assets::g_assetdb->GetHandle(norm, rec)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Handle not found or inactive");
            }
            if (rec.has_offer) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Cancel the pending transfer offer before burning this handle");
            }
            for (const auto& entry : pwallet->mapWallet) {
                const CWalletTx& wtx = entry.second;
                if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                int op_idx = -1;
                assets::AssetPayload p;
                std::string perr;
                if (assets::FindAssetOpReturn(*wtx.tx, op_idx, p, perr) == assets::ParseStatus::OK && p.handle == norm) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Another operation for this handle is already pending confirmation");
                }
            }

            const CScript op_return = assets::BuildHandleOpReturn(assets::AssetOpCode::HANDLE_BURN, norm);
            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(op_return), 0, false});

            CCoinControl coin_control;
            coin_control.Select(rec.outpoint);
            coin_control.fAllowOtherInputs = true;
            SetAssetChangeDest(pwallet, coin_control, rec.owner_script);

            CAmount nFeeRequired = 0;
            int nChangePosRet = 1;
            bilingual_str error;
            CTransactionRef tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, true)) {
                throw JSONRPCError(RPC_WALLET_ERROR, error.original);
            }
            mapValue_t map_value;
            map_value["comment"] = "Burn @" + norm;
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            UniValue res(UniValue::VOBJ);
            res.pushKV("handle", "@" + norm);
            res.pushKV("txid", tx->GetHash().GetHex());
            return res;
        },
    };
}

static RPCHelpMan accepthandle()
{
    return RPCHelpMan{"accepthandle",
        "\nAccept an incoming @handle transfer offer.\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"handle", RPCArg::Type::STR, RPCArg::Optional::NO, "The @handle to accept."},
            {"address", RPCArg::Type::STR, RPCArg::Optional::OMITTED, "Optional receiving address in this wallet that does not already own a handle."},
        },
        RPCResult{
            RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::STR, "handle", "Accepted @handle"},
                {RPCResult::Type::STR, "address", "New owner address"},
                {RPCResult::Type::STR_HEX, "txid", "Transaction ID"},
            }
        },
        RPCExamples{
            HelpExampleCli("accepthandle", "\"@handle\"")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);

            const std::string norm = assets::NormalizeHandle(request.params[0].get_str());
            assets::HandleRecord rec;
            if (!assets::g_assetdb->GetHandle(norm, rec) || !rec.has_offer) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "No pending transfer offer for this handle");
            }
            for (const auto& entry : pwallet->mapWallet) {
                const CWalletTx& wtx = entry.second;
                if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                int op_idx = -1;
                assets::AssetPayload p;
                std::string perr;
                if (assets::FindAssetOpReturn(*wtx.tx, op_idx, p, perr) == assets::ParseStatus::OK && p.handle == norm) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Another operation for this handle is already pending confirmation");
                }
            }

            CTxDestination dest;
            if (!request.params[1].isNull() && !request.params[1].get_str().empty()) {
                dest = DecodeDestination(request.params[1].get_str());
                if (!IsValidDestination(dest)) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid Pudimcoin address");
                }
                const CScript dest_script = GetScriptForDestination(dest);
                std::string existing_handle;
                if (dest_script != rec.owner_script &&
                    assets::g_assetdb->OwnerHasHandle(dest_script, existing_handle)) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Selected address already owns handle @" + existing_handle);
                }
                for (const auto& entry : pwallet->mapWallet) {
                    const CWalletTx& wtx = entry.second;
                    if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                    int op_idx = -1;
                    assets::AssetPayload p;
                    std::string perr;
                    if (assets::FindAssetOpReturn(*wtx.tx, op_idx, p, perr) == assets::ParseStatus::OK &&
                        (p.opcode == assets::AssetOpCode::HANDLE_REGISTER || p.opcode == assets::AssetOpCode::HANDLE_ACCEPT) &&
                        wtx.tx->vout.size() >= 2 && wtx.tx->vout[1].scriptPubKey == dest_script) {
                        throw JSONRPCError(RPC_INVALID_PARAMETER, "Selected address already has a pending handle confirmation");
                    }
                }
            } else {
                std::string existing_handle;
                if (ExtractDestination(rec.pending_target, dest) && IsValidDestination(dest) &&
                    (rec.pending_target == rec.owner_script || !assets::g_assetdb->OwnerHasHandle(rec.pending_target, existing_handle))) {
                } else {
                    std::string err;
                    if (!pwallet->GetNewDestination(pwallet->m_default_address_type, "@" + norm, dest, err)) {
                        throw JSONRPCError(RPC_WALLET_KEYPOOL_RAN_OUT, err);
                    }
                }
            }

            const CScript op_return = assets::BuildHandleOpReturn(assets::AssetOpCode::HANDLE_ACCEPT, norm);
            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(op_return), 0, false});
            recipients.push_back({DestinationAddr(dest), assets::ASSET_UTXO_VALUE, false});

            CCoinControl coin_control;
            coin_control.Select(rec.offer_outpoint);
            coin_control.fAllowOtherInputs = true;
            SetAssetChangeDest(pwallet, coin_control, GetScriptForDestination(dest));

            CAmount nFeeRequired = 0;
            int nChangePosRet = 2;
            bilingual_str error;
            CTransactionRef tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, true)) {
                throw JSONRPCError(RPC_WALLET_ERROR, error.original);
            }
            mapValue_t map_value;
            map_value["comment"] = "Accept @" + norm;
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            UniValue res(UniValue::VOBJ);
            res.pushKV("handle", "@" + norm);
            res.pushKV("address", EncodeDestination(dest));
            res.pushKV("txid", tx->GetHash().GetHex());
            return res;
        },
    };
}

static RPCHelpMan rejecthandle()
{
    return RPCHelpMan{"rejecthandle",
        "\nReject an incoming @handle transfer offer.\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"handle", RPCArg::Type::STR, RPCArg::Optional::NO, "The @handle offer to reject."},
        },
        RPCResult{
            RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::STR, "handle", "Rejected @handle"},
                {RPCResult::Type::STR_HEX, "txid", "Transaction ID"},
            }
        },
        RPCExamples{
            HelpExampleCli("rejecthandle", "\"@handle\"")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);

            const std::string norm = assets::NormalizeHandle(request.params[0].get_str());
            assets::HandleRecord rec;
            if (!assets::g_assetdb->GetHandle(norm, rec) || !rec.has_offer) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "No pending transfer offer for this handle");
            }
            for (const auto& entry : pwallet->mapWallet) {
                const CWalletTx& wtx = entry.second;
                if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                int op_idx = -1;
                assets::AssetPayload p;
                std::string perr;
                if (assets::FindAssetOpReturn(*wtx.tx, op_idx, p, perr) == assets::ParseStatus::OK && p.handle == norm) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Another operation for this handle is already pending confirmation");
                }
            }

            const CScript op_return = assets::BuildHandleOpReturn(assets::AssetOpCode::HANDLE_REJECT, norm);
            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(op_return), 0, false});

            CCoinControl coin_control;
            coin_control.Select(rec.offer_outpoint);
            coin_control.fAllowOtherInputs = true;
            SetAssetChangeDest(pwallet, coin_control, rec.pending_target);

            CAmount nFeeRequired = 0;
            int nChangePosRet = 1;
            bilingual_str error;
            CTransactionRef tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, true)) {
                throw JSONRPCError(RPC_WALLET_ERROR, error.original);
            }
            mapValue_t map_value;
            map_value["comment"] = "Reject @" + norm;
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            UniValue res(UniValue::VOBJ);
            res.pushKV("handle", "@" + norm);
            res.pushKV("txid", tx->GetHash().GetHex());
            return res;
        },
    };
}

static RPCHelpMan cancelhandletransfer()
{
    return RPCHelpMan{"cancelhandletransfer",
        "\nCancel an outgoing @handle transfer offer you created.\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"handle", RPCArg::Type::STR, RPCArg::Optional::NO, "The @handle whose pending offer should be canceled."},
        },
        RPCResult{
            RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::STR, "handle", "Canceled @handle"},
                {RPCResult::Type::STR_HEX, "txid", "Transaction ID"},
            }
        },
        RPCExamples{
            HelpExampleCli("cancelhandletransfer", "\"@handle\"")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);

            const std::string norm = assets::NormalizeHandle(request.params[0].get_str());
            assets::HandleRecord rec;
            if (!assets::g_assetdb->GetHandle(norm, rec) || !rec.has_offer) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "No pending transfer offer for this handle");
            }
            for (const auto& entry : pwallet->mapWallet) {
                const CWalletTx& wtx = entry.second;
                if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                int op_idx = -1;
                assets::AssetPayload p;
                std::string perr;
                if (assets::FindAssetOpReturn(*wtx.tx, op_idx, p, perr) == assets::ParseStatus::OK && p.handle == norm) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Another operation for this handle is already pending confirmation");
                }
            }

            const CScript op_return = assets::BuildHandleOpReturn(assets::AssetOpCode::HANDLE_CANCEL, norm);
            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(op_return), 0, false});
            recipients.push_back({DestinationAddr(rec.owner_script), assets::ASSET_UTXO_VALUE, false});

            CCoinControl coin_control;
            coin_control.Select(rec.outpoint);
            coin_control.fAllowOtherInputs = true;
            SetAssetChangeDest(pwallet, coin_control, rec.owner_script);

            CAmount nFeeRequired = 0;
            int nChangePosRet = 2;
            bilingual_str error;
            CTransactionRef tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, true)) {
                throw JSONRPCError(RPC_WALLET_ERROR, error.original);
            }
            mapValue_t map_value;
            map_value["comment"] = "Cancel transfer @" + norm;
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            UniValue res(UniValue::VOBJ);
            res.pushKV("handle", "@" + norm);
            res.pushKV("txid", tx->GetHash().GetHex());
            return res;
        },
    };
}

static RPCHelpMan listhandleoffers()
{
    return RPCHelpMan{"listhandleoffers",
        "\nList pending incoming and outgoing @handle transfer offers involving this wallet.\n",
        {},
        RPCResult{
            RPCResult::Type::ARR, "", "",
            {
                {RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::STR, "handle", "Formatted @handle"},
                        {RPCResult::Type::STR, "direction", "incoming or outgoing"},
                        {RPCResult::Type::STR, "from_address", "Current owner address"},
                        {RPCResult::Type::STR, "to_address", "Invited recipient address"},
                    }
                }
            }
        },
        RPCExamples{
            HelpExampleCli("listhandleoffers", "")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            UniValue arr(UniValue::VARR);
            for (const auto& rec : assets::g_assetdb->ListPendingOffers()) {
                const bool is_outgoing = (pwallet->IsMine(DestinationAddr(rec.owner_script)) != ISMINE_NO);
                const bool is_incoming = (pwallet->IsMine(DestinationAddr(rec.pending_target)) != ISMINE_NO);
                if (!is_outgoing && !is_incoming) continue;

                CTxDestination from_dest, to_dest;
                const std::string from_addr = ExtractDestination(rec.owner_script, from_dest) ? EncodeDestination(from_dest) : "";
                const std::string to_addr = ExtractDestination(rec.pending_target, to_dest) ? EncodeDestination(to_dest) : "";

                if (is_incoming) {
                    UniValue obj(UniValue::VOBJ);
                    obj.pushKV("handle", "@" + rec.handle);
                    obj.pushKV("direction", "incoming");
                    obj.pushKV("from_address", from_addr);
                    obj.pushKV("to_address", to_addr);
                    arr.push_back(std::move(obj));
                }
                if (is_outgoing) {
                    UniValue obj(UniValue::VOBJ);
                    obj.pushKV("handle", "@" + rec.handle);
                    obj.pushKV("direction", "outgoing");
                    obj.pushKV("from_address", from_addr);
                    obj.pushKV("to_address", to_addr);
                    arr.push_back(std::move(obj));
                }
            }
            return arr;
        },
    };
}

static RPCHelpMan listmyhandles()
{
    return RPCHelpMan{"listmyhandles",
        "\nList active @handles owned by this wallet.\n",
        {},
        RPCResult{
            RPCResult::Type::ARR, "", "",
            {
                {RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::STR, "handle", "Formatted @handle"},
                        {RPCResult::Type::STR, "address", "Owner address"},
                        {RPCResult::Type::STR_HEX, "txid", "Asset UTXO txid"},
                        {RPCResult::Type::NUM, "vout", "Asset UTXO vout"},
                        {RPCResult::Type::NUM, "registered_height", "Registration block height"},
                    }
                }
            }
        },
        RPCExamples{
            HelpExampleCli("listmyhandles", "")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            UniValue arr(UniValue::VARR);
            for (const auto& rec : assets::g_assetdb->ListHandles(10000, 0)) {
                if (pwallet->IsMine(DestinationAddr(rec.owner_script)) != ISMINE_NO) {
                    CTxDestination dest;
                    UniValue obj(UniValue::VOBJ);
                    obj.pushKV("handle", "@" + rec.handle);
                    obj.pushKV("address", ExtractDestination(rec.owner_script, dest) ? EncodeDestination(dest) : "");
                    obj.pushKV("txid", rec.outpoint.hash.GetHex());
                    obj.pushKV("vout", static_cast<int>(rec.outpoint.n));
                    obj.pushKV("registered_height", rec.registered_height);
                    arr.push_back(std::move(obj));
                }
            }
            return arr;
        },
    };
}

static RPCHelpMan createcollection()
{
    return RPCHelpMan{"createcollection",
        "\nCreate a new Pudimcoin NFT collection on-chain (burns 25 PUDIM).\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"name", RPCArg::Type::STR, RPCArg::Optional::NO, "Collection name (1-64 bytes)."},
            {"description", RPCArg::Type::STR, /* default */ "\"\"", "Collection description (0-160 bytes)."},
            {"max_supply", RPCArg::Type::NUM, /* default */ "0", "Maximum number of NFTs in the collection (0 = unlimited)."},
            {"address", RPCArg::Type::STR, RPCArg::Optional::OMITTED, "Optional creator authority address (defaults to a new wallet address)."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{
            HelpExampleCli("createcollection", "\"Pudim Club\" \"Colecao oficial\" 100")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);
            if (pwallet->IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS)) {
                throw JSONRPCError(RPC_WALLET_ERROR, "Error: Private keys are disabled for this wallet");
            }

            const std::string name = request.params[0].get_str();
            const std::string description = request.params[1].isNull() ? "" : request.params[1].get_str();
            const int64_t max_supply_in = request.params[2].isNull() ? 0 : request.params[2].get_int64();
            if (!assets::IsValidAssetName(name)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid collection name (1-64 chars)");
            }
            if (!assets::IsValidAssetText(description, assets::ASSET_DESC_MAX_LEN)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid collection description (max 160 chars)");
            }
            if (max_supply_in < 0 || max_supply_in > std::numeric_limits<uint32_t>::max()) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid max_supply");
            }

            CTxDestination dest;
            if (!request.params[3].isNull() && !request.params[3].get_str().empty()) {
                dest = DecodeDestination(request.params[3].get_str());
                if (!IsValidDestination(dest)) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid Pudimcoin address");
                }
            } else {
                bool found_handle_addr = false;
                for (const auto& hrec : assets::g_assetdb->ListHandles(10000, 0)) {
                    if (pwallet->IsMine(DestinationAddr(hrec.owner_script)) != ISMINE_NO &&
                        ExtractDestination(hrec.owner_script, dest) && IsValidDestination(dest)) {
                        found_handle_addr = true;
                        break;
                    }
                }
                if (!found_handle_addr) {
                    std::string err;
                    if (!pwallet->GetNewDestination(pwallet->m_default_address_type, "Collection: " + name, dest, err)) {
                        throw JSONRPCError(RPC_WALLET_KEYPOOL_RAN_OUT, err);
                    }
                }
            }

            const CScript op_return = assets::BuildCollectionCreateOpReturn(name, description, static_cast<uint32_t>(max_supply_in));
            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(op_return), assets::COLLECTION_BURN_FEE, false});
            recipients.push_back({DestinationAddr(dest), assets::ASSET_UTXO_VALUE, false});

            CCoinControl coin_control;
            SetAssetChangeDest(pwallet, coin_control, GetScriptForDestination(dest));
            CAmount nFeeRequired = 0;
            int nChangePosRet = 2;
            bilingual_str error;
            CTransactionRef tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, true)) {
                throw JSONRPCError(RPC_WALLET_INSUFFICIENT_FUNDS, error.original);
            }
            mapValue_t map_value;
            map_value["comment"] = "Create collection " + name;
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            UniValue res(UniValue::VOBJ);
            res.pushKV("collection_id", tx->GetHash().GetHex());
            res.pushKV("name", name);
            res.pushKV("description", description);
            res.pushKV("max_supply", max_supply_in);
            res.pushKV("address", EncodeDestination(dest));
            res.pushKV("txid", tx->GetHash().GetHex());
            res.pushKV("burn_fee", ValueFromAmount(assets::COLLECTION_BURN_FEE));
            return res;
        },
    };
}

static RPCHelpMan mintnft()
{
    return RPCHelpMan{"mintnft",
        "\nMint a new Pudimcoin NFT on-chain (burns 10 PUDIM).\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"name", RPCArg::Type::STR, RPCArg::Optional::NO, "NFT name (1-64 bytes)."},
            {"description", RPCArg::Type::STR, /* default */ "\"\"", "NFT description (0-160 bytes)."},
            {"uri", RPCArg::Type::STR, /* default */ "\"\"", "Image or metadata URI/path (0-180 bytes)."},
            {"content_hash", RPCArg::Type::STR_HEX, /* default */ "\"\"", "Optional SHA-256 hex hash of the image/metadata (64 hex chars)."},
            {"collection_id", RPCArg::Type::STR_HEX, /* default */ "\"\"", "Optional collection ID (must be owned by this wallet)."},
            {"address", RPCArg::Type::STR, RPCArg::Optional::OMITTED, "Optional recipient address or @handle (defaults to a wallet address)."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{
            HelpExampleCli("mintnft", "\"Pudim #1\" \"Primeiro NFT\" \"https://example.com/1.png\"")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);
            if (pwallet->IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS)) {
                throw JSONRPCError(RPC_WALLET_ERROR, "Error: Private keys are disabled for this wallet");
            }

            const std::string name = request.params[0].get_str();
            const std::string description = request.params[1].isNull() ? "" : request.params[1].get_str();
            const std::string uri = request.params[2].isNull() ? "" : request.params[2].get_str();
            if (!assets::IsValidAssetName(name)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid NFT name (1-64 chars)");
            }
            if (!assets::IsValidAssetText(description, assets::ASSET_DESC_MAX_LEN)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid NFT description (max 160 chars)");
            }
            if (uri.empty() || !assets::IsValidAssetText(uri, assets::ASSET_URI_MAX_LEN)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "NFT URI is required (1-180 chars)");
            }

            if (request.params[3].isNull() || request.params[3].get_str().empty()) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "NFT content_hash (SHA-256) is required");
            }
            const uint256 content_hash = ParseHashV(request.params[3], "content_hash");
            if (content_hash.IsNull()) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "NFT content_hash cannot be all zeros");
            }

            bool has_collection = false;
            uint256 collection_id;
            assets::CollectionRecord col;
            if (!request.params[4].isNull() && !request.params[4].get_str().empty()) {
                has_collection = true;
                collection_id = ParseHashV(request.params[4], "collection_id");
                if (!assets::g_assetdb->GetCollection(collection_id, col)) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Collection not found (wait for 1 confirmation if just created)");
                }
                if (col.max_supply > 0 && col.minted_count >= col.max_supply) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Collection max supply reached");
                }
                for (const auto& entry : pwallet->mapWallet) {
                    const CWalletTx& wtx = entry.second;
                    if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                    for (const CTxIn& txin : wtx.tx->vin) {
                        if (txin.prevout == col.outpoint) {
                            throw JSONRPCError(RPC_INVALID_PARAMETER, "Another mint in this collection is already pending confirmation");
                        }
                    }
                }
            }

            CTxDestination dest;
            if (!request.params[5].isNull() && !request.params[5].get_str().empty()) {
                const std::string dest_str = request.params[5].get_str();
                if (!dest_str.empty() && dest_str[0] == '@') {
                    assets::HandleRecord dest_rec;
                    if (!assets::g_assetdb->GetHandle(dest_str, dest_rec) || !ExtractDestination(dest_rec.owner_script, dest)) {
                        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Destination handle not found");
                    }
                } else {
                    dest = DecodeDestination(dest_str);
                }
                if (!IsValidDestination(dest)) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid destination address");
                }
            } else {
                bool found_handle_addr = false;
                for (const auto& hrec : assets::g_assetdb->ListHandles(10000, 0)) {
                    if (pwallet->IsMine(DestinationAddr(hrec.owner_script)) != ISMINE_NO &&
                        ExtractDestination(hrec.owner_script, dest) && IsValidDestination(dest)) {
                        found_handle_addr = true;
                        break;
                    }
                }
                if (!found_handle_addr) {
                    std::string err;
                    if (!pwallet->GetNewDestination(pwallet->m_default_address_type, "NFT: " + name, dest, err)) {
                        throw JSONRPCError(RPC_WALLET_KEYPOOL_RAN_OUT, err);
                    }
                }
            }

            const CScript op_return = assets::BuildNftMintOpReturn(has_collection, collection_id, name, description, uri, content_hash);
            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(op_return), assets::NFT_MINT_BURN_FEE, false});
            recipients.push_back({DestinationAddr(dest), assets::ASSET_UTXO_VALUE, false});

            CCoinControl coin_control;
            int nChangePosRet = 2;
            if (has_collection) {
                recipients.push_back({DestinationAddr(col.creator_script), assets::ASSET_UTXO_VALUE, false});
                coin_control.Select(col.outpoint);
                coin_control.fAllowOtherInputs = true;
                nChangePosRet = 3;
                SetAssetChangeDest(pwallet, coin_control, col.creator_script);
            } else {
                SetAssetChangeDest(pwallet, coin_control, GetScriptForDestination(dest));
            }

            CAmount nFeeRequired = 0;
            bilingual_str error;
            CTransactionRef tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, true)) {
                throw JSONRPCError(RPC_WALLET_INSUFFICIENT_FUNDS, error.original);
            }
            mapValue_t map_value;
            map_value["comment"] = "Mint NFT " + name;
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            UniValue res(UniValue::VOBJ);
            res.pushKV("nft_id", tx->GetHash().GetHex());
            res.pushKV("collection_id", has_collection ? collection_id.GetHex() : "");
            res.pushKV("name", name);
            res.pushKV("address", EncodeDestination(dest));
            res.pushKV("txid", tx->GetHash().GetHex());
            res.pushKV("burn_fee", ValueFromAmount(assets::NFT_MINT_BURN_FEE));
            return res;
        },
    };
}

static RPCHelpMan transfernft()
{
    return RPCHelpMan{"transfernft",
        "\nTransfer/gift an NFT you own to another Pudimcoin address or @handle.\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"nft_id", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The NFT ID to transfer."},
            {"address", RPCArg::Type::STR, RPCArg::Optional::NO, "Destination Pudimcoin address or @handle."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{
            HelpExampleCli("transfernft", "\"<nft_id>\" \"@handle\"")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);

            const uint256 nft_id = ParseHashV(request.params[0], "nft_id");
            assets::NftRecord rec;
            if (!assets::g_assetdb->GetNft(nft_id, rec)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "NFT not found or burned");
            }
            assets::ListingRecord active_listing;
            if (assets::g_assetdb->GetListing(nft_id, active_listing)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "NFT is currently listed for sale; cancel the listing first");
            }
            for (const auto& entry : pwallet->mapWallet) {
                const CWalletTx& wtx = entry.second;
                if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                for (const CTxIn& txin : wtx.tx->vin) {
                    if (txin.prevout == rec.outpoint) {
                        throw JSONRPCError(RPC_INVALID_PARAMETER, "Another operation for this NFT is already pending confirmation");
                    }
                }
            }

            const std::string dest_str = request.params[1].get_str();
            CTxDestination dest;
            if (!dest_str.empty() && dest_str[0] == '@') {
                assets::HandleRecord dest_rec;
                if (!assets::g_assetdb->GetHandle(dest_str, dest_rec) || !ExtractDestination(dest_rec.owner_script, dest)) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Destination handle not found");
                }
            } else {
                dest = DecodeDestination(dest_str);
            }
            if (!IsValidDestination(dest)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid destination address");
            }

            const CScript op_return = assets::BuildNftTransferOpReturn(nft_id);
            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(op_return), 0, false});
            recipients.push_back({DestinationAddr(dest), assets::ASSET_UTXO_VALUE, false});

            CCoinControl coin_control;
            coin_control.Select(rec.outpoint);
            coin_control.fAllowOtherInputs = true;
            SetAssetChangeDest(pwallet, coin_control, rec.owner_script);

            CAmount nFeeRequired = 0;
            int nChangePosRet = 2;
            bilingual_str error;
            CTransactionRef tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, true)) {
                throw JSONRPCError(RPC_WALLET_ERROR, error.original);
            }
            mapValue_t map_value;
            map_value["comment"] = "Transfer NFT " + rec.name;
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            UniValue res(UniValue::VOBJ);
            res.pushKV("nft_id", nft_id.GetHex());
            res.pushKV("name", rec.name);
            res.pushKV("address", EncodeDestination(dest));
            res.pushKV("txid", tx->GetHash().GetHex());
            return res;
        },
    };
}

static RPCHelpMan burnnft()
{
    return RPCHelpMan{"burnnft",
        "\nPermanently burn an NFT you own.\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"nft_id", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The NFT ID to burn."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{
            HelpExampleCli("burnnft", "\"<nft_id>\"")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);

            const uint256 nft_id = ParseHashV(request.params[0], "nft_id");
            assets::NftRecord rec;
            if (!assets::g_assetdb->GetNft(nft_id, rec)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "NFT not found or burned");
            }
            assets::ListingRecord active_listing;
            if (assets::g_assetdb->GetListing(nft_id, active_listing)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "NFT is currently listed for sale; cancel the listing first");
            }
            for (const auto& entry : pwallet->mapWallet) {
                const CWalletTx& wtx = entry.second;
                if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                for (const CTxIn& txin : wtx.tx->vin) {
                    if (txin.prevout == rec.outpoint) {
                        throw JSONRPCError(RPC_INVALID_PARAMETER, "Another operation for this NFT is already pending confirmation");
                    }
                }
            }

            const CScript op_return = assets::BuildNftBurnOpReturn(nft_id);
            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(op_return), 0, false});

            CCoinControl coin_control;
            coin_control.Select(rec.outpoint);
            coin_control.fAllowOtherInputs = true;
            SetAssetChangeDest(pwallet, coin_control, rec.owner_script);

            CAmount nFeeRequired = 0;
            int nChangePosRet = 1;
            bilingual_str error;
            CTransactionRef tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, true)) {
                throw JSONRPCError(RPC_WALLET_ERROR, error.original);
            }
            mapValue_t map_value;
            map_value["comment"] = "Burn NFT " + rec.name;
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            UniValue res(UniValue::VOBJ);
            res.pushKV("nft_id", nft_id.GetHex());
            res.pushKV("name", rec.name);
            res.pushKV("txid", tx->GetHash().GetHex());
            return res;
        },
    };
}

static RPCHelpMan updatenfturi()
{
    return RPCHelpMan{"updatenfturi",
        "\nUpdate the media URI of an NFT you own (content_hash remains immutable).\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"nft_id", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The NFT ID to update."},
            {"uri", RPCArg::Type::STR, RPCArg::Optional::NO, "New media URI (1-180 chars, must serve the exact same SHA-256 content)."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{
            HelpExampleCli("updatenfturi", "\"<nft_id>\" \"https://files.catbox.moe/example.png\"")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);

            const uint256 nft_id = ParseHashV(request.params[0], "nft_id");
            const std::string new_uri = request.params[1].get_str();
            if (new_uri.empty() || !assets::IsValidAssetText(new_uri, assets::ASSET_URI_MAX_LEN)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid or empty NFT URI (1-180 chars)");
            }

            assets::NftRecord rec;
            if (!assets::g_assetdb->GetNft(nft_id, rec)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "NFT not found or burned");
            }
            assets::ListingRecord active_listing;
            if (assets::g_assetdb->GetListing(nft_id, active_listing)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "NFT is currently listed for sale; cancel the listing first");
            }
            for (const auto& entry : pwallet->mapWallet) {
                const CWalletTx& wtx = entry.second;
                if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                for (const CTxIn& txin : wtx.tx->vin) {
                    if (txin.prevout == rec.outpoint) {
                        throw JSONRPCError(RPC_INVALID_PARAMETER, "Another operation for this NFT is already pending confirmation");
                    }
                }
            }

            const CScript op_return = assets::BuildNftUpdateUriOpReturn(nft_id, new_uri);
            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(op_return), 0, false});
            recipients.push_back({DestinationAddr(rec.owner_script), assets::ASSET_UTXO_VALUE, false});

            CCoinControl coin_control;
            coin_control.Select(rec.outpoint);
            coin_control.fAllowOtherInputs = true;
            SetAssetChangeDest(pwallet, coin_control, rec.owner_script);

            CAmount nFeeRequired = 0;
            int nChangePosRet = 2;
            bilingual_str error;
            CTransactionRef tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, true)) {
                throw JSONRPCError(RPC_WALLET_ERROR, error.original);
            }
            mapValue_t map_value;
            map_value["comment"] = "Update URI NFT " + rec.name;
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            UniValue res(UniValue::VOBJ);
            res.pushKV("nft_id", nft_id.GetHex());
            res.pushKV("name", rec.name);
            res.pushKV("uri", new_uri);
            res.pushKV("txid", tx->GetHash().GetHex());
            return res;
        },
    };
}

static RPCHelpMan listmycollections()
{
    return RPCHelpMan{"listmycollections",
        "\nList NFT collections owned by this wallet (including unconfirmed creations).\n",
        {},
        RPCResult{RPCResult::Type::ARR, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("listmycollections", "")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            UniValue arr(UniValue::VARR);
            for (const auto& rec : assets::g_assetdb->ListCollections(10000, 0)) {
                if (pwallet->IsMine(DestinationAddr(rec.creator_script)) != ISMINE_NO) {
                    CTxDestination dest;
                    UniValue obj(UniValue::VOBJ);
                    obj.pushKV("collection_id", rec.collection_id.GetHex());
                    obj.pushKV("name", rec.name);
                    obj.pushKV("description", rec.description);
                    obj.pushKV("creator_address", ExtractDestination(rec.creator_script, dest) ? EncodeDestination(dest) : "");
                    obj.pushKV("max_supply", static_cast<int64_t>(rec.max_supply));
                    obj.pushKV("minted_count", static_cast<int64_t>(rec.minted_count));
                    obj.pushKV("created_height", rec.created_height);
                    obj.pushKV("pending", false);
                    arr.push_back(std::move(obj));
                }
            }
            for (const auto& entry : pwallet->mapWallet) {
                const CWalletTx& wtx = entry.second;
                if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                int op_idx = -1;
                assets::AssetPayload p;
                std::string perr;
                if (assets::FindAssetOpReturn(*wtx.tx, op_idx, p, perr) == assets::ParseStatus::OK &&
                    p.opcode == assets::AssetOpCode::COLLECTION_CREATE && wtx.tx->vout.size() >= 2 &&
                    pwallet->IsMine(DestinationAddr(wtx.tx->vout[1].scriptPubKey)) != ISMINE_NO) {
                    CTxDestination dest;
                    UniValue obj(UniValue::VOBJ);
                    obj.pushKV("collection_id", wtx.tx->GetHash().GetHex());
                    obj.pushKV("name", p.name);
                    obj.pushKV("description", p.description);
                    obj.pushKV("creator_address", ExtractDestination(wtx.tx->vout[1].scriptPubKey, dest) ? EncodeDestination(dest) : "");
                    obj.pushKV("max_supply", static_cast<int64_t>(p.max_supply));
                    obj.pushKV("minted_count", 0);
                    obj.pushKV("created_height", 0);
                    obj.pushKV("pending", true);
                    arr.push_back(std::move(obj));
                }
            }
            return arr;
        },
    };
}

static RPCHelpMan listmynfts()
{
    return RPCHelpMan{"listmynfts",
        "\nList NFTs owned by this wallet (including unconfirmed mints and pending actions).\n",
        {},
        RPCResult{RPCResult::Type::ARR, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("listmynfts", "")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            std::map<COutPoint, std::string> pending_actions;
            for (const auto& entry : pwallet->mapWallet) {
                const CWalletTx& wtx = entry.second;
                if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                int op_idx = -1;
                assets::AssetPayload p;
                std::string perr;
                if (assets::FindAssetOpReturn(*wtx.tx, op_idx, p, perr) == assets::ParseStatus::OK) {
                    if (p.opcode == assets::AssetOpCode::NFT_TRANSFER ||
                        p.opcode == assets::AssetOpCode::NFT_BURN ||
                        p.opcode == assets::AssetOpCode::NFT_UPDATE_URI ||
                        p.opcode == assets::AssetOpCode::MARKET_LIST ||
                        p.opcode == assets::AssetOpCode::MARKET_CANCEL) {
                        const std::string act = (p.opcode == assets::AssetOpCode::NFT_BURN) ? "burn"
                                              : (p.opcode == assets::AssetOpCode::NFT_UPDATE_URI) ? "update_uri"
                                              : (p.opcode == assets::AssetOpCode::MARKET_LIST) ? "list"
                                              : (p.opcode == assets::AssetOpCode::MARKET_CANCEL) ? "cancel_list"
                                              : "transfer";
                        for (const CTxIn& txin : wtx.tx->vin) {
                            pending_actions[txin.prevout] = act;
                        }
                    }
                }
            }

            UniValue arr(UniValue::VARR);
            for (const auto& rec : assets::g_assetdb->ListNfts(10000, 0)) {
                if (pwallet->IsMine(DestinationAddr(rec.owner_script)) != ISMINE_NO) {
                    CTxDestination dest, creator_dest;
                    std::string col_name;
                    if (!rec.collection_id.IsNull()) {
                        assets::CollectionRecord col;
                        if (assets::g_assetdb->GetCollection(rec.collection_id, col)) {
                            col_name = col.name;
                        }
                    }
                    std::string creator_handle, owner_handle;
                    assets::g_assetdb->OwnerHasHandle(rec.creator_script, creator_handle);
                    assets::g_assetdb->OwnerHasHandle(rec.owner_script, owner_handle);
                    auto it_act = pending_actions.find(rec.outpoint);
                    UniValue obj(UniValue::VOBJ);
                    obj.pushKV("nft_id", rec.nft_id.GetHex());
                    obj.pushKV("collection_id", rec.collection_id.IsNull() ? "" : rec.collection_id.GetHex());
                    obj.pushKV("collection_name", col_name);
                    obj.pushKV("name", rec.name);
                    obj.pushKV("description", rec.description);
                    obj.pushKV("uri", rec.uri);
                    obj.pushKV("content_hash", rec.content_hash.IsNull() ? "" : rec.content_hash.GetHex());
                    obj.pushKV("owner_address", ExtractDestination(rec.owner_script, dest) ? EncodeDestination(dest) : "");
                    obj.pushKV("owner_handle", owner_handle.empty() ? "" : "@" + owner_handle);
                    obj.pushKV("creator_address", ExtractDestination(rec.creator_script, creator_dest) ? EncodeDestination(creator_dest) : "");
                    obj.pushKV("creator_handle", creator_handle.empty() ? "" : "@" + creator_handle);
                    assets::ListingRecord listing;
                    const bool is_listed = assets::g_assetdb->GetListing(rec.nft_id, listing);
                    obj.pushKV("listed", is_listed);
                    obj.pushKV("listing_price", is_listed ? ValueFromAmount(listing.price) : ValueFromAmount(0));
                    obj.pushKV("minted_height", rec.minted_height);
                    obj.pushKV("updated_height", rec.updated_height);
                    obj.pushKV("pending", false);
                    obj.pushKV("pending_action", it_act != pending_actions.end() ? it_act->second : "");
                    arr.push_back(std::move(obj));
                }
            }
            for (const auto& entry : pwallet->mapWallet) {
                const CWalletTx& wtx = entry.second;
                if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                int op_idx = -1;
                assets::AssetPayload p;
                std::string perr;
                if (assets::FindAssetOpReturn(*wtx.tx, op_idx, p, perr) == assets::ParseStatus::OK &&
                    p.opcode == assets::AssetOpCode::NFT_MINT && wtx.tx->vout.size() >= 2 &&
                    pwallet->IsMine(DestinationAddr(wtx.tx->vout[1].scriptPubKey)) != ISMINE_NO) {
                    CTxDestination dest, creator_dest;
                    std::string col_name;
                    CScript creator_script = wtx.tx->vout[1].scriptPubKey;
                    if (p.has_collection) {
                        assets::CollectionRecord col;
                        if (assets::g_assetdb->GetCollection(p.collection_id, col)) {
                            col_name = col.name;
                            creator_script = col.creator_script;
                        }
                    }
                    std::string creator_handle, owner_handle;
                    assets::g_assetdb->OwnerHasHandle(creator_script, creator_handle);
                    assets::g_assetdb->OwnerHasHandle(wtx.tx->vout[1].scriptPubKey, owner_handle);
                    UniValue obj(UniValue::VOBJ);
                    obj.pushKV("nft_id", wtx.tx->GetHash().GetHex());
                    obj.pushKV("collection_id", p.has_collection ? p.collection_id.GetHex() : "");
                    obj.pushKV("collection_name", col_name);
                    obj.pushKV("name", p.name);
                    obj.pushKV("description", p.description);
                    obj.pushKV("uri", p.uri);
                    obj.pushKV("content_hash", p.content_hash.IsNull() ? "" : p.content_hash.GetHex());
                    obj.pushKV("owner_address", ExtractDestination(wtx.tx->vout[1].scriptPubKey, dest) ? EncodeDestination(dest) : "");
                    obj.pushKV("owner_handle", owner_handle.empty() ? "" : "@" + owner_handle);
                    obj.pushKV("creator_address", ExtractDestination(creator_script, creator_dest) ? EncodeDestination(creator_dest) : "");
                    obj.pushKV("creator_handle", creator_handle.empty() ? "" : "@" + creator_handle);
                    obj.pushKV("listed", false);
                    obj.pushKV("listing_price", ValueFromAmount(0));
                    obj.pushKV("minted_height", 0);
                    obj.pushKV("updated_height", 0);
                    obj.pushKV("pending", true);
                    obj.pushKV("pending_action", "mint");
                    arr.push_back(std::move(obj));
                }
            }
            return arr;
        },
    };
}

static RPCHelpMan listnftforsale()
{
    return RPCHelpMan{"listnftforsale",
        "\nList an NFT you own for sale on the native Pudimcoin marketplace.\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"nft_id", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The NFT ID to list for sale."},
            {"price", RPCArg::Type::AMOUNT, RPCArg::Optional::NO, "Sale price in PUDIM."},
            {"allowed_buyers", RPCArg::Type::ARR, /* default */ "[]", "Optional list of up to 5 allowed buyer addresses or @handles (empty = anyone can buy).",
                {{"buyer", RPCArg::Type::STR, RPCArg::Optional::OMITTED, "Address or @handle"}}},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("listnftforsale", "\"<nft_id>\" 25")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);

            const uint256 nft_id = ParseHashV(request.params[0], "nft_id");
            const CAmount price = AmountFromValue(request.params[1]);
            if (price < assets::ASSET_UTXO_VALUE) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Price must be at least 0.0001 PUDIM");
            }

            std::vector<CScript> allowed_buyers;
            std::set<CScript> seen_buyers;
            if (!request.params[2].isNull()) {
                const UniValue& arr = request.params[2].get_array();
                if (arr.size() > assets::MARKET_MAX_ALLOWED_BUYERS) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Maximum 5 allowed buyers");
                }
                for (size_t i = 0; i < arr.size(); ++i) {
                    const std::string s = arr[i].get_str();
                    if (s.empty()) {
                        throw JSONRPCError(RPC_INVALID_PARAMETER, "Allowed buyer entry cannot be empty");
                    }
                    CTxDestination d;
                    if (s[0] == '@') {
                        assets::HandleRecord hrec;
                        if (!assets::g_assetdb->GetHandle(s, hrec) || !ExtractDestination(hrec.owner_script, d)) {
                            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Allowed buyer handle not found: " + s);
                        }
                    } else {
                        d = DecodeDestination(s);
                    }
                    if (!IsValidDestination(d)) {
                        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid allowed buyer address: " + s);
                    }
                    const CScript buyer_script = GetScriptForDestination(d);
                    if (!seen_buyers.insert(buyer_script).second) {
                        throw JSONRPCError(RPC_INVALID_PARAMETER, "Duplicate allowed buyer: " + s);
                    }
                    allowed_buyers.push_back(buyer_script);
                }
            }

            assets::NftRecord rec;
            if (!assets::g_assetdb->GetNft(nft_id, rec)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "NFT not found or burned");
            }
            assets::ListingRecord existing;
            if (assets::g_assetdb->GetListing(nft_id, existing)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "NFT is already listed for sale");
            }
            for (const auto& entry : pwallet->mapWallet) {
                const CWalletTx& wtx = entry.second;
                if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                for (const CTxIn& txin : wtx.tx->vin) {
                    if (txin.prevout == rec.outpoint) {
                        throw JSONRPCError(RPC_INVALID_PARAMETER, "Another operation for this NFT is already pending confirmation");
                    }
                }
            }

            const CScript op_return = assets::BuildMarketListOpReturn(nft_id, price, allowed_buyers);
            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(op_return), 0, false});
            recipients.push_back({DestinationAddr(rec.owner_script), assets::ASSET_UTXO_VALUE, false});
            recipients.push_back({DestinationAddr(assets::GetMarketBuyTicketScriptPubKey()), assets::ASSET_UTXO_VALUE, false});

            CCoinControl coin_control;
            coin_control.Select(rec.outpoint);
            coin_control.fAllowOtherInputs = true;
            SetAssetChangeDest(pwallet, coin_control, rec.owner_script);

            CAmount nFeeRequired = 0;
            int nChangePosRet = 3;
            bilingual_str error;
            CTransactionRef tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, true)) {
                throw JSONRPCError(RPC_WALLET_ERROR, error.original);
            }
            mapValue_t map_value;
            map_value["comment"] = "List NFT " + rec.name;
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            UniValue res(UniValue::VOBJ);
            res.pushKV("nft_id", nft_id.GetHex());
            res.pushKV("name", rec.name);
            res.pushKV("price", ValueFromAmount(price));
            res.pushKV("restricted", !allowed_buyers.empty());
            res.pushKV("txid", tx->GetHash().GetHex());
            return res;
        },
    };
}

static RPCHelpMan cancellisting()
{
    return RPCHelpMan{"cancellisting",
        "\nCancel an active NFT marketplace listing you created.\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"nft_id", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The listed NFT ID to cancel."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("cancellisting", "\"<nft_id>\"")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);

            const uint256 nft_id = ParseHashV(request.params[0], "nft_id");
            assets::ListingRecord listing;
            if (!assets::g_assetdb->GetListing(nft_id, listing)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "NFT is not listed for sale");
            }
            for (const auto& entry : pwallet->mapWallet) {
                const CWalletTx& wtx = entry.second;
                if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                for (const CTxIn& txin : wtx.tx->vin) {
                    if (txin.prevout == listing.seller_outpoint) {
                        throw JSONRPCError(RPC_INVALID_PARAMETER, "Cancel already pending confirmation");
                    }
                }
            }

            const CScript op_return = assets::BuildMarketCancelOpReturn(nft_id);
            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(op_return), 0, false});
            recipients.push_back({DestinationAddr(listing.seller_script), assets::ASSET_UTXO_VALUE, false});

            CCoinControl coin_control;
            coin_control.Select(listing.seller_outpoint);
            coin_control.fAllowOtherInputs = true;
            SetAssetChangeDest(pwallet, coin_control, listing.seller_script);

            CAmount nFeeRequired = 0;
            int nChangePosRet = 2;
            bilingual_str error;
            CTransactionRef tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, true)) {
                throw JSONRPCError(RPC_WALLET_ERROR, error.original);
            }
            mapValue_t map_value;
            map_value["comment"] = "Cancel NFT listing";
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            UniValue res(UniValue::VOBJ);
            res.pushKV("nft_id", nft_id.GetHex());
            res.pushKV("txid", tx->GetHash().GetHex());
            return res;
        },
    };
}

static RPCHelpMan buynft()
{
    return RPCHelpMan{"buynft",
        "\nAtomically buy an NFT listed on the Pudimcoin marketplace in a single transaction.\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"nft_id", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The listed NFT ID to buy."},
            {"address", RPCArg::Type::STR, RPCArg::Optional::OMITTED, "Optional receiving address in this wallet."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("buynft", "\"<nft_id>\"")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);

            const uint256 nft_id = ParseHashV(request.params[0], "nft_id");
            assets::ListingRecord listing;
            if (!assets::g_assetdb->GetListing(nft_id, listing)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "NFT is not listed for sale");
            }
            if (pwallet->IsMine(DestinationAddr(listing.seller_script)) != ISMINE_NO) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "You already own this listing; use cancellisting instead");
            }
            for (const auto& entry : pwallet->mapWallet) {
                const CWalletTx& wtx = entry.second;
                if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                for (const CTxIn& txin : wtx.tx->vin) {
                    if (txin.prevout == listing.buy_ticket_outpoint) {
                        throw JSONRPCError(RPC_INVALID_PARAMETER, "A purchase for this NFT is already pending confirmation");
                    }
                }
            }

            CTxDestination dest;
            CScript buyer_script;
            if (!request.params[1].isNull() && !request.params[1].get_str().empty()) {
                dest = DecodeDestination(request.params[1].get_str());
                if (!IsValidDestination(dest)) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid Pudimcoin address");
                }
                buyer_script = GetScriptForDestination(dest);
            } else if (!listing.allowed_buyers.empty()) {
                bool found = false;
                for (const CScript& s : listing.allowed_buyers) {
                    if (pwallet->IsMine(DestinationAddr(s)) != ISMINE_NO && ExtractDestination(s, dest)) {
                        buyer_script = s;
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "This private sale is restricted to specific buyers; none of your addresses are allowed");
                }
            } else {
                bool found_handle_addr = false;
                for (const auto& hrec : assets::g_assetdb->ListHandles(10000, 0)) {
                    if (pwallet->IsMine(DestinationAddr(hrec.owner_script)) != ISMINE_NO &&
                        ExtractDestination(hrec.owner_script, dest) && IsValidDestination(dest)) {
                        buyer_script = hrec.owner_script;
                        found_handle_addr = true;
                        break;
                    }
                }
                if (!found_handle_addr) {
                    std::string err;
                    if (!pwallet->GetNewDestination(pwallet->m_default_address_type, "Bought NFT", dest, err)) {
                        throw JSONRPCError(RPC_WALLET_KEYPOOL_RAN_OUT, err);
                    }
                    buyer_script = GetScriptForDestination(dest);
                }
            }

            if (!listing.allowed_buyers.empty()) {
                bool allowed = false;
                for (const CScript& s : listing.allowed_buyers) {
                    if (s == buyer_script) {
                        allowed = true;
                        break;
                    }
                }
                if (!allowed) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Selected receiving address is not in the allowed buyers list");
                }
            }

            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(assets::BuildMarketBuyOpReturn(nft_id)), 0, false});
            recipients.push_back({DestinationAddr(buyer_script), assets::ASSET_UTXO_VALUE, false});
            recipients.push_back({DestinationAddr(listing.seller_script), listing.price, false});

            CCoinControl coin_control;
            SetAssetChangeDest(pwallet, coin_control, buyer_script);
            CAmount nFeeRequired = 0;
            int nChangePosRet = 3;
            bilingual_str error;
            CTransactionRef funded_tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, funded_tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, false)) {
                throw JSONRPCError(RPC_WALLET_INSUFFICIENT_FUNDS, error.original);
            }

            CMutableTransaction rawTx(*funded_tx);
            for (CTxIn& txin : rawTx.vin) {
                txin.scriptSig.clear();
                txin.scriptWitness.SetNull();
            }
            rawTx.vin.insert(rawTx.vin.begin(), CTxIn(listing.buy_ticket_outpoint));

            std::map<COutPoint, Coin> coins;
            coins[listing.buy_ticket_outpoint] = Coin(
                CTxOut(assets::ASSET_UTXO_VALUE, assets::GetMarketBuyTicketScriptPubKey()),
                listing.listed_height, false, false);
            for (const CTxIn& input : rawTx.vin) {
                if (input.prevout == listing.buy_ticket_outpoint) continue;
                auto mi = pwallet->mapWallet.find(input.prevout.hash);
                if (mi != pwallet->mapWallet.end() && input.prevout.n < mi->second.tx->vout.size()) {
                    const CWalletTx& wtx = mi->second;
                    coins[input.prevout] = Coin(wtx.tx->vout[input.prevout.n], wtx.m_confirm.block_height, wtx.IsCoinBase(), wtx.IsHogEx());
                }
            }
            std::map<int, std::string> input_errors;
            pwallet->SignTransaction(rawTx, coins, SIGHASH_ALL, input_errors);
            for (const auto& ie : input_errors) {
                if (ie.first != 0) {
                    throw JSONRPCError(RPC_WALLET_ERROR, "Failed to sign buyer input: " + ie.second);
                }
            }
            rawTx.vin[0].scriptSig = assets::GetMarketBuyTicketScriptSig();

            CTransactionRef tx = MakeTransactionRef(std::move(rawTx));
            std::string asset_err;
            if (!assets::g_assetdb->CheckTransaction(*tx, asset_err)) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, asset_err);
            }
            mapValue_t map_value;
            map_value["comment"] = "Buy NFT";
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            UniValue res(UniValue::VOBJ);
            res.pushKV("nft_id", nft_id.GetHex());
            res.pushKV("price", ValueFromAmount(listing.price));
            res.pushKV("address", EncodeDestination(dest));
            res.pushKV("txid", tx->GetHash().GetHex());
            return res;
        },
    };
}

static RPCHelpMan createtradeoffer()
{
    return RPCHelpMan{"createtradeoffer",
        "\nCreate an atomic multi-NFT trade offer (Steam-style PSBT) signed by your side.\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"my_nfts", RPCArg::Type::ARR, RPCArg::Optional::NO, "Array of NFT IDs you are offering.",
                {{"nft_id", RPCArg::Type::STR_HEX, RPCArg::Optional::OMITTED, "NFT ID"}}},
            {"their_nfts", RPCArg::Type::ARR, RPCArg::Optional::NO, "Array of NFT IDs you want from the counterparty.",
                {{"nft_id", RPCArg::Type::STR_HEX, RPCArg::Optional::OMITTED, "NFT ID"}}},
            {"counterparty", RPCArg::Type::STR, RPCArg::Optional::NO, "Counterparty @handle or Pudimcoin address."},
            {"my_pudim", RPCArg::Type::AMOUNT, /* default */ "0", "Optional extra PUDIM amount you pay to the counterparty."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("createtradeoffer", "'[\"<my_nft>\"]' '[\"<their_nft>\"]' \"@bob\" 10")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);

            const UniValue& my_arr = request.params[0].get_array();
            const UniValue& their_arr = request.params[1].get_array();
            const size_t total_nfts = my_arr.size() + their_arr.size();
            if (total_nfts == 0 || total_nfts > assets::TRADE_MAX_NFTS) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Trade must involve between 1 and 10 NFTs");
            }

            const std::string cp_str = request.params[2].get_str();
            CTxDestination cp_dest;
            if (!cp_str.empty() && cp_str[0] == '@') {
                assets::HandleRecord hrec;
                if (!assets::g_assetdb->GetHandle(cp_str, hrec) || !ExtractDestination(hrec.owner_script, cp_dest)) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Counterparty handle not found");
                }
            } else {
                cp_dest = DecodeDestination(cp_str);
            }
            if (!IsValidDestination(cp_dest)) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid counterparty address");
            }
            const CScript cp_script = GetScriptForDestination(cp_dest);

            CAmount my_pudim = 0;
            if (!request.params[3].isNull()) {
                my_pudim = AmountFromValue(request.params[3]);
                if (my_pudim < 0) throw JSONRPCError(RPC_INVALID_PARAMETER, "Negative my_pudim");
            }

            CTxDestination my_dest;
            CScript my_script;
            bool found_my_addr = false;
            for (const auto& hrec : assets::g_assetdb->ListHandles(10000, 0)) {
                if (pwallet->IsMine(DestinationAddr(hrec.owner_script)) != ISMINE_NO &&
                    ExtractDestination(hrec.owner_script, my_dest)) {
                    my_script = hrec.owner_script;
                    found_my_addr = true;
                    break;
                }
            }
            if (!found_my_addr) {
                std::string err;
                if (!pwallet->GetNewDestination(pwallet->m_default_address_type, "Trade", my_dest, err)) {
                    throw JSONRPCError(RPC_WALLET_KEYPOOL_RAN_OUT, err);
                }
                my_script = GetScriptForDestination(my_dest);
            }

            std::vector<uint256> all_ids;
            std::vector<assets::NftRecord> my_recs, their_recs;
            std::set<uint256> seen_ids;

            for (size_t i = 0; i < my_arr.size(); ++i) {
                uint256 id = ParseHashV(my_arr[i], "my_nft_id");
                if (!seen_ids.insert(id).second) throw JSONRPCError(RPC_INVALID_PARAMETER, "Duplicate NFT ID in trade");
                assets::NftRecord rec;
                assets::ListingRecord lst;
                if (!assets::g_assetdb->GetNft(id, rec) || assets::g_assetdb->GetListing(id, lst)) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "One of your NFTs is unavailable or currently listed");
                }
                if (pwallet->IsMine(DestinationAddr(rec.owner_script)) == ISMINE_NO) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "You do not own NFT " + id.GetHex());
                }
                for (const auto& entry : pwallet->mapWallet) {
                    const CWalletTx& wtx = entry.second;
                    if (wtx.isAbandoned() || !wtx.InMempool() || wtx.GetDepthInMainChain() != 0 || !wtx.tx) continue;
                    for (const CTxIn& txin : wtx.tx->vin) {
                        if (txin.prevout == rec.outpoint) {
                            throw JSONRPCError(RPC_INVALID_PARAMETER, "One of your NFTs already has a pending transaction");
                        }
                    }
                }
                my_recs.push_back(rec);
                all_ids.push_back(id);
            }
            for (size_t i = 0; i < their_arr.size(); ++i) {
                uint256 id = ParseHashV(their_arr[i], "their_nft_id");
                if (!seen_ids.insert(id).second) throw JSONRPCError(RPC_INVALID_PARAMETER, "Duplicate NFT ID in trade");
                assets::NftRecord rec;
                assets::ListingRecord lst;
                if (!assets::g_assetdb->GetNft(id, rec) || assets::g_assetdb->GetListing(id, lst)) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "One of counterparty NFTs is unavailable or currently listed");
                }
                their_recs.push_back(rec);
                all_ids.push_back(id);
            }

            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(assets::BuildAssetTradeOpReturn(all_ids)), 0, false});
            for (size_t i = 0; i < my_recs.size(); ++i) {
                recipients.push_back({DestinationAddr(cp_script), assets::ASSET_UTXO_VALUE, false});
            }
            for (size_t i = 0; i < their_recs.size(); ++i) {
                recipients.push_back({DestinationAddr(my_script), assets::ASSET_UTXO_VALUE, false});
            }
            if (my_pudim > 0) {
                recipients.push_back({DestinationAddr(cp_script), my_pudim, false});
            }

            CCoinControl coin_control;
            for (const auto& r : my_recs) {
                coin_control.Select(r.outpoint);
            }
            coin_control.fAllowOtherInputs = true;
            SetAssetChangeDest(pwallet, coin_control, my_script);

            CAmount nFeeRequired = 0;
            int nChangePosRet = static_cast<int>(recipients.size());
            bilingual_str error;
            CTransactionRef funded_tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, funded_tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, false)) {
                throw JSONRPCError(RPC_WALLET_INSUFFICIENT_FUNDS, error.original);
            }

            CMutableTransaction rawTx(*funded_tx);
            for (CTxIn& txin : rawTx.vin) {
                txin.scriptSig.clear();
                txin.scriptWitness.SetNull();
            }
            for (const auto& r : their_recs) {
                rawTx.vin.emplace_back(r.outpoint);
            }

            PartiallySignedTransaction psbtx(rawTx);
            for (size_t i = 0; i < rawTx.vin.size(); ++i) {
                for (const auto& r : their_recs) {
                    if (rawTx.vin[i].prevout == r.outpoint) {
                        psbtx.inputs[i].witness_utxo = CTxOut(assets::ASSET_UTXO_VALUE, r.owner_script);
                    }
                }
            }

            bool complete = false;
            const TransactionError err = pwallet->FillPSBT(psbtx, complete, SIGHASH_ALL, true, false);
            if (err != TransactionError::OK) {
                throw JSONRPCTransactionError(err);
            }

            CDataStream ssTx(SER_NETWORK, PROTOCOL_VERSION);
            ssTx << psbtx;
            UniValue res(UniValue::VOBJ);
            res.pushKV("offer_code", EncodeBase64(ssTx.str()));
            res.pushKV("complete", complete);
            res.pushKV("my_nfts", static_cast<int>(my_recs.size()));
            res.pushKV("their_nfts", static_cast<int>(their_recs.size()));
            res.pushKV("my_pudim", ValueFromAmount(my_pudim));
            return res;
        },
    };
}

static RPCHelpMan inspecttradeoffer()
{
    return RPCHelpMan{"inspecttradeoffer",
        "\nInspect a Steam-style atomic NFT trade offer code before accepting.\n",
        {
            {"offer_code", RPCArg::Type::STR, RPCArg::Optional::NO, "Base64 trade offer PSBT code."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("inspecttradeoffer", "\"<offer_code>\"")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            const CWallet* const pwallet = wallet.get();

            PartiallySignedTransaction psbtx;
            std::string decode_err;
            if (!DecodeBase64PSBT(psbtx, request.params[0].get_str(), decode_err) || !psbtx.tx) {
                throw JSONRPCError(RPC_DESERIALIZATION_ERROR, "Invalid trade offer code: " + decode_err);
            }

            const CTransaction tx(*psbtx.tx);
            int op_idx = -1;
            assets::AssetPayload payload;
            std::string parse_err;
            if (assets::FindAssetOpReturn(tx, op_idx, payload, parse_err) != assets::ParseStatus::OK ||
                op_idx != 0 || payload.opcode != assets::AssetOpCode::ASSET_TRADE) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "PSBT is not a valid Pudimcoin NFT trade offer");
            }
            if (tx.vout.size() < 1 + payload.trade_nft_ids.size()) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Malformed trade outputs");
            }

            LOCK(pwallet->cs_wallet);
            std::set<COutPoint> trade_nft_outpoints;
            UniValue give_nfts(UniValue::VARR);
            UniValue recv_nfts(UniValue::VARR);
            bool all_valid = true;

            for (size_t i = 0; i < payload.trade_nft_ids.size(); ++i) {
                const uint256& id = payload.trade_nft_ids[i];
                assets::NftRecord rec;
                assets::ListingRecord lst;
                if (!assets::g_assetdb->GetNft(id, rec) || assets::g_assetdb->GetListing(id, lst)) {
                    all_valid = false;
                    continue;
                }
                trade_nft_outpoints.insert(rec.outpoint);
                bool input_present = false;
                for (const CTxIn& txin : tx.vin) {
                    if (txin.prevout == rec.outpoint) {
                        input_present = true;
                        break;
                    }
                }
                if (!input_present || tx.vout[1 + i].nValue != assets::ASSET_UTXO_VALUE) all_valid = false;

                const bool is_mine_now = (pwallet->IsMine(DestinationAddr(rec.owner_script)) == ISMINE_SPENDABLE);
                const bool goes_to_me = (pwallet->IsMine(DestinationAddr(tx.vout[1 + i].scriptPubKey)) == ISMINE_SPENDABLE);

                UniValue item(UniValue::VOBJ);
                item.pushKV("nft_id", id.GetHex());
                item.pushKV("name", rec.name);
                if (is_mine_now && !goes_to_me) {
                    give_nfts.push_back(std::move(item));
                } else if (!is_mine_now && goes_to_me) {
                    recv_nfts.push_back(std::move(item));
                }
            }

            // Bloqueia qualquer proposta que tente gastar UTXOs nao-NFT da carteira (via mapWallet ou PSBT witness/non_witness_utxo).
            for (size_t i = 0; i < tx.vin.size(); ++i) {
                const CTxIn& txin = tx.vin[i];
                if (trade_nft_outpoints.count(txin.prevout) > 0) continue;
                auto mi = pwallet->mapWallet.find(txin.prevout.hash);
                if (mi != pwallet->mapWallet.end() && txin.prevout.n < mi->second.tx->vout.size() &&
                    pwallet->IsMine(DestinationAddr(mi->second.tx->vout[txin.prevout.n].scriptPubKey)) != ISMINE_NO) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Security error: trade offer attempts to spend non-NFT PUDIM funds from your wallet");
                }
                if (i < psbtx.inputs.size()) {
                    const PSBTInput& pin = psbtx.inputs[i];
                    if (!pin.witness_utxo.IsNull() &&
                        pwallet->IsMine(DestinationAddr(pin.witness_utxo.scriptPubKey)) != ISMINE_NO) {
                        throw JSONRPCError(RPC_INVALID_PARAMETER, "Security error: trade offer attempts to spend non-NFT funds via PSBT witness_utxo");
                    }
                    if (pin.non_witness_utxo && txin.prevout.n < pin.non_witness_utxo->vout.size() &&
                        pwallet->IsMine(DestinationAddr(pin.non_witness_utxo->vout[txin.prevout.n].scriptPubKey)) != ISMINE_NO) {
                        throw JSONRPCError(RPC_INVALID_PARAMETER, "Security error: trade offer attempts to spend non-NFT funds via PSBT non_witness_utxo");
                    }
                }
            }

            CAmount recv_pudim = 0;
            for (size_t i = 1 + payload.trade_nft_ids.size(); i < tx.vout.size(); ++i) {
                if (pwallet->IsMine(DestinationAddr(tx.vout[i].scriptPubKey)) == ISMINE_SPENDABLE) {
                    recv_pudim += tx.vout[i].nValue;
                }
            }

            UniValue res(UniValue::VOBJ);
            res.pushKV("you_give_nfts", std::move(give_nfts));
            res.pushKV("you_receive_nfts", std::move(recv_nfts));
            res.pushKV("you_receive_pudim", ValueFromAmount(recv_pudim));
            res.pushKV("valid", all_valid);
            return res;
        },
    };
}

static RPCHelpMan accepttradeoffer()
{
    return RPCHelpMan{"accepttradeoffer",
        "\nSign and broadcast an atomic Steam-style NFT trade offer.\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"offer_code", RPCArg::Type::STR, RPCArg::Optional::NO, "Base64 trade offer PSBT code."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("accepttradeoffer", "\"<offer_code>\"")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);

            PartiallySignedTransaction psbtx;
            std::string decode_err;
            if (!DecodeBase64PSBT(psbtx, request.params[0].get_str(), decode_err) || !psbtx.tx) {
                throw JSONRPCError(RPC_DESERIALIZATION_ERROR, "Invalid trade offer code: " + decode_err);
            }

            const CTransaction check_tx(*psbtx.tx);
            int op_idx = -1;
            assets::AssetPayload payload;
            std::string parse_err;
            if (assets::FindAssetOpReturn(check_tx, op_idx, payload, parse_err) != assets::ParseStatus::OK ||
                op_idx != 0 || payload.opcode != assets::AssetOpCode::ASSET_TRADE) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "PSBT is not a valid Pudimcoin NFT trade offer");
            }

            if (check_tx.vout.size() < 1 + payload.trade_nft_ids.size()) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Trade PSBT is missing NFT outputs");
            }
            for (size_t i = 0; i < payload.trade_nft_ids.size(); ++i) {
                if (check_tx.vout[1 + i].nValue != assets::ASSET_UTXO_VALUE) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid NFT output value in trade PSBT");
                }
            }

            std::set<COutPoint> trade_nft_outpoints;
            for (const uint256& id : payload.trade_nft_ids) {
                assets::NftRecord rec;
                assets::ListingRecord lst;
                if (!assets::g_assetdb->GetNft(id, rec) || assets::g_assetdb->GetListing(id, lst)) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "One of the NFTs in this trade is no longer available");
                }
                trade_nft_outpoints.insert(rec.outpoint);
            }
            for (size_t i = 0; i < check_tx.vin.size(); ++i) {
                const CTxIn& txin = check_tx.vin[i];
                if (trade_nft_outpoints.count(txin.prevout) > 0) continue;
                auto mi = pwallet->mapWallet.find(txin.prevout.hash);
                if (mi != pwallet->mapWallet.end() && txin.prevout.n < mi->second.tx->vout.size() &&
                    pwallet->IsMine(DestinationAddr(mi->second.tx->vout[txin.prevout.n].scriptPubKey)) != ISMINE_NO) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Security error: trade offer attempts to spend non-NFT PUDIM funds from your wallet");
                }
                if (i < psbtx.inputs.size()) {
                    const PSBTInput& pin = psbtx.inputs[i];
                    if (!pin.witness_utxo.IsNull() &&
                        pwallet->IsMine(DestinationAddr(pin.witness_utxo.scriptPubKey)) != ISMINE_NO) {
                        throw JSONRPCError(RPC_INVALID_PARAMETER, "Security error: trade offer attempts to spend non-NFT funds via PSBT witness_utxo");
                    }
                    if (pin.non_witness_utxo && txin.prevout.n < pin.non_witness_utxo->vout.size() &&
                        pwallet->IsMine(DestinationAddr(pin.non_witness_utxo->vout[txin.prevout.n].scriptPubKey)) != ISMINE_NO) {
                        throw JSONRPCError(RPC_INVALID_PARAMETER, "Security error: trade offer attempts to spend non-NFT funds via PSBT non_witness_utxo");
                    }
                }
            }

            bool complete = false;
            const TransactionError err = pwallet->FillPSBT(psbtx, complete, SIGHASH_ALL, true, false);
            if (err != TransactionError::OK) {
                throw JSONRPCTransactionError(err);
            }

            CMutableTransaction mtx;
            if (!FinalizeAndExtractPSBT(psbtx, mtx)) {
                throw JSONRPCError(RPC_WALLET_ERROR, "Trade transaction could not be finalized (missing signatures or you do not own the requested NFTs)");
            }

            CTransactionRef tx = MakeTransactionRef(std::move(mtx));
            std::string asset_err;
            if (!assets::g_assetdb->CheckTransaction(*tx, asset_err)) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, asset_err);
            }

            mapValue_t map_value;
            map_value["comment"] = "Atomic NFT Trade";
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            UniValue res(UniValue::VOBJ);
            res.pushKV("txid", tx->GetHash().GetHex());
            res.pushKV("nfts_traded", static_cast<int>(payload.trade_nft_ids.size()));
            return res;
        },
    };
}

static RPCHelpMan setprofilebio()
{
    return RPCHelpMan{"setprofilebio",
        "\nSet or update the on-chain profile bio for an address owned by this wallet (pass empty string to clear).\n" + HELP_REQUIRING_PASSPHRASE,
        {
            {"bio", RPCArg::Type::STR, RPCArg::Optional::NO, "Profile bio text (max 250 bytes UTF-8; empty string clears bio)."},
            {"address", RPCArg::Type::STR, RPCArg::Optional::OMITTED, "Optional Pudimcoin address or @handle owned by this wallet."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {{RPCResult::Type::ELISION, "", ""}}},
        RPCExamples{HelpExampleCli("setprofilebio", "\"Colecionadora de NFTs de Pudim!\" \"@alice\"")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            if (!assets::g_assetdb) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Asset database is not initialized");
            }
            std::shared_ptr<CWallet> const wallet = GetWalletForJSONRPCRequest(request);
            if (!wallet) return NullUniValue;
            CWallet* const pwallet = wallet.get();
            pwallet->BlockUntilSyncedToCurrentChain();

            LOCK(pwallet->cs_wallet);
            EnsureWalletIsUnlocked(pwallet);

            const std::string bio = request.params[0].get_str();
            if (!assets::IsValidAssetText(bio, assets::PROFILE_BIO_MAX_LEN)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid bio (max 250 bytes UTF-8, no NUL bytes)");
            }

            std::vector<COutputCoin> available;
            pwallet->AvailableCoins(available);

            CScript target_script;
            std::string target_addr;
            if (!request.params[1].isNull() && !request.params[1].get_str().empty()) {
                const std::string addr_or_handle = request.params[1].get_str();
                if (addr_or_handle[0] == '@') {
                    assets::HandleRecord hrec;
                    if (!assets::g_assetdb->GetHandle(addr_or_handle, hrec)) {
                        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Handle not found: " + addr_or_handle);
                    }
                    target_script = hrec.owner_script;
                    CTxDestination d;
                    if (ExtractDestination(target_script, d)) target_addr = EncodeDestination(d);
                } else {
                    CTxDestination dest = DecodeDestination(addr_or_handle);
                    if (!IsValidDestination(dest)) {
                        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid Pudimcoin address: " + addr_or_handle);
                    }
                    target_script = GetScriptForDestination(dest);
                    target_addr = EncodeDestination(dest);
                }
            } else {
                for (const auto& hrec : assets::g_assetdb->ListHandles(10000, 0)) {
                    if (pwallet->IsMine(DestinationAddr(hrec.owner_script)) == ISMINE_SPENDABLE) {
                        target_script = hrec.owner_script;
                        CTxDestination d;
                        if (ExtractDestination(target_script, d)) target_addr = EncodeDestination(d);
                        break;
                    }
                }
                if (target_script.empty()) {
                    for (const COutputCoin& coin : available) {
                        if (coin.IsMWEB()) continue;
                        const COutput& out = boost::get<COutput>(coin.m_output);
                        if (!out.tx || !out.tx->tx) continue;
                        const COutPoint op(out.tx->GetHash(), out.i);
                        if (assets::g_assetdb->IsAssetOutPoint(op)) continue;
                        const CScript& spk = out.tx->tx->vout[out.i].scriptPubKey;
                        if (!spk.IsUnspendable() && pwallet->IsMine(DestinationAddr(spk)) == ISMINE_SPENDABLE) {
                            target_script = spk;
                            CTxDestination d;
                            if (ExtractDestination(target_script, d)) target_addr = EncodeDestination(d);
                            break;
                        }
                    }
                }
            }

            if (target_script.empty() || pwallet->IsMine(DestinationAddr(target_script)) != ISMINE_SPENDABLE) {
                throw JSONRPCError(RPC_WALLET_ERROR, "Target address is not owned by the active wallet");
            }

            COutPoint owner_proof_utxo;
            bool found_utxo = false;
            for (const COutputCoin& coin : available) {
                if (coin.IsMWEB()) continue;
                const COutput& out = boost::get<COutput>(coin.m_output);
                if (!out.tx || !out.tx->tx) continue;
                const COutPoint op(out.tx->GetHash(), out.i);
                if (assets::g_assetdb->IsAssetOutPoint(op)) continue;
                if (out.tx->tx->vout[out.i].scriptPubKey == target_script) {
                    owner_proof_utxo = op;
                    found_utxo = true;
                    break;
                }
            }
            if (!found_utxo) {
                // Self-fund the target address with a tiny spendable UTXO so it can cryptographically sign PROFILE_SET_BIO in the same block.
                std::vector<CRecipient> fund_recips;
                fund_recips.push_back({DestinationAddr(target_script), 10 * assets::ASSET_UTXO_VALUE, false});
                CCoinControl fund_cc;
                SetAssetChangeDest(pwallet, fund_cc, target_script);
                CAmount fund_fee = 0;
                int fund_change_pos = 1;
                bilingual_str fund_err;
                CTransactionRef fund_tx;
                FeeCalculation fund_fee_calc;
                if (!pwallet->CreateTransaction(fund_recips, fund_tx, fund_fee, fund_change_pos, fund_err, fund_cc, fund_fee_calc, true)) {
                    throw JSONRPCError(RPC_WALLET_INSUFFICIENT_FUNDS, fund_err.original);
                }
                mapValue_t fund_map;
                fund_map["comment"] = "Self-fund address for profile bio";
                pwallet->CommitTransaction(fund_tx, std::move(fund_map), {});
                auto fund_it = pwallet->mapWallet.find(fund_tx->GetHash());
                if (fund_it == pwallet->mapWallet.end() || !fund_it->second.InMempool()) {
                    throw JSONRPCError(RPC_WALLET_ERROR, "Self-funding transaction was not accepted into mempool");
                }
                bool found_vout = false;
                for (size_t vi = 0; vi < fund_tx->vout.size(); ++vi) {
                    if (fund_tx->vout[vi].scriptPubKey == target_script) {
                        owner_proof_utxo = COutPoint(fund_tx->GetHash(), static_cast<uint32_t>(vi));
                        found_vout = true;
                        break;
                    }
                }
                if (!found_vout) {
                    throw JSONRPCError(RPC_WALLET_ERROR, "Could not locate self-funded output for target address");
                }
            }

            const CScript op_return = assets::BuildProfileSetBioOpReturn(bio);
            std::vector<CRecipient> recipients;
            recipients.push_back({DestinationAddr(op_return), 0, false});
            recipients.push_back({DestinationAddr(target_script), assets::ASSET_UTXO_VALUE, false});

            CCoinControl coin_control;
            coin_control.Select(owner_proof_utxo);
            coin_control.fAllowOtherInputs = true;
            SetAssetChangeDest(pwallet, coin_control, target_script);

            CAmount nFeeRequired = 0;
            int nChangePosRet = 2;
            bilingual_str error;
            CTransactionRef tx;
            FeeCalculation fee_calc_out;
            if (!pwallet->CreateTransaction(recipients, tx, nFeeRequired, nChangePosRet, error, coin_control, fee_calc_out, true)) {
                throw JSONRPCError(RPC_WALLET_ERROR, error.original);
            }

            mapValue_t map_value;
            map_value["comment"] = "Update profile bio " + target_addr;
            pwallet->CommitTransaction(tx, std::move(map_value), {});

            std::string handle;
            assets::g_assetdb->OwnerHasHandle(target_script, handle);

            UniValue res(UniValue::VOBJ);
            res.pushKV("address", target_addr);
            res.pushKV("handle", handle.empty() ? "" : "@" + handle);
            res.pushKV("bio", bio);
            res.pushKV("txid", tx->GetHash().GetHex());
            return res;
        },
    };
}

Span<const CRPCCommand> GetWalletRPCCommands()
{
// clang-format off
static const CRPCCommand commands[] =
{ //  category              name                                actor (function)                argNames
    //  --------------------- ------------------------          -----------------------         ----------
    { "rawtransactions",    "fundrawtransaction",               &fundrawtransaction,            {"hexstring","options","iswitness"} },
    { "wallet",             "abandontransaction",               &abandontransaction,            {"txid"} },
    { "wallet",             "abortrescan",                      &abortrescan,                   {} },
    { "wallet",             "addmultisigaddress",               &addmultisigaddress,            {"nrequired","keys","label","address_type"} },
    { "wallet",             "backupwallet",                     &backupwallet,                  {"destination"} },
    { "wallet",             "bumpfee",                          &bumpfee,                       {"txid", "options"} },
    { "wallet",             "accepthandle",                   &accepthandle,                {"handle", "address"} },
    { "wallet",             "accepttradeoffer",               &accepttradeoffer,            {"offer_code"} },
    { "wallet",             "burnhandle",                     &burnhandle,                  {"handle"} },
    { "wallet",             "burnnft",                        &burnnft,                     {"nft_id"} },
    { "wallet",             "buynft",                         &buynft,                      {"nft_id", "address"} },
    { "wallet",             "cancelhandletransfer",           &cancelhandletransfer,        {"handle"} },
    { "wallet",             "cancellisting",                  &cancellisting,               {"nft_id"} },
    { "wallet",             "createcollection",               &createcollection,            {"name", "description", "max_supply", "address"} },
    { "wallet",             "createtradeoffer",               &createtradeoffer,            {"my_nfts", "their_nfts", "counterparty", "my_pudim"} },
    { "wallet",             "inspecttradeoffer",              &inspecttradeoffer,           {"offer_code"} },
    { "wallet",             "listmycollections",              &listmycollections,           {} },
    { "wallet",             "listmyhandles",                  &listmyhandles,               {} },
    { "wallet",             "listmynfts",                     &listmynfts,                  {} },
    { "wallet",             "listnftforsale",                 &listnftforsale,              {"nft_id", "price", "allowed_buyers"} },
    { "wallet",             "listhandleoffers",               &listhandleoffers,            {} },
    { "wallet",             "mintnft",                        &mintnft,                     {"name", "description", "uri", "content_hash", "collection_id", "address"} },
    { "wallet",             "registerhandle",                 &registerhandle,              {"handle", "address"} },
    { "wallet",             "rejecthandle",                   &rejecthandle,                {"handle"} },
    { "wallet",             "setprofilebio",                  &setprofilebio,               {"bio", "address"} },
    { "wallet",             "transferhandle",                 &transferhandle,              {"handle", "address"} },
    { "wallet",             "transfernft",                    &transfernft,                 {"nft_id", "address"} },
    { "wallet",             "updatenfturi",                   &updatenfturi,                {"nft_id", "uri"} },
    { "wallet",             "psbtbumpfee",                      &psbtbumpfee,                   {"txid", "options"} },
    { "wallet",             "createwallet",                     &createwallet,                  {"wallet_name", "disable_private_keys", "blank", "passphrase", "avoid_reuse", "descriptors", "load_on_startup"} },
    { "wallet",             "dumpprivkey",                      &dumpprivkey,                   {"address"}  },
    { "wallet",             "dumpwallet",                       &dumpwallet,                    {"filename"} },
    { "wallet",             "encryptwallet",                    &encryptwallet,                 {"passphrase"} },
    { "wallet",             "getaddressesbylabel",              &getaddressesbylabel,           {"label"} },
    { "wallet",             "getaddressinfo",                   &getaddressinfo,                {"address"} },
    { "wallet",             "getbalance",                       &getbalance,                    {"dummy","minconf","include_watchonly","avoid_reuse"} },
    { "wallet",             "getnewaddress",                    &getnewaddress,                 {"label","address_type"} },
    { "wallet",             "getrawchangeaddress",              &getrawchangeaddress,           {"address_type"} },
    { "wallet",             "getreceivedbyaddress",             &getreceivedbyaddress,          {"address","minconf"} },
    { "wallet",             "getreceivedbylabel",               &getreceivedbylabel,            {"label","minconf"} },
    { "wallet",             "gettransaction",                   &gettransaction,                {"txid","include_watchonly","verbose"} },
    { "wallet",             "getunconfirmedbalance",            &getunconfirmedbalance,         {} },
    { "wallet",             "getbalances",                      &getbalances,                   {} },
    { "wallet",             "getwalletinfo",                    &getwalletinfo,                 {} },
    { "wallet",             "importaddress",                    &importaddress,                 {"address","label","rescan","p2sh"} },
    { "wallet",             "importdescriptors",                &importdescriptors,             {"requests"} },
    { "wallet",             "importmulti",                      &importmulti,                   {"requests","options"} },
    { "wallet",             "importprivkey",                    &importprivkey,                 {"privkey","label","rescan"} },
    { "wallet",             "importprunedfunds",                &importprunedfunds,             {"rawtransaction","txoutproof"} },
    { "wallet",             "importpubkey",                     &importpubkey,                  {"pubkey","label","rescan"} },
    { "wallet",             "importwallet",                     &importwallet,                  {"filename"} },
    { "wallet",             "keypoolrefill",                    &keypoolrefill,                 {"newsize"} },
    { "wallet",             "listaddressgroupings",             &listaddressgroupings,          {} },
    { "wallet",             "listlabels",                       &listlabels,                    {"purpose"} },
    { "wallet",             "listlockunspent",                  &listlockunspent,               {} },
    { "wallet",             "listreceivedbyaddress",            &listreceivedbyaddress,         {"minconf","include_empty","include_watchonly","address_filter"} },
    { "wallet",             "listreceivedbylabel",              &listreceivedbylabel,           {"minconf","include_empty","include_watchonly"} },
    { "wallet",             "listsinceblock",                   &listsinceblock,                {"blockhash","target_confirmations","include_watchonly","include_removed"} },
    { "wallet",             "listtransactions",                 &listtransactions,              {"label|dummy","count","skip","include_watchonly"} },
    { "wallet",             "listwallettransactions",           &listwallettransactions,        {"txid"} },
    { "wallet",             "listunspent",                      &listunspent,                   {"minconf","maxconf","addresses","include_unsafe","query_options"} },
    { "wallet",             "listwalletdir",                    &listwalletdir,                 {} },
    { "wallet",             "listwallets",                      &listwallets,                   {} },
    { "wallet",             "loadwallet",                       &loadwallet,                    {"filename", "load_on_startup"} },
    { "wallet",             "lockunspent",                      &lockunspent,                   {"unlock","transactions"} },
    { "wallet",             "removeprunedfunds",                &removeprunedfunds,             {"txid"} },
    { "wallet",             "rescanblockchain",                 &rescanblockchain,              {"start_height", "stop_height"} },
    { "wallet",             "send",                             &send,                          {"outputs","conf_target","estimate_mode","fee_rate","options"} },
    { "wallet",             "sendmany",                         &sendmany,                      {"dummy","amounts","minconf","comment","subtractfeefrom","replaceable","conf_target","estimate_mode","fee_rate","verbose"} },
    { "wallet",             "sendtoaddress",                    &sendtoaddress,                 {"address","amount","comment","comment_to","subtractfeefromamount","replaceable","conf_target","estimate_mode","avoid_reuse","fee_rate","verbose"} },
    { "wallet",             "sethdseed",                        &sethdseed,                     {"newkeypool","seed"} },
    { "wallet",             "setlabel",                         &setlabel,                      {"address","label"} },
    { "wallet",             "settxfee",                         &settxfee,                      {"amount"} },
    { "wallet",             "setwalletflag",                    &setwalletflag,                 {"flag","value"} },
    { "wallet",             "signmessage",                      &signmessage,                   {"address","message"} },
    { "wallet",             "signrawtransactionwithwallet",     &signrawtransactionwithwallet,  {"hexstring","prevtxs","sighashtype"} },
    { "wallet",             "unloadwallet",                     &unloadwallet,                  {"wallet_name", "load_on_startup"} },
    { "wallet",             "upgradewallet",                    &upgradewallet,                 {"version"} },
    { "wallet",             "walletcreatefundedpsbt",           &walletcreatefundedpsbt,        {"inputs","outputs","locktime","options","bip32derivs"} },
    { "wallet",             "walletlock",                       &walletlock,                    {} },
    { "wallet",             "walletpassphrase",                 &walletpassphrase,              {"passphrase","timeout"} },
    { "wallet",             "walletpassphrasechange",           &walletpassphrasechange,        {"oldpassphrase","newpassphrase"} },
    { "wallet",             "walletprocesspsbt",                &walletprocesspsbt,             {"psbt","sign","sighashtype","bip32derivs"} },
};
// clang-format on
    return MakeSpan(commands);
}
