#!/usr/bin/env python3
"""Generate or verify the Pudimcoin (Scrypt) genesis block parameters."""

import argparse
import hashlib
import struct
import time

DEFAULT_TIMESTAMP = "Pudim é bom de comer de manhã. 18/05/2021 15:30"
DEFAULT_PUBKEY = (
    "04c3bc9f354950ea845c4e96733114b7b97eb2a05c646125ba337375b4b69a19"
    "5157990df85ab0477328d046ce9457e8dc236025c9550b250476d40a4699bb569d"
)
DEFAULT_TIME = 1621362600
DEFAULT_BITS = 0x1E0FFFF0
DEFAULT_REWARD_COINS = 10000
DEFAULT_VERSION = 1
COIN = 100_000_000


def double_sha256(data: bytes) -> bytes:
    return hashlib.sha256(hashlib.sha256(data).digest()).digest()


def encode_varint(value: int) -> bytes:
    if value < 0xFD:
        return struct.pack("<B", value)
    if value <= 0xFFFF:
        return b"\xfd" + struct.pack("<H", value)
    if value <= 0xFFFFFFFF:
        return b"\xfe" + struct.pack("<I", value)
    return b"\xff" + struct.pack("<Q", value)


def push_data(data: bytes) -> bytes:
    length = len(data)
    if length < 0x4C:
        return struct.pack("<B", length) + data
    if length <= 0xFF:
        return b"\x4c" + struct.pack("<B", length) + data
    return b"\x4d" + struct.pack("<H", length) + data


def bits_to_target(bits: int) -> int:
    exponent = bits >> 24
    mantissa = bits & 0x00FFFFFF
    if exponent <= 3:
        return mantissa >> (8 * (3 - exponent))
    return mantissa << (8 * (exponent - 3))


def build_coinbase_tx(timestamp: str, pubkey_hex: str, reward_sats: int) -> bytes:
    timestamp_bytes = timestamp.encode("utf-8")
    pubkey_bytes = bytes.fromhex(pubkey_hex)
    script_sig = b"\x04\xff\xff\x00\x1d\x01\x04" + push_data(timestamp_bytes)
    script_pubkey = push_data(pubkey_bytes) + b"\xac"

    return (
        struct.pack("<I", 1)
        + b"\x01"
        + b"\x00" * 32
        + struct.pack("<I", 0xFFFFFFFF)
        + encode_varint(len(script_sig))
        + script_sig
        + struct.pack("<I", 0xFFFFFFFF)
        + b"\x01"
        + struct.pack("<Q", reward_sats)
        + encode_varint(len(script_pubkey))
        + script_pubkey
        + struct.pack("<I", 0)
    )


def build_header_prefix(merkle_root: bytes, n_time: int, n_bits: int, n_version: int) -> bytes:
    return (
        struct.pack("<I", n_version)
        + b"\x00" * 32
        + merkle_root
        + struct.pack("<II", n_time, n_bits)
    )


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Gera ou valida o bloco genese Scrypt da Pudimcoin."
    )
    parser.add_argument("-z", "--timestamp", default=DEFAULT_TIMESTAMP)
    parser.add_argument("-p", "--pubkey", default=DEFAULT_PUBKEY)
    parser.add_argument("-t", "--time", type=int, default=DEFAULT_TIME, help="Unix timestamp (default: Pudimcoin atual)")
    parser.add_argument("--now", action="store_true", help="Usa o horario Unix atual")
    parser.add_argument("-b", "--bits", type=lambda v: int(v, 0), default=DEFAULT_BITS)
    parser.add_argument("-r", "--reward", type=int, default=DEFAULT_REWARD_COINS, help="Recompensa em moedas inteiras")
    parser.add_argument("-v", "--version", type=int, default=DEFAULT_VERSION)
    parser.add_argument("-n", "--nonce", type=int, default=0)
    parser.add_argument("--max-attempts", type=int, default=0, help="Limite de tentativas (0 = ilimitado)")
    return parser.parse_args()


def main() -> int:
    if not hasattr(hashlib, "scrypt"):
        raise SystemExit("Python 3.6+ com suporte a hashlib.scrypt (OpenSSL) e obrigatorio.")

    args = parse_args()
    n_time = int(time.time()) if args.now else args.time
    reward_sats = args.reward * COIN
    target = bits_to_target(args.bits)

    coinbase_tx = build_coinbase_tx(args.timestamp, args.pubkey, reward_sats)
    merkle_root = double_sha256(coinbase_tx)
    header_prefix = build_header_prefix(merkle_root, n_time, args.bits, args.version)

    print(f"timestamp : {args.timestamp}")
    print(f"pubkey    : {args.pubkey}")
    print(f"nTime     : {n_time}")
    print(f"nBits     : 0x{args.bits:08x}")
    print(f"reward    : {args.reward} * COIN")
    print(f"merkle    : 0x{merkle_root[::-1].hex()}")
    print("Minerando bloco genese (Scrypt)...")

    nonce = args.nonce
    attempts = 0
    started = time.time()

    while True:
        header = header_prefix + struct.pack("<I", nonce)
        pow_hash = hashlib.scrypt(header, salt=header, n=1024, r=1, p=1, dklen=32)
        if int.from_bytes(pow_hash, "little") <= target:
            genesis_hash = double_sha256(header)[::-1].hex()
            merkle_hex = merkle_root[::-1].hex()
            elapsed = time.time() - started
            print(f"\nBloco genese encontrado em {elapsed:.2f}s (nonce={nonce})!")
            print("\n// Trecho pronto para src/chainparams.cpp:")
            print(f'const char* pszTimestamp = "{args.timestamp}";')
            print(f'const CScript genesisOutputScript = CScript() << ParseHex("{args.pubkey}") << OP_CHECKSIG;')
            print(f"genesis = CreateGenesisBlock({n_time}, {nonce}, 0x{args.bits:08x}, {args.version}, {args.reward} * COIN);")
            print("consensus.hashGenesisBlock = genesis.GetHash();")
            print(f'assert(consensus.hashGenesisBlock == uint256S("0x{genesis_hash}"));')
            print(f'assert(genesis.hashMerkleRoot == uint256S("0x{merkle_hex}"));')
            return 0

        nonce += 1
        attempts += 1
        if args.max_attempts and attempts >= args.max_attempts:
            print(f"Nao encontrado apos {attempts} tentativa(s).")
            return 1
        if attempts % 25000 == 0:
            rate = attempts / max(time.time() - started, 0.001)
            print(f"  nonce={nonce} ({rate:.0f} H/s)")


if __name__ == "__main__":
    raise SystemExit(main())
