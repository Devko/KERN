// Storage-thread only. Cache records contain only file fingerprints and program types.
#pragma once
#include "sample_browser.hpp"
#include <dirent.h>
#include <string>
#include <vector>

namespace kern {
class ExpansionIndex {
  public:
    ~ExpansionIndex();
    void begin(const char* root, bool force = false);
    bool started() const { return started_; }
    bool scanning() const { return !stack_.empty(); }
    void step();
    void load_favorites(const char* data_dir);
    bool toggle(const char* path);
    void edit(int key);
    void choose(int delta);
    void remember(const char* path, uint8_t flags);
    void show(SampleListData& out, int filter, int page) const;

  private:
    struct Folder {
        DIR* dir;
        std::string path;
    };
    using Rows = std::vector<SampleEntry>;
    bool enter(int parent, const char* name, const std::string& path);
    void leave();
    std::vector<Folder> stack_;
    Rows rows_[3];
    Rows recent_;
    std::vector<std::string> favorites_;
    std::string data_dir_, query_, pack_;
    std::vector<std::string> packs_;
    bool save_favorites() const;
    using Cache = std::vector<uint64_t>;
    Cache prior_, current_;
    void load_cache();
    void save_cache();
    bool cached_ = false;
    bool started_ = false;
    int remaining_ = 0;
    uint32_t unsupported_ = 0, overlong_ = 0;
};
} // namespace kern
