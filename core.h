// 화면과 무관한 핵심 기능: 로그 해석, 프로필 변환, 주소 저장, 지연 측정
#pragma once
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace core {
namespace fs = std::filesystem;

struct Join { std::string at, ip; int port = 0; };

inline bool parseIPv4(const std::string& s, int (&o)[4]) {
    int part = 0, val = 0, digits = 0;
    for (size_t i = 0; i <= s.size(); i++) {
        if (i < s.size() && std::isdigit((unsigned char)s[i])) {
            val = val * 10 + (s[i] - '0');
            if (++digits > 3 || val > 255) return false;
        } else if (i == s.size() || s[i] == '.') {
            if (!digits || part > 3) return false;
            o[part++] = val; val = digits = 0;
        } else return false;
    }
    return part == 4;
}

inline bool isPublicIPv4(const std::string& s) {
    int o[4];
    if (!parseIPv4(s, o)) return false;
    int a = o[0], b = o[1];
    return !(a == 0 || a == 10 || a == 127 || a >= 224 || (a == 100 && b >= 64 && b < 128) ||
             (a == 169 && b == 254) || (a == 172 && b >= 16 && b < 32) || (a == 192 && b == 168));
}

inline std::optional<Join> parseServer(const std::string& line) {
    static const std::string A = "UDMUX Address = ", P = ", Port = ";
    size_t a = line.find(A), c = line.find(',');
    if (a == std::string::npos || c == std::string::npos || c < 20 || c > 30 || line[c - 1] != 'Z') return {};
    size_t p = line.find(P, a);
    if (p == std::string::npos) return {};
    Join j{line.substr(0, c), line.substr(a + A.size(), p - a - A.size()), std::atoi(line.c_str() + p + P.size())};
    if (!isPublicIPv4(j.ip)) return {};
    return j;
}

// Roblox address 128.116.<zone>.<host>
struct Address { int zone, host; };
inline std::optional<Address> robloxAddress(const std::string& ip) {
    int o[4];
    if (!parseIPv4(ip, o) || o[0] != 128 || o[1] != 116) return {};
    return Address{o[2], o[3]};
}
// Guessed entries written by earlier versions: 128.116.N.33/32
inline bool isOldEntry(const std::string& s) {
    if (s.size() < 3 || s.compare(s.size() - 3, 3, "/32") != 0) return false;
    const auto a = robloxAddress(s.substr(0, s.size() - 3));
    return a && a->zone < 128 && a->host == 33;
}
// A zone N is 128.116.N.0/24. It is used only after 128.116.N.3 proved to be Roblox's web server;
// then .0-.31 stays on the VPN and .32-.255 goes direct.
using Zones = std::set<int>;
enum class Check { Valid, Wrong, NoReply };
// Reads "128.116.N.0/24" entries from the RIPEstat reply.
inline Zones parseZones(const std::string& json) {
    static const std::string K = "\"128.116.";
    Zones z;
    for (size_t p = 0; (p = json.find(K, p)) != std::string::npos;) {
        p += K.size();
        size_t e = json.find('"', p);
        if (e == std::string::npos) break;
        int o[4];
        std::string v = json.substr(p, e - p);
        if (v.size() > 5 && v.compare(v.size() - 5, 5, ".0/24") == 0 && parseIPv4("128.116." + v.substr(0, v.size() - 3), o)) z.insert(o[2]);
    }
    return z;
}
// A zone verified earlier survives a missing reply, but not a wrong certificate.
inline Zones mergeZones(const Zones& verifiedBefore, const std::map<int, Check>& now) {
    Zones z;
    for (auto& [n, c] : now) if (c == Check::Valid || (c == Check::NoReply && verifiedBefore.count(n))) z.insert(n);
    return z;
}
inline bool inZones(const std::string& ip, const Zones& zones) {
    const auto a = robloxAddress(ip);
    return a && a->host >= 32 && zones.count(a->zone);
}
// Verified zones, plus logged game servers outside them. A range that holds a known web address stays on the VPN.
inline std::vector<std::string> exclusionList(const Zones& zones, const std::set<std::string>& observed, const std::set<std::string>& web = {}) {
    std::vector<std::string> v;
    std::set<std::string> covered;
    struct Part { int lo, hi; const char* cidr; };
    for (int n : zones)
        for (Part r : {Part{32, 63, ".32/27"}, Part{64, 127, ".64/26"}, Part{128, 255, ".128/25"}}) {
            auto inside = [&](const std::string& ip) {
                const auto a = robloxAddress(ip);
                return a && a->zone == n && a->host >= r.lo && a->host <= r.hi;
            };
            if (std::any_of(web.begin(), web.end(), inside)) continue;
            v.push_back("128.116." + std::to_string(n) + r.cidr);
            for (auto& ip : observed) if (inside(ip)) covered.insert(ip);
        }
    for (auto& ip : observed) if (!covered.count(ip) && !web.count(ip)) v.push_back(ip + "/32");
    return v;
}

inline std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
inline std::string lower(std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; }

// Merges the addresses and Roblox into one [Peer] section; every other line is kept.
inline std::vector<std::string> patchPeer(const std::vector<std::string>& peer, const std::vector<std::string>& ips) {
    std::vector<std::string> all, apps, rest;
    auto add = [](std::vector<std::string>& v, const std::string& s) { if (std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s); };
    for (auto& l : peer) {
        size_t eq = l.find('=');
        std::string key = eq == std::string::npos ? "" : lower(trim(l.substr(0, eq)));
        if (key.rfind("#@ws:", 0) == 0) key = trim(key.substr(5)); // WireSock also accepts its own keys with this prefix
        const bool isIps = key == "disallowedips", isApps = key == "allowedapps";
        if (!isIps && !isApps) { rest.push_back(l); continue; }
        std::string v = l.substr(eq + 1);
        if (isIps) v = v.substr(0, v.find('#'));
        for (size_t p = 0; p <= v.size();) {
            size_t c = std::min(v.find(',', p), v.size());
            std::string s = trim(v.substr(p, c - p));
            p = c + 1;
            if (s.empty()) continue;
            if (isApps) { add(apps, s); continue; }
            int o[4];
            if (parseIPv4(s, o)) s += "/32";
            if (!isOldEntry(s)) add(all, s);
        }
    }
    for (auto& ip : ips) add(all, ip);
    if (std::none_of(apps.begin(), apps.end(), [](auto& a) { return lower(a).find("robloxplayer") != std::string::npos; })) apps.push_back("RobloxPlayerBeta");
    auto join = [](const char* k, const std::vector<std::string>& v) {
        std::string r = k;
        for (size_t i = 0; i < v.size(); i++) r += (i ? ", " : " = ") + v[i];
        return r;
    };
    size_t end = rest.size();
    while (end > 1 && trim(rest[end - 1]).empty()) end--;
    if (!all.empty()) rest.insert(rest.begin() + end, join("DisallowedIPs", all));
    rest.insert(rest.begin() + end, join("AllowedApps", apps));
    return rest;
}
// [Peer]마다 DisallowedIPs를 한 줄로 합친다. 기존 항목과 다른 설정은 유지한다.
inline std::string patchProfile(const std::string& text, const std::vector<std::string>& ips) {
    const std::string eol = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::vector<std::string> lines, out, peer;
    for (size_t pos = 0;;) {
        size_t n = text.find('\n', pos);
        std::string l = text.substr(pos, n == std::string::npos ? n : n - pos);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        lines.push_back(l);
        if (n == std::string::npos) break;
        pos = n + 1;
    }
    bool inPeer = false; int peers = 0;
    auto flush = [&] {
        if (!inPeer) return;
        const auto done = patchPeer(peer, ips);
        out.insert(out.end(), done.begin(), done.end());
        peer.clear(); inPeer = false;
    };
    for (auto& l : lines) {
        std::string t = lower(trim(l));
        if (!t.empty() && t[0] == '[') {
            flush();
            if (t.rfind("[peer]", 0) == 0) { inPeer = true; peers++; }
        }
        (inPeer ? peer : out).push_back(l);
    }
    flush();
    if (!peers) throw std::runtime_error("No [Peer] section. Is this a WireGuard/WireSock profile?");
    std::string r;
    for (size_t i = 0; i < out.size(); i++) r += (i ? eol : "") + out[i];
    return r;
}

inline std::string readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("Could not open the file");
    return {std::istreambuf_iterator<char>(f), {}};
}
inline void writeFile(const fs::path& p, const std::string& s) {
    fs::path tmp = p; tmp += L".tmp";
    {
        std::ofstream f(tmp, std::ios::binary);
        f << s; f.flush();
        if (!f) throw std::runtime_error("Could not save the file");
    }
    if (!MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        throw std::runtime_error("Could not replace the file");
    }
}

