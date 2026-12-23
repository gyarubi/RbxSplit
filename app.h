// 프로그램 상태와 뒤에서 도는 작업: 로그 감시, 구역 검증, 프로필 갱신
#pragma once
#include "core.h"
#include "verify.h"
#include <condition_variable>

namespace fs = std::filesystem;

inline std::string utf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
inline std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}
inline std::wstring envOr(const wchar_t* key, const std::wstring& fallback) {
    wchar_t b[2048];
    DWORD n = GetEnvironmentVariableW(key, b, 2048);
    return n && n < 2048 ? std::wstring(b, n) : fallback;
}

class App {
public:
    // 화면은 m을 잡고 아래 값을 읽는다.
    std::mutex m;
    bool ready = false, zonesDone = false;
    std::vector<core::Join> joins;            // 최신이 앞
    std::map<std::string, int> ms;            // 주소별 예상 지연. -1 = 응답 없음
    std::set<std::string> servers;            // 로그에 찍힌 게임 서버
    std::set<std::string> web, webSeen;       // 웹 주소 전체 / 그중 제외 범위 안에서 발견된 것
    core::Zones zones;                        // 검증을 통과한 구역
    core::Zones listed;                       // 이번에 확인하는 모든 구역
    std::map<int, verify::ZoneResult> checks; // 구역별 확인 결과. 없으면 확인 중
    std::string zoneInfo = "Checking zones...";
    std::string zoneSource;                   // 구역 목록을 어디서 언제 가져왔는지
    fs::path profile, output;
    std::string note; bool noteBad = false;   // 마지막 작업 결과
    std::string reloadWhy;                    // 비어 있지 않으면 WireSock에서 다시 불러와야 한다
    std::string changedIp;                    // 비어 있지 않으면 사용자가 직접 변환해야 한다

    void load() {
        logs = envOr(L"RBX_LOG_DIR", (fs::path(envOr(L"LOCALAPPDATA", L"")) / "Roblox" / "logs").wstring());
        data = envOr(L"RBX_DATA_DIR", exeDir().wstring());
        servers = core::loadServers(data / "game-servers.txt");
        webSeen = web = core::loadServers(data / "web-seen.txt");
        zones = core::loadZones(data / "verified-zones.txt");
        std::error_code ec;
        if (!fs::exists(data / "profile-path.txt", ec)) return;
        try {
            fs::path p = wide(core::trim(core::readFile(data / "profile-path.txt")));
            if (fs::exists(p, ec)) profile = p;
        } catch (const std::exception& e) { setNote(e.what(), true); }
    }
    void start() {
        threads.emplace_back([this] { watch(); });
        threads.emplace_back([this] { verifyZones(); remeasureZones(); });
    }
    void stop() {
        { std::lock_guard l(m); quit = true; }
        cv.notify_all();
        for (auto& t : threads) t.join();
    }

    // 아래 함수는 m을 잡은 상태에서 호출한다.
    bool canConvert() const { return zonesDone && !profile.empty(); }
    void chooseProfile(const fs::path& p) {
        try {
            core::splitPath(p); // 이미 변환된 파일이면 거부
            profile = p; output.clear(); setNote("", false);
            core::writeFile(data / "profile-path.txt", utf8(p.wstring()));
        } catch (const std::exception& e) { setNote(e.what(), true); }
    }
    void convert() {
        try {
            output = core::convertProfile(profile, exclusions());
            reloadWhy.clear(); changedIp.clear();
            setNote("Saved. Load it in WireSock.", false);
        } catch (const std::exception& e) { output.clear(); setNote(e.what(), true); }
    }
    bool measured() const {
        return ready && zonesDone && std::all_of(joins.begin(), joins.end(), [&](auto& j) { return ms.count(j.ip) > 0; });
    }

private:
    fs::path logs, data;
    std::atomic<bool> quit{false};
    std::condition_variable cv;
    std::vector<std::thread> threads;

    static fs::path exeDir() {
        wchar_t b[MAX_PATH * 4];
        GetModuleFileNameW(nullptr, b, MAX_PATH * 4);
        return fs::path(b).parent_path();
    }
    void setNote(const std::string& s, bool bad) { note = s; noteBad = bad; }
    std::vector<std::string> exclusions() const { return core::exclusionList(zones, servers, web); }

    // 이미 변환해 둔 프로필의 내용이 달라져야 할 때만 다시 쓴다.
    bool refresh(const std::string& why) {
        if (!canConvert() || !core::refreshProfile(profile, exclusions())) return false;
        output = core::splitPath(profile);
        reloadWhy = why; changedIp.clear();
        return true;
    }

