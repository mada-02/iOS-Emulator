#include "datafolder.h"

#include <winioctl.h>

#include <algorithm>

namespace {

// What a data folder holds. Only these are ever moved or deleted.
const wchar_t *const kMoved[] = {L"library", L"downloads", L"bootroms", L"network", L"pairing", L"screenshots", L"recordings"};
const wchar_t *const kLeft[] = {L"logs", L"cache"};   // made again as needed, so they aren't worth moving
const wchar_t *const kMoving = L".moving";              // there while data is being copied in, so a move cut short shows

// The longest path inside a data folder has 162 characters (firmwarekit's cache), and Windows
// allows 259 in all.
constexpr size_t kLongestFolder = 90;

// A file handle that closes itself.
struct File {
    HANDLE h;
    explicit File(HANDLE handle) : h(handle) {}
    File(const File &) = delete;
    File &operator=(const File &) = delete;
    ~File() {
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
    }
};

bool IsEmpty(const fs::path &folder) {
    std::error_code error;
    return fs::is_empty(folder, error) || error;   // one that isn't there is as good as empty
}

// Nothing is in it but what a data folder holds.
bool OnlyData(const fs::path &folder) {
    std::error_code error;
    for (const auto &entry : fs::directory_iterator(folder, error)) {
        const std::wstring name = entry.path().filename().wstring();
        const auto is = [&](const wchar_t *known) { return _wcsicmp(name.c_str(), known) == 0; };
        if (!std::any_of(std::begin(kMoved), std::end(kMoved), is) && !std::any_of(std::begin(kLeft), std::end(kLeft), is) && !is(L"settings.json") && !is(kMoving))
            return false;
    }
    return !error;
}

// The space a file takes. The devices' flash images are sparse: 8 GB files with a few hundred MB in them.
uint64_t BytesOnDisk(const fs::path &file) {
    DWORD high = 0;
    const DWORD low = GetCompressedFileSizeW(file.c_str(), &high);
    return low == INVALID_FILE_SIZE && GetLastError() != NO_ERROR ? 0 : uint64_t(high) << 32 | low;
}

uint64_t TreeBytes(const fs::path &folder) {
    uint64_t bytes = 0;
    for (const auto &entry : fs::directory_iterator(folder))
        bytes += entry.is_directory() ? TreeBytes(entry.path()) : BytesOnDisk(entry.path());
    return bytes;
}

[[noreturn]] void Fail(const std::string &what, const fs::path &path) {
    const DWORD error = GetLastError();
    const bool inUse = error == ERROR_SHARING_VIOLATION || error == ERROR_ACCESS_DENIED || error == ERROR_LOCK_VIOLATION;
    throw std::runtime_error(what + " " + PathText(path) +
                             (inUse                          ? ": it's in use. Close any other iOS Emulator window and folders open in Explorer."
                              : error == ERROR_DISK_FULL ? ": the drive is full."
                                                         : " (error " + std::to_string(error) + ")."));
}

}  // namespace

// ---- Choosing a folder -----------------------------------------------------------------------

fs::path DataFolderFor(const fs::path &picked) {
    return IsEmpty(picked) || OnlyData(picked) ? picked : picked / "iOS-Emulator";
}

bool HoldsData(const fs::path &folder) { return !IsEmpty(folder / "library" / "records") || !IsEmpty(folder / "downloads"); }

