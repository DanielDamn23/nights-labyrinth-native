#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <wtsapi32.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <cstring>
#include <cwchar>
#include <intrin.h>
#include "depth_rules.h"
// Automatisch aus der hashgeprüften lokalen EXE erzeugt; nur unter build/.
#include "depth3_version.h"

namespace {
HMODULE self;
uintptr_t image;
HANDLE logFile = INVALID_HANDLE_VALUE;
SRWLOCK logLock = SRWLOCK_INIT;
volatile LONG lastRating = -1;
volatile LONG lastLabyrinthRating = -1;
volatile LONG tableMode = -1;
volatile LONG firstWrite = 0;
volatile LONG cacheCorrections = 0;
volatile LONG reportedDepth = 0;
using FlagLookup = uint32_t(__fastcall*)(void*, uint32_t);
using RatingSetter = void(__fastcall*)(void*, uint32_t);
FlagLookup originalFlags;
RatingSetter originalRatingSetter;
using ResultConstructor = void*(__fastcall*)(void*, void*, uint32_t);
using ResultUpdate = void(__fastcall*)(void*, uint32_t);
using CreateBloodstain = void(__fastcall*)(void*, uint8_t);
using UpdateFlaskRecharge = void(__fastcall*)(void*, const void*);
ResultConstructor originalResultConstructor;
ResultUpdate originalResultUpdate;
CreateBloodstain originalCreateBloodstain;
UpdateFlaskRecharge originalUpdateFlaskRecharge;
void* flagTrampoline;
bool initialized;
uint32_t forcedDepth = 3;
bool traceRating = false;
volatile LONG ratingWrites = 0;
volatile LONG startRating = -1;
wchar_t configurationPath[32768];
SRWLOCK seedLock = SRWLOCK_INIT;
LONG labyrinthTestRating = -1;
wchar_t labyrinthRatingPath[32768];
struct ResultRating { uint32_t before; uint32_t after; bool started; bool complete; };
ResultRating resultRating{};
SRWLOCK labyrinthLock = SRWLOCK_INIT;
volatile LONG gateTextReadyFlag = 0;

void log(const char* format, ...) {
    if (logFile == INVALID_HANDLE_VALUE) return;
    char text[2048];
    SYSTEMTIME time;
    GetLocalTime(&time);
    int offset = sprintf_s(text, "%02u:%02u:%02u ", time.wHour, time.wMinute, time.wSecond);
    va_list args;
    va_start(args, format);
    vsnprintf_s(text + offset, sizeof(text) - offset, _TRUNCATE, format, args);
    va_end(args);
    strcat_s(text, "\r\n");
    AcquireSRWLockExclusive(&logLock);
    DWORD written;
    WriteFile(logFile, text, static_cast<DWORD>(strlen(text)), &written, nullptr);
    FlushFileBuffers(logFile);
    ReleaseSRWLockExclusive(&logLock);
}

void openLog() {
    wchar_t path[32768];
    DWORD length = GetModuleFileNameW(self, path, _countof(path));
    if (!length || length >= _countof(path)) return;
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash) return;
    wchar_t host[MAX_PATH];
    GetModuleFileNameW(nullptr, host, _countof(host));
    const wchar_t* hostName = wcsrchr(host, L'\\');
    const bool testHost = hostName && _wcsicmp(hostName + 1, L"test-depth3.exe") == 0;
    wcscpy_s(slash + 1, _countof(path) - (slash + 1 - path),
             testHost ? L"selftest.log" : L"labyrinth-depth3.log");
    logFile = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

bool readConfiguration(const wchar_t* path) {
    wchar_t value[32];
    traceRating = GetPrivateProfileIntW(L"Labyrinth", L"TraceRating", 0, path) == 1;
    GetPrivateProfileStringW(L"Labyrinth", L"Depth", L"3", value, _countof(value), path);
    startRating = -1;
    if (_wcsicmp(value, L"null") == 0) {
        forcedDepth = 0;
        GetPrivateProfileStringW(L"Labyrinth", L"StartRating", L"", value, _countof(value), path);
        if (*value) {
            if (wcsspn(value, L"0123456789") != wcslen(value) || wcslen(value) > 4 ||
                wcscpy_s(configurationPath, path)) {
                log("DISABLED: StartRating must be an integer from 0 through 9999");
                return false;
            }
            startRating = static_cast<LONG>(wcstoul(value, nullptr, 10));
        }
        log("native rating mode; one-time start rating=%ld (-1 means none)", startRating);
        return true;
    }
    if (wcslen(value) != 1 || value[0] < L'1' || value[0] > L'5') {
        log("DISABLED: labyrinth-depth.ini [Labyrinth] Depth must be null or 1 through 5");
        return false;
    }
    forcedDepth = value[0] - L'0';
    log("local test depth=%u (labyrinth-depth.ini; restart required for changes)", forcedDepth);
    return true;
}

bool readLabyrinthConfiguration(const wchar_t* path) {
    wchar_t value[32];
    labyrinthTestRating = -1;
    if (wcscpy_s(labyrinthRatingPath, path)) return false;
    GetPrivateProfileStringW(L"Labyrinth", L"StartRating", L"null", value, _countof(value), path);
    if (_wcsicmp(value, L"null") == 0) return true;
    if (!*value || wcslen(value) > 4 || wcsspn(value, L"0123456789") != wcslen(value)) {
        log("Labyrinth test rating ignored: StartRating must be null or 0 through 9999");
        return true;
    }
    labyrinthTestRating = static_cast<LONG>(wcstoul(value, nullptr, 10));
    log("Labyrinth one-time test rating=%ld; waiting for Roundtable save event", labyrinthTestRating);
    return true;
}

bool loadConfiguration() {
    wchar_t path[32768];
    DWORD length = GetModuleFileNameW(self, path, _countof(path));
    if (!length || length >= _countof(path)) return false;
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash) return false;
    if (wcscpy_s(slash + 1, _countof(path) - (slash + 1 - path), L"labyrinth-depth.ini")) return false;
    if (!readConfiguration(path)) return false;
    if (wcscpy_s(slash + 1, _countof(path) - (slash + 1 - path), L"labyrinth-rating.ini")) return false;
    return readLabyrinthConfiguration(path);
}

