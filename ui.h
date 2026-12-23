// 화면 (ImGui 기본 스타일). ImGui 창이 곧 프로그램 창이다.
#pragma once
#include "app.h"
#include "imgui.h"

namespace ui {
constexpr float WIDTH = 460, HEIGHT = 300, MIN_WIDTH = 360, MIN_HEIGHT = 200;
struct Result { bool open = true, choose = false, show = false; ImVec2 size; };

inline const char* verdict(int ms) { return ms < 0 ? "UNKNOWN" : ms <= 120 ? "GOOD" : ms <= 180 ? "OK" : "FAR - REJOIN"; }
inline std::string subnet(const std::string& ip) { return ip.substr(0, ip.rfind('.')); }
inline const char* knownRegion(const std::string& net) { // 게임 화면의 Region 표시로 직접 확인한 대역만
    return net == "128.116.97" ? "Singapore" : net == "128.116.5" ? "Frankfurt" : nullptr;
}
inline std::string region(const std::string& ip) {
    const char* r = knownRegion(subnet(ip));
    return r ? r : subnet(ip) + ".x";
}
inline std::string fileName(const fs::path& p) { return utf8(p.filename().wstring()); }

struct Latency { int ms; std::string text; };
inline Latency latency(const App& app, const std::string& ip) {
    auto it = app.ms.find(ip);
    if (it == app.ms.end()) return {-1, "measuring"};
    return {it->second, it->second < 0 ? "no reply" : std::to_string(it->second) + " ms"};
}

// 글자가 다 들어갈 때만 버튼을 같은 줄에 둔다.
inline void sameLineIfFits(const char* label) {
    const float w = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < w) ImGui::NewLine();
}
inline void wrappedDisabled(const std::string& s) {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("%s", s.c_str());
    ImGui::PopTextWrapPos();
}

inline std::string title(const App& app) {
    if (!app.reloadWhy.empty()) return "RbxSplit | RELOAD PROFILE";
    if (!app.changedIp.empty()) return "RbxSplit | CONVERT AGAIN";
    if (app.joins.empty()) return "RbxSplit";
    const std::string& ip = app.joins.front().ip;
    const Latency t = latency(app, ip);
    return std::string("RbxSplit | ") + verdict(t.ms) + " | " + region(ip) + " | " + t.text;
}

// 해야 할 일이 있을 때만 탭 위에 나온다.
inline void alerts(App& app) {
    if (!app.reloadWhy.empty()) {
        ImGui::TextWrapped("%s", app.reloadWhy.c_str());
        ImGui::TextWrapped("Reload %s in WireSock, then rejoin.", fileName(app.output).c_str());
        if (ImGui::Button("Done")) app.reloadWhy.clear();
    } else if (!app.changedIp.empty()) {
        ImGui::TextWrapped("Address list changed: %s", app.changedIp.c_str());
        ImGui::TextWrapped("Press Convert in Settings, then load the file in WireSock.");
        if (ImGui::Button("Dismiss")) app.changedIp.clear();
    } else return;
    ImGui::Separator();
}

inline void status(const App& app) {
    if (app.joins.empty()) {
        ImGui::TextWrapped("%s", app.ready ? "No joins found yet. Join a Roblox game and it will show up here." : "Reading logs...");
        return;
    }
    const core::Join& j = app.joins.front();
    const Latency t = latency(app, j.ip);
    const char* direct = app.web.count(j.ip) ? "no, web address" : core::inZones(j.ip, app.zones) ? "yes, verified zone" : app.servers.count(j.ip) ? "yes, logged game server" : "no";
    ImGui::TextUnformatted(verdict(t.ms));
    ImGui::Text("%s, %s", region(j.ip).c_str(), t.text.c_str());
    wrappedDisabled("Estimated latency. In-game ping is usually higher.");
    ImGui::Separator();
    ImGui::Text("Direct   %s", direct);
    ImGui::Text("Server   %s:%d", j.ip.c_str(), j.port);
    ImGui::Text("Joined   %s", core::localTime(j.at).c_str());
}