std::string DataFolderProblem(const fs::path &folder) {
    if (folder.wstring().size() > kLongestFolder)
        return "This folder's path is too long: Windows couldn't open the files inside. Choose one nearer to the drive's root.";
    std::error_code error;
    if (fs::exists(folder / kMoving, error))
        return "An earlier move to " + PathText(folder) + " was cut short, and what's there is incomplete. Delete that folder first, or choose another.";
    const fs::path inside = fs::relative(folder, DataDir(), error);
    if (!error && !inside.empty() && inside != "." && *inside.begin() != "..")
        return "This folder is inside the one in use now. Choose another.";
    fs::create_directories(folder, error);
    if (error)
        return "Couldn't create " + PathText(folder) + ".";
    {
        const fs::path test = folder / (".test-" + RandomHex(4));
        File file(CreateFileW(test.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, nullptr));
        if (file.h == INVALID_HANDLE_VALUE)
            return "Can't write to " + PathText(folder) + ".";
    }
    wchar_t volume[MAX_PATH];
    DWORD features = 0;
    if (GetVolumePathNameW(folder.c_str(), volume, MAX_PATH) &&
        GetVolumeInformationW(volume, nullptr, 0, nullptr, nullptr, &features, nullptr, 0) && !(features & FILE_SUPPORTS_SPARSE_FILES))
        return "This drive can't hold the devices' flash images (they need sparse files, which NTFS has and FAT32 and exFAT lack).";
    return "";
}

// ---- Moving ----------------------------------------------------------------------------------

DataMove::DataMove(fs::path from, fs::path to) : from_(std::move(from)), to_(std::move(to)) {
    status_.step = "Starting";
    thread_ = std::thread(&DataMove::Run, this);
}

DataMove::~DataMove() {
    Cancel();
    thread_.join();
}

