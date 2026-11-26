#pragma once

// Included inside depth3.cpp's anonymous namespace, after readFlagValue.
// No extra game hooks, memory offsets, flag writes or network traffic.
constexpr uint32_t diagnosticRoleHost = 9146250, diagnosticRoleClient = 9146251;
constexpr uint32_t diagnosticFirst = 9146400, diagnosticLast = 9146999;
struct DiagnosticMarker { char kind[24]; char detail[640]; };
DiagnosticMarker diagnosticMarkers[diagnosticLast - diagnosticFirst + 1]{};
SRWLOCK diagnosticLock = SRWLOCK_INIT;
thread_local const char* diagnosticRole = "unknown";
uint64_t diagnosticSequence = 0, diagnosticRequest = 0, diagnosticStarted = 0;
uint64_t diagnosticLastWait = 0;
uint32_t diagnosticPending = 0;
char diagnosticTarget[32]{};
bool diagnosticsLoaded = false;

void diagnosticLog(const char* kind, const char* detail) {
    SYSTEMTIME utc;
    GetSystemTime(&utc);
    log("WARP_DIAG utc=%04u-%02u-%02uT%02u:%02u:%02u.%03uZ mono_ms=%llu pid=%lu seq=%llu role=%s kind=%s %s",
        utc.wYear, utc.wMonth, utc.wDay, utc.wHour, utc.wMinute, utc.wSecond,
        utc.wMilliseconds, GetTickCount64(), GetCurrentProcessId(), ++diagnosticSequence,
        diagnosticRole, kind, detail);
}

bool loadWarpDiagnostics() {
    wchar_t path[32768];
    if (!GetModuleFileNameW(self, path, _countof(path))) return false;
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash || wcscpy_s(slash + 1, _countof(path) - (slash + 1 - path), L"labyrinth-warp-diagnostics.tsv")) return false;
    FILE* file = nullptr;
    if (_wfopen_s(&file, path, L"rb") || !file) {
        log("WARP_DIAG DISABLED: marker table missing; diagnostic probes remain no-ops");
        return false;
    }
    char line[1024], signature[65]{};
    bool valid = fgets(line, sizeof(line), file) &&
        sscanf_s(line, "LABYRINTH_WARP_DIAGNOSTICS_V1\t%64s", signature, static_cast<unsigned>(_countof(signature))) == 1 &&
        strlen(signature) == 64;
    unsigned count = 0;
    while (valid && fgets(line, sizeof(line), file)) {
        unsigned flag;
        DiagnosticMarker entry{};
        valid = sscanf_s(line, "%u\t%23[^\t]\t%639[^\r\n]", &flag,
            entry.kind, static_cast<unsigned>(_countof(entry.kind)),
            entry.detail, static_cast<unsigned>(_countof(entry.detail))) == 3;
        if (!valid || flag != diagnosticFirst + count || flag > diagnosticLast) { valid = false; break; }
        diagnosticMarkers[count++] = entry;
    }
    if (ferror(file)) valid = false;
    fclose(file);
    diagnosticsLoaded = valid && count != 0;
    log("WARP_DIAG %s: schema=1 markers=%u table_sha256=%s (compare packaged JSON); map-loaded/stable are engine predicates, not screen visibility",
        diagnosticsLoaded ? "ACTIVE" : "DISABLED", count, signature);
    return diagnosticsLoaded;
}

void diagnosticContext(void* manager, char* context, size_t capacity) {
    __try {
        sprintf_s(context, capacity, "completed=%u enter=%u exit=%u gates=%u/%u/%u",
            readFlagValue(manager, 1159960, 4), originalFlags(manager, 80123), originalFlags(manager, 80124),
            originalFlags(manager, 80120), originalFlags(manager, 80121), originalFlags(manager, 80122));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        strcpy_s(context, capacity, "context=unavailable");
    }
}

