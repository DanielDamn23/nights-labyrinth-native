// Eigener Prozess mit synthetischen Daten; startet/öffnet das Spiel nicht.
#define LABYRINTH_NATIVE_TEST
#include "depth3.cpp"
#include <cstdlib>
#include <initializer_list>

static unsigned checks;
static bool testResultActive;
static void check(bool condition, const char* message) {
    ++checks;
    if (!condition) { fprintf(stderr, "FAIL: %s\n", message); exit(1); }
}

int main(int argc, char** argv) {
    check(argc == 2, "DLL path supplied");
    // Falscher Host muss vollständig ablehnen; auch kein Spiel nötig.
    HMODULE dll = LoadLibraryA(argv[1]);
    check(dll != nullptr, "built DLL loads with Windows dependencies");
    auto init = reinterpret_cast<bool(*)()>(GetProcAddress(dll, "labyrinth_depth3_initialize"));
    check(init && !init(), "non-game executable rejected by runtime SHA-256 gate");
    auto initGateText = reinterpret_cast<bool(*)()>(GetProcAddress(dll, "labyrinth_gate_text_initialize"));
    check(initGateText && !initGateText(), "pedestal initializer also rejects a non-game executable");
    auto initFallDeath = reinterpret_cast<bool(*)()>(GetProcAddress(dll, "labyrinth_fall_death_initialize"));
    check(initFallDeath && !initFallDeath(), "fall death initializer also rejects a non-game executable");
    FreeLibrary(dll);

    auto memory = static_cast<BYTE*>(VirtualAlloc(nullptr, 0x3c14000,
        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    check(memory != nullptr, "synthetic image allocation");
    image = reinterpret_cast<uintptr_t>(memory);
    alignas(8) BYTE owner[0x98]{};
    alignas(8) BYTE player[0x1b0]{};
    alignas(8) BYTE rankOwner[0xc50]{};
    *reinterpret_cast<uintptr_t*>(image + 0x3c078d0) = reinterpret_cast<uintptr_t>(owner);
    *reinterpret_cast<uintptr_t*>(owner + 8) = reinterpret_cast<uintptr_t>(player);
    *reinterpret_cast<uintptr_t*>(image + 0x3c13258) = reinterpret_cast<uintptr_t>(rankOwner);
    const auto flagsBeforeFallTest = originalFlags;
    *reinterpret_cast<void**>(image + 0x3c115a8) = owner;
    auto* world = memory + 0x10000;
    *reinterpret_cast<void**>(image + 0x3c0f0a8) = world;
    *reinterpret_cast<void**>(world + 0x174e8) = player;
    *reinterpret_cast<void**>(owner + 0x90) = owner;
    owner[0] = 12;  // Captured level.
    owner[1] = 1;   // Fall region armed.
    *reinterpret_cast<uint32_t*>(player + 0x68) = 12;
    originalFlags = [](void* flags, uint32_t id) -> uint32_t {
        auto* context = static_cast<BYTE*>(flags);
        if (id == 7500) return 1;
        if (id == 1159064) return context[1];
        return id >= 1159060 && id < 1159064 ? (context[0] >> (id - 1159060)) & 1u : 0;
    };
    originalCreateBloodstain = [](void* manager, uint8_t suppressed) {
        auto* flags = static_cast<BYTE*>(manager);
        flags[2] = suppressed;
        ++flags[3];
        auto* data = *reinterpret_cast<BYTE**>(flags + 8);
        *reinterpret_cast<uint32_t*>(flags + 0x10) = *reinterpret_cast<uint32_t*>(data + 0x6c);
    };
    auto& carriedRunes = *reinterpret_cast<uint32_t*>(player + 0x6c);
    auto& nativeDropSeed = *reinterpret_cast<uint32_t*>(owner + 0x10);
    carriedRunes = 500;
    player[0xdb] = 0xf3;
    createFallBloodstain(owner, 1);
    check(player[0xdb] == 0xf3 && owner[2] == 1 && nativeDropSeed == 500,
          "suppressed fall leaves carried runes and the native death guard alone");
    *reinterpret_cast<void**>(owner + 0x90) = nullptr;
    createFallBloodstain(owner, 0);
    check(player[0xdb] == 0xf3 && nativeDropSeed == 500, "missing bloodstain data leaves the wallet unchanged");
    *reinterpret_cast<void**>(owner + 0x90) = owner;
    createFallBloodstain(owner, 0);
    check(player[0xdb] == 0xf2 && owner[2] == 0 && nativeDropSeed == 0,
          "armed fall seeds the bloodstain with zero carried runes and enables the native level refund");
    *reinterpret_cast<uint32_t*>(player + 0x68) = 11;
    player[0xdb] = 0xf3;
    createFallBloodstain(owner, 0);
    check(player[0xdb] == 0xf3, "second call cannot re-enable the deduction at the reduced level");
    *reinterpret_cast<uint32_t*>(player + 0x68) = 1;
    owner[0] = 1;
    carriedRunes = 500;
    createFallBloodstain(owner, 0);
    check(player[0xdb] == 0xf3 && nativeDropSeed == 0, "fall at level one forfeits the wallet without a level refund");
    owner[0] = 11;
    owner[1] = 0;
    *reinterpret_cast<uint32_t*>(player + 0x68) = 11;
    carriedRunes = 500;
    createFallBloodstain(owner, 0);
    check(player[0xdb] == 0xf3 && owner[3] == 6 && nativeDropSeed == 500,
          "ordinary death calls the original with the full wallet and unchanged guard");
    originalFlags = [](void* flags, uint32_t id) -> uint32_t {
        const auto bits = *static_cast<const BYTE*>(flags);
        switch (id) {
        case 7500: return bits & 1u;
        case 1159067: return bits & 2u;
        case 1159068: return bits & 4u;
        case 1159069: return bits & 8u;
        case 1159072: return bits & 16u;
        case 1159073: return bits & 32u;
        case 5000: return bits & 64u;
        default: return 0;
        }
    };
    owner[0] = 3;
    check(pauseFlaskRecharge(player), "Bossfight pauses recharge even before a bar appears");
    check(!pauseFlaskRecharge(owner), "room state never pauses recharge for a remote character");
    owner[0] = 5;
    check(!pauseFlaskRecharge(player), "Gauntlet without a boss bar recharges");
    for (unsigned bar : {8u, 16u, 32u, 64u}) {
        owner[0] = static_cast<BYTE>(5 | bar);
        check(pauseFlaskRecharge(player), "any active local or field boss bar pauses a Gauntlet");
        owner[0] = static_cast<BYTE>(1 | bar);
        check(!pauseFlaskRecharge(player), "boss bars in Waves and Elimination do not pause recharge");
    }
    owner[0] = 2;
    check(!pauseFlaskRecharge(player), "room flag outside an active run cannot pause recharge");
    originalUpdateFlaskRecharge = [](void* target, const void*) {
        ++*static_cast<BYTE*>(target);
    };
    owner[0] = 5 | 8 | 16;
    updateFlaskRecharge(player, nullptr);
    owner[0] = 5 | 16;
    updateFlaskRecharge(player, nullptr);
    check(player[0] == 0, "closing one of two bars does not resume recharge");
    owner[0] = 5;
    updateFlaskRecharge(player, nullptr);
    check(player[0] == 1, "the original charge timer resumes after the final bar closes");
    *reinterpret_cast<void**>(image + 0x3c115a8) = nullptr;
    *reinterpret_cast<void**>(image + 0x3c0f0a8) = nullptr;
    originalFlags = flagsBeforeFallTest;
    auto packed = reinterpret_cast<uint32_t*>(player + 0x1a0);
    *packed = 0xab00002a;
    check(getRating() == 2000, "empty table yields offline depth-3 rating");
    check(*packed == 0xab0007d0, "upper packed byte preserved by cache write");
    check(convertRating(getRating()) == 3, "getter rating converts to depth 3");
    check(getUpper(2) == 1999 && getUpper(3) == 3999 && getMaximum() == 5,
          "offline bounds and maximum agree");
    check(convertRating(999) == 1 && convertRating(1000) == 2 &&
          convertRating(3999) == 3 && convertRating(4000) == 4,
          "inclusive boundaries preserved for other ratings");
    labyrinth::Rank native[] = {{1, 99}, {2, 499}, {3, 999}, {4, 2999}, {5, 9999}};
    *reinterpret_cast<uintptr_t*>(rankOwner + 0xc40) = reinterpret_cast<uintptr_t>(native);
    *reinterpret_cast<uintptr_t*>(rankOwner + 0xc48) = reinterpret_cast<uintptr_t>(native + 5);
    check(getRating() == 500 && *packed == 0xab0001f4, "late native table changes target correctly");
    check(convertRating(getRating()) == 3 && getUpper(2) == 499 && getUpper(3) == 999,
          "native rating, depth and UI bounds agree");
    setRating(nullptr, 9000);
    check((*packed & 0xffffff) == 500, "download setter cannot replace forced local rating");
    native[2].upper = 400;
    check(getRating() == 2000, "malformed table uses fallback");
    *reinterpret_cast<uintptr_t*>(owner + 8) = 0;
    check(getRating() == 0, "uninitialized player handled");
    *reinterpret_cast<uintptr_t*>(owner + 8) = reinterpret_cast<uintptr_t>(player);

    // Echte x64-Sprünge in eigenem Speicher prüfen, inklusive Konflikt-Abbruch.
    for (const auto& site : patchSites)
        memcpy(memory + site.rva, site.bytes, site.length);
    // Synthetischer Originalpfad nach dem kopierten Präfix: Eingangs-ID
    // aus R11D zurückgeben. So beweist der Test den echten Trampolin-Rücksprung.
    const BYTE flagReturn[] = {0x44, 0x89, 0xd8, 0xc3};
    memcpy(memory + patchSites[5].rva + patchSites[5].length, flagReturn, sizeof(flagReturn));
    const size_t last = _countof(patchSites) - 1;
    memory[patchSites[last].rva] ^= 1;
    check(!install(), "unexpected existing hook rejects whole installation");
    for (size_t i = 0; i < last; ++i)
        check(!memcmp(memory + patchSites[i].rva, patchSites[i].bytes, patchSites[i].length),
              "conflict leaves every other entry untouched");
    memory[patchSites[last].rva] ^= 1;
    for (const auto& site : patchSites) {
        DWORD previous;
        check(VirtualProtect(memory + site.rva, site.length, PAGE_EXECUTE_READ, &previous) != 0,
              "synthetic code page executable and read-only");
    }
    check(install(), "all native entry-point jumps installed in synthetic image");
    for (const auto& site : patchSites) {
        MEMORY_BASIC_INFORMATION information;
        check(VirtualQuery(memory + site.rva, &information, sizeof(information)) &&
              information.Protect == PAGE_EXECUTE_READ, "code page protection restored after installation");
    }
    auto patchedGetter = reinterpret_cast<uint32_t(*)()>(memory + patchSites[0].rva);
    auto patchedSetter = reinterpret_cast<void(*)(void*, uint32_t)>(memory + patchSites[1].rva);
    auto patchedConvert = reinterpret_cast<uint32_t(*)(uint32_t)>(memory + patchSites[2].rva);
    auto patchedUpper = reinterpret_cast<uint32_t(*)(uint32_t)>(memory + patchSites[3].rva);
    auto patchedMaximum = reinterpret_cast<uint32_t(*)()>(memory + patchSites[4].rva);
    check(patchedGetter() == 2000 && patchedConvert(2000) == 3 &&
          patchedUpper(3) == 3999 && patchedMaximum() == 5, "machine-code jumps execute correctly");
    patchedSetter(nullptr, 1);
    check((*packed & 0xffffff) == 2000, "patched setter preserves forced value");
    auto patchedFlag = reinterpret_cast<FlagLookup>(memory + patchSites[5].rva);
    alignas(8) BYTE manager[64]{};
    *reinterpret_cast<uint32_t*>(manager + 0x1c) = 1000;
    for (uint32_t id : {0u, 7800u, 80370u, 80375u, 9146200u, 9146206u})
        check(patchedFlag(manager, id) == id, "non-query flags pass through original trampoline unchanged");
    for (uint32_t query = 0; query < 5; ++query)
        check(patchedFlag(manager, labyrinth::depthQueryFirst + query) == 0, "flag storage not initialized");
    const auto originalTestFlags = originalFlags;
    const FlagLookup savedRatingFlags = [](void* context, uint32_t id) -> uint32_t {
        if (id == 80377 || id == 7512) return testResultActive;
        if (id < labyrinth::ratingBaseFlag || id >= labyrinth::ratingMarkerFlag + labyrinth::ratingMarkerBits)
            return 0;
        const auto bits = *reinterpret_cast<uint32_t*>(static_cast<BYTE*>(context) + 0x20);
        return (bits >> (id - labyrinth::ratingBaseFlag)) & 1u;
    };
    auto savedFlags = reinterpret_cast<uint32_t*>(manager + 0x20);
    *reinterpret_cast<void**>(manager + 0x38) = manager;
    originalFlags = savedRatingFlags;
    check(patchedFlag(manager, labyrinth::depthQueryFirst) == 1, "unmarked save votes at Labyrinth depth 1");
    for (uint32_t depth = 1; depth <= 5; ++depth) {
        *savedFlags = labyrinth::ratingForDepth(labyrinth::offlineRanks, depth)
            | (labyrinth::ratingMarkerValue << labyrinth::ratingFlagCount);
        for (uint32_t query = 1; query <= 5; ++query)
            check(bool(patchedFlag(manager, labyrinth::depthQueryFirst + query - 1)) == (query == depth),
                  "vote reads saved Labyrinth depth independently of native rating");
        check(*packed == 0xab0007d0, "Labyrinth vote leaves native rating untouched");
    }
    originalFlags = originalTestFlags;
    alignas(8) BYTE expeditionPlayer[0x1b0]{};
    auto expeditionPacked = reinterpret_cast<uint32_t*>(expeditionPlayer + 0x1a0);
    *expeditionPacked = 0xcd000000u;
    *reinterpret_cast<uintptr_t*>(owner + 8) = reinterpret_cast<uintptr_t>(expeditionPlayer);
    check(patchedGetter() == 2000 && *expeditionPacked == 0xcd0007d0,
          "new player cache repaired consistently with UI getter");
    native[2].upper = 999;
    *expeditionPacked = 0xcd000000u;
    check(patchedGetter() == 500 && *expeditionPacked == 0xcd0001f4,
          "native getter reapplies target from live native table, not hardcoded 2000");
    MEMORY_BASIC_INFORMATION trampolineProtection;
    check(VirtualQuery(flagTrampoline, &trampolineProtection, sizeof(trampolineProtection)) &&
          trampolineProtection.Protect == PAGE_EXECUTE_READ, "original flag trampoline is executable, not writable");
    // Beide Rechner wählen ihre Tiefe unabhängig über eine lokale INI.
    wchar_t temporaryFolder[MAX_PATH], temporaryIni[MAX_PATH];
    check(GetTempPathW(_countof(temporaryFolder), temporaryFolder) != 0 &&
          GetTempFileNameW(temporaryFolder, L"nld", 0, temporaryIni) != 0, "temporary local INI created");
    *reinterpret_cast<uintptr_t*>(owner + 8) = reinterpret_cast<uintptr_t>(expeditionPlayer);
    for (uint32_t depth = 1; depth <= 5; ++depth) {
        wchar_t value[] = {static_cast<wchar_t>(L'0' + depth), 0};
        check(WritePrivateProfileStringW(L"Labyrinth", L"Depth", value, temporaryIni) != 0 &&
              readConfiguration(temporaryIni) && forcedDepth == depth, "local INI selects requested depth 1-5");
        *expeditionPacked = 0xcd000000u;
        const uint32_t target = labyrinth::ratingForDepth(native, depth);
        check(patchedGetter() == target && patchedConvert(target) == depth &&
              *expeditionPacked == (0xcd000000u | target), "native rating matches selected test depth");
    }
    for (const wchar_t* invalid : {L"0", L"6", L"4abc", L"abc"}) {
        check(WritePrivateProfileStringW(L"Labyrinth", L"Depth", invalid, temporaryIni) != 0 &&
              !readConfiguration(temporaryIni), "invalid local depth rejected");
    }
    check(WritePrivateProfileStringW(L"Labyrinth", L"Depth", L"null", temporaryIni) &&
          WritePrivateProfileStringW(L"Labyrinth", L"StartRating", L"3000", temporaryIni) &&
          readConfiguration(temporaryIni), "native mode accepts a one-time start rating");
    auto resetSyntheticHooks = [&]() {
        for (const auto& site : patchSites) {
            DWORD previous;
            check(VirtualProtect(memory + site.rva, site.length, PAGE_EXECUTE_READWRITE, &previous),
                  "synthetic code page available for native-mode test setup");
            memcpy(memory + site.rva, site.bytes, site.length);
            check(VirtualProtect(memory + site.rva, site.length, previous, &previous),
                  "restored original synthetic code before native-mode install");
        }
        VirtualFree(flagTrampoline, 0, MEM_RELEASE);
    };
    resetSyntheticHooks();
    check(install() && !memcmp(memory + patchSites[1].rva, patchSites[1].bytes, patchSites[1].length),
          "native-mode installation leaves the game's setter intact");
    *reinterpret_cast<uintptr_t*>(owner + 8) = 0;
    check(patchedGetter() == 0 && startRating == 3000, "seed waits for available player data");
    *reinterpret_cast<uintptr_t*>(owner + 8) = reinterpret_cast<uintptr_t>(expeditionPlayer);
    check(patchedGetter() == 3000 && *expeditionPacked == 0xcd000bb8, "seed writes once and preserves packed bits");
    *expeditionPacked = 0xcd000000u | 2800;
    check(patchedGetter() == 2800 && *expeditionPacked == (0xcd000000u | 2800), "getter preserves a native rating change");
    originalFlags = savedRatingFlags;
    *reinterpret_cast<uintptr_t*>(image + 0x3c115a8) = reinterpret_cast<uintptr_t>(manager);
    *reinterpret_cast<void**>(manager + 0x38) = manager;
    // Der native Wrapper tail-jumpt in den Getter. Im Test denselben
    // Rücksprungpunkt mit einem direkten CALL und ABI-Shadow-Space erzeugen.
    for (auto caller : menuRatingReturns) {
        auto entry = memory + caller - 9;
        const BYTE code[] = {0x48, 0x83, 0xec, 0x28, 0xe8, 0, 0, 0, 0, 0x48, 0x83, 0xc4, 0x28, 0xc3};
        memcpy(entry, code, sizeof(code));
        int32_t displacement = static_cast<int32_t>(patchSites[0].rva - caller);
        memcpy(entry + 5, &displacement, sizeof(displacement));
    }
    DWORD menuProtection;
    check(VirtualProtect(memory + menuRatingReturns[0] - 9,
                         menuRatingReturns[_countof(menuRatingReturns) - 1] - menuRatingReturns[0] + 14,
                         PAGE_EXECUTE_READ, &menuProtection), "synthetic menu executable");
    for (auto caller : menuRatingReturns) {
        auto menuValue = reinterpret_cast<uint32_t(*)()>(memory + caller - 9);
        *savedFlags = 225;
        check(menuValue() == 0, "uncommitted or fresh save displays zero");
        *savedFlags = 16128 | (1u << labyrinth::ratingFlagCount);
        check(menuValue() == 0, "pre-existing single marker and observed junk value rejected");
        *savedFlags = 16128 | (labyrinth::ratingMarkerValue << labyrinth::ratingFlagCount);
        check(menuValue() == 0, "out-of-range rating rejected even with valid marker");
        *savedFlags = 225 | (labyrinth::ratingMarkerValue << labyrinth::ratingFlagCount);
        check(menuValue() == 225, "menu reads the committed local rating");
    }
    for (uint32_t rating : {0u, 999u, 1000u, 1999u, 2000u, 3999u, 4000u, 5999u, 6000u, 9999u}) {
        *savedFlags = rating | (labyrinth::ratingMarkerValue << labyrinth::ratingFlagCount);
        const auto depth = labyrinth::depthForRating(labyrinth::offlineRanks, 5, rating);
        for (uint32_t query = 1; query <= 5; ++query)
            check(bool(patchedFlag(manager, labyrinth::depthQueryFirst + query - 1)) == (depth == query),
                  "persisted Labyrinth rating boundaries control host voting independently of native depth");
    }
    const auto originalTestConstructor = originalResultConstructor;
    const auto originalTestUpdate = originalResultUpdate;
    originalResultConstructor = [](void* context, void*, uint32_t rating) -> void* {
        *static_cast<uint32_t*>(context) = rating;
        return context;
    };
    originalResultUpdate = [](void* context, uint32_t rating) {
        *static_cast<uint32_t*>(context) = rating;
    };
    testResultActive = true;
    uint32_t displayed = 0;
    const uint32_t resultPairs[][2] = {{950, 1150}, {4200, 3800}};
    for (const auto& pair : resultPairs) {
        const uint32_t before = pair[0], after = pair[1];
        *savedFlags = before | (labyrinth::ratingMarkerValue << labyrinth::ratingFlagCount);
        check(patchedFlag(manager, labyrinth::resultBeforeQuery) == 1, "rating before result captured");
        *savedFlags = after | (labyrinth::ratingMarkerValue << labyrinth::ratingFlagCount);
        check(patchedFlag(manager, labyrinth::resultAfterQuery) == 1, "rating after result captured");
        check(createResult(&displayed, nullptr, 763) == &displayed && displayed == before,
              "result constructor starts at Labyrinth rating before the expedition result");
        updateResult(&displayed, 988);
        check(displayed == after, "original result animation targets updated Labyrinth rating");
    }
    testResultActive = false;
    createResult(&displayed, nullptr, 763);
    check(displayed == 763, "regular expedition result constructor passes through");
    updateResult(&displayed, 988);
    check(displayed == 988, "regular expedition result animation passes through");
    originalResultConstructor = originalTestConstructor;
    originalResultUpdate = originalTestUpdate;

    check(WritePrivateProfileStringW(L"Labyrinth", L"StartRating", L"4500", temporaryIni) &&
          readLabyrinthConfiguration(temporaryIni), "Labyrinth seed has its own INI configuration");
    uint32_t seedBits = 0;
    for (uint32_t bit = 0; bit < labyrinth::ratingFlagCount; ++bit)
        seedBits |= patchedFlag(manager, labyrinth::testRatingBits + bit) << bit;
    check(patchedFlag(manager, labyrinth::testRatingPending) == 1 && seedBits == 4500,
          "Labyrinth seed bits are available to the save event");
    check(patchedFlag(manager, labyrinth::testRatingApplied) == 0 && labyrinthTestRating == 4500,
          "seed remains pending until flags contain the requested value");
    *savedFlags = 4500 | (labyrinth::ratingMarkerValue << labyrinth::ratingFlagCount);
    check(patchedFlag(manager, labyrinth::testRatingApplied) == 1 && labyrinthTestRating == -1 &&
          readLabyrinthConfiguration(temporaryIni) && labyrinthTestRating == -1,
          "committed seed is consumed and remains inactive on restart");
    for (const wchar_t* invalid : {L"10000", L"-1", L"abc", L"4500junk"}) {
        check(WritePrivateProfileStringW(L"Labyrinth", L"StartRating", invalid, temporaryIni) &&
              readLabyrinthConfiguration(temporaryIni) && labyrinthTestRating == -1,
              "invalid Labyrinth seed ignored");
    }
    check(WritePrivateProfileStringW(L"Labyrinth", L"StartRating", L"0", temporaryIni) &&
          readLabyrinthConfiguration(temporaryIni) && labyrinthTestRating == 0,
          "zero is a valid explicit Labyrinth reset");
    labyrinthTestRating = -1;
    check(WritePrivateProfileStringW(L"Labyrinth", L"StartRating", nullptr, temporaryIni),
          "Labyrinth INI test cleanup preserves the native seed test below");
    originalFlags = originalTestFlags;
    check(patchedGetter() == 2800 && *expeditionPacked == (0xcd000000u | 2800),
          "Labyrinth menu reads leave the real rating intact");
    check(readConfiguration(temporaryIni) && startRating == -1, "consumed start rating stays cleared on restart");
    check(patchedGetter() == 2800, "native getter still reads the live rating");
    check(WritePrivateProfileStringW(L"Labyrinth", L"TraceRating", L"1", temporaryIni) &&
          readConfiguration(temporaryIni) && traceRating, "rating trace can be enabled in native mode");
    resetSyntheticHooks();
    // Synthetischer Rest des Original-Setters. Der RIP-Lesezugriff und die
    // Nullprüfung davor kommen aus dem echten, geprüften Patch-Präfix.
    const BYTE setterBody[] = {0x74, 0x16, 0x81, 0xa1, 0xa0, 1, 0, 0, 0, 0, 0, 0xff,
                               0x81, 0xe2, 0xff, 0xff, 0xff, 0, 0x09, 0x91, 0xa0, 1, 0, 0, 0xc3};
    auto setterTail = memory + patchSites[1].rva + patchSites[1].length;
    DWORD setterProtection;
    check(VirtualProtect(setterTail, sizeof(setterBody), PAGE_EXECUTE_READWRITE, &setterProtection),
          "synthetic setter body page writable for test setup");
    memcpy(setterTail, setterBody, sizeof(setterBody));
    check(VirtualProtect(setterTail, sizeof(setterBody), setterProtection, &setterProtection) && install(),
          "native trace trampoline installed");
    patchedSetter(nullptr, 538);
    check(ratingWrites == 1 && *expeditionPacked == (0xcd000000u | 538) && patchedGetter() == 538,
          "trace forwards the original write and preserves the high byte");
    check(WritePrivateProfileStringW(L"Labyrinth", L"StartRating", L"10000", temporaryIni) &&
          !readConfiguration(temporaryIni), "out-of-range start rating is rejected");
    check(DeleteFileW(temporaryIni) != 0 && readConfiguration(temporaryIni) && forcedDepth == 3,
          "missing local INI defaults to depth 3");
    check(!diagnosticFlag(manager, 7500), "ordinary game flag not consumed by diagnostics");
    check(diagnosticFlag(manager, diagnosticFirst), "missing table never blocks a diagnostic probe");
    diagnosticsLoaded = true;
    strcpy_s(diagnosticMarkers[0].kind, "warp");
    strcpy_s(diagnosticMarkers[0].detail, "common.patch.txt event=1 Area ID=15, Block ID=50, Region ID=0, Index ID=0");
    strcpy_s(diagnosticMarkers[1].kind, "map-stable");
    strcpy_s(diagnosticMarkers[1].detail, "m15_81_00_00");
    strcpy_s(diagnosticMarkers[2].kind, "map-stable");
    strcpy_s(diagnosticMarkers[2].detail, "m15_50_00_00");
    diagnosticFlag(manager, diagnosticRoleClient);
    check(!strcmp(diagnosticRole, "client"), "diagnostic role records local guest");
    diagnosticFlag(manager, diagnosticFirst);
    check(diagnosticPending == diagnosticFirst && !strcmp(diagnosticTarget, "m15_50_00_00"),
          "warp marker starts pending request with exact destination map");
    diagnosticFlag(manager, diagnosticFirst + 1);
    check(diagnosticPending == diagnosticFirst, "unrelated stable map cannot complete pending warp");
    auto sequenceBeforeOverlap = diagnosticSequence;
    diagnosticFlag(manager, diagnosticFirst);
    check(diagnosticSequence == sequenceBeforeOverlap + 2, "second pending warp logs explicit overlap");
    check(diagnosticRequest == sequenceBeforeOverlap + 1, "request references warp marker, not overlap message");
    diagnosticFlag(manager, diagnosticFirst + 2);
    check(!diagnosticPending, "matching stable map completes diagnostic request");
    check(!survivalDiagnosticFlag(manager, 7500), "survival diagnostics do not consume ordinary flags");
    survivalDiagnosticFlag(manager, survivalBegin);
    survivalDiagnosticFlag(manager, survivalCount + 1);
    survivalDiagnosticFlag(manager, survivalCount + 1);
    // Host down, loaded living guest, unloaded slot with stale HP0, empty fourth slot.
    const uint32_t sampleBits = 5u | (1u << 3) | (2u << 6);
    for (uint32_t field = 0; field < 12; ++field)
        survivalDiagnosticFlag(manager, survivalSlots + field * 2 + ((sampleBits >> field) & 1u));
    survivalDiagnosticFlag(manager, survivalCommit);
    check(survivalAvailable && survivalLatest.count == 1 && survivalLatest.bits == sampleBits,
          "raw count and all slot bits captured; identical repeated count query is harmless");
    auto savedSample = survivalLatest;
    survivalDiagnosticFlag(manager, survivalBegin + 1);
    survivalDiagnosticFlag(manager, survivalSlots + 1);
    survivalDiagnosticFlag(manager, survivalCommit);
    check(sameSurvivalState(survivalLatest, savedSample), "partial sample cannot replace last complete snapshot");
    survivalDiagnosticFlag(manager, survivalBegin);
    for (uint32_t field = 0; field < 12; ++field)
        survivalDiagnosticFlag(manager, survivalSlots + field * 2);
    survivalDiagnosticFlag(manager, survivalCommit);
    check(survivalLatest.count == -1, "unmatched player count is explicitly unknown");
    survivalDiagnosticFlag(manager, survivalBegin);
    survivalDiagnosticFlag(manager, survivalCount + 1);
    survivalDiagnosticFlag(manager, survivalCount + 2);
    check(survivalCollecting.count == -2, "conflicting count probes explicitly inconsistent");
    survivalCollectingActive = false;
    diagnosticsLoaded = false;
    resetSyntheticHooks();
    check(install(true), "pedestal and fall death bridges install");
    for (size_t i = 0; i < _countof(patchSites); ++i) {
        if (i != 5 && i != 8 && i != 9)
            check(!memcmp(memory + patchSites[i].rva, patchSites[i].bytes, patchSites[i].length),
                  "pedestal-only installation preserves other entry points");
    }
    gateTextReadyFlag = 0;
    check(!patchedFlag(manager, labyrinth::gateTextReady), "pedestal flag is off before text is ready");
    gateTextReadyFlag = 1;
    check(patchedFlag(manager, labyrinth::gateTextReady) == 1, "pedestal flag is on when text is ready");
    check(patchedFlag(manager, labyrinth::depthQueryFirst) == labyrinth::depthQueryFirst &&
          patchedFlag(manager, labyrinth::resultBeforeQuery) == labyrinth::resultBeforeQuery,
          "pedestal-only flag hook forwards depth and result queries to the game");
    audioDiagnosticsOnly = true;
    check(patchedFlag(manager, diagnosticRoleClient) == 1 && !strcmp(diagnosticRole, "client"),
          "audio-only bridge accepts diagnostic role probes");
    check(patchedFlag(manager, diagnosticFirst) == 1, "audio-only bridge accepts no-op marker without table");
    check(patchedFlag(manager, labyrinth::depthQueryFirst) == labyrinth::depthQueryFirst &&
          patchedFlag(manager, labyrinth::resultBeforeQuery) == labyrinth::resultBeforeQuery &&
          patchedFlag(manager, 7500) == 7500,
          "audio-only bridge preserves depth, result and gameplay flags");
    audioDiagnosticsOnly = false;
    resetSyntheticHooks();
    check(install(true, true), "fall-death-only bridge installs");
    for (size_t i = 0; i < _countof(patchSites); ++i) {
        const auto& site = patchSites[i];
        const bool unchanged = !memcmp(memory + site.rva, site.bytes, site.length);
        check(unchanged == (i != 8 && i != 9), "gameplay-only profile patches only bloodstains and recharge");
    }
    VirtualFree(memory, 0, MEM_RELEASE);
    printf("PASS: %u native integration checks (no game process)\n", checks);
    return 0;
}