// Roblox가 공지한 구역 목록. 제목을 누르면 그 열로 정렬한다.
inline void servers(const App& app) {
    struct Row { int zone, ms, joins; std::string net, region, check, route; };
    std::vector<Row> rows;
    int verified = 0;
    for (int z : app.listed) {
        Row r{z, -1, 0, "128.116." + std::to_string(z), "-", "Checking", "VPN"};
        if (const char* known = knownRegion(r.net)) r.region = known;
        for (auto& j : app.joins) r.joins += subnet(j.ip) == r.net;
        if (auto it = app.checks.find(z); it != app.checks.end()) {
            const core::Check c = it->second.check;
            r.ms = it->second.ms;
            r.check = c == core::Check::Valid ? "Verified" : c == core::Check::Wrong ? "Bad cert" : "No reply";
            verified += c == core::Check::Valid;
        }
        if (app.zones.count(z)) r.route = "Direct";
        else if (std::any_of(app.servers.begin(), app.servers.end(), [&](auto& ip) { return subnet(ip) == r.net; })) r.route = "Partial";
        rows.push_back(std::move(r));
    }
    if (rows.empty()) {
        ImGui::TextUnformatted(app.zonesDone ? "No zones to show." : "Looking up Roblox zones...");
        if (app.zonesDone) wrappedDisabled(app.zoneSource);
        return;
    }
    wrappedDisabled("Roblox AS22697: " + std::to_string(rows.size()) + " zones, " + std::to_string(app.checks.size()) + " checked, " + std::to_string(verified) + " verified");
    const auto flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Borders | ImGuiTableFlags_Resizable | ImGuiTableFlags_Sortable | ImGuiTableFlags_SizingStretchProp;
    // 표 아래에 출처 줄이 들어갈 자리를 남긴다.
    const float footer = ImGui::CalcTextSize(app.zoneSource.c_str(), nullptr, false, ImGui::GetContentRegionAvail().x).y + ImGui::GetStyle().ItemSpacing.y;
    if (!ImGui::BeginTable("servers", 6, flags, {0, -footer})) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Zone", 0, 0.88f);
    ImGui::TableSetupColumn("Region", 0, 0.75f);
    ImGui::TableSetupColumn("Latency", ImGuiTableColumnFlags_DefaultSort, 0.75f);
    ImGui::TableSetupColumn("Check", 0, 0.68f);
    ImGui::TableSetupColumn("Route", 0, 0.62f);
    ImGui::TableSetupColumn("Joins", ImGuiTableColumnFlags_PreferSortDescending, 0.58f);
    ImGui::TableHeadersRow();
    if (const ImGuiTableSortSpecs* s = ImGui::TableGetSortSpecs(); s && s->SpecsCount) {
        const int col = s->Specs[0].ColumnIndex;
        const bool desc = s->Specs[0].SortDirection == ImGuiSortDirection_Descending;
        std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
            if (col == 2 && (a.ms < 0 || b.ms < 0)) return a.ms >= 0 && b.ms < 0; // 측정값이 없는 구역은 항상 아래
            const Row &x = desc ? b : a, &y = desc ? a : b;
            switch (col) {
            case 1: return x.region < y.region;
            case 2: return x.ms < y.ms;
            case 3: return x.check < y.check;
            case 4: return x.route < y.route;
            case 5: return x.joins < y.joins;
            default: return x.zone < y.zone;
            }
        });
    }
    for (auto& r : rows) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn(); ImGui::TextUnformatted(r.net.c_str());
        ImGui::TableNextColumn(); ImGui::TextUnformatted(r.region.c_str());
        ImGui::TableNextColumn(); if (r.ms >= 0) ImGui::Text("%d ms", r.ms); else ImGui::TextUnformatted("-");
        ImGui::TableNextColumn(); ImGui::TextUnformatted(r.check.c_str());
        ImGui::TableNextColumn(); ImGui::TextUnformatted(r.route.c_str());
        ImGui::TableNextColumn(); if (r.joins) ImGui::Text("%d", r.joins); else ImGui::TextUnformatted("-");
    }
    ImGui::EndTable();
    wrappedDisabled(app.zoneSource);
}