    // 실행할 때 한 번: 공지된 구역을 조회하고 하나씩 검증한 뒤 프로필에 반영한다.
    void verifyZones() {
        const std::wstring host = envOr(L"RBX_RANGES_HOST", L"stat.ripe.net");
        const core::Zones announced = core::parseZones(verify::fetchAnnounced(host));
        SYSTEMTIME t;
        GetLocalTime(&t);
        char at[32];
        snprintf(at, sizeof at, "%02d/%02d %02d:%02d", t.wMonth, t.wDay, t.wHour, t.wMinute);
        core::Zones before;
        core::Zones todo;
        { std::lock_guard l(m); before = zones; todo = listed = announced.empty() ? before : announced;
          zoneSource = announced.empty() ? "Saved list (" + utf8(host) + " lookup failed " + at + ")" : "RIPEstat (" + utf8(host) + "), updated " + at; }
        verify::checkZones(todo, quit, [this](int zone, verify::ZoneResult r) { std::lock_guard l(m); checks[zone] = r; });
        if (quit) return;
        std::lock_guard l(m);
        std::map<int, core::Check> results;
        for (auto& [zone, r] : checks) results[zone] = r.check;
        zones = core::mergeZones(before, results);
        zonesDone = true;
        zoneInfo = std::to_string(zones.size()) + " of " + std::to_string(checks.size()) + " zones verified" + (announced.empty() ? " (lookup failed, saved list)" : "");
        try {
            if (zones != before) core::saveZones(data / "verified-zones.txt", zones);
            refresh("Profile updated.");
        } catch (const std::exception& e) { setNote(e.what(), true); }
    }

    // 잠깐 느려진 순간의 값이 남지 않도록, 간격을 두고 두 번 더 재서 가장 낮은 값을 쓴다.
    void remeasureZones() {
        std::vector<int> valid;
        std::vector<std::string> ips;
        { std::lock_guard l(m); for (auto& [zone, r] : checks) if (r.check == core::Check::Valid) { valid.push_back(zone); ips.push_back("128.116." + std::to_string(zone) + ".3"); } }
        for (int pass = 0; pass < 2; pass++) {
            { std::unique_lock l(m); if (cv.wait_for(l, std::chrono::seconds(3), [this] { return quit.load(); })) return; }
            const auto t = core::connectMs(ips);
            std::lock_guard l(m);
            for (size_t i = 0; i < valid.size(); i++) {
                int& best = checks[valid[i]].ms;
                if (t[i] >= 0 && (best < 0 || t[i] < best)) best = t[i];
            }
        }
    }

    // 새 접속과 현재 웹 연결을 상태에 반영한다.
    void apply(const std::vector<core::Join>& found, const std::set<std::string>& live, bool first) {
        std::string added, broken;
        for (auto& j : found) {
            joins.insert(joins.begin(), j);
            if (!web.count(j.ip) && servers.insert(j.ip).second) added = j.ip;
        }
        // 제외한 범위로 웹 연결이 나갔다면 그 범위의 규칙이 틀린 것이다. VPN으로 되돌린다.
        for (auto& ip : live)
            if ((core::inZones(ip, zones) || servers.count(ip)) && web.insert(ip).second) { webSeen.insert(ip); broken = ip; }
        try {
            if (!added.empty()) core::saveServers(data / "game-servers.txt", servers);
            if (!broken.empty()) {
                core::saveServers(data / "web-seen.txt", webSeen);
                if (!refresh("Web traffic seen at " + broken + ". Range put back on the VPN.")) changedIp = broken;
            } else if (!added.empty() && !core::inZones(added, zones)) {
                if (!refresh("New game server " + added + ".") && !first && zonesDone) changedIp = added;
            }
        } catch (const std::exception& e) { setNote(e.what(), true); }
        ready = true;
    }

    void watch() {
        core::LogReader reader(logs);
        const std::wstring exe = envOr(L"RBX_PROCESS", L"RobloxPlayerBeta.exe");
        const auto dns = core::webIps();
        { std::lock_guard l(m); web.insert(dns.begin(), dns.end()); }
        for (bool first = true;; first = false) {
            const auto found = reader.poll();
            const auto live = verify::webConnections(exe);
            { std::lock_guard l(m); apply(found, live, first); }
            std::set<std::string> done;
            for (auto j = found.rbegin(); j != found.rend(); ++j) { // 최신 서버부터 잰다
                if (quit) return;
                if (!done.insert(j->ip).second) continue;
                const int v = core::estimateMs(j->ip);
                std::lock_guard l(m);
                ms[j->ip] = v;
            }
            std::unique_lock l(m);
            if (cv.wait_for(l, std::chrono::seconds(1), [this] { return quit.load(); })) return;
        }
    }
};
