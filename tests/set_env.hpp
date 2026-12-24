#pragma once
#include <cstdlib>
#include <filesystem>

// Sets an environment variable for this process and the programs it starts, and restores it at the
// end of the scope. An empty value counts as unset (Windows has no empty variables).
class ScopedEnv {
public:
    ScopedEnv(const char* name, const std::filesystem::path& value) : name_(name) {
#ifdef _WIN32
        if (const wchar_t* previous = _wgetenv(name_.c_str())) previous_ = previous;
#else
        if (const char* previous = std::getenv(name)) previous_ = previous;
#endif
        set(value);
    }
    ~ScopedEnv() { set(previous_); }
    ScopedEnv(const ScopedEnv&) = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;

private:
    void set(const std::filesystem::path& value) {
#ifdef _WIN32
        _wputenv_s(name_.c_str(), value.c_str());
#else
        if (value.empty()) unsetenv(name_.c_str());
        else setenv(name_.c_str(), value.c_str(), 1);
#endif
    }
    std::filesystem::path name_, previous_;
};