inline void history(const App& app) {
    std::vector<std::vector<const core::Join*>> groups; // 대역별 묶음, 최근에 접속한 대역부터
    std::map<std::string, size_t> index;
    for (auto& j : app.joins) {
        auto [it, isNew] = index.try_emplace(subnet(j.ip), groups.size());
        if (isNew) groups.emplace_back();
        groups[it->second].push_back(&j);
    }
    const auto flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Borders | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp;
    if (!ImGui::BeginTable("history", 4, flags)) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Region", 0, 1.5f);
    ImGui::TableSetupColumn("Latency", 0, 0.8f);
    ImGui::TableSetupColumn("Joins", 0, 0.5f);
    ImGui::TableSetupColumn("Last joined", 0, 1.3f);
    ImGui::TableHeadersRow();
    for (auto& g : groups) {
        const core::Join& last = *g.front();
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const bool open = ImGui::TreeNodeEx(subnet(last.ip).c_str(), ImGuiTreeNodeFlags_SpanAllColumns, "%s", region(last.ip).c_str());
        ImGui::TableNextColumn(); ImGui::TextUnformatted(latency(app, last.ip).text.c_str());
        ImGui::TableNextColumn(); ImGui::Text("%d", (int)g.size());
        ImGui::TableNextColumn(); ImGui::TextUnformatted(core::localTime(last.at).c_str());
        if (!open) continue;
        for (auto* j : g) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(j->ip.c_str());
            ImGui::TableSetColumnIndex(3); ImGui::TextUnformatted(core::localTime(j->at).c_str());
        }
        ImGui::TreePop();
    }
    ImGui::EndTable();
}

// 위에서 아래로 작업 순서대로: 원본 고르기 -> 검증 상태 -> 변환 -> 결과
inline void settings(App& app, Result& r) {
    ImGui::SeparatorText("Original profile");
    ImGui::TextWrapped("%s", app.profile.empty() ? "Choose the original .conf from Proton VPN" : fileName(app.profile).c_str());
    r.choose = ImGui::Button("Choose...");

    ImGui::SeparatorText("Converted profile");
    wrappedDisabled(app.zoneInfo + ", " + std::to_string(app.servers.size()) + " game servers seen");
    if (!app.webSeen.empty()) wrappedDisabled(std::to_string(app.webSeen.size()) + " addresses put back on the VPN");
    ImGui::BeginDisabled(!app.canConvert());
    if (ImGui::Button("Convert")) app.convert();
    ImGui::EndDisabled();
    if (!app.output.empty()) {
        sameLineIfFits("Show in folder");
        r.show = ImGui::Button("Show in folder");
        ImGui::TextWrapped("%s", fileName(app.output).c_str());
    }
    if (!app.note.empty()) ImGui::TextWrapped("%s%s", app.noteBad ? "Error: " : "", app.note.c_str());
}

// 빈 곳이나 제목 표시줄을 끌면 OS 창을 옮긴다.
inline void dragWindow(HWND hwnd) {
    static bool dragging = false; static POINT from; static RECT origin;
    if (ImGui::IsMouseClicked(0) && ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && !ImGui::IsAnyItemActive()) {
        dragging = true; GetCursorPos(&from); GetWindowRect(hwnd, &origin);
    }
    if (!ImGui::IsMouseDown(0)) dragging = false;
    POINT p;
    if (dragging && GetCursorPos(&p) && (p.x != from.x || p.y != from.y))
        SetWindowPos(hwnd, nullptr, origin.left + p.x - from.x, origin.top + p.y - from.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// view: 화면 확인용으로 열 탭. status, servers, history, settings, narrow(가장 좁은 설정 탭), collapsed
inline Result draw(App& app, HWND hwnd, float dpi, const std::wstring& view) {
    std::lock_guard l(app.m);
    Result r;
    const bool narrow = view == L"narrow";
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(narrow ? ImVec2(1, 1) : ImVec2(WIDTH * dpi, HEIGHT * dpi), ImGuiCond_Once);
    ImGui::SetNextWindowSizeConstraints({MIN_WIDTH * dpi, MIN_HEIGHT * dpi}, {FLT_MAX, FLT_MAX});
    if (view == L"collapsed") ImGui::SetNextWindowCollapsed(true, ImGuiCond_Once);
    const bool visible = ImGui::Begin((title(app) + "###main").c_str(), &r.open, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    r.size = ImGui::GetWindowSize();
    dragWindow(hwnd);
    if (visible) {
        alerts(app);
        if (ImGui::BeginTabBar("tabs")) {
            auto flag = [](bool selected) { return selected ? ImGuiTabItemFlags_SetSelected : 0; };
            if (ImGui::BeginTabItem("Status", nullptr, flag(view == L"status"))) { status(app); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Servers", nullptr, flag(view == L"servers"))) { servers(app); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("History", nullptr, flag(view == L"history"))) { history(app); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Settings", nullptr, flag(narrow || view == L"settings"))) { settings(app, r); ImGui::EndTabItem(); }
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
    return r;
}
} // namespace ui