bool executableMatches() {
    wchar_t path[32768];
    DWORD length = GetModuleFileNameW(nullptr, path, _countof(path));
    if (!length || length >= _countof(path)) return false;
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    BYTE digest[32], buffer[65536];
    bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0;
    if (ok) ok = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    while (ok) {
        DWORD lengthRead = 0;
        if (!ReadFile(file, buffer, sizeof(buffer), &lengthRead, nullptr)) { ok = false; break; }
        if (!lengthRead) break;
        ok = BCryptHashData(hash, buffer, lengthRead, 0) >= 0;
    }
    if (ok) ok = BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    CloseHandle(file);
    return ok && memcmp(digest, expectedExeHash, sizeof(digest)) == 0;
}

struct Ranks {
    labyrinth::Rank values[32];
    size_t count;
};

// Kopie statt fremde Engine-Container zu ersetzen. Zugriffe auch während
// Initialisierung/Profilwechsel gegen fehlende Objekte absichern.
Ranks readRanks() {
    Ranks result{};
    bool native = false;
    __try {
        uintptr_t owner = *reinterpret_cast<uintptr_t*>(image + 0x3c13258);
        if (owner) {
            uintptr_t begin = *reinterpret_cast<uintptr_t*>(owner + 0xc40);
            uintptr_t end = *reinterpret_cast<uintptr_t*>(owner + 0xc48);
            if (begin && end > begin && (end - begin) % sizeof(labyrinth::Rank) == 0 &&
                end - begin <= sizeof(result.values)) {
                result.count = (end - begin) / sizeof(labyrinth::Rank);
                memcpy(result.values, reinterpret_cast<void*>(begin), end - begin);
                native = labyrinth::validRanks(result.values, result.count) &&
                    (!forcedDepth || (result.count >= forcedDepth &&
                     labyrinth::ratingForDepth(result.values, forcedDepth) <= 9999));
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { native = false; }
    if (!native) {
        result.count = _countof(labyrinth::offlineRanks);
        memcpy(result.values, labyrinth::offlineRanks, sizeof(labyrinth::offlineRanks));
    }
    LONG mode = native ? 1 : 0;
    if (InterlockedExchange(&tableMode, mode) != mode)
        log("rank table: %s (%zu entries)", native ? "native" : "local offline test fallback", result.count);
    return result;
}

struct PersonalRating { uint32_t value; bool available; };

LONG exchangeRating(volatile LONG* packed, uint32_t target) {
    LONG before = InterlockedCompareExchange(packed, 0, 0);
    for (;;) {
        LONG after = static_cast<LONG>((static_cast<uint32_t>(before) & 0xff000000u) | target);
        LONG observed = InterlockedCompareExchange(packed, after, before);
        if (observed == before) return before;
        before = observed;
    }
}

void applyStartRating(volatile LONG* packed) {
    if (InterlockedCompareExchange(&startRating, -1, -1) < 0) return;
    AcquireSRWLockExclusive(&seedLock);
    __try {
        LONG target = InterlockedCompareExchange(&startRating, -1, -1);
        if (target < 0) return;
        if (!WritePrivateProfileStringW(L"Labyrinth", L"StartRating", nullptr, configurationPath)) {
            log("start rating skipped: could not clear one-time StartRating from INI");
            return;
        }
        LONG before = exchangeRating(packed, static_cast<uint32_t>(target));
        log("one-time start rating: %u -> %ld; native rating writes enabled", before & 0xffffffu, target);
    } __finally {
        InterlockedExchange(&startRating, -1);
        ReleaseSRWLockExclusive(&seedLock);
    }
}

PersonalRating readPersonalRating() {
    __try {
        uintptr_t owner = *reinterpret_cast<uintptr_t*>(image + 0x3c078d0);
        if (!owner) return {};
        uintptr_t player = *reinterpret_cast<uintptr_t*>(owner + 8);
        if (!player) return {};
        auto packed = reinterpret_cast<volatile LONG*>(player + 0x1a0);
        applyStartRating(packed);
        LONG rating = InterlockedCompareExchange(packed, 0, 0) & 0xffffff;
        LONG previous = InterlockedExchange(&lastRating, rating);
        if (previous != rating) log("native personal rating=%ld (previous observed=%ld)", rating, previous);
        return {static_cast<uint32_t>(rating), true};
    } __except (EXCEPTION_EXECUTE_HANDLER) { return {}; }
}

PersonalRating forceRating() {
    Ranks ranks = readRanks();
    uint32_t target = labyrinth::ratingForDepth(ranks.values, forcedDepth);
    __try {
        uintptr_t owner = *reinterpret_cast<uintptr_t*>(image + 0x3c078d0);
        if (!owner) return {};
        uintptr_t player = *reinterpret_cast<uintptr_t*>(owner + 8);
        if (!player) return {};
        auto packed = reinterpret_cast<volatile LONG*>(player + 0x1a0);
        LONG before = exchangeRating(packed, target);
        if (!InterlockedExchange(&firstWrite, 1))
            log("first cache write: original rating=%u, forced=%u, depth=%u; native save paths may persist this value",
                static_cast<uint32_t>(before) & 0xffffffu, target, forcedDepth);
        else if ((static_cast<uint32_t>(before) & 0xffffffu) != target &&
                 InterlockedIncrement(&cacheCorrections) <= 8)
            log("rating override reapplied: cached=%u, forced=%u, player=%p",
                static_cast<uint32_t>(before) & 0xffffffu, target, reinterpret_cast<void*>(player));
        if (InterlockedExchange(&lastRating, static_cast<LONG>(target)) != static_cast<LONG>(target))
            log("personal rating=%u -> depth=%u (upper=%u)", target, forcedDepth, ranks.values[forcedDepth - 1].upper);
        return {target, true};
    } __except (EXCEPTION_EXECUTE_HANDLER) { return {}; }
}

uint32_t readFlagValue(void* manager, uint32_t base, uint32_t count) {
    uint32_t value = 0;
    for (uint32_t bit = 0; bit < count; ++bit) {
        if (originalFlags(manager, base + bit)) value |= 1u << bit;
    }
    return value;
}

void prepareFallBloodstain() {
    __try {
        auto* flags = *reinterpret_cast<void**>(image + 0x3c115a8);
        if (!flags || !originalFlags(flags, 7500) || !originalFlags(flags, 1159064)) return;
        const auto before = readFlagValue(flags, 1159060, 4);
        if (before == 0) return;

        // Check the same three inputs as native bloodstain creation before
        // changing the wallet. The engine consumes the wallet on this path.
        auto* world = *reinterpret_cast<BYTE**>(image + 0x3c0f0a8);
        if (!world || !*reinterpret_cast<void**>(world + 0x174e8)) return;
        auto* gameData = *reinterpret_cast<BYTE**>(image + 0x3c078d0);
        if (!gameData || !*reinterpret_cast<void**>(gameData + 0x90)) return;
        auto* player = *reinterpret_cast<BYTE**>(gameData + 8);
        // The original routine lowers the level immediately. A second call
        // during the same fall must not re-enable the native deduction.
        if (!player || *reinterpret_cast<uint32_t*>(player + 0x68) != before) return;

        // Native creation copies this amount into the stain, then adds the
        // actual cost of each lost level. Start that calculation at zero.
        *reinterpret_cast<uint32_t*>(player + 0x6c) = 0;
        if (before > 1) player[0xdb] &= 0xfe;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        log("Fall death: could not read local death state");
    }
}

void __fastcall createFallBloodstain(void* manager, uint8_t suppressBloodstain) {
    if (!suppressBloodstain) prepareFallBloodstain();
    originalCreateBloodstain(manager, suppressBloodstain);
}

bool pauseFlaskRecharge(void* player) {
    __try {
        const auto* world = *reinterpret_cast<BYTE**>(image + 0x3c0f0a8);
        if (!world || *reinterpret_cast<void* const*>(world + 0x174e8) != player) return false;
        auto* flags = *reinterpret_cast<void**>(image + 0x3c115a8);
        if (!flags || !originalFlags(flags, 7500)) return false;
        // Keep in sync with the local flags emitted by labyrinth_flask.py.
        if (originalFlags(flags, 1159067)) return true;
        if (!originalFlags(flags, 1159068)) return false;
        constexpr uint32_t barFlags[] = {1159069, 1159072, 1159073, 5000};
        for (uint32_t bar : barFlags) {
            if (originalFlags(flags, bar)) return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void __fastcall updateFlaskRecharge(void* player, const void* frameTime) {
    if (!pauseFlaskRecharge(player)) originalUpdateFlaskRecharge(player, frameTime);
}

#include "warp_diagnostics.h"
#include "survival_diagnostics.h"
#include "rune_diagnostics.h"
#ifndef LABYRINTH_NATIVE_TEST
#include "forsaken_hollows.h"
#endif

PersonalRating readSavedLabyrinthRating(void* flags) {
    __try {
        auto manager = static_cast<BYTE*>(flags);
        if (!manager || !*reinterpret_cast<uint32_t*>(manager + 0x1c) ||
            !*reinterpret_cast<void**>(manager + 0x38)) return {};
        const auto marker = readFlagValue(manager, labyrinth::ratingMarkerFlag, labyrinth::ratingMarkerBits);
        uint32_t rating = marker == labyrinth::ratingMarkerValue
            ? readFlagValue(manager, labyrinth::ratingBaseFlag, labyrinth::ratingFlagCount) : 0;
        if (rating > 9999) rating = 0;
        if (InterlockedExchange(&lastLabyrinthRating, static_cast<LONG>(rating)) != static_cast<LONG>(rating))
            log("Labyrinth menu rating=%u (local save flags)", rating);
        return {rating, true};
    } __except (EXCEPTION_EXECUTE_HANDLER) { return {}; }
}

ResultRating readResultRating() {
    AcquireSRWLockShared(&labyrinthLock);
    ResultRating result = resultRating;
    ReleaseSRWLockShared(&labyrinthLock);
    return result;
}

bool recordResultRating(void* manager, bool completed) {
    const auto rating = readSavedLabyrinthRating(manager);
    if (!rating.available) return false;
    AcquireSRWLockExclusive(&labyrinthLock);
    if (completed) {
        resultRating.after = rating.value;
        resultRating.complete = resultRating.started;
    } else {
        resultRating = {rating.value, rating.value, true, false};
    }
    ReleaseSRWLockExclusive(&labyrinthLock);
    return true;
}

bool labyrinthResultActive() {
    __try {
        void* manager = *reinterpret_cast<void**>(image + 0x3c115a8);
        return manager && originalFlags(manager, 80377) &&
            (originalFlags(manager, 7512) || originalFlags(manager, 7519));
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void* __fastcall createResult(void* context, void* movie, uint32_t rating) {
    if (labyrinthResultActive()) {
        const auto snapshot = readResultRating();
        const auto saved = readSavedLabyrinthRating(*reinterpret_cast<void**>(image + 0x3c115a8));
        rating = snapshot.started ? snapshot.before : saved.value;
    }
    return originalResultConstructor(context, movie, rating);
}

void __fastcall updateResult(void* context, uint32_t rating) {
    if (labyrinthResultActive()) {
        const auto snapshot = readResultRating();
        const auto saved = readSavedLabyrinthRating(*reinterpret_cast<void**>(image + 0x3c115a8));
        rating = snapshot.complete ? snapshot.after : saved.value;
    }
    originalResultUpdate(context, rating);
}

uint32_t __fastcall getRating() {
    const auto caller = reinterpret_cast<uintptr_t>(_ReturnAddress()) - image;
    for (auto menuCaller : menuRatingReturns) {
        if (caller == menuCaller) {
            // CSEventFlagMan-Singleton wie im nativen IsEventFlag-Pfad.
            return readSavedLabyrinthRating(*reinterpret_cast<void**>(image + 0x3c115a8)).value;
        }
    }
    return (forcedDepth ? forceRating() : readPersonalRating()).value;
}
void __fastcall setRating(void*, uint32_t) { forceRating(); }

void __fastcall traceRatingWrite(void* context, uint32_t rating) {
    if (InterlockedIncrement(&ratingWrites) <= 48) {
        void* caller = _ReturnAddress();
        void* module = nullptr;
        if (RtlPcToFileHeader(caller, &module)) {
            wchar_t name[MAX_PATH]{};
            GetModuleFileNameW(static_cast<HMODULE>(module), name, _countof(name));
            const wchar_t* basename = wcsrchr(name, L'\\');
            log("native rating setter: value=%u caller=%ls+0x%llx", rating,
                basename ? basename + 1 : name,
                reinterpret_cast<uintptr_t>(caller) - reinterpret_cast<uintptr_t>(module));
        } else {
            log("native rating setter: value=%u caller=%p (no image)", rating, caller);
        }
    }
    originalRatingSetter(context, rating);
}
uint32_t __fastcall convertRating(uint32_t rating) {
    Ranks ranks = readRanks();
    return labyrinth::depthForRating(ranks.values, ranks.count, rating);
}
uint32_t __fastcall getUpper(uint32_t depth) {
    Ranks ranks = readRanks();
    return labyrinth::upperForDepth(ranks.values, ranks.count, depth);
}
uint32_t __fastcall getMaximum() {
    Ranks ranks = readRanks();
    return ranks.values[ranks.count - 1].depth;
}

uint32_t __fastcall getFlag(void* manager, uint32_t id) {
    if (survivalDiagnosticFlag(manager, id)) return 1;
    if (runeDiagnosticFlag(manager, id)) return 1;
    if (diagnosticFlag(manager, id)) return 1;
    if (id == labyrinth::gateTextReady) return gateTextReadyFlag != 0;
    if (id == labyrinth::resultBeforeQuery || id == labyrinth::resultAfterQuery)
        return recordResultRating(manager, id == labyrinth::resultAfterQuery);
    if (id >= labyrinth::testRatingPending && id <= labyrinth::testRatingApplied) {
        AcquireSRWLockExclusive(&labyrinthLock);
        const LONG target = labyrinthTestRating;
        uint32_t answer = 0;
        if (target >= 0) {
            if (id == labyrinth::testRatingPending) {
                answer = readSavedLabyrinthRating(manager).available;
            } else if (id == labyrinth::testRatingApplied) {
                const auto saved = readSavedLabyrinthRating(manager);
                if (saved.available && saved.value == static_cast<uint32_t>(target) &&
                    readFlagValue(manager, labyrinth::ratingMarkerFlag, labyrinth::ratingMarkerBits)
                        == labyrinth::ratingMarkerValue &&
                    WritePrivateProfileStringW(L"Labyrinth", L"StartRating", L"null", labyrinthRatingPath)) {
                    labyrinthTestRating = -1;
                    resultRating = {};
                    answer = 1;
                    log("Labyrinth test rating=%ld saved to local flags; INI consumed", target);
                }
            } else {
                answer = (static_cast<uint32_t>(target) >> (id - labyrinth::testRatingBits)) & 1u;
            }
        } else if (id == labyrinth::testRatingApplied) {
            answer = 1;
        }
        ReleaseSRWLockExclusive(&labyrinthLock);
        return answer;
    }
    if (id >= labyrinth::depthQueryFirst && id < labyrinth::depthQueryFirst + labyrinth::depthQueryCount) {
        const PersonalRating rating = readSavedLabyrinthRating(manager);
        const uint32_t depth = rating.available
            ? labyrinth::depthForRating(labyrinth::offlineRanks, _countof(labyrinth::offlineRanks), rating.value)
            : 0;
        if (InterlockedExchange(&reportedDepth, static_cast<LONG>(depth)) != static_cast<LONG>(depth))
            log("host depth query: Labyrinth depth=%u (virtual flags %u-%u)", depth,
                labyrinth::depthQueryFirst, labyrinth::depthQueryFirst + labyrinth::depthQueryCount - 1);
        return depth != 0 && id - labyrinth::depthQueryFirst + 1 == depth;
    }
    // Sämtliche echten Spiel- und Netzwerkflags unverändert an den Originalcode.
    return originalFlags(manager, id);
}

bool audioDiagnosticsOnly = false;
uint32_t __fastcall getGateTextFlag(void* manager, uint32_t id) {
    if (audioDiagnosticsOnly) {
        if (survivalDiagnosticFlag(manager, id) || runeDiagnosticFlag(manager, id) || diagnosticFlag(manager, id)) return 1;
        return originalFlags(manager, id);
    }
    if (id == labyrinth::gateTextReady) return gateTextReadyFlag != 0;
    return originalFlags(manager, id);
}

// ---------------------------------------------------------------------------------------------------------------
// Podest-Text per DLL (Nutzer, 12.11.2026). Der Generator legt je Tor einen Platzhaltertext in CL_MenuText an
// (Markierung LBXGATE<n># + Füllzeichen, feste Länge). Diese DLL sucht die Platzhalter nach dem Laden im Speicher
// (keine Codeadressen, also unabhängig von Spielversionen), liest die lokalen Tor-Flags (angezeigter Raum, Modifier)
// und schreibt „Raumname – Typ / Modifier“ hinein. Daten: labyrinth-gate-text.tsv neben der DLL.
// ---------------------------------------------------------------------------------------------------------------
struct GateRoom { uint32_t number; wchar_t name[96]; wchar_t type[80]; };   // Typ samt <font color>-Tag
struct GateText {
    uint32_t showBase, roomBits, modBase, modCount, mystery, capacity;
    wchar_t markers[3][32];
    wchar_t mysteryName[64];
    GateRoom rooms[160];
    uint32_t roomCount;
    wchar_t mods[24][96];
    wchar_t* slots[3][8];
    uint32_t slotCount[3];
    wchar_t last[3][640];
};
GateText* gateText;

void copyField(wchar_t* target, size_t size, const wchar_t* source, size_t length) {
    size_t n = length < size - 1 ? length : size - 1;
    // \n im Datensatz steht für einen Zeilenumbruch.
    size_t out = 0;
    for (size_t i = 0; i < n && out < size - 1; ++i) {
        if (source[i] == L'\\' && i + 1 < n && source[i + 1] == L'n') { target[out++] = L'\n'; ++i; }
        else target[out++] = source[i];
    }
    target[out] = 0;
}

bool loadGateText() {
    wchar_t path[32768];
    DWORD length = GetModuleFileNameW(self, path, _countof(path));
    if (!length || length >= _countof(path)) return false;
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash || wcscpy_s(slash + 1, _countof(path) - (slash + 1 - path), L"labyrinth-gate-text.tsv")) return false;
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 4 * 1024 * 1024) { CloseHandle(file); return false; }
    char* bytes = static_cast<char*>(VirtualAlloc(nullptr, static_cast<SIZE_T>(size.QuadPart) + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    DWORD read = 0;
    BOOL ok = bytes && ReadFile(file, bytes, static_cast<DWORD>(size.QuadPart), &read, nullptr) && read == size.QuadPart;
    CloseHandle(file);
    if (!ok) { if (bytes) VirtualFree(bytes, 0, MEM_RELEASE); return false; }
    int wide = MultiByteToWideChar(CP_UTF8, 0, bytes, static_cast<int>(read), nullptr, 0);
    wchar_t* text = static_cast<wchar_t*>(VirtualAlloc(nullptr, (static_cast<SIZE_T>(wide) + 1) * sizeof(wchar_t), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    gateText = static_cast<GateText*>(VirtualAlloc(nullptr, sizeof(GateText), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!text || !gateText) return false;
    MultiByteToWideChar(CP_UTF8, 0, bytes, static_cast<int>(read), text, wide);
    text[wide] = 0;
    VirtualFree(bytes, 0, MEM_RELEASE);
    for (wchar_t* line = text; line && *line;) {
        wchar_t* end = wcschr(line, L'\n');
        if (end) *end = 0;
        wchar_t* field[8]{};
        size_t fields = 0;
        for (wchar_t* cursor = line; cursor && fields < 8;) {
            field[fields++] = cursor;
            wchar_t* tab = wcschr(cursor, L'\t');
            if (tab) { *tab = 0; cursor = tab + 1; } else cursor = nullptr;
        }
        if (fields >= 7 && !wcscmp(field[0], L"CONFIG")) {
            // CONFIG <angezeigter Raum> <Raum-Bits> <Modifier-Flags> <Modifier-Anzahl> <Mystery-Wert> <Platzhalterlänge>
            gateText->showBase = wcstoul(field[1], nullptr, 10);
            gateText->roomBits = wcstoul(field[2], nullptr, 10);
            gateText->modBase = wcstoul(field[3], nullptr, 10);
            gateText->modCount = wcstoul(field[4], nullptr, 10);
            gateText->mystery = wcstoul(field[5], nullptr, 10);
            gateText->capacity = wcstoul(field[6], nullptr, 10);
        } else if (fields >= 3 && !wcscmp(field[0], L"MARKER")) {
            uint32_t gate = wcstoul(field[1], nullptr, 10);
            if (gate >= 1 && gate <= 3) copyField(gateText->markers[gate - 1], _countof(gateText->markers[gate - 1]), field[2], wcslen(field[2]));
        } else if (fields >= 2 && !wcscmp(field[0], L"MYSTERY")) {
            copyField(gateText->mysteryName, _countof(gateText->mysteryName), field[1], wcslen(field[1]));
        } else if (fields >= 4 && !wcscmp(field[0], L"ROOM") && gateText->roomCount < _countof(gateText->rooms)) {
            auto& room = gateText->rooms[gateText->roomCount++];
            room.number = wcstoul(field[1], nullptr, 10);
            copyField(room.name, _countof(room.name), field[2], wcslen(field[2]));
            copyField(room.type, _countof(room.type), field[3], wcslen(field[3]));
        } else if (fields >= 3 && !wcscmp(field[0], L"MOD")) {
            uint32_t index = wcstoul(field[1], nullptr, 10);
            if (index < _countof(gateText->mods)) copyField(gateText->mods[index], _countof(gateText->mods[index]), field[2], wcslen(field[2]));
        }
        line = end ? end + 1 : nullptr;
    }
    VirtualFree(text, 0, MEM_RELEASE);
    return gateText->roomBits && gateText->modCount && gateText->modCount <= _countof(gateText->mods);
}

struct ScanStats { uint64_t bytes; uint32_t regions; uint32_t wideHits; uint32_t asciiHits; DWORD hitProtect; };

void scanRegion(const MEMORY_BASIC_INFORMATION& info, ScanStats& stats, const size_t* markerLength) {
    // Schnelle Suche: memchr nach 'L', danach Vergleich „L\0B\0X\0G\0“ (UTF-16) bzw. „LBXG“ (ASCII, nur Diagnose).
    const auto* base = static_cast<const unsigned char*>(info.BaseAddress);
    const size_t size = info.RegionSize;
    __try {
        for (const unsigned char* at = base; at + 32 < base + size;) {
            at = static_cast<const unsigned char*>(memchr(at, 'L', static_cast<size_t>(base + size - 32 - at)));
            if (!at) break;
            if (!memcmp(at, "LBXG", 4)) ++stats.asciiHits;
            if (!memcmp(at, "L\0B\0X\0G\0", 8) && !((at - base) & 1)) {
                auto* text = reinterpret_cast<wchar_t*>(const_cast<unsigned char*>(at));
                const size_t room = static_cast<size_t>(base + size - at) / sizeof(wchar_t);
                for (int gate = 0; gate < 3; ++gate) {
                    if (markerLength[gate] + 2 < room && !wmemcmp(text, gateText->markers[gate], markerLength[gate])) {
                        ++stats.wideHits;
                        stats.hitProtect = info.Protect;
                        // Nur echte Platzhalter: Markierung, danach Füllpunkte (nicht die eigene Markierungstabelle).
                        if (text[markerLength[gate]] == L'.' && text[markerLength[gate] + 1] == L'.' &&
                            gateText->slotCount[gate] < _countof(gateText->slots[gate]))
                            gateText->slots[gate][gateText->slotCount[gate]++] = text;
                    }
                }
            }
            ++at;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void scanForPlaceholders(ScanStats& stats) {
    // Privater Speicher (Heap, dort liegen geladene Texte), lesbar, auch schreibgeschützt (Nutzertest 12.11.2026:
    // nur beschreibbar → nicht gefunden; Zeichen für Zeichen über ~9 GB → nie fertig).
    size_t markerLength[3];
    for (int gate = 0; gate < 3; ++gate) markerLength[gate] = wcslen(gateText->markers[gate]);
    MEMORY_BASIC_INFORMATION info;
    for (uintptr_t address = 0x10000; address < 0x7ffffffeffffULL;) {
        if (!VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info))) break;
        const uintptr_t next = reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
        const DWORD protect = info.Protect & 0xff;
        const bool readable = protect == PAGE_READWRITE || protect == PAGE_EXECUTE_READWRITE || protect == PAGE_READONLY ||
                              protect == PAGE_WRITECOPY || protect == PAGE_EXECUTE_READ || protect == PAGE_EXECUTE_WRITECOPY;
        const bool own = reinterpret_cast<BYTE*>(info.BaseAddress) <= reinterpret_cast<BYTE*>(gateText) &&
                         reinterpret_cast<BYTE*>(gateText) < reinterpret_cast<BYTE*>(info.BaseAddress) + info.RegionSize;
        if (info.State == MEM_COMMIT && info.Type == MEM_PRIVATE && !(info.Protect & PAGE_GUARD) && readable && !own) {
            ++stats.regions;
            stats.bytes += info.RegionSize;
            scanRegion(info, stats, markerLength);
        }
        address = next > address ? next : address + 0x1000;
    }
}

bool writeSlot(wchar_t* slot, const wchar_t* text, size_t length) {
    // Platzhalter kann schreibgeschützt liegen: kurz beschreibbar machen.
    DWORD previous;
    if (!VirtualProtect(slot, (length + 1) * sizeof(wchar_t), PAGE_READWRITE, &previous)) return false;
    memcpy(slot, text, (length + 1) * sizeof(wchar_t));
    DWORD ignored;
    VirtualProtect(slot, (length + 1) * sizeof(wchar_t), previous, &ignored);
    return true;
}

void appendText(wchar_t* target, size_t size, const wchar_t* source) {
    wcsncat_s(target, size, source, _TRUNCATE);
}

void composeGate(void* manager, int gate, wchar_t* out, size_t size) {
    out[0] = 0;
    const uint32_t show = readFlagValue(manager, gateText->showBase + gate * gateText->roomBits, gateText->roomBits);
    if (!show) return;
    wchar_t mods[480] = L"";
    for (uint32_t index = 0; index < gateText->modCount; ++index) {
        if (originalFlags(manager, gateText->modBase + gate * gateText->modCount + index)) {
            if (mods[0]) appendText(mods, _countof(mods), L"   ");
            appendText(mods, _countof(mods), gateText->mods[index]);
        }
    }
    const wchar_t* name = nullptr;
    const wchar_t* type = nullptr;
    if (show == gateText->mystery) name = gateText->mysteryName;
    for (uint32_t i = 0; !name && i < gateText->roomCount; ++i)
        if (gateText->rooms[i].number == show) { name = gateText->rooms[i].name; type = gateText->rooms[i].type; }
    if (!name) return;
    appendText(out, size, name);
    // Zeile 1 „Raumname - Missionstyp“ (Typ blau, Farbe im Datensatz), Zeile 2 Modifier. Der Hinweis zeigt nur zwei
    // Zeilen; eine dritte fiel im Spiel weg (Nutzertest 12.11.2026).
    if (type) { appendText(out, size, L" - "); appendText(out, size, type); }
    if (mods[0]) { appendText(out, size, L"\n"); appendText(out, size, mods); }
}

DWORD WINAPI gateTextWorker(void*) {
    if (!loadGateText()) { log("gate text: labyrinth-gate-text.tsv missing or invalid; pedestal keeps event texts"); return 0; }
    log("gate text: %u rooms, %u modifiers loaded", gateText->roomCount, gateText->modCount);
    ULONGLONG lastScan = 0;
    for (;;) {
        Sleep(250);
        if (!gateTextReadyFlag && GetTickCount64() - lastScan > 5000) {
            lastScan = GetTickCount64();
            for (int gate = 0; gate < 3; ++gate) gateText->slotCount[gate] = 0;
            ScanStats stats{};
            static int started = 0;
            const ULONGLONG begin = GetTickCount64();
            if (++started <= 2) log("gate text scan %d started", started);
            scanForPlaceholders(stats);
            const ULONGLONG took = GetTickCount64() - begin;
            static int scans = 0;
            if (++scans <= 6 || stats.wideHits || stats.asciiHits)
                if (scans <= 24) log("gate text scan %d: %llu ms, %u regions, %llu MB, UTF-16 hits %u (protect 0x%lx), ASCII hits %u, slots %u/%u/%u",
                    scans, took, stats.regions, stats.bytes >> 20, stats.wideHits, stats.hitProtect, stats.asciiHits,
                    gateText->slotCount[0], gateText->slotCount[1], gateText->slotCount[2]);
            if (gateText->slotCount[0] && gateText->slotCount[1] && gateText->slotCount[2]) {
                InterlockedExchange(&gateTextReadyFlag, 1);
                log("gate text: placeholders found (%u/%u/%u); pedestal text active",
                    gateText->slotCount[0], gateText->slotCount[1], gateText->slotCount[2]);
            }
            continue;
        }
        if (!gateTextReadyFlag) continue;
        __try {
            void* manager = *reinterpret_cast<void**>(image + 0x3c115a8);
            if (!manager || !originalFlags) continue;
            for (int gate = 0; gate < 3; ++gate) {
                wchar_t text[640];
                composeGate(manager, gate, text, _countof(text));
                if (!text[0] || !wcscmp(text, gateText->last[gate])) continue;
                wcscpy_s(gateText->last[gate], text);
                const size_t length = wcslen(text);
                if (length + 1 >= gateText->capacity) continue;
                for (uint32_t i = 0; i < gateText->slotCount[gate]; ++i)
                    if (!writeSlot(gateText->slots[gate][i], text, length)) log("gate text: write to slot failed (gate %d)", gate + 1);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
}

void absoluteJump(BYTE* bytes, const void* destination) {
    bytes[0] = 0xff; bytes[1] = 0x25;
    memset(bytes + 2, 0, 4);
    memcpy(bytes + 6, &destination, sizeof(destination));
}

bool install(bool gateTextOnly = false, bool fallOnly = false) {
    const void* destinations[] = {
        reinterpret_cast<void*>(&getRating),
        forcedDepth ? reinterpret_cast<void*>(&setRating) :
            (traceRating ? reinterpret_cast<void*>(&traceRatingWrite) : nullptr),
        reinterpret_cast<void*>(&convertRating), reinterpret_cast<void*>(&getUpper),
        reinterpret_cast<void*>(&getMaximum), reinterpret_cast<void*>(&getFlag),
        reinterpret_cast<void*>(&createResult), reinterpret_cast<void*>(&updateResult),
        reinterpret_cast<void*>(&createFallBloodstain), reinterpret_cast<void*>(&updateFlaskRecharge)
    };
    static_assert(_countof(destinations) == _countof(patchSites));
    if (gateTextOnly) {
        for (auto& destination : destinations) destination = nullptr;
        if (!fallOnly) destinations[5] = reinterpret_cast<void*>(&getGateTextFlag);
        if (!audioDiagnosticsOnly) {
            destinations[8] = reinterpret_cast<void*>(&createFallBloodstain);
            destinations[9] = reinterpret_cast<void*>(&updateFlaskRecharge);
        }
    }
    // Keine bestehenden Hooks (auch nicht von Seamless) überschreiben.
    for (size_t i = 0; i < _countof(patchSites); ++i) {
        if (!destinations[i] && i != 5) continue;
        const auto& site = patchSites[i];
        if (memcmp(reinterpret_cast<void*>(image + site.rva), site.bytes, site.length)) {
            log("DISABLED: code mismatch at RVA 0x%llx; no patches applied", site.rva);
            return false;
        }
    }
    // Originalpfad für den Flag-Leser und optional für den Rating-Trace.
    const auto& flagSite = patchSites[5];
    constexpr size_t trampolineSize = 384;
    flagTrampoline = VirtualAlloc(nullptr, trampolineSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!flagTrampoline) { log("DISABLED: flag trampoline allocation failed"); return false; }
    memcpy(flagTrampoline, flagSite.bytes, flagSite.length);
    absoluteJump(static_cast<BYTE*>(flagTrampoline) + flagSite.length,
                 reinterpret_cast<void*>(image + flagSite.rva + flagSite.length));
    // Copy the position-independent prologues before resuming each routine.
    for (size_t i = 6; i < _countof(patchSites); ++i) {
        if (!destinations[i]) continue;
        const auto& site = patchSites[i];
        auto entry = static_cast<BYTE*>(flagTrampoline) + 128 + (i - 6) * 64;
        memcpy(entry, site.bytes, site.length);
        absoluteJump(entry + site.length, reinterpret_cast<void*>(image + site.rva + site.length));
    }
    originalResultConstructor = reinterpret_cast<ResultConstructor>(static_cast<BYTE*>(flagTrampoline) + 128);
    originalResultUpdate = reinterpret_cast<ResultUpdate>(static_cast<BYTE*>(flagTrampoline) + 192);
    originalCreateBloodstain = reinterpret_cast<CreateBloodstain>(static_cast<BYTE*>(flagTrampoline) + 256);
    originalUpdateFlaskRecharge = reinterpret_cast<UpdateFlaskRecharge>(static_cast<BYTE*>(flagTrampoline) + 320);
    if (traceRating && !forcedDepth) {
        const auto& site = patchSites[1];
        auto entry = static_cast<BYTE*>(flagTrampoline) + 64;
        // Original: mov rax,[rip+disp32]. Im Trampolin dieselbe Adresse absolut laden.
        int32_t displacement;
        memcpy(&displacement, site.bytes + 3, sizeof(displacement));
        const uintptr_t source = image + site.rva + 7 + displacement;
        const BYTE load[] = {0x48, 0xb8};  // mov rax, imm64
        const BYTE dereference[] = {0x48, 0x8b, 0x00};  // mov rax, [rax]
        memcpy(entry, load, sizeof(load));
        memcpy(entry + 2, &source, sizeof(source));
        memcpy(entry + 10, dereference, sizeof(dereference));
        memcpy(entry + 13, site.bytes + 7, site.length - 7);
        absoluteJump(entry + 13 + site.length - 7, reinterpret_cast<void*>(image + site.rva + site.length));
        originalRatingSetter = reinterpret_cast<RatingSetter>(entry);
    }
    DWORD oldTrampolineProtection;
    if (!VirtualProtect(flagTrampoline, trampolineSize, PAGE_EXECUTE_READ, &oldTrampolineProtection) ||
        !FlushInstructionCache(GetCurrentProcess(), flagTrampoline, trampolineSize)) {
        VirtualFree(flagTrampoline, 0, MEM_RELEASE);
        flagTrampoline = nullptr;
        originalRatingSetter = nullptr;
        log("DISABLED: flag trampoline protection/cache failure");
        return false;
    }
    originalFlags = reinterpret_cast<FlagLookup>(flagTrampoline);
    // ME3 ruft diesen Early-Initializer vor der Spielinitialisierung auf.
    // Alle Seiten vor dem ersten Schreibzugriff freigeben; Fehler -> kein Patch.
    struct Page { void* address; DWORD previous; } pages[2 * _countof(patchSites)]{};
    size_t pageCount = 0;
    SYSTEM_INFO system;
    GetSystemInfo(&system);
    for (size_t i = 0; i < _countof(patchSites); ++i) {
        if (!destinations[i]) continue;
        const auto& site = patchSites[i];
        uintptr_t start = (image + site.rva) & ~(static_cast<uintptr_t>(system.dwPageSize) - 1);
        uintptr_t end = (image + site.rva + site.length - 1) & ~(static_cast<uintptr_t>(system.dwPageSize) - 1);
        for (uintptr_t page = start; page <= end; page += system.dwPageSize) {
            bool found = false;
            for (size_t j = 0; j < pageCount; ++j) if (pages[j].address == reinterpret_cast<void*>(page)) found = true;
            if (!found) pages[pageCount++].address = reinterpret_cast<void*>(page);
        }
    }
    size_t protectedCount = 0;
    for (; protectedCount < pageCount; ++protectedCount) {
        if (!VirtualProtect(pages[protectedCount].address, system.dwPageSize,
                            PAGE_EXECUTE_READWRITE, &pages[protectedCount].previous)) break;
    }
    bool ok = protectedCount == pageCount;
    if (ok) {
        for (size_t i = 0; i < _countof(patchSites); ++i) {
            if (!destinations[i]) continue;
            BYTE replacement[32];
            memset(replacement, 0x90, sizeof(replacement));
            absoluteJump(replacement, destinations[i]);
            memcpy(reinterpret_cast<void*>(image + patchSites[i].rva), replacement, patchSites[i].length);
        }
        ok = FlushInstructionCache(GetCurrentProcess(), nullptr, 0) != 0;
        if (!ok) {
            for (size_t i = 0; i < _countof(patchSites); ++i) {
                if (!destinations[i]) continue;
                const auto& site = patchSites[i];
                memcpy(reinterpret_cast<void*>(image + site.rva), site.bytes, site.length);
            }
            FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
        }
    }
    while (protectedCount) {
        --protectedCount;
        DWORD ignored;
        if (!VirtualProtect(pages[protectedCount].address, system.dwPageSize,
                            pages[protectedCount].previous, &ignored))
            log("WARNING: could not restore page protection");
    }
    if (!ok) {
        VirtualFree(flagTrampoline, 0, MEM_RELEASE);
        flagTrampoline = nullptr;
        originalFlags = nullptr;
        originalRatingSetter = nullptr;
    }
    if (ok && fallOnly) log("ACTIVE: native fall death level and rune loss");
    else if (ok && gateTextOnly) log("ACTIVE: pedestal text flag bridge");
    else if (ok) log("ACTIVE: Labyrinth vote, result animation and INI save bridge; native test depth=%u", forcedDepth);
    else log("DISABLED: patch installation failed");
    return ok;
}

bool initialize(bool gateTextOnly, bool fallOnly = false) {
    if (initialized) return true;
    openLog();
    log("Labyrinth DLL; expected App 1.03.3; %s",
        fallOnly ? "fall death" : gateTextOnly ? "pedestal text" : "Labyrinth Mode");
    if (!executableMatches()) { log("DISABLED: executable SHA-256 mismatch/read failure; no patches applied"); return false; }
    log("executable SHA-256 verified");
    image = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // Die DLL darf nach Installation ihrer Sprünge nicht entladen werden.
    HMODULE pinned;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&initialize), &pinned)) {
        log("DISABLED: could not pin DLL"); return false;
    }
#ifndef LABYRINTH_NATIVE_TEST
    if (!gateTextOnly) {
        HANDLE entitlementCheck = CreateThread(nullptr, 0, checkForsakenHollows, nullptr, 0, nullptr);
        if (!entitlementCheck) failForsakenHollows(DlcAccess::unavailable);
        CloseHandle(entitlementCheck);
    }
#endif
    if (!gateTextOnly && !loadConfiguration()) return false;
    if (!gateTextOnly || audioDiagnosticsOnly) loadWarpDiagnostics();
    initialized = install(gateTextOnly, fallOnly);
    if (initialized && !gateTextOnly)
        log("SURVIVAL_DIAG ARMED: schema=1; isolated EMEVD snapshot event required; count=-1 unknown/-2 inconsistent; HP is <=0 predicate; changed states + 5s heartbeat");
#ifndef LABYRINTH_NATIVE_TEST
    // Podest-Text: braucht den Flag-Leser (originalFlags) der installierten Brücke.
    if (initialized && !audioDiagnosticsOnly && !fallOnly) {
        HANDLE worker = CreateThread(nullptr, 0, gateTextWorker, nullptr, 0, nullptr);
        if (worker) { SetThreadPriority(worker, THREAD_PRIORITY_BELOW_NORMAL); CloseHandle(worker); }
        if (!gateTextOnly && diagnosticsLoaded) {
            HANDLE watcher = CreateThread(nullptr, 0, diagnosticWatchdog, nullptr, 0, nullptr);
            if (watcher) CloseHandle(watcher);
            else log("WARP_DIAG WARNING: watchdog thread unavailable; synchronous markers still active");
        }
    }
#endif
    return initialized;
}
}

extern "C" __declspec(dllexport) bool labyrinth_depth3_initialize() {
    return initialize(false);
}

extern "C" __declspec(dllexport) bool labyrinth_gate_text_initialize() {
    return initialize(true);
}

extern "C" __declspec(dllexport) bool labyrinth_fall_death_initialize() {
    return initialize(true, true);
}

extern "C" __declspec(dllexport) bool labyrinth_audio_diagnostics_initialize() {
    audioDiagnosticsOnly = true;
    return initialize(true);
}

#ifndef LABYRINTH_NATIVE_TEST
BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { self = module; DisableThreadLibraryCalls(module); }
    return TRUE;
}
#endif
