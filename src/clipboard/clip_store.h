#pragma once
#include "clipboard/clip_types.h"
#include "clipboard/clip_config.h"

// In-memory history with optional JSON persistence.
// Newest entries are at the front of Entries().
class ClipStore {
public:
    bool Init(const ClipConfig& cfg, std::string& err);
    void Shutdown();

    // Adds a snapshot at the front, enforces capacity, returns assigned id.
    unsigned long long Add(ClipEntry e);
    void Delete(unsigned long long id);
    void Clear();                       // clears everything, including pinned
    void ClearUnpinned();               // keeps pinned items
    void SetPinned(unsigned long long id, bool pinned);
    const ClipEntry* Find(unsigned long long id) const;

    const std::vector<ClipEntry>& Entries() const { return entries_; }
    size_t Size() const { return entries_.size(); }

    // Returns the full path for a media filename stored under data_dir\media.
    std::wstring MediaPath(const std::wstring& file) const;
    // Returns an unused filename (with extension) in data_dir\media.
    std::wstring NewMediaFile(const std::wstring& ext) const;

    bool SaveNow(std::string& err) const;

private:
    bool LoadFromDisk(std::string& err);

    ClipConfig cfg_;
    std::vector<ClipEntry> entries_;
    unsigned long long nextId_ = 1;

    std::wstring indexFile_;
    std::wstring mediaDir_;
};
