#pragma once
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include "ipc/commands.hpp"
#include "ipc/views.hpp"

namespace kern::ui {

inline void earlier_size(char* out, int size, uint32_t bytes) {
    if (bytes >= 1024u * 1024u) std::snprintf(out, size, "%.1f MiB", double(bytes) / (1024. * 1024.));
    else if (bytes >= 1024u) std::snprintf(out, size, "%.1f KiB", double(bytes) / 1024.);
    else std::snprintf(out, size, "%u B", unsigned(bytes));
}
inline void earlier_date(char* out, int size, uint32_t modified) {
    const time_t stamp = time_t(modified);
    tm local{};
    if (!modified || !localtime_r(&stamp, &local) || !std::strftime(out, size, "%Y-%m-%d  %H:%M", &local))
        std::snprintf(out, size, "DATE UNAVAILABLE");
}

class EarlierSaves {
public:
    Command request(const EngineView& v, int project) {
        follow(v.proj[project].name, v.project_earlier.generation);
        return Command{Cmd::ProjectEarlier, 0, 0, 0, int16_t(project), int32_t(v.proj_gen), 0};
    }
    void follow(const char* name, uint32_t generation) {
        std::snprintf(name_, sizeof name_, "%s", name);
        initial_ = generation;
        armed_ = -1;
    }

    void close() { name_[0] = 0; armed_ = -1; }
    bool active() const { return name_[0] != 0; }
    const char* name() const { return name_; }
    bool ready(const EngineView& v) const {
        return active() && v.project_earlier.generation != initial_ &&
               std::strncmp(name_, v.project_earlier.name, sizeof name_) == 0;
    }
    int count(const EngineView& v) const { return ready(v) ? std::min(int(v.project_earlier.count), kProjectEarlierMax) : 0; }
    bool confirming(const EngineView& v, int row, double now) const {
        return v.project_dirty && v.project_earlier.generation == armed_gen_ && row == armed_ && now < armed_until_;
    }
    bool confirmation_visible(const EngineView& v, double now) const {
        return armed_ >= 0 && confirming(v, armed_, now);
    }
    bool open_save(const EngineView& v, int row, uint32_t pressed_gen, double now, Command& out) {
        if (v.project_busy || v.proj_queued || row < 0 || row >= count(v) || pressed_gen != v.project_earlier.generation)
            return false;
        if (v.project_dirty && !confirming(v, row, now)) {
            armed_ = row;
            armed_gen_ = v.project_earlier.generation;
            armed_until_ = now + 3.;
            return false;
        }
        out = Command{Cmd::ProjectEarlierOpen, 0, 0, 0, int16_t(row), int32_t(v.project_earlier.generation), 0};
        return true;
    }

private:
    char name_[kProjectNameLen]{};
    uint32_t initial_ = 0, armed_gen_ = 0;
    int armed_ = -1;
    double armed_until_ = 0.;
};

}  // namespace kern::ui
