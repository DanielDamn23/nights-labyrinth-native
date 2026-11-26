#pragma once

// RUNE_DIAG (24.11.2026): Runen-Faktor-Diagnose. Included after survival_diagnostics.h.
// Probes come from tools/labyrinth_mode_rune_diagnostics.py: a local sampler (tick, player count, commit) and two
// markers inside every room-rune factor run (effect already present / applied fresh). Room, level, completed rooms
// and evergaol values are read here from the existing flags. No flag writes, hooks, offsets or network traffic.
constexpr uint32_t runeTick = 9146150, runeCount = 9146151, runeCommit = 9146156;
constexpr uint32_t runeMatchHad = 9146157, runeMatchNew = 9146158;
constexpr uint32_t runeCurrent = 1159560, runeCurrentBits = 7, runeLevelFirst = 1159888;
constexpr uint32_t runeBossBase = 1159000, runeBossBits = 6, runePhaseDone = 1159012;

struct RuneEntry { unsigned room, level, phase, boss, effect; double factor; char id[64]; };
RuneEntry runeEntries[2048]{};
unsigned runeEntryCount = 0;
bool runeTableTried = false;

struct RuneState { int room = -1, level = -1, completed = -1, boss1 = -1, boss2 = -1, phaseDone = -1; };
thread_local int runeCollectCount = -1;
thread_local bool runeCollecting = false;
RuneState runeLast;
bool runeHaveLast = false, runeMissing = false;
uint64_t runeLastMatch = 0, runeLastEmit = 0, runeLastPeriodic = 0, runeMissingSince = 0;
int runeLastMatchRoom = -1;
unsigned runeHad = 0, runeNew = 0, runeLost = 0;

void loadRuneTable() {
    runeTableTried = true;
    wchar_t path[32768];
    if (!GetModuleFileNameW(self, path, _countof(path))) return;
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash || wcscpy_s(slash + 1, _countof(path) - (slash + 1 - path), L"labyrinth-rune-diagnostics.tsv")) return;
    FILE* file = nullptr;
    if (_wfopen_s(&file, path, L"rb") || !file) {
        log("RUNE_DIAG table missing; logs without expected factor");
        return;
    }
    char line[512];
    bool valid = fgets(line, sizeof(line), file) && !strncmp(line, "LABYRINTH_RUNE_DIAGNOSTICS_V1", 29);
    while (valid && runeEntryCount < _countof(runeEntries) && fgets(line, sizeof(line), file)) {
        RuneEntry entry{};
        if (sscanf_s(line, "%u\t%u\t%u\t%u\t%u\t%lf\t%63[^\r\n]", &entry.room, &entry.level, &entry.phase, &entry.boss,
                &entry.effect, &entry.factor, entry.id, static_cast<unsigned>(_countof(entry.id))) == 7)
            runeEntries[runeEntryCount++] = entry;
    }
    fclose(file);
    log("RUNE_DIAG %s: factor_runs=%u", valid ? "ACTIVE" : "TABLE-INVALID", runeEntryCount);
}

RuneState readRuneState(void* manager) {
    RuneState state;
    __try {
        state.room = static_cast<int>(readFlagValue(manager, runeCurrent, runeCurrentBits));
        int level = 0;
        for (int index = 0; index < 10; ++index) {
            if (!originalFlags(manager, runeLevelFirst + index)) continue;
            level = level == 0 ? index + 1 : -2;   // -2: more than one level flag on
        }
        state.level = level;
        state.completed = static_cast<int>(readFlagValue(manager, 1159960, 4));
        state.boss1 = static_cast<int>(readFlagValue(manager, runeBossBase, runeBossBits));
        state.boss2 = static_cast<int>(readFlagValue(manager, runeBossBase + runeBossBits, runeBossBits));
        state.phaseDone = static_cast<int>(originalFlags(manager, runePhaseDone));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        state = {};
    }
    return state;
}

const RuneEntry* expectedRune(const RuneState& state) {
    const RuneEntry* plain = nullptr;
    const int phase = state.phaseDone == 1 ? 2 : 1;
    const int boss = phase == 1 ? state.boss1 : state.boss2;
    for (unsigned index = 0; index < runeEntryCount; ++index) {
        const auto& entry = runeEntries[index];
        if (static_cast<int>(entry.room) != state.room || static_cast<int>(entry.level) != state.level) continue;
        if (entry.phase == 0) plain = &entry;
        else if (static_cast<int>(entry.phase) == phase && static_cast<int>(entry.boss) == boss) return &entry;
    }
    return plain;
}

