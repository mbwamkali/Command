// The table picture and order menus as service messages (2026-12-23), so a view can draw a battle that runs in
// sf-service exactly as it draws one it runs itself (the Unreal table: -SFService=host:port).
//
//   service side:  tableFrameJson(table.frame(fold), table.logSeq(), clientSeq)  -> {"type":"table",...}
//                  tableMenuJson(world, side, rank, table, shipId, "ship"|"unit"|"group") -> {"type":"menu",...}
//   view side:     RemoteTable r;  for each line from the service: r.apply(line);  then draw r.frame()
//
// Positions and numbers are written so they read back to the same doubles: a frame read back is the frame sent.
#pragma once
#include "json.hpp"
#include "sf/menu.hpp"
#include "table.hpp"
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace sf {

std::string tableFrameJson(const TableFrame& f, uint64_t logSeqNow, uint64_t clientSeq);
std::string tableMenuJson(const World& w, int side, Rank rank, const TableView& table, int shipId, const std::string& scope);
bool tableFrameFromJson(const json::Node& msg, TableFrame& f, std::deque<TableLogLine>& log, size_t maxLog = 200);

struct RemoteMenu { std::string title, spec; std::vector<MenuItem> items; bool ok = false; std::string reason; };

// A view's copy of what the service last said, built only from its messages.
class RemoteTable {
public:
    // One line from the service. Returns its "type" ("table", "event", "reply", "menu", "clock", "welcome", "stop",
    // "over", ...), or "" if the line isn't JSON.
    std::string apply(const std::string& line);
    const TableFrame& frame() const { return frame_; }
    std::string clockText(double t) const;   // "HH:MM:SS"
    double t = 0, rate = 0; bool paused = true, over = false, joined = false;
    int side = -1, playerSide = -1; uint64_t seed = 0;
    std::string scenario, briefing, stopReason, overSummary;
    int framesSeen = 0;
    // the highest event priority since the last call (-1 if none): the view slows its clock on notable news
    int takeTopPrio() { int p = topPrio_; topPrio_ = -1; return p; }
    // the answer to the last request
    int replies = 0; bool replyOk = false; std::string replyText;
    int menus = 0; RemoteMenu menu;
    size_t maxLog = 200;
private:
    TableFrame frame_; std::deque<TableLogLine> log_;
    int topPrio_ = -1;
};

} // namespace sf
