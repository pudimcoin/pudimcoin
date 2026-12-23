# Guia de Inicialização da Pudimcoin (Primeira Vez)

Este guia reúne, em ordem, todos os passos necessários para preparar, compilar, configurar os nós iniciais, gerar o bloco gênese (se desejar resetar a rede) e subir a **Pudimcoin** pela primeira vez.

---

## 1. Pré-requisitos

- **Python 3.6+** com suporte a `hashlib.scrypt` (OpenSSL) — usado para gerar/validar o bloco gênese e os fixed seeds.
- **Docker** (Docker Desktop no Windows ou Docker Engine no Linux) — usado para compilar `pudimcoind`, `pudimcoin-cli` e `pudimcoin-qt`.
- **Pelo menos 2 servidores/máquinas** (VPS ou hosts dedicados) para operar como nós iniciais (*seed nodes*) na `mainnet`.
- **Domínio DNS próprio** (recomendado) para apontar `DNS seeds` estáveis para os IPs dos seus nós.
- **Portas de firewall**:
  - **P2P aberta publicamente**: `8333/tcp` (mainnet), `18333/tcp` (testnet).
  - **RPC fechada para a internet**: `8332/tcp` (mainnet), `18332/tcp` (testnet) — permita acesso apenas em `127.0.0.1` ou rede interna/Docker.

---

## 2. Revisar Política Monetária e Consenso

Antes de compilar os binários finais de produção, confirme os valores nos arquivos abaixo:

- **`src/consensus/consensus.h`**:
  - `COINBASE_MATURITY = 50` (número de blocos necessários para gastar uma recompensa de mineração).
- **`src/amount.h`**:
  - `MAX_MONEY = 11511900 * COIN` (`11.511.900 PUDIM`).
- **`src/validation.cpp` (`GetBlockSubsidy`)**:
  - Bloco `1`: `1000000 * COIN` (`1.000.000 PUDIM`).
  - Bloco `2+`: `50 * COIN` (`50 PUDIM`), com halving a cada `consensusParams.nSubsidyHalvingInterval` (`105120` blocos na mainnet/testnet).
- **`src/chainparams.cpp`**:
  - `CMainParams`: `fPowAllowMinDifficultyBlocks = false`, `nDefaultPort = 8333`, `bech32_hrp = "pudim"`, `mweb_hrp = "pudimmweb"`.
  - `CTestNetParams`: `fPowAllowMinDifficultyBlocks = true`, `nDefaultPort = 18333`, `bech32_hrp = "tpudim"`.
  - `pchMessageStart`: bytes mágicos da rede (`0xf6, 0xc0, 0xb6, 0xdb` na mainnet) — nunca devem coincidir com Litecoin ou Bitcoin.
- **`src/assets/protocol.h`**:
  - Taxas fixas queimadas: `@handle` = `50 PUDIM`, coleção = `25 PUDIM`, mint de NFT = `10 PUDIM`.
  - Limites: bio = `250` bytes UTF-8, URI = `180` bytes, até `5` compradores em venda restrita, até `10` NFTs por troca `ASSET_TRADE`.

> **Atenção:** depois que a rede pública iniciar e minerar blocos reais, **não altere** nenhum parâmetro de consenso (recompensa, gênese, `MAX_MONEY`, `pchMessageStart`, `COINBASE_MATURITY`) sem planejar um hard fork coordenado.

---

## 3. Gerar (ou Validar) o Bloco Gênese

O script oficial fica em `contrib/generate_genesis.py` (usa apenas stdlib do Python 3).

### Opção A — Apenas validar o bloco gênese atual

```bash
python3 contrib/generate_genesis.py
```

Com os valores padrão já configurados no script, ele deve confirmar o gênese atual de `src/chainparams.cpp`:
- `nTime`: `1621362600`
- `nNonce`: `253274`
- `nBits`: `0x1e0ffff0`
- `nVersion`: `1`
- `reward`: `10000 * COIN`
- `hashGenesisBlock`: `0x9d0292e3a1dbe21c89cd5dbafac39d2c63a6164627ddcca364e469a79264d9ff`
- `hashMerkleRoot`: `0xf64c4b133c61daae5030b02de63b381a056afe6ca7478316109d07591d6a4e74`

### Opção B — Criar um novo bloco gênese para o lançamento

Use `--now` para gerar um `nTime` atual e uma frase (`-z`) que comprove a data de lançamento (ex.: manchete do dia):

