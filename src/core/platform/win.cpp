#include <windows.h>
#include "core/platform/platform.hpp"
#include "core/unicode.hpp"

namespace beatdown::platform {

static atomic<bool>* g_flag = nullptr;

static BOOL WINAPI on_ctrl(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        if (g_flag && !g_flag->exchange(true)) return TRUE;  // first: handled
        return FALSE;                                        // second: default action
    }
    return FALSE;
}

void install_interrupt_handler(atomic<bool>& flag) {
    g_flag = &flag;
    SetConsoleCtrlHandler(on_ctrl, TRUE);
}

void console_utf8() {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
}

SNDFILE* sf_open_path(const fs::path& path, int mode, SF_INFO* info) {
    return sf_wchar_open(path.c_str(), mode, info);
}

optional<FileId> file_id(const fs::path& path) {
    // Access 0 (metadata only, no read/write) with full sharing so this never contends with
    // another process's open handle; FILE_FLAG_BACKUP_SEMANTICS is required to open a directory
    // and also relaxes the access checks CreateFileW would otherwise apply.
    HANDLE handle = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return nullopt;
    BY_HANDLE_FILE_INFORMATION info{};
    bool ok = GetFileInformationByHandle(handle, &info) != 0;
    CloseHandle(handle);
    if (!ok) return nullopt;
    return FileId{static_cast<uint64_t>(info.dwVolumeSerialNumber),
                  (static_cast<uint64_t>(info.nFileIndexHigh) << 32) | info.nFileIndexLow};
}

optional<string> ca_file() { return nullopt; }

static std::wstring environment_variable(const wchar_t* name) {
    std::wstring value(32767, L'\0');   // the longest an environment variable can be
    value.resize(GetEnvironmentVariableW(name, value.data(), static_cast<DWORD>(value.size())));
    return value;
}

optional<fs::path> config_folder() {
    std::wstring folder = environment_variable(L"APPDATA");
    if (folder.empty()) return nullopt;
    return folder;
}

optional<fs::path> find_program(string_view name) {
    std::wistringstream entries(environment_variable(L"PATH"));
    for (std::wstring entry; std::getline(entries, entry, L';');) {
        std::erase(entry, L'"');   // entries may be quoted
        fs::path folder(entry);
        if (!folder.is_absolute()) continue;
        fs::path candidate = folder / path_from_utf8(string(name) + ".exe");
        error_code fs_error;
        if (fs::is_regular_file(candidate, fs_error)) return candidate;
    }
    return nullopt;
}

