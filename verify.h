// Lookup and verification of Roblox zones, and a read-only view of Roblox's own web connections.
#pragma once
#include "core.h"
#include <iphlpapi.h>
#include <tlhelp32.h>
#include <winhttp.h>
#include <atomic>
#include <mutex>
#include <thread>

#ifndef WINHTTP_OPTION_RESOLUTION_HOSTNAME
#define WINHTTP_OPTION_RESOLUTION_HOSTNAME 203
#endif

namespace verify {
struct Handle {
    HINTERNET h = nullptr;
    Handle(HINTERNET x) : h(x) {}
    ~Handle() { if (h) WinHttpCloseHandle(h); }
    Handle(const Handle&) = delete;
    operator HINTERNET() const { return h; }
};

// Prefixes announced by Roblox (AS22697) according to RIPEstat. Empty on failure.
inline std::string fetchAnnounced(const std::wstring& host) {
    Handle s(WinHttpOpen(L"range-check", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0));
    if (!s) return "";
    WinHttpSetTimeouts(s, 5000, 5000, 5000, 8000);
    Handle c(WinHttpConnect(s, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (!c) return "";
    Handle r(WinHttpOpenRequest(c, L"GET", L"/data/announced-prefixes/data.json?resource=AS22697", nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE));
    DWORD status = 0, n = sizeof status;
    if (!r || !WinHttpSendRequest(r, nullptr, 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(r, nullptr) ||
        !WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &n, nullptr) || status != 200) return "";
    std::string body;
    for (;;) {
        char b[8192]; DWORD got = 0;
        if (!WinHttpReadData(r, b, sizeof b, &got) || body.size() > 4 * 1024 * 1024) return "";
        if (!got) return body;
        body.append(b, got);
    }
}

// Does 128.116.N.3 answer as www.roblox.com with a certificate Windows trusts?
inline core::Check checkZone(int zone) {
    const std::wstring ip = L"128.116." + std::to_wstring(zone) + L".3";
    // One session per zone, so a pooled connection to another zone can never be reused.
    Handle s(WinHttpOpen(L"range-check", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0));
    if (!s) return core::Check::NoReply;
    WinHttpSetTimeouts(s, 4000, 4000, 4000, 4000);
    Handle c(WinHttpConnect(s, L"www.roblox.com", INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (!c) return core::Check::NoReply;
    Handle r(WinHttpOpenRequest(c, L"HEAD", L"/robots.txt", nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE));
    if (!r) return core::Check::NoReply;
    DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES, tries = 1;
    WinHttpSetOption(r, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off);
    WinHttpSetOption(r, WINHTTP_OPTION_CONNECT_RETRIES, &tries, sizeof tries);
    if (!WinHttpSetOption(r, WINHTTP_OPTION_RESOLUTION_HOSTNAME, (void*)ip.c_str(), (DWORD)ip.size())) return core::Check::NoReply;
    if (!WinHttpSendRequest(r, nullptr, 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(r, nullptr))
        return GetLastError() == ERROR_WINHTTP_SECURE_FAILURE ? core::Check::Wrong : core::Check::NoReply;
    // Make sure the reply really came from the address being checked.
    WINHTTP_CONNECTION_INFO info{}; info.cbSize = sizeof info; DWORD n = sizeof info;
    if (!WinHttpQueryOption(r, WINHTTP_OPTION_CONNECTION_INFO, &info, &n) || info.RemoteAddress.ss_family != AF_INET) return core::Check::NoReply;
    char b[64] = "";
    inet_ntop(AF_INET, &((sockaddr_in*)&info.RemoteAddress)->sin_addr, b, sizeof b);
    return "128.116." + std::to_string(zone) + ".3" == b ? core::Check::Valid : core::Check::NoReply;
}

struct ZoneResult { core::Check check; int ms; }; // ms: -1 when not measured
// Checks every zone, a few at a time. onResult is called from the pool as each one finishes.
template <class F> void checkZones(const core::Zones& zones, const std::atomic<bool>& quit, F onResult) {
    std::vector<int> todo(zones.begin(), zones.end());
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (size_t t = 0; t < std::min<size_t>(11, todo.size()); t++)
        pool.emplace_back([&] {
            for (size_t i; !quit && (i = next++) < todo.size();) {
                const core::Check c = checkZone(todo[i]);
                onResult(todo[i], ZoneResult{c, c == core::Check::Valid ? core::estimateMs("128.116." + std::to_string(todo[i]) + ".3") : -1});
            }
        });
    for (auto& t : pool) t.join();
}

// Remote addresses of the web connections (TCP 80/443) held by a process, from the Windows connection table.
inline std::set<std::string> webConnections(const std::wstring& exe) {
    std::set<std::string> r;
    std::set<DWORD> pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return r;
    PROCESSENTRY32W e{}; e.dwSize = sizeof e;
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e))
        if (!_wcsicmp(e.szExeFile, exe.c_str())) pids.insert(e.th32ProcessID);
    CloseHandle(snap);
    if (pids.empty()) return r;
    DWORD n = 0;
    GetExtendedTcpTable(nullptr, &n, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0);
    std::vector<char> buf(n + 4096);
    n = (DWORD)buf.size();
    if (GetExtendedTcpTable(buf.data(), &n, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0) != NO_ERROR) return r;
    auto* t = (MIB_TCPTABLE_OWNER_PID*)buf.data();
    for (DWORD i = 0; i < t->dwNumEntries; i++) {
        auto& row = t->table[i];
        int port = ntohs((u_short)row.dwRemotePort);
        if (!pids.count(row.dwOwningPid) || row.dwState == MIB_TCP_STATE_LISTEN || (port != 443 && port != 80)) continue;
        in_addr a; a.s_addr = row.dwRemoteAddr;
        char b[64];
        if (inet_ntop(AF_INET, &a, b, sizeof b)) r.insert(b);
    }
    return r;
}
} // namespace verify
