#!/usr/bin/env python3
"""Verify CAssetDB reconciles automatically when chainstate lags behind or is rebuilt."""

import shutil
from pathlib import Path

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error


class AssetDBCrashRecoveryTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.extra_args = [["-fallbackfee=0.0001"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def run_test(self):
        node = self.nodes[0]
        miner_addr = node.getnewaddress()
        node.generatetoaddress(55, miner_addr)
        self.stop_node(0)

        chainstate_dir = Path(node.datadir) / "regtest" / "chainstate"
        cs55_backup = Path(node.datadir) / "chainstate_at_55"
        shutil.copytree(chainstate_dir, cs55_backup)

        self.start_node(0, extra_args=["-fallbackfee=0.0001"])
        node.loadwallet(node.wallet_name if hasattr(node, "wallet_name") else "default_wallet")
        handle_res = node.registerhandle("crashfix")
        assert_equal(handle_res["handle"], "@crashfix")
        node.generatetoaddress(1, miner_addr)

        nft_res = node.mintnft(
            "Crash NFT",
            "Survives stale or empty chainstate recovery",
            "https://example.com/crash.png",
            "11" * 32,
        )
        nft_id = nft_res["nft_id"]
        node.generatetoaddress(1, miner_addr)
        tip_height = node.getblockcount()
        assert_equal(tip_height, 57)
        self.stop_node(0)

        # Scenario A: stale chainstate (55) while blocks/index and CAssetDB are at 57.
        shutil.rmtree(chainstate_dir)
        shutil.copytree(cs55_backup, chainstate_dir)
        self.start_node(0, extra_args=["-fallbackfee=0.0001"])
        self.wait_until(lambda: node.getblockcount() == tip_height, timeout=30)
        assert_equal(node.gethandle("crashfix")["active"], True)
        assert_equal(node.getnft(nft_id)["active"], True)
        self.stop_node(0)

        # Scenario B: deleted chainstate rebuilt via -reindex-chainstate while CAssetDB stayed at 57.
        shutil.rmtree(chainstate_dir)
        self.start_node(0, extra_args=["-fallbackfee=0.0001", "-reindex-chainstate"])
        self.wait_until(lambda: node.getblockcount() == tip_height, timeout=30)
        assert_equal(node.gethandle("crashfix")["active"], True)
        assert_equal(node.getnft(nft_id)["active"], True)
        self.stop_node(0)

        # Scenario C: deleted chainstate without flags unwinds CAssetDB cleanly to -1.
        shutil.rmtree(chainstate_dir)
        self.start_node(0, extra_args=["-fallbackfee=0.0001"])
        assert_raises_rpc_error(-5, "Handle not found or inactive", node.gethandle, "crashfix")


if __name__ == "__main__":
    AssetDBCrashRecoveryTest().main()