namespace {

struct HandleCloser {
    using pointer = HANDLE;
    void operator()(HANDLE handle) const {
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
    }
};
using UniqueHandle = unique_ptr<HANDLE, HandleCloser>;

// Quotes one argument so that the C runtime's parser (and CommandLineToArgvW) gives it back
// unchanged: backslashes are literal except before a quote, where each has to be doubled.
void append_quoted(std::wstring& command_line, const std::wstring& arg) {
    command_line += L'"';
    size_t backslashes = 0;
    for (wchar_t unit : arg) {
        if (unit == L'\\') { ++backslashes; continue; }
        command_line.append(unit == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
        backslashes = 0;
        command_line += unit;
    }
    command_line.append(backslashes * 2, L'\\');   // these come before the closing quote
    command_line += L'"';
}

UniqueHandle open_inheritable(const wchar_t* path, DWORD access, DWORD disposition) {
    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    return UniqueHandle(CreateFileW(path, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &inheritable,
                                    disposition, FILE_ATTRIBUTE_NORMAL, nullptr));
}

}  // namespace

const char* yt_dlp_install_command() { return "winget install yt-dlp.yt-dlp"; }

optional<int> run_program(const fs::path& program, const vector<string>& args, const fs::path& stdout_file,
                          const fs::path& stderr_file, const atomic<bool>& cancel, string& error) {
    auto fail = [&](DWORD code) {
        error = "couldn't start " + path_to_utf8(program) + " (Windows error " + to_string(code) + ")";
        return nullopt;
    };

    // Windows runs these through cmd.exe, where a link could turn into a command (see find_program).
    const string extension = path_to_utf8(program.extension());
    if (_stricmp(extension.c_str(), ".exe") != 0) { error = "couldn't start " + path_to_utf8(program) + ": it isn't an .exe file"; return nullopt; }

    std::wstring command_line;
    append_quoted(command_line, program.wstring());
    for (const string& arg : args) {
        u16string units = utf8_to_utf16(arg);
        command_line += L' ';
        append_quoted(command_line, std::wstring(units.begin(), units.end()));
    }

    UniqueHandle input = open_inheritable(L"NUL", GENERIC_READ, OPEN_EXISTING);
    if (input.get() == INVALID_HANDLE_VALUE) return fail(GetLastError());
    UniqueHandle output = open_inheritable(stdout_file.c_str(), GENERIC_WRITE, CREATE_ALWAYS);
    if (output.get() == INVALID_HANDLE_VALUE) return fail(GetLastError());
    UniqueHandle errors = open_inheritable(stderr_file.c_str(), GENERIC_WRITE, CREATE_ALWAYS);
    if (errors.get() == INVALID_HANDLE_VALUE) return fail(GetLastError());

    // yt-dlp.exe unpacks itself and runs the real program as a child, so stopping only the process
    // started here would leave that one downloading. The job covers both, and also ends them if
    // beatdown itself is killed.
    UniqueHandle job(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        return fail(GetLastError());

    // Only these three handles are inherited, not whatever other threads have open.
    HANDLE inherited[] = {input.get(), output.get(), errors.get()};
    SIZE_T list_bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &list_bytes);   // "fails" by design: asks for the size
    vector<unsigned char> list_storage(list_bytes);
    auto attribute_list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(list_storage.data());
    if (!InitializeProcThreadAttributeList(attribute_list, 1, 0, &list_bytes)) return fail(GetLastError());

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input.get();
    startup.StartupInfo.hStdOutput = output.get();
    startup.StartupInfo.hStdError = errors.get();
    startup.lpAttributeList = attribute_list;
    PROCESS_INFORMATION info{};
    // Suspended until it is in the job, so that it can't start anything outside it.
    // yt-dlp looks for its helper programs in the current folder first, so it mustn't be the user's.
    const fs::path folder = stdout_file.parent_path();
    bool started = UpdateProcThreadAttribute(attribute_list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                             sizeof(inherited), nullptr, nullptr) &&
                   CreateProcessW(program.c_str(), command_line.data(), nullptr, nullptr, TRUE,
                                  CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, folder.c_str(),
                                  &startup.StartupInfo, &info);
    DWORD start_error = GetLastError();
    DeleteProcThreadAttributeList(attribute_list);
    if (!started) return fail(start_error);
    UniqueHandle process(info.hProcess);
    UniqueHandle main_thread(info.hThread);
    if (!AssignProcessToJobObject(job.get(), process.get()) || ResumeThread(main_thread.get()) == static_cast<DWORD>(-1)) {
        start_error = GetLastError();
        TerminateProcess(process.get(), 1);
        return fail(start_error);
    }

    while (WaitForSingleObject(process.get(), 50) == WAIT_TIMEOUT) {
        if (!cancel) continue;
        TerminateJobObject(job.get(), 1);
        // Wait for the child process too: until it is gone, its files can't be deleted.
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION usage{};
        for (int attempt = 0; attempt < 100; ++attempt) {
            if (!QueryInformationJobObject(job.get(), JobObjectBasicAccountingInformation, &usage, sizeof(usage), nullptr) ||
                usage.ActiveProcesses == 0) break;
            Sleep(20);
        }
        break;
    }
    DWORD exit_code = 0;
    GetExitCodeProcess(process.get(), &exit_code);
    return static_cast<int>(exit_code);
}

}  // namespace beatdown::platform