```bash
python3 contrib/generate_genesis.py \
  --now \
  -z "Pudimcoin mainnet launch - 2026-12-23" \
  -b 0x1e0ffff0 \
  -r 10000
```

> **Sobre a chave pública (`-p / --pubkey`) do gênese:** a saída coinbase do bloco `0` **nunca pode ser gasta** no código do Core (mesma regra do Bitcoin/Litecoin). Por isso, a premine inicial real da Pudimcoin é emitida no **bloco 1** (`1.000.000 PUDIM` para o minerador do bloco 1).

O script exibirá o bloco pronto para colar em `src/chainparams.cpp`:

```cpp
const char* pszTimestamp = "...";
const CScript genesisOutputScript = CScript() << ParseHex("...") << OP_CHECKSIG;
genesis = CreateGenesisBlock(<nTime>, <nNonce>, 0x1e0ffff0, 1, 10000 * COIN);
consensus.hashGenesisBlock = genesis.GetHash();
assert(consensus.hashGenesisBlock == uint256S("0x<hashGenesisBlock>"));
assert(genesis.hashMerkleRoot == uint256S("0x<hashMerkleRoot>"));
```

### Onde atualizar em `src/chainparams.cpp`

1. Função `CreateGenesisBlock(uint32_t nTime, uint32_t nNonce, uint32_t nBits, int32_t nVersion, const CAmount& genesisReward)`:
   - Atualize `pszTimestamp` e `genesisOutputScript` (se tiver trocado).
2. **`CMainParams`** (mainnet):
   - Substitua `CreateGenesisBlock(...)`, `assert(consensus.hashGenesisBlock == ...)` e `assert(genesis.hashMerkleRoot == ...)`.
   - Atualize `checkpointData` com o novo hash no bloco `0`.
   - Atualize `chainTxData`: `nTime` igual ao novo gênese, `nTxCount = 0`, `dTxRate = 0.0`.
   - Deixe `consensus.defaultAssumeValid = uint256S("0x00");` e `consensus.nMinimumChainWork = uint256S("0x00");`.
3. **`CTestNetParams`** (testnet):
   - Atualize com o mesmo gênese ou um gênese exclusivo da testnet (recomendado gerar com `--now` separado para evitar confusão entre redes).
4. **`CRegTestParams`** (regtest):
   - **Mantenha** `nBits = 0x207fffff` (dificuldade instantânea para testes locais). Se mudar `pszTimestamp` ou `genesisOutputScript`, gere o novo `nonce` para regtest com:
     ```bash
     python3 contrib/generate_genesis.py -t 1621362600 -b 0x207fffff -z "<nova frase>" -p "<nova pubkey>"
     ```
   - E atualize o `assert(consensus.hashGenesisBlock == ...)` e `assert(genesis.hashMerkleRoot == ...)` dentro de `CRegTestParams`.

---

## 4. Configurar os Nodes Iniciais (DNS Seeds e Fixed Seeds)

Para que novos usuários encontrem a rede automaticamente ao abrir a carteira pela primeira vez, existem 3 mecanismos:

### 4.1 DNS Seeds (`vSeeds` em `src/chainparams.cpp`) — recomendado

Aponte um ou mais subdomínios (ex.: `seed1.pudimcoin.com`, `seed2.pudimcoin.com`) com registros DNS `A`/`AAAA` para os IPs públicos dos seus nós que ficam 24/7 online com a porta `8333` aberta.

Em `src/chainparams.cpp` (dentro de `CMainParams`), remova qualquer seed temporário de teste e adicione os definitivos:

```cpp
vSeeds.clear();
vSeeds.emplace_back("seed1.pudimcoin.com");
vSeeds.emplace_back("seed2.pudimcoin.com");
```

Faça o mesmo em `CTestNetParams` se for manter testnet pública (ex.: `testnet-seed.pudimcoin.com`).

> **Importante:** se você usar um servidor de DNS seed dedicado (estilo `bitcoin-seeder`), o hostname retorna apenas nós saudáveis. Caso comece simples, registros `A`/`AAAA` apontando direto para seus nós seed fixos já resolvem para lançar a rede.

### 4.2 Fixed Seeds (`vFixedSeeds` em `src/chainparamsseeds.h`) — fallback

Caso o DNS falhe, o Core tenta conectar aos IPs gravados diretamente em `src/chainparamsseeds.h`:

