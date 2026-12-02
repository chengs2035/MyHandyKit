#pragma once
#include "common/platform.h"

// One captured clipboard snapshot. Only one payload kind is active per entry;
// HTML entries additionally carry a plain-text fallback for preview/search.
enum class ClipKind {
    Text,
    Html,
    Image,
    Files,
};

struct ClipEntry {
    unsigned long long id = 0;   // monotonically increasing, never reused
    ClipKind kind = ClipKind::Text;
    std::wstring text;           // payload for Text; plain-text fallback for Html
    std::wstring html;           // raw CF_HTML payload (HTML kind only)
    std::wstring mediaFile;      // filename under data_dir\media (Image kind only)
    std::vector<std::wstring> files;  // full paths (Files kind only)
    std::wstring preview;        // single-line preview text
    std::wstring addedAt;        // ISO-8601 local time
    std::wstring hash;           // content fingerprint for dedupe
    bool pinned = false;
};

inline const wchar_t* KindName(ClipKind k) {
    switch (k) {
        case ClipKind::Text:  return L"文本";
        case ClipKind::Html:  return L"网页";
        case ClipKind::Image: return L"图片";
        case ClipKind::Files: return L"文件";
    }
    return L"未知";
}