inline fs::path splitPath(const fs::path& src) {
    std::wstring stem = src.stem().wstring();
    if (stem.size() >= 6 && stem.compare(stem.size() - 6, 6, L"-split") == 0)
        throw std::runtime_error("This is already a -split file. Choose the original profile.");
    return src.parent_path() / (stem + L"-split.conf");
}
inline fs::path convertProfile(const fs::path& src, const std::vector<std::string>& ranges) {
    fs::path dst = splitPath(src);
    writeFile(dst, patchProfile(readFile(src), ranges));
    return dst;
}
// Rewrites an existing -split profile only when its content would change.
inline bool refreshProfile(const fs::path& src, const std::vector<std::string>& ranges) {
    fs::path dst = splitPath(src);
    if (!fs::exists(dst)) return false;
    std::string now = patchProfile(readFile(src), ranges);
    if (readFile(dst) == now) return false;
    writeFile(dst, now);
    return true;
}

class LogReader {
    struct State { uintmax_t pos = 0; std::string rest; };
    std::map<fs::path, State> seen;
    fs::path dir;
public:
    explicit LogReader(fs::path d) : dir(std::move(d)) {}
    // 이전 호출 이후에 추가된 줄에서 접속 기록을 찾는다. 첫 호출은 전체를 읽는다.
    std::vector<Join> poll() {
        std::vector<Join> found;
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            std::wstring n = it->path().filename().wstring();
            if (n.find(L"_Player_") == std::wstring::npos || n.find(L"CrashHandler") != std::wstring::npos || it->path().extension() != L".log") continue;
            State& st = seen[it->path()];
            std::ifstream f(it->path(), std::ios::binary | std::ios::ate); // 열어서 크기를 재야 최신 값이 나온다
            if (!f) continue;
            uintmax_t size = (uintmax_t)f.tellg();
            if (size < st.pos) st = {};
            if (size == st.pos) continue;
            std::string buf((size_t)(size - st.pos), '\0');
            f.seekg((std::streamoff)st.pos);
            f.read(buf.data(), (std::streamsize)buf.size());
            buf.resize((size_t)f.gcount());
            st.pos += buf.size();
            buf = st.rest + buf;
            size_t p = 0;
            for (size_t e; (e = buf.find('\n', p)) != std::string::npos; p = e + 1)
                if (auto j = parseServer(buf.substr(p, e - p))) found.push_back(*j);
            st.rest = buf.substr(p);
        }
        std::sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.at < b.at; });
        return found;
    }
};

