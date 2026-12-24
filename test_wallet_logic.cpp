// Etappe 9 (v1.0-RC): wallet validation with known public test vectors
// (Genesis address, BIP 173/350 examples), private-key rejection,
// worker composition and first-setup validation. No network, no mining,
// no real keys: the WIF string below is the long-published example from
// the Bitcoin wiki and must be REJECTED as private material.
#include "wallet_logic.h"
#include <cstdio>
#include <string>
static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

int main() {
    using kn::WalletKind;
    // --- Base58Check vectors ---
    auto genesis = kn::checkWalletAddress("1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa");
    CHECK(genesis.valid() && genesis.kind == WalletKind::Base58P2pkh && genesis.mainnet);
    auto p2sh = kn::checkWalletAddress("3J98t1WpEZ73CNmQviecrnyiWrnqRhWNLy");
    CHECK(p2sh.valid() && p2sh.kind == WalletKind::Base58P2sh && p2sh.mainnet);
    // Corrupted checksum (last char changed) must fail.
    CHECK(!kn::checkWalletAddress("1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNb").valid());
    CHECK(!kn::checkWalletAddress("3J98t1WpEZ73CNmQviecrnyiWrnqRhWNLz").valid());
    // Invalid Base58 characters (0, O, I, l) must fail.
    CHECK(!kn::checkWalletAddress("1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfN0").valid());

    // --- Bech32 / Bech32m vectors (BIP 173 / BIP 350) ---
    auto segwit = kn::checkWalletAddress("bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4");
    CHECK(segwit.valid() && segwit.kind == WalletKind::SegwitV0 && segwit.mainnet);
    auto segwitUpper = kn::checkWalletAddress("BC1QW508D6QEJXTDG4Y5R3ZARVARY0C5XW7KV8F3T4");
    CHECK(segwitUpper.valid() && segwitUpper.kind == WalletKind::SegwitV0);
    auto taproot = kn::checkWalletAddress(
        "bc1p0xlxvlhemja6c4dqv22uapctqupfhlxm9h8z3k2e72q4k9hcz7vqzk5jj0");
    CHECK(taproot.valid() && taproot.kind == WalletKind::TaprootV1 && taproot.mainnet);
    auto testnet = kn::checkWalletAddress("tb1qw508d6qejxtdg4y5r3zarvary0c5xw7kxpjzsx");
    CHECK(testnet.valid() && !testnet.mainnet);
    // Corrupted Bech32 checksum / mixed case must fail.
    CHECK(!kn::checkWalletAddress("bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t5").valid());
    CHECK(!kn::checkWalletAddress("bc1p0xlxvlhemja6c4dqv22uapctqupfhlxm9h8z3k2e72q4k9hcz7vqzk5jj1").valid());
    CHECK(!kn::checkWalletAddress("bc1Qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4").valid());

    // --- private material is rejected, never accepted ---
    CHECK(kn::checkWalletAddress(
              "5HueCGU8rMjxEXxiPuD5BDku4MkFqeZyd4dZ1jvhTVqvbTLvyTJ").kind ==
          WalletKind::PrivateKey);  // published WIF example
    CHECK(kn::checkWalletAddress(
              "xprv9s21ZrQH143K3QTDL4LXw2F7HEK3wJUD2nW2nRk4stbPy6cq3jPPqjiChkVvvNKmPGJxWUtg6LnF5kejMRNNU3TGtRBeJgk33yuGBxrMPHi").kind ==
          WalletKind::PrivateKey);
    CHECK(kn::checkWalletAddress(
              "0000000000000000000000000000000000000000000000000000000000000001").kind ==
          WalletKind::PrivateKey);  // raw hex key
    CHECK(kn::checkWalletAddress("abandon ability able about above absent absorb abstract absurd abuse access accident").kind ==
          WalletKind::PrivateKey);  // seed-phrase shaped
    CHECK(!kn::checkWalletAddress("").valid());
    CHECK(!kn::checkWalletAddress("hello").valid());

    // --- worker composition / classification ---
    CHECK(kn::composeWorker("bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4", "") ==
          "bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4");
    CHECK(kn::composeWorker("bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4", "rig-1") ==
          "bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4.rig-1");
    CHECK(kn::composeWorker("bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t5", "rig").empty());
    CHECK(kn::composeWorker("bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4", "rig 1").empty());
    CHECK(kn::composeWorker("5HueCGU8rMjxEXxiPuD5BDku4MkFqeZyd4dZ1jvhTVqvbTLvyTJ", "rig").empty());
    CHECK(kn::classifyWorker("1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa.worker1") == kn::WorkerKind::Wallet);
    CHECK(kn::classifyWorker("1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNb.worker1") == kn::WorkerKind::InvalidWallet);
    CHECK(kn::classifyWorker("meinkonto.worker1") == kn::WorkerKind::Account);
    CHECK(kn::classifyWorker("5HueCGU8rMjxEXxiPuD5BDku4MkFqeZyd4dZ1jvhTVqvbTLvyTJ") == kn::WorkerKind::PrivateKey);
    CHECK(kn::validWorkerName("rig_1-A"));
    CHECK(!kn::validWorkerName(""));
    CHECK(!kn::validWorkerName("rig.1"));

    // --- first-setup validation ---
    kn::SetupInput good{"stratum.example.com", 3333, false,
                        "bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4", "rig1"};
    CHECK(kn::validateSetup(good).empty());
    kn::SetupInput empty{};
    CHECK(kn::validateSetup(empty).size() >= 2);
    kn::SetupInput badWallet = good;
    badWallet.wallet = "bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t5";
    CHECK(!kn::validateSetup(badWallet).empty());
    kn::SetupInput priv = good;
    priv.wallet = "5HueCGU8rMjxEXxiPuD5BDku4MkFqeZyd4dZ1jvhTVqvbTLvyTJ";
    auto privProblems = kn::validateSetup(priv);
    CHECK(privProblems.size() == 1 &&
          privProblems[0].find("privaten") != std::string::npos);
    kn::SetupInput testnetIn = good;
    testnetIn.wallet = "tb1qw508d6qejxtdg4y5r3zarvary0c5xw7kxpjzsx";
    CHECK(!kn::validateSetup(testnetIn).empty());
    kn::SetupInput badPort = good;
    badPort.port = 70000;
    CHECK(!kn::validateSetup(badPort).empty());
    CHECK(kn::needsSetup("", "x"));
    CHECK(kn::needsSetup("pool.example.com", ""));
    CHECK(!kn::needsSetup("pool.example.com", "wallet.worker"));

    if (failures) { std::printf("%d failures\n", failures); return 1; }
    std::printf("wallet_logic ok\n");
    return 0;
}