void emitRune(const char* stage, const RuneState& state, int count, uint64_t now, const char* extra) {
    SYSTEMTIME utc;
    GetSystemTime(&utc);
    const RuneEntry* expected = expectedRune(state);
    log("RUNE_DIAG utc=%04u-%02u-%02uT%02u:%02u:%02u.%03uZ mono_ms=%llu pid=%lu seq=%llu role=%s stage=%s players=%d room=%d room_id=%s level=%d completed=%d evergaol_boss=%d/%d phase1_done=%d expected_effect=%d expected_factor=%.6g last_match_ms=%lld match_room=%d had=%u new=%u lost=%u %s",
        utc.wYear, utc.wMonth, utc.wDay, utc.wHour, utc.wMinute, utc.wSecond, utc.wMilliseconds,
        now, GetCurrentProcessId(), ++diagnosticSequence, diagnosticRole, stage, count, state.room,
        expected ? expected->id : (state.room > 0 ? "no-run-for-room-level" : "-"), state.level, state.completed,
        state.boss1, state.boss2, state.phaseDone, expected ? static_cast<int>(expected->effect) : -1,
        expected ? expected->factor : 0.0, runeLastMatch ? static_cast<long long>(now - runeLastMatch) : -1LL,
        runeLastMatchRoom, runeHad, runeNew, runeLost, extra ? extra : "");
    runeLastEmit = now;
}

bool runeDiagnosticFlag(void* manager, uint32_t id) {
    if (id < runeTick || id > runeMatchNew) return false;
    AcquireSRWLockExclusive(&diagnosticLock);
    if (!runeTableTried) loadRuneTable();
    const auto now = GetTickCount64();
    if (id == runeTick) {
        runeCollecting = true;
        runeCollectCount = -1;
    } else if (id >= runeCount && id < runeCount + 5) {
        if (runeCollecting) {
            const int count = static_cast<int>(id - runeCount);
            runeCollectCount = runeCollectCount == -1 ? count : (runeCollectCount == count ? count : -2);
        }
    } else if (id == runeMatchHad || id == runeMatchNew) {
        const RuneState state = readRuneState(manager);
        const bool sameRoom = runeLastMatch && runeLastMatchRoom == state.room && now - runeLastMatch < 6000;
        if (id == runeMatchHad) {
            ++runeHad;
        } else if (sameRoom) {
            // Effect vanished between two refreshes (2 s refresh, 5 s duration): something removed or replaced it.
            ++runeLost;
            emitRune("factor-lost-between-refresh", state, runeCollectCount, now, "");
        } else {
            ++runeNew;
            emitRune("factor-applied", state, runeCollectCount, now, "");
        }
        runeLastMatch = now;
        runeLastMatchRoom = state.room;
    } else if (id == runeCommit && runeCollecting) {
        runeCollecting = false;
        const RuneState state = readRuneState(manager);
        const bool changed = !runeHaveLast || state.room != runeLast.room || state.level != runeLast.level ||
            state.boss1 != runeLast.boss1 || state.boss2 != runeLast.boss2 || state.phaseDone != runeLast.phaseDone;
        if (changed) emitRune("room-change", state, runeCollectCount, now, "");
        runeLast = state;
        runeHaveLast = true;
        const bool matched = runeLastMatch && runeLastMatchRoom == state.room && now - runeLastMatch <= 3000;
        if (state.room > 0 && !matched) {
            if (!runeMissing) {
                runeMissing = true;
                runeMissingSince = now;
                emitRune("factor-missing", state, runeCollectCount, now, "");
            } else if (now - runeLastEmit >= 5000) {
                char extra[48];
                sprintf_s(extra, _countof(extra), "missing_ms=%llu", now - runeMissingSince);
                emitRune("factor-still-missing", state, runeCollectCount, now, extra);
            }
        } else if (runeMissing) {
            runeMissing = false;
            char extra[48];
            sprintf_s(extra, _countof(extra), "missing_ms=%llu", now - runeMissingSince);
            emitRune(state.room > 0 ? "factor-restored" : "left-room", state, runeCollectCount, now, extra);
        }
        if (state.room > 0 && now - runeLastPeriodic >= 10000) {
            emitRune("periodic", state, runeCollectCount, now, "");
            runeLastPeriodic = now;
            runeHad = runeNew = runeLost = 0;
        }
    }
    ReleaseSRWLockExclusive(&diagnosticLock);
    // Probes never gate gameplay: both branches continue at the same instruction.
    return true;
}