inline Zones loadZones(const fs::path& p) {
    Zones z;
    std::ifstream f(p);
    for (int n; f >> n;) if (n >= 0 && n <= 255) z.insert(n);
    return z;
}
inline void saveZones(const fs::path& p, const Zones& z) {
    std::string t;
    for (int n : z) t += std::to_string(n) + "\n";
    writeFile(p, t);
}
inline std::set<std::string> loadServers(const fs::path& p) {
    std::set<std::string> s;
    std::ifstream f(p);
    for (std::string l; std::getline(f, l);) if (l = trim(l); isPublicIPv4(l)) s.insert(l);
    return s;
}
inline void saveServers(const fs::path& p, const std::set<std::string>& s) {
    std::string t;
    for (auto& ip : s) t += ip + "\n";
    writeFile(p, t);
}

inline std::set<std::string> webIps() {
    std::set<std::string> r;
    for (const char* h : {"www.roblox.com", "apis.roblox.com", "games.roblox.com", "gamejoin.roblox.com", "assetgame.roblox.com", "auth.roblox.com"}) {
        addrinfo hint{}, *res = nullptr;
        hint.ai_family = AF_INET;
        if (getaddrinfo(h, nullptr, &hint, &res)) continue;
        for (auto* a = res; a; a = a->ai_next) {
            char b[64];
            if (inet_ntop(AF_INET, &((sockaddr_in*)a->ai_addr)->sin_addr, b, sizeof b)) r.insert(b);
        }
        freeaddrinfo(res);
    }
    return r;
}

