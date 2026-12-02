#pragma once
#include "common/platform.h"
#include "common/util.h"
#include <type_traits>

enum class LogLevel { Debug = 0, Info = 1, Warn = 2, Error = 3 };

class Logger {
public:
    static Logger& Instance();
    ~Logger();

    bool Init(const std::wstring& path, LogLevel minLevel);
    bool Enabled(LogLevel l) const { return (int)l >= (int)min_; }
    void Write(LogLevel l, const std::wstring& msg);

    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

private:
    Logger() = default;
    HANDLE    file_ = INVALID_HANDLE_VALUE;
    LogLevel  min_  = LogLevel::Info;
};

class LogStream {
public:
    explicit LogStream(LogLevel l) : lvl_(l) {}
    ~LogStream() {
        if (Logger::Instance().Enabled(lvl_)) Logger::Instance().Write(lvl_, oss_.str());
    }
    // Narrow char arrays would print a pointer address; route to overload below.
    template <typename T,
              typename std::enable_if<!std::is_convertible<T, const char*>::value, int>::type = 0>
    LogStream& operator<<(const T& v) { oss_ << v; return *this; }
    LogStream& operator<<(const std::string& v) { oss_ << Utf8ToWide(v); return *this; }
    LogStream& operator<<(const char* v) { oss_ << Utf8ToWide(v ? std::string(v) : std::string()); return *this; }

private:
    LogLevel lvl_;
    std::wostringstream oss_;
};

#define LOGD LogStream(LogLevel::Debug)
#define LOGI LogStream(LogLevel::Info)
#define LOGW LogStream(LogLevel::Warn)
#define LOGE LogStream(LogLevel::Error)