bool diagnosticFlag(void* manager, uint32_t id) {
    if (id == diagnosticRoleHost || id == diagnosticRoleClient) {
        diagnosticRole = id == diagnosticRoleHost ? "host-or-solo" : "client";
        return true;
    }
    if (id < diagnosticFirst || id > diagnosticLast) return false;
    // Always pass the probe; diagnostics must never gate gameplay.
    if (!diagnosticsLoaded) return true;
    const auto& marker = diagnosticMarkers[id - diagnosticFirst];
    if (!marker.kind[0]) return true;
    // Shared Library audio event also serves Scion/BBH: log only Red Wolf.
    unsigned audioRoom = 0, audioBase = 0, audioBits = 0, audioSignal = 0;
    const bool audio = !strncmp(marker.kind, "audio-", 6);
    if (audio) {
        if (sscanf_s(marker.detail, "room=%u base=%u bits=%u", &audioRoom, &audioBase, &audioBits) != 3
            || audioBits != 7) return true;
        __try {
            if (readFlagValue(manager, audioBase, audioBits) != audioRoom) return true;
            audioSignal = originalFlags(manager, 80254) ? 1u : 0u;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return true; // Failed diagnostic reads must never block gameplay.
        }
    }
    AcquireSRWLockExclusive(&diagnosticLock);
    char context[96];
    // Existing flags only, through the original reader, never recursively through getFlag.
    diagnosticContext(manager, context, _countof(context));
    char detail[720];
    sprintf_s(detail, "marker=%u %s %s", id, context, marker.detail);
    if (audio) sprintf_s(detail, "marker=%u %s signal_now=%u %s", id, context, audioSignal, marker.detail);
    diagnosticLog(marker.kind, detail);
    const auto requestSequence = diagnosticSequence;
    if (!strcmp(marker.kind, "warp") || !strcmp(marker.kind, "reload")) {
        if (diagnosticPending) {
            sprintf_s(detail, "previous_request=%llu previous_marker=%u elapsed_ms=%llu new_marker=%u; no matching map-stable observed yet",
                diagnosticRequest, diagnosticPending, GetTickCount64() - diagnosticStarted, id);
            diagnosticLog("overlap", detail);
        }
        diagnosticPending = id;
        diagnosticRequest = requestSequence;
        diagnosticStarted = diagnosticLastWait = GetTickCount64();
        diagnosticTarget[0] = 0;
        const char* area = strstr(marker.detail, "Area ID=");
        unsigned a, b, r, i;
        if (area && sscanf_s(area, "Area ID=%u, Block ID=%u, Region ID=%u, Index ID=%u", &a, &b, &r, &i) == 4)
            sprintf_s(diagnosticTarget, "m%02u_%02u_%02u_%02u", a, b, r, i);
    } else if (!strcmp(marker.kind, "map-stable") && diagnosticPending &&
               (!diagnosticTarget[0] || !strcmp(diagnosticTarget, marker.detail))) {
        sprintf_s(detail, "request=%llu marker=%u target=%s elapsed_ms=%llu; engine predicate only",
            diagnosticRequest, diagnosticPending, marker.detail, GetTickCount64() - diagnosticStarted);
        diagnosticLog("arrival-observed", detail);
        diagnosticPending = 0;
    }
    ReleaseSRWLockExclusive(&diagnosticLock);
    return true;
}

DWORD WINAPI diagnosticWatchdog(void*) {
    for (;;) {
        Sleep(1000);
        AcquireSRWLockExclusive(&diagnosticLock);
        const auto now = GetTickCount64();
        if (diagnosticPending && now - diagnosticStarted >= 15000 && now - diagnosticLastWait >= 15000) {
            diagnosticLastWait = now;
            char detail[256];
            sprintf_s(detail, "request=%llu marker=%u target=%s elapsed_ms=%llu; no matching map-stable observed (not proof of a hang)",
                diagnosticRequest, diagnosticPending, diagnosticTarget, now - diagnosticStarted);
            diagnosticLog("waiting", detail);
        }
        ReleaseSRWLockExclusive(&diagnosticLock);
    }
}
