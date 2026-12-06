#include "pch.h"
#include "log.h"

#include "core/engine/profiler/profiler.h"


namespace eng
{
    static constexpr const char* LogLevelToStr(LogLevel level)
    {
        switch (level) {
            case LogLevel::TRACE: return "TRACE";
            case LogLevel::INFO: return "INFO";
            case LogLevel::WARN: return "WARN";
            case LogLevel::ERROR: return "ERROR";
        };

        return "UNKNOWN";
    }


#ifdef ENG_OS_WINDOWS
    enum OutputColor : WORD
    {
        OUTPUT_COLOR_DEFAULT = FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE,
        OUTPUT_COLOR_RED = FOREGROUND_RED,
        OUTPUT_COLOR_GREEN = FOREGROUND_GREEN,
        OUTPUT_COLOR_BLUE = FOREGROUND_BLUE,
        OUTPUT_COLOR_YELLOW = FOREGROUND_RED | FOREGROUND_GREEN,
    };


    static constexpr WORD LogLevelToColor(eng::LogLevel level)
    {
        switch (level) {
            case LogLevel::TRACE: return OUTPUT_COLOR_DEFAULT;
            case LogLevel::INFO:  return OUTPUT_COLOR_GREEN;
            case LogLevel::WARN:  return OUTPUT_COLOR_YELLOW;
            case LogLevel::ERROR: return OUTPUT_COLOR_RED;
        };

        return OUTPUT_COLOR_DEFAULT;
    }


    void LogInternal(FILE* pStream, LogLevel level, std::string_view file, std::string_view function, uint32_t line, std::string_view system, const char* fmt, ...) noexcept
    {
        static std::mutex s_logMutex;
        const std::scoped_lock lock(s_logMutex);

        HANDLE hConsole = GetStdHandle(pStream == stderr ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);

        const WORD logColor = LogLevelToColor(level);

        fputc('[', pStream);
        SetConsoleTextAttribute(hConsole, logColor);
            fputs(LogLevelToStr(level), pStream);
        SetConsoleTextAttribute(hConsole, OUTPUT_COLOR_DEFAULT);
        fputs("] ", pStream);

        fprintf_s(pStream, "[%s]: ", system.data());

        va_list args;
        va_start(args, fmt);

        #ifdef ENG_PROFILING_ENABLED
            // vfprintf_s consumes args, the profiler message needs its own copy
            va_list profilerArgs;
            va_copy(profilerArgs, args);
        #endif

            SetConsoleTextAttribute(hConsole, logColor);
                vfprintf_s(pStream, fmt, args);
            SetConsoleTextAttribute(hConsole, OUTPUT_COLOR_DEFAULT);

        va_end(args);

        #ifdef ENG_PROFILING_ENABLED
            char profilerMsgBuffer[2048] = {'\0'};
            vsnprintf(profilerMsgBuffer, sizeof(profilerMsgBuffer), fmt, profilerArgs);
            va_end(profilerArgs);

            switch (level) {
                case LogLevel::TRACE:
                    TM_LOG_C(0xffffff, profilerMsgBuffer);
                    break;
                case LogLevel::INFO:
                    TM_LOG_C(0x00ff00, profilerMsgBuffer);
                    break;
                case LogLevel::WARN:
                    TM_LOG_C(0xffff00, profilerMsgBuffer);
                    break;
                case LogLevel::ERROR:
                    TM_LOG_C(0xff0000, profilerMsgBuffer);
                    break;
            }
        #endif

        fprintf_s(pStream, " (File: %s; Function: %s; Line: %u)\n", file.data(), function.data(), line);
    }
}
#else
    #error Unsupported OS type!
#endif