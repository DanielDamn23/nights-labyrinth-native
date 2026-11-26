// Included inside the Labyrinth DLL's anonymous namespace.
enum class DlcAccess { unavailable, missing, granted };

DlcAccess queryForsakenHollows() {
    constexpr uint32_t nightreign = 2622380;
    constexpr uint32_t forsakenHollows = 3531720;

    // Use the Steam context initialized by Nightreign. Do not initialize or
    // shut down Steam from the mod, which shares this process with Seamless.
    const auto steamApi = GetModuleHandleW(L"steam_api64.dll");
    if (!steamApi) return DlcAccess::unavailable;
    using GetSteamHandle = int32_t(__cdecl*)();
    using GetSteamInterface = void*(__cdecl*)();
    using GetAppId = uint32_t(__cdecl*)(void*);
    using IsDlcInstalled = bool(__cdecl*)(void*, uint32_t);
    const auto getUser = reinterpret_cast<GetSteamHandle>(GetProcAddress(steamApi, "SteamAPI_GetHSteamUser"));
    const auto getPipe = reinterpret_cast<GetSteamHandle>(GetProcAddress(steamApi, "SteamAPI_GetHSteamPipe"));
    const auto getUtils = reinterpret_cast<GetSteamInterface>(GetProcAddress(steamApi, "SteamAPI_SteamUtils_v010"));
    const auto getAppId = reinterpret_cast<GetAppId>(GetProcAddress(steamApi, "SteamAPI_ISteamUtils_GetAppID"));
    const auto getApps = reinterpret_cast<GetSteamInterface>(GetProcAddress(steamApi, "SteamAPI_SteamApps_v008"));
    const auto isInstalled = reinterpret_cast<IsDlcInstalled>(GetProcAddress(steamApi, "SteamAPI_ISteamApps_BIsDlcInstalled"));
    if (!getUser || !getPipe || !getUtils || !getAppId || !getApps || !isInstalled ||
        !getUser() || !getPipe()) return DlcAccess::unavailable;

    auto* utils = getUtils();
    if (!utils || getAppId(utils) != nightreign) return DlcAccess::unavailable;
    auto* apps = getApps();
    if (!apps) return DlcAccess::unavailable;
    return isInstalled(apps, forsakenHollows) ? DlcAccess::granted : DlcAccess::missing;
}

[[noreturn]] void failForsakenHollows(DlcAccess access) {
    const bool missing = access == DlcAccess::missing;
    log("DLC CHECK FAILED: %s", missing ? "Forsaken Hollows unavailable for this Steam account" : "Steam context unavailable");
    wchar_t title[] = L"Night's Labyrinth";
    wchar_t missingMessage[] = L"Night's Labyrinth requires The Forsaken Hollows. Activate and install the DLC in your Steam library, then restart the mod.";
    wchar_t unavailableMessage[] = L"Night's Labyrinth could not verify The Forsaken Hollows. Start Steam, sign in and restart the mod.";
    auto* message = missing ? missingMessage : unavailableMessage;
    const auto messageBytes = static_cast<DWORD>(wcslen(message) * sizeof(wchar_t));
    DWORD response = 0;
    // The session owns the dialog. The game can exit without waiting for OK.
    if (!WTSSendMessageW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, title,
                         sizeof(title) - sizeof(wchar_t), message, messageBytes,
                         MB_OK | MB_ICONERROR | MB_SETFOREGROUND, 0, &response, FALSE)) {
        log("DLC CHECK: Windows could not show the startup message (error %lu)", GetLastError());
    }
    ExitProcess(missing ? ERROR_ACCESS_DENIED : ERROR_NOT_READY);
}

DWORD WINAPI checkForsakenHollows(void*) {
    // ME3 calls the native initializer before Nightreign initializes Steam.
    constexpr ULONGLONG timeoutMs = 30000;
    const auto start = GetTickCount64();
    do {
        const auto access = queryForsakenHollows();
        if (access == DlcAccess::granted) {
            log("DLC CHECK OK: The Forsaken Hollows");
            return 0;
        }
        if (access == DlcAccess::missing) failForsakenHollows(access);
        Sleep(100);
    } while (GetTickCount64() - start < timeoutMs);
    failForsakenHollows(DlcAccess::unavailable);
}
