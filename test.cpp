#include "core.h"
#include <iostream>
using namespace core;
static int failed = 0;
#define CHECK(x) do { if (!(x)) { failed++; std::cout << "FAIL line " << __LINE__ << ": " #x "\n"; } } while (0)

static std::string row(const std::string& ip) {
    return "2026-12-22T14:25:00.724Z,10.72,0280,7 [FLog::Network] UDMUX Address = " + ip + ", Port = 49915 | RCC Server Address = 10.32.0.231, Port = 49915\n";
}
static size_t count(const std::string& s, const std::string& n) {
    size_t c = 0;
    for (size_t p = 0; (p = s.find(n, p)) != std::string::npos; p += n.size()) c++;
    return c;
}

int main() {
    auto j = parseServer(row("128.116.54.33"));
    CHECK(j && j->ip == "128.116.54.33" && j->port == 49915 && j->at == "2026-12-22T14:25:00.724Z");
    CHECK(!parseServer(row("10.32.0.1")));
    CHECK(!parseServer(row("999.1.1.1")));
    CHECK(!parseServer("garbage"));
    const std::string conf = "[Interface]\r\nPrivateKey = FAKEKEY=\r\n\r\n[Peer]\r\nPublicKey = FAKEPUB=\r\nAllowedIPs = 0.0.0.0/0\r\nAllowedApps = RobloxPlayerBeta\r\nDisallowedIPs = 128.116.54.33, 192.168.0.0/16\r\nEndpoint = 192.0.2.1:51820\r\n";
    auto out = patchProfile(conf, exclusionList({}, {"128.116.46.33", "128.116.200.40"}));
    CHECK(count(out, "DisallowedIPs") == 1);
    CHECK(count(out, "128.116.54.33") == 0); // guessed earlier, never observed here
    CHECK(count(out, "128.116.46.33/32") == 1 && count(out, "128.116.200.40/32") == 1);
    CHECK(count(out, "128.116.") == 2);
    CHECK(count(patchProfile("[Peer]\nEndpoint = x\n", {}), "DisallowedIPs") == 0);
    CHECK(exclusionList({}, {"128.116.5.33", "128.116.54.3"}, {"128.116.54.3"}) == std::vector<std::string>{"128.116.5.33/32"});
    CHECK(count(out, "192.168.0.0/16") == 1);
    CHECK(count(out, "128.116.54.3/32") == 0);
    CHECK(patchProfile(out, exclusionList({}, {"128.116.46.33", "128.116.200.40"})) == out);
    for (auto s : {"PrivateKey = FAKEKEY=\r\n", "AllowedApps = RobloxPlayerBeta\r\n", "AllowedIPs = 0.0.0.0/0\r\n", "Endpoint = 192.0.2.1:51820\r\n"}) CHECK(count(out, s) == 1);
    CHECK(count(out, "AllowedApps") == 1);
    out = patchProfile("[Peer]\nEndpoint = x\n", {"128.116.5.33/32"});
    CHECK(out == "[Peer]\nEndpoint = x\nAllowedApps = RobloxPlayerBeta\nDisallowedIPs = 128.116.5.33/32\n");
    out = patchProfile("[Peer]\n#@ws:AllowedApps = chrome, C:\\Apps #1\\a.exe\n#@ws:DisallowedIPs = 10.0.0.0/8\n# note = kept\n", {"128.116.5.33/32"});
    CHECK(out == "[Peer]\n# note = kept\nAllowedApps = chrome, C:\\Apps #1\\a.exe, RobloxPlayerBeta\nDisallowedIPs = 10.0.0.0/8, 128.116.5.33/32\n");
    CHECK(patchProfile(out, {"128.116.5.33/32"}) == out);
    // Idempotence: converting a converted profile changes nothing, whatever the input looks like.
    const auto list = exclusionList({5, 54}, {"128.116.46.33", "128.116.54.33"});
    for (std::string in : {"[Peer]", "[Peer]\n", "[Peer]\r\nEndpoint = x\r\n\r\n\r\n", "[Interface]\nDNS = 1.1.1.1\n[Peer]\nEndpoint = a\n\n[Peer]\nEndpoint = b",
                           "[Peer]\nDisallowedIPs = 10.0.0.0/8\n#@ws:DisallowedIPs = 10.0.0.0/8, 128.116.9.33/32\nallowedapps=ROBLOXPLAYERBETA.exe\n",
                           "[Peer]\nDisallowedIPs =\nAllowedApps =\n", "[Peer]\nEndpoint = x\n[Other]\nKey = v\n"}) {
        const std::string once = patchProfile(in, list);
        CHECK(patchProfile(once, list) == once);
        CHECK(patchProfile(in, list) == once);
        const size_t peers = count(in, "[Peer]");
        CHECK(count(once, "DisallowedIPs") == peers && count(lower(once), "allowedapps") == peers && count(lower(once), "robloxplayerbeta") == peers);
        CHECK(count(once, "128.116.54.32/27") == peers && count(once, "128.116.46.33/32") == peers);
    }
    bool threw = false;
    try { patchProfile("[Interface]\n", {}); } catch (const std::exception&) { threw = true; }
    CHECK(threw);

    fs::path dir = fs::temp_directory_path() / (L"rbxsplit-테스트-" + std::to_wstring(GetCurrentProcessId()));
    fs::create_directories(dir);
    writeFile(dir / L"내 프로필.conf", conf);
    auto dst = convertProfile(dir / L"내 프로필.conf", {});
    CHECK(dst.filename() == L"내 프로필-split.conf" && readFile(dir / L"내 프로필.conf") == conf);
    threw = false;
    try { convertProfile(dst, {}); } catch (const std::exception&) { threw = true; }
    CHECK(threw);

    fs::path log = dir / L"0.1_x_Player_AAAA_last.log";
    writeFile(log, row("128.116.46.33"));
    writeFile(dir / L"0.1_x_Player_BBBB_CrashHandler_last.log", row("128.116.47.33"));
    LogReader r(dir);
    auto a = r.poll();
    CHECK(a.size() == 1 && a[0].ip == "128.116.46.33");
    std::string l = row("128.116.201.77");
    { std::ofstream f(log, std::ios::binary | std::ios::app); f << l.substr(0, 70); }
    CHECK(r.poll().empty());
    { std::ofstream f(log, std::ios::binary | std::ios::app); f << l.substr(70); }
    a = r.poll();
    CHECK(a.size() == 1 && a[0].ip == "128.116.201.77");
    CHECK(r.poll().empty());

    CHECK(!refreshProfile(dir / L"\uB0B4 \uD504\uB85C\uD544.conf", {}));
    CHECK(refreshProfile(dir / L"\uB0B4 \uD504\uB85C\uD544.conf", {"128.116.5.33/32"}) && count(readFile(dst), "128.116.5.33/32") == 1);
    fs::remove(dst);
    CHECK(!refreshProfile(dir / L"\uB0B4 \uD504\uB85C\uD544.conf", {"128.116.5.33/32"}) && !fs::exists(dst));
    std::string js = "{\"prefix\":\"128.116.0.0/17\"},{\"prefix\":\"103.140.28.0/23\"},{\"prefix\":\"128.116.5.0/24\"},{\"prefix\":\"128.116.54.0/24\"}";
    CHECK((parseZones(js) == Zones{5, 54}) && parseZones("<html>error</html>").empty());
    CHECK((mergeZones({1, 2, 3}, {{1, Check::Valid}, {2, Check::NoReply}, {3, Check::Wrong}, {4, Check::NoReply}, {5, Check::Valid}}) == Zones{1, 2, 5}));
    using V = std::vector<std::string>;
    CHECK((exclusionList({54}, {"128.116.54.33", "128.116.46.33"}) == V{"128.116.54.32/27", "128.116.54.64/26", "128.116.54.128/25", "128.116.46.33/32"}));
    CHECK((exclusionList({54}, {"128.116.54.33"}, {"128.116.54.40"}) == V{"128.116.54.64/26", "128.116.54.128/25", "128.116.54.33/32"}));
    CHECK(inZones("128.116.54.32", {54}) && !inZones("128.116.54.31", {54}) && !inZones("128.116.55.33", {54}));
    saveZones(dir / "z.txt", {5, 54});
    CHECK((loadZones(dir / "z.txt") == Zones{5, 54}) && loadZones(dir / "none.txt").empty());

    saveServers(dir / "s.txt", {"128.116.201.77", "10.0.0.1"});
    CHECK(loadServers(dir / "s.txt") == std::set<std::string>{"128.116.201.77"});
    fs::remove_all(dir);
    std::cout << (failed ? "FAILED\n" : "ALL PASSED\n");
    return failed != 0;
}
