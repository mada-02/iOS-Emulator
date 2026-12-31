// The data folder (DataDir in common.h) can be anywhere the user likes, such as a bigger drive. This
// checks a folder picked for it, and moves what the old one holds.
#pragma once

#include "common.h"

#include <mutex>
#include <thread>

// The folder to use when the user picks `picked`: itself if it's empty or already a data folder,
// else a folder "iOS-Emulator" in it, so the data never mixes with other files.
fs::path DataFolderFor(const fs::path &picked);

// Whether a folder holds devices or downloads: something to move, or to go on using.
bool HoldsData(const fs::path &folder);

// Why a folder can't be the data folder (not writable, a drive without sparse files, a path too long
// for the files inside), or "" if it can. Creates the folder.
std::string DataFolderProblem(const fs::path &folder);

// Moves the data on a background thread. On one drive that's immediate. To another, everything is
// copied first, and the old copy goes only once the new one is complete; a failure or Cancel leaves
// the old folder as it was. Poll GetStatus from the UI, and call SetDataDir when it's done.
class DataMove {
public:
    struct Status {
        std::string step;
        double fraction = 0;   // 0..1
        bool finished = false;
        std::string error;     // why it failed ("" if it didn't)
    };

    DataMove(fs::path from, fs::path to);
    ~DataMove();   // cancels and waits
    DataMove(const DataMove &) = delete;
    DataMove &operator=(const DataMove &) = delete;

    Status GetStatus();
    void Cancel() { cancelled_ = true; }
    const fs::path &To() const { return to_; }

private:
    void Run();
    bool Rename();     // false if the folders are on different drives
    void Copy();
    void CopyTree(const fs::path &from, const fs::path &to);
    void CopyOne(const fs::path &from, const fs::path &to);

    fs::path from_, to_;
    std::mutex mutex_;
    Status status_;
    std::atomic<bool> cancelled_{false};
    uint64_t total_ = 0, copied_ = 0;   // bytes on disk
    std::thread thread_;
};