1. Edite `contrib/seeds/nodes_main.txt` (um `IP:PORTA` por linha, ex.: `203.0.113.10:8333`).
2. Edite `contrib/seeds/nodes_test.txt` (se aplicável).
3. Gere o arquivo `src/chainparamsseeds.h`:
   ```bash
   python3 contrib/seeds/generate-seeds.py contrib/seeds > src/chainparamsseeds.h
   ```
4. Verifique em `src/chainparams.cpp` que `vFixedSeeds` é populado (remova `vFixedSeeds.clear();` apenas quando `src/chainparamsseeds.h` já contiver seus nós reais; caso contrário, mantenha `vFixedSeeds.clear();`).

### 4.3 Conexão manual (`pudimcoin.conf` / linha de comando)

Durante testes ou para interligar servidores antes do DNS propagar, use:

```ini
addnode=<IP_DO_OUTRO_NO>:8333
```

---

## 5. Compilar os Binários

Sempre compile **após** finalizar as alterações em `src/chainparams.cpp` e `src/chainparamsseeds.h`. Todos os nós e carteiras precisam rodar com o mesmo bloco gênese e consenso.

### Windows (PowerShell)
```powershell
.\build.ps1 -Target windows       # Binários Windows x64 (.exe + instalador)
.\build.ps1 -Target linux         # Linux x86_64
.\build.ps1 -Target linux-arm64   # Linux ARM64 (ex.: Oracle Cloud Ampere)
.\build.ps1 -Target all-arch      # Windows + Linux x64 + ARM64 + ARM32
```

### Linux / macOS
```bash
./build.sh linux --no-qt          # Apenas pudimcoind e pudimcoin-cli (ideal para VPS)
./build.sh linux-arm64 --no-qt
```

Os executáveis são gravados em `build-output/<alvo>/`.

---

## 6. Criar e Iniciar o Primeiro Nó (Seed Node 1)

### Diretórios de dados padrão

- **Windows**: `%APPDATA%\Pudimcoin\`
- **Linux**: `~/.pudimcoin/`

### Arquivo `pudimcoin.conf` seguro (servidor / VPS)

Crie `~/.pudimcoin/pudimcoin.conf` (no Linux, proteja com `chmod 600 ~/.pudimcoin/pudimcoin.conf`):

```ini
server=1
listen=1
daemon=1
port=8333

# Credenciais RPC fortes (troque antes de subir!)
rpcuser=GERE_UM_USUARIO_ALEATORIO
rpcpassword=GERE_UMA_SENHA_LONGA_E_ALEATORIA
rpcport=8332
rpcbind=127.0.0.1
rpcallowip=127.0.0.1

# Descomente se o nó for usado por block explorer ou serviços que consultam TXs antigas
txindex=1