DataMove::Status DataMove::GetStatus() {
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

void DataMove::Run() {
    std::string problem;
    try {
        fs::create_directories(to_);
        for (const wchar_t *name : kMoved)
            if (fs::exists(from_ / name) && !IsEmpty(to_ / name))
                throw std::runtime_error("There's already a folder " + PathText(to_ / name) + ".");
        if (!Rename())
            Copy();
        std::error_code ignored;
        for (const wchar_t *name : kLeft)
            fs::remove_all(from_ / name, ignored);
        if (from_ != HomeDir())   // which keeps settings.json
            fs::remove(from_, ignored);   // only if nothing is left in it
    } catch (const std::exception &e) {
        problem = e.what();
        Log("Moving the data folder failed: %s", e.what());
    }
    std::lock_guard<std::mutex> lock(mutex_);
    status_.finished = true;
    status_.error = problem;
}

// Moves the folders by renaming them, all or none.
bool DataMove::Rename() {
    std::vector<std::wstring> moved;
    std::error_code ignored;
    for (const wchar_t *name : kMoved) {
        if (!fs::exists(from_ / name))
            continue;
        fs::remove(to_ / name, ignored);   // an empty one, which would be in the way
        if (MoveFileExW((from_ / name).c_str(), (to_ / name).c_str(), 0)) {
            moved.push_back(name);
            continue;
        }
        const DWORD error = GetLastError();
        for (const auto &back : moved)
            MoveFileExW((to_ / back).c_str(), (from_ / back).c_str(), 0);
        if (error == ERROR_NOT_SAME_DEVICE)
            return false;
        SetLastError(error);
        Fail("Couldn't move", from_ / name);
    }
    return true;
}

void DataMove::Copy() {
    for (const wchar_t *name : kMoved)
        if (fs::exists(from_ / name))
            total_ += TreeBytes(from_ / name);
    const uint64_t free = fs::space(to_).available, needed = total_ + total_ / 50 + (100u << 20);
    if (free < needed)
        throw std::runtime_error("There isn't enough space: the data takes " + FormatBytes(total_) + ", and that drive has " + FormatBytes(free) + " free.");
    std::error_code ignored;
    SaveFile(to_ / kMoving, "");
    try {
        for (const wchar_t *name : kMoved)
            if (fs::exists(from_ / name))
                CopyTree(from_ / name, to_ / name);
    } catch (...) {
        for (const wchar_t *name : kMoved)   // these were empty or missing before (Run checked)
            fs::remove_all(to_ / name, ignored);
        fs::remove(to_ / kMoving, ignored);
        throw;
    }
    fs::remove(to_ / kMoving);
    for (const wchar_t *name : kMoved)   // the copy is complete: what can't be deleted is only left over
        fs::remove_all(from_ / name, ignored);
}

void DataMove::CopyTree(const fs::path &from, const fs::path &to) {
    fs::create_directories(to);
    for (const auto &entry : fs::directory_iterator(from)) {
        if (entry.is_directory())
            CopyTree(entry.path(), to / entry.path().filename());
        else
            CopyOne(entry.path(), to / entry.path().filename());
    }
}

// Copies a file with its date. Of a sparse one, only the parts that hold something, so it stays small.
void DataMove::CopyOne(const fs::path &from, const fs::path &to) {
    File in(CreateFileW(from.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (in.h == INVALID_HANDLE_VALUE)
        Fail("Couldn't read", from);
    File out(CreateFileW(to.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (out.h == INVALID_HANDLE_VALUE)
        Fail("Couldn't write", to);
    BY_HANDLE_FILE_INFORMATION info{};
    GetFileInformationByHandle(in.h, &info);
    LARGE_INTEGER size;
    GetFileSizeEx(in.h, &size);
    const bool sparse = info.dwFileAttributes & FILE_ATTRIBUTE_SPARSE_FILE;
    DWORD returned = 0;
    if (sparse && !DeviceIoControl(out.h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &returned, nullptr))
        Fail("Couldn't write", to);
    if (!SetFilePointerEx(out.h, size, nullptr, FILE_BEGIN) || !SetEndOfFile(out.h))
        Fail("Couldn't write", to);

    std::vector<char> buffer(4 << 20);
    auto copyRange = [&](int64_t at, int64_t length) {
        LARGE_INTEGER position;
        position.QuadPart = at;
        SetFilePointerEx(in.h, position, nullptr, FILE_BEGIN);
        SetFilePointerEx(out.h, position, nullptr, FILE_BEGIN);
        while (length > 0) {
            if (cancelled_)
                throw std::runtime_error("Cancelled.");
            DWORD read = 0, written = 0;
            if (!ReadFile(in.h, buffer.data(), DWORD(std::min<int64_t>(length, int64_t(buffer.size()))), &read, nullptr) || read == 0)
                Fail("Couldn't read", from);
            if (!WriteFile(out.h, buffer.data(), read, &written, nullptr) || written != read)
                Fail("Couldn't write", to);
            length -= read;
            copied_ += read;
            std::lock_guard<std::mutex> lock(mutex_);
            status_.step = "Copying " + FormatBytes(copied_) + " of " + FormatBytes(std::max(total_, copied_));
            status_.fraction = std::min(1.0, double(copied_) / std::max<uint64_t>(total_, 1));
        }
    };
    if (sparse) {
        FILE_ALLOCATED_RANGE_BUFFER query{}, ranges[256];
        query.Length = size;
        for (bool more = true; more;) {
            const BOOL ok = DeviceIoControl(in.h, FSCTL_QUERY_ALLOCATED_RANGES, &query, sizeof query, ranges, sizeof ranges, &returned, nullptr);
            more = !ok && GetLastError() == ERROR_MORE_DATA;
            if (!ok && !more)
                Fail("Couldn't read", from);
            const size_t count = returned / sizeof ranges[0];
            for (size_t i = 0; i < count; i++) {
                const int64_t at = ranges[i].FileOffset.QuadPart;
                copyRange(at, std::min(ranges[i].Length.QuadPart, size.QuadPart - at));
            }
            if (count == 0)
                break;
            query.FileOffset.QuadPart = ranges[count - 1].FileOffset.QuadPart + ranges[count - 1].Length.QuadPart;
            query.Length.QuadPart = size.QuadPart - query.FileOffset.QuadPart;
        }
    } else {
        copyRange(0, size.QuadPart);
    }
    SetFileTime(out.h, &info.ftCreationTime, nullptr, &info.ftLastWriteTime);
}