// TCP connect time to port 443 of each address, -1 without a reply. One connection starts every 10 ms:
// an idle Wi-Fi adapter dozes and holds replies until the next beacon (102.4 ms), steady traffic keeps it awake.
inline std::vector<int> connectMs(const std::vector<std::string>& ips) {
    struct Try { SOCKET s; LARGE_INTEGER start; };
    std::vector<Try> tries;
    std::vector<int> out(ips.size(), -1);
    LARGE_INTEGER f, now;
    QueryPerformanceFrequency(&f);
    auto since = [&](const LARGE_INTEGER& t) { QueryPerformanceCounter(&now); return 1000.0 * (double)(now.QuadPart - t.QuadPart) / (double)f.QuadPart; };
    for (;;) {
        if (tries.size() < ips.size() && (tries.empty() || since(tries.back().start) >= 10)) {
            Try t{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP), {}};
            u_long nb = 1;
            sockaddr_in a{};
            a.sin_family = AF_INET; a.sin_port = htons(443);
            inet_pton(AF_INET, ips[tries.size()].c_str(), &a.sin_addr);
            QueryPerformanceCounter(&t.start);
            if (t.s != INVALID_SOCKET) { ioctlsocket(t.s, FIONBIO, &nb); connect(t.s, (sockaddr*)&a, sizeof a); }
            tries.push_back(t);
        }
        fd_set w;
        FD_ZERO(&w);
        for (auto& t : tries) if (t.s != INVALID_SOCKET) {
            if (since(t.start) > 2000) { closesocket(t.s); t.s = INVALID_SOCKET; }
            else FD_SET(t.s, &w);
        }
        if (!w.fd_count) {
            if (tries.size() == ips.size()) return out;
            Sleep(1);
            continue;
        }
        timeval tv{0, 2000};
        if (select(0, nullptr, &w, nullptr, &tv) <= 0) continue;
        for (size_t i = 0; i < tries.size(); i++)
            if (tries[i].s != INVALID_SOCKET && FD_ISSET(tries[i].s, &w)) {
                out[i] = (int)(since(tries[i].start) + 0.5);
                closesocket(tries[i].s);
                tries[i].s = INVALID_SOCKET;
            }
    }
}// 같은 대역의 웹 서버(.3)까지 TCP 연결 시간(ms). 게임 핑의 근삿값이며 실패하면 -1
inline int estimateMs(const std::string& ip) {
    const auto t = connectMs(std::vector<std::string>(3, ip.substr(0, ip.rfind('.')) + ".3"));
    int best = -1;
    for (int v : t) if (v >= 0 && (best < 0 || v < best)) best = v;
    return best;
}
inline std::string localTime(const std::string& iso) {
    SYSTEMTIME u{}, l{};
    int y, mo, d, h, mi, s;
    if (sscanf(iso.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &s) != 6) return iso;
    u.wYear = (WORD)y; u.wMonth = (WORD)mo; u.wDay = (WORD)d; u.wHour = (WORD)h; u.wMinute = (WORD)mi; u.wSecond = (WORD)s;
    if (!SystemTimeToTzSpecificLocalTime(nullptr, &u, &l)) return iso;
    char b[32]; snprintf(b, sizeof b, "%02d/%02d %02d:%02d:%02d", l.wMonth, l.wDay, l.wHour, l.wMinute, l.wSecond);
    return b;
}
} // namespace core