# Limites úteis de operação
maxconnections=125
fallbackfee=0.0001
```

> **Segurança:**
> - **Nunca** use `rpcallowip=0.0.0.0/0` em um servidor público. Se `miningcore` ou `pudimcoin-wallet` rodarem em Docker no mesmo host, permita apenas a sub-rede interna do Docker ou rede privada.
> - **Nunca** abra a porta `8332` no firewall público.
> - **Nunca** versione `pudimcoin.conf`, `wallet.dat` ou chaves privadas no Git.

### Iniciar o nó e verificar

```bash
./pudimcoind -daemon
./pudimcoin-cli getblockchaininfo
./pudimcoin-cli getblockhash 0
```

Confirme que o hash do bloco `0` retornado por `getblockhash 0` é **idêntico** ao `hashGenesisBlock` configurado em `src/chainparams.cpp`.

### Criar a carteira do nó (se ainda não existir)

```bash
./pudimcoin-cli createwallet "principal"
./pudimcoin-cli getnewaddress "mineracao" bech32
```

Anote o endereço gerado (`pudim1...`) — ele pode ser usado para receber a recompensa do **bloco 1**.

---

## 7. Subir o Segundo Nó (Seed Node 2) e Validar P2P

Repita o Passo 6 no segundo servidor com `rpcuser`/`rpcpassword` próprios.

Se o DNS ainda não tiver propagado, adicione no `pudimcoin.conf` do Seed Node 2:

```ini
addnode=<IP_DO_SEED_NODE_1>:8333
```

Ou conecte manualmente sem reiniciar:

```bash
./pudimcoin-cli addnode "<IP_DO_SEED_NODE_1>:8333" "onetry"
./pudimcoin-cli getconnectioncount
./pudimcoin-cli getpeerinfo
```

Confirme nos dois nós:
- `getconnectioncount` >= `1`.
- `getblockhash 0` é **exatamente igual** em ambos.
- `getblockchaininfo` mostra `"chain": "main"`.

---

## 8. Minerar o Bloco 1 (e Validar a Propagação)

Com os dois nós conectados:

1. **Pela pool** (recomendado): configure e suba `pudimcoin/miningcore` + `pudimcoin/miningcore-ui` apontando para o Seed Node 1, e conecte `cpuminer-opt`, `ccminer` ou `sgminer` usando seu endereço `pudim1...`.
2. **Validar no bloco 1**:
   - Confira `getblockcount` em **todos** os nós — ambos devem avançar para `1` com o mesmo `getblockhash 1`.
   - Confira que o bloco `1` pagou `1.000.000 PUDIM` (+ taxas) para o endereço esperado:
     ```bash
     ./pudimcoin-cli getblock $(./pudimcoin-cli getblockhash 1) 2
     ```
3. **Maturidade**: a recompensa só poderá ser gasta após **`50` blocos** (`COINBASE_MATURITY = 50`). Continue minerando até confirmar que a dificuldade se ajusta normalmente e que uma transação comum entre duas carteiras confirma sem erros.

---

## 9. Subir Carteira Web, Pool e Backup

- **Pool (`miningcore` + `miningcore-ui`)**: siga o README de `pudimcoin/miningcore` (`docker compose up -d --build`) apontando `stratum` para o domínio da pool e RPC para o nó interno.
- **Carteira Web (`pudimcoin-wallet`)**: suba com `docker compose up -d --build` atrás de proxy reverso **HTTPS** (obrigatório para o PWA/Service Worker e proteção local da carteira).
- **Backup offline**:
  - Faça backup criptografado de `wallet.dat` (`backupwallet`) e/ou da chave WIF (`dumpprivkey`) em local seguro fora do servidor.
  - Se estiver usando a carteira web, anote a frase de 12/24 palavras (ou o WIF, se importada do Core).

---

## 10. Checklist Final Antes de Anunciar a Rede

- [ ] Seed temporário de teste removido de `src/chainparams.cpp`.
- [ ] `fPowAllowMinDifficultyBlocks = false` na mainnet.
- [ ] Bloco gênese final conferido (`getblockhash 0` igual em todos os nós).
- [ ] Pelo menos 2 nós públicos 24/7 com porta `8333` aberta e porta `8332` fechada.
- [ ] DNS seeds respondendo (`nslookup seed1.pudimcoin.com`) e/ou `vFixedSeeds` preenchido.
- [ ] Binários Windows/Linux/ARM64 compilados a partir do **mesmo** commit final.
- [ ] Senhas padrão removidas de todos os arquivos de configuração.
- [ ] Bloco 1 minerado, validado em todos os nós e backup da carteira salvo offline.
- [ ] Teste real de transação, `@handle`, NFT, marketplace e troca atômica concluído.

---

## 11. Solução de Problemas Comuns

- **Erro `Assertion failed: consensus.hashGenesisBlock == ...` ao abrir**: você alterou `pszTimestamp`, `pubkey`, `nTime`, `nNonce` ou `nBits` sem atualizar os `assert(...)` correspondentes em `src/chainparams.cpp` (ou esqueceu de atualizar `CRegTestParams`).
- **Os nós não se conectam (`getconnectioncount = 0`)**: verifique se a porta `8333` está liberada no firewall/roteador do servidor de destino, se `listen=1` está no `pudimcoin.conf`, e se ambos usam o mesmo `pchMessageStart` e bloco gênese.
- **Carteira nova baixada mostra "0 peers"**: confirme que os domínios em `vSeeds` resolvem para IPs públicos ativos e que não há apenas `vSeeds.clear()` sem `vFixedSeeds`.
- **Erro ao consultar transações antigas via `getrawtransaction`**: adicione `txindex=1` no `pudimcoin.conf` e reinicie com `-reindex` (necessário apenas se um app externo exigir `txindex`; a `pudimcoin-wallet` já funciona sem ele).
- **Recompensa do bloco 1 não pode ser gasta ainda**: comportamento esperado até atingir `COINBASE_MATURITY` (`50` confirmações).
