#include "common/logger.h"

namespace {
const wchar_t* LevelName(LogLevel l) {
    switch (l) {
    case LogLevel::Debug: return L"DEBUG";
    case LogLevel::Info:  return L"INFO ";
    case LogLevel::Warn:  return L"WARN ";
    case LogLevel::Error: return L"ERROR";
    }
    return L"?????";
}
} // namespace

Logger& Logger::Instance() {
    static Logger instance;
    return instance;
}

Logger::~Logger() {
    if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
}

bool Logger::Init(const std::wstring& path, LogLevel minLevel) {
    min_ = minLevel;
    if (path.empty()) return true;
    file_ = CreateFileW(path.c_str(), FILE_APPEND_DATA,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file_ == INVALID_HANDLE_VALUE) return false;
    DWORD size = GetFileSize(file_, nullptr);
    if (size == 0) {
        static const unsigned char bom[] = { 0xEF, 0xBB, 0xBF };
        DWORD written = 0;
        WriteFile(file_, bom, sizeof(bom), &written, nullptr);
    }
    return true;
}

void Logger::Write(LogLevel l, const std::wstring& msg) {
    std::wstring line = L"[" + Utf8ToWide(NowString()) + L"] [" + LevelName(l) + L"] " + msg + L"\r\n";
    PrintWide(line);
    if (file_ != INVALID_HANDLE_VALUE) {
        std::string bytes = WideToUtf8(line);
        DWORD written = 0;
        WriteFile(file_, bytes.data(), (DWORD)bytes.size(), &written, nullptr);
    }
}
