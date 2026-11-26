#pragma once

// Included after warp_diagnostics.h. Samples come from isolated EMEVD
// predicates, without extra memory offsets, native hooks or flag writes.
constexpr uint32_t survivalBegin = 9146261, survivalCount = 9146264;
constexpr uint32_t survivalSlots = 9146269, survivalCommit = 9146293;
constexpr uint32_t survivalDecision = 9146294, survivalDefeat = 9146295;
struct SurvivalSample {
    int count = -1;
    uint32_t bits = 0, seen = 0, stage = 0;
    int defeat = -1, result = -1, victory = -1, ending = -1;
    uint64_t tick = 0;
    const char* role = "unknown";
};
thread_local SurvivalSample survivalCollecting;
thread_local bool survivalCollectingActive = false;
SurvivalSample survivalLatest;
bool survivalAvailable = false;
uint64_t survivalLastEmission = 0;

void survivalFlags(void* manager, SurvivalSample* sample) {
    __try {
        sample->defeat = static_cast<int>(originalFlags(manager, 7516));
        sample->result = static_cast<int>(originalFlags(manager, 7001));
        sample->victory = static_cast<int>(originalFlags(manager, 7513));
        sample->ending = static_cast<int>(originalFlags(manager, 7512));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        sample->defeat = sample->result = sample->victory = sample->ending = -1;
    }
}

bool sameSurvivalState(const SurvivalSample& a, const SurvivalSample& b) {
    return a.count == b.count && a.bits == b.bits && a.defeat == b.defeat &&
        a.result == b.result && a.victory == b.victory && a.ending == b.ending &&
        !strcmp(a.role, b.role);
}

const char* survivalStage(uint32_t stage) {
    return stage == survivalBegin ? "periodic" : stage == survivalBegin + 1 ? "candidate" : "confirmation";
}

void emitSurvival(void* manager, const char* stage, const SurvivalSample& sample, bool available) {
    SYSTEMTIME utc;
    GetSystemTime(&utc);
    const auto now = GetTickCount64();
    SurvivalSample current;
    survivalFlags(manager, &current);
    char context[96], slots[512]{};
    diagnosticContext(manager, context, _countof(context));
    unsigned loadedCount = 0, aliveCount = 0;
    for (unsigned slot = 0; slot < 4; ++slot) {
        const auto bits = sample.bits >> (slot * 3);
        const bool loaded = available && (bits & 1u) != 0;
        const bool hpZero = (bits & 2u) != 0, down = (bits & 4u) != 0;
        const char* state = !available ? "unknown" : !loaded ? "unloaded" : hpZero ? "hp-zero" : down ? "down" : "alive";
        loadedCount += loaded ? 1u : 0u;
        aliveCount += loaded && !hpZero && !down ? 1u : 0u;
        const size_t offset = strlen(slots);
        sprintf_s(slots + offset, _countof(slots) - offset,
            "%u[backread=%d,hp_le0=%d,team77=%d,state=%s] ", 10002 + slot,
            available ? static_cast<int>(loaded) : -1, available ? static_cast<int>(hpZero) : -1,
            available ? static_cast<int>(down) : -1, state);
    }
    log("SURVIVAL_DIAG utc=%04u-%02u-%02uT%02u:%02u:%02u.%03uZ mono_ms=%llu pid=%lu seq=%llu role=%s stage=%s available=%u sample_stage=%s sample_role=%s sample_age_ms=%llu count=%d loaded=%u alive=%u sample_7516=%d sample_7001=%d now_7516=%d now_7001=%d now_7512=%d now_7513=%d %s %s",
        utc.wYear, utc.wMonth, utc.wDay, utc.wHour, utc.wMinute, utc.wSecond, utc.wMilliseconds,
        now, GetCurrentProcessId(), ++diagnosticSequence, diagnosticRole, stage, available ? 1u : 0u,
        available ? survivalStage(sample.stage) : "none", available ? sample.role : "unknown",
        available ? now - sample.tick : 0, available ? sample.count : -1, loadedCount, aliveCount,
        sample.defeat, sample.result, current.defeat, current.result, current.ending, current.victory, context, slots);
}

bool survivalDiagnosticFlag(void* manager, uint32_t id) {
    if (id < survivalBegin || id > survivalDefeat) return false;
    if (id <= survivalBegin + 2) {
        survivalCollecting = {};
        survivalCollecting.stage = id;
        survivalCollecting.tick = GetTickCount64();
        survivalCollecting.role = diagnosticRole;
        survivalCollectingActive = true;
    } else if (id >= survivalCount && id < survivalCount + 5 && survivalCollectingActive) {
        const int count = static_cast<int>(id - survivalCount);
        if (survivalCollecting.count == -1) survivalCollecting.count = count;
        else if (survivalCollecting.count != count) survivalCollecting.count = -2; // inconsistent predicates
    } else if (id >= survivalSlots && id < survivalCommit && survivalCollectingActive) {
        const auto field = (id - survivalSlots) / 2;
        const auto bit = 1u << field;
        survivalCollecting.seen |= bit;
        if ((id - survivalSlots) % 2) survivalCollecting.bits |= bit;
        else survivalCollecting.bits &= ~bit;
    } else if (id == survivalCommit && survivalCollectingActive) {
        AcquireSRWLockExclusive(&diagnosticLock);
        if (survivalCollecting.seen == 0xfffu) {
            survivalFlags(manager, &survivalCollecting);
            const bool changed = !survivalAvailable || !sameSurvivalState(survivalLatest, survivalCollecting);
            survivalLatest = survivalCollecting;
            survivalAvailable = true;
            const auto now = GetTickCount64();
            if (changed || survivalLatest.stage != survivalBegin || now - survivalLastEmission >= 5000) {
                emitSurvival(manager, survivalStage(survivalLatest.stage), survivalLatest, true);
                survivalLastEmission = now;
            }
        } else {
            emitSurvival(manager, "incomplete-sample", survivalCollecting, false);
        }
        survivalCollectingActive = false;
        ReleaseSRWLockExclusive(&diagnosticLock);
    } else if (id == survivalDecision || id == survivalDefeat) {
        AcquireSRWLockExclusive(&diagnosticLock);
        emitSurvival(manager, id == survivalDecision ? "decision" : "defeat-observed", survivalLatest, survivalAvailable);
        ReleaseSRWLockExclusive(&diagnosticLock);
    }
    // Reserved probes are no-ops for gameplay even without a complete sample.
    return true;
}
