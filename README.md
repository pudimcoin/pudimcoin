# Pudimcoin Core

https://pudimcoin.com/

Pudimcoin Core é o nó completo e a carteira desktop oficial da **Pudimcoin** — uma criptomoeda peer-to-peer baseada no **Litecoin Core v0.21.5.8**, com prova de trabalho **Scrypt** e recursos nativos on-chain de identidade, NFTs, marketplace descentralizado e perfis.

---

## Parâmetros Principais

| Parâmetro | Mainnet | Testnet | Regtest |
| --- | --- | --- | --- |
| Algoritmo PoW | Scrypt (`n=1024, r=1, p=1`) | Scrypt | Scrypt |
| Tempo alvo por bloco | 2 minutos (`120 s`) | 2 minutos | Instantâneo |
| Janela de ajuste de dificuldade | 3,5 dias (`2.520` blocos) | 3,5 dias | Sem retarget |
| Bloco 1 (recompensa inicial) | `1.000.000 PUDIM` | `1.000.000 PUDIM` | `1.000.000 PUDIM` |
| Recompensa padrão (bloco 2+) | `50 PUDIM` | `50 PUDIM` | `50 PUDIM` |
| Halving | A cada `105.120` blocos | A cada `105.120` blocos | A cada `150` blocos |
| Limite máximo (`MAX_MONEY`) | `11.511.900 PUDIM` | `11.511.900 PUDIM` | `11.511.900 PUDIM` |
| Maturidade da coinbase | `50` blocos | `50` blocos | `50` blocos |
| `fPowAllowMinDifficultyBlocks` | `false` | `true` | `true` |
| Prefixo Bech32 | `pudim` | `tpudim` | `rpudim` |
| Prefixo MWEB | `pudimmweb` | — | — |
| Porta P2P | `8333` | `18333` | `18444` |
| Porta RPC | `8332` | `18332` | `18442` |
| Porta Tor | `8334` | `18334` | `18445` |

---

## Recursos Nativos (`PDM\0` v1)

Todos os recursos extras funcionam diretamente no consenso via `OP_RETURN` versionado (`PDM\0`) + Asset UTXOs de `10.000` sats, com indexação local em LevelDB (`CAssetDB`) e rollback completo em reorganizações:

- **Handles únicos (`@handle`)**: registro com queima fixa de `50 PUDIM` (`3–30` chars), limite de 1 por endereço, envio direto para `@handle` e transferência em 2 etapas (`HANDLE_TRANSFER` → `ACCEPT` / `REJECT` / `CANCEL`) + `HANDLE_BURN`.
- **Coleções e NFTs**: criação de coleções (`25 PUDIM` queimados, `max_supply` opcional), cunhagem de NFTs (`10 PUDIM` queimados, hash SHA-256 obrigatória), transferência gratuita, atualização de URI mantendo hash e criador imutáveis (`NFT_UPDATE_URI`) e queima (`NFT_BURN`).
- **Marketplace descentralizado**: listagem pública ou restrita (até `5` compradores permitidos) com compra atômica na mesma transação via `P2SH(OP_TRUE)` (`MARKET_LIST`, `MARKET_CANCEL`, `MARKET_BUY`).
- **Trocas atômicas (`ASSET_TRADE` via PSBT)**: troca estilo Steam de até `10` NFTs + PUDIM opcional entre dois usuários na mesma transação (`createtradeoffer`, `inspecttradeoffer`, `accepttradeoffer`).
- **Perfis e bio on-chain**: busca de usuários por `@handle` ou endereço e bio opcional vinculada diretamente ao endereço (`PROFILE_SET_BIO`, até `250` bytes UTF-8, sem taxa de queima).

---

## Compilação com Docker

O repositório inclui um ambiente portátil de build em `docker/` com scripts prontos para Windows, Linux, ARM64 e ARM32:

### Windows (PowerShell)
```powershell
.\build.ps1 -Target windows       # pudimcoind.exe, pudimcoin-cli.exe, pudimcoin-qt.exe
.\build.ps1 -Target linux         # Linux x86_64
.\build.ps1 -Target linux-arm64   # Linux ARM64 (aarch64)
.\build.ps1 -Target linux-armhf   # Linux ARM32 (armhf)
.\build.ps1 -Target all           # Windows + Linux x64
.\build.ps1 -Target all-arch      # Todas as arquiteturas
```

### Linux / macOS
```bash
./build.sh windows
./build.sh linux --no-qt
./build.sh linux-arm64
./build.sh all-arch
```

Os binários gerados ficam em `build-output/<alvo>/`.

---

## Ecossistema Pudimcoin

- **Carteira Web / PWA**: [github.com/pudimcoin/pudimcoin-wallet](https://github.com/pudimcoin/pudimcoin-wallet)
- **Pool de Mineração (backend)**: [github.com/pudimcoin/miningcore](https://github.com/pudimcoin/miningcore)
- **Pool de Mineração (interface)**: [github.com/pudimcoin/miningcore-ui](https://github.com/pudimcoin/miningcore-ui)
- **Mineradores oficiais (Scrypt)**:
  - CPU: [cpuminer-opt (releases)](https://github.com/pudimcoin/cpuminer-opt/releases/latest)
  - GPU NVIDIA (CUDA): [ccminer (releases)](https://github.com/pudimcoin/ccminer/releases/latest)
  - GPU AMD / OpenCL: [sgminer (releases)](https://github.com/pudimcoin/sgminer/releases/latest)

---

## Testes

Testes unitários e de integração (quando habilitados no build):

```bash
make check
test/functional/test_runner.py
```

Para validar rapidamente em rede local isolada, inicie o nó com `-regtest`.

---

## Licença

Pudimcoin Core é distribuído sob a licença **MIT**. Consulte [COPYING](COPYING) para mais detalhes.

Baseado em [Litecoin Core](https://github.com/litecoin-project/litecoin) e [Bitcoin Core](https://github.com/bitcoin/bitcoin).

---

## Inicialização pela primeira vez

Para configurar o bloco gênese, os nodes iniciais (`DNS seeds` / `fixed seeds`), compilar os binários e subir a rede do zero, siga [doc/LAUNCH-GUIDE.md](doc/LAUNCH-GUIDE.md).
