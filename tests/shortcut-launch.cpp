#define NOMINMAX
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <winrt/base.h>

#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct Attempt {
    std::wstring path, verb;
    bool hasArguments, hasDirectory, hasPidl;
};
std::vector<Attempt> attempts;
std::vector<DWORD> launchErrors;
std::vector<std::wstring> recorded;
bool runNativeFixture = false;
DWORD nativeExitCode = STILL_ACTIVE;
unsigned checks = 0;

void Check(bool ok, const char* message) {
    ++checks;
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

BOOL WINAPI TestShellExecuteExW(SHELLEXECUTEINFOW* info) {
    attempts.push_back({info->lpFile ? info->lpFile : L"", info->lpVerb ? info->lpVerb : L"",
                        info->lpParameters != nullptr, info->lpDirectory != nullptr, info->lpIDList != nullptr});
    if (runNativeFixture) {
        auto native = *info;
        native.fMask |= SEE_MASK_NOCLOSEPROCESS;
        native.nShow = SW_HIDE;
        if (!ShellExecuteExW(&native)) return FALSE;
        if (native.hProcess) {
            if (WaitForSingleObject(native.hProcess, 10000) == WAIT_OBJECT_0)
                GetExitCodeProcess(native.hProcess, &nativeExitCode);
            CloseHandle(native.hProcess);
        }
        return TRUE;
    }
    Check(attempts.size() <= launchErrors.size(), "unexpected extra launch attempt");
    const DWORD error = launchErrors[attempts.size() - 1];
    SetLastError(error);
    return error == ERROR_SUCCESS;
}

template<class Callback> void SpawnTrackedLaunch(Callback&& callback) { callback(); }
template<class... T> void Wh_Log(T&&...) {}
namespace everything {
void RecordFileOpen(const std::wstring& path) { recorded.push_back(path); }
}

#define ShellExecuteExW TestShellExecuteExW
// PRODUCTION_SHORTCUT_LAUNCH
#undef ShellExecuteExW

void Expect(std::initializer_list<DWORD> errors) {
    attempts.clear();
    recorded.clear();
    launchErrors = errors;
}

void CheckOriginalShortcut(const std::wstring& path, bool asAdmin) {
    Check(attempts.size() == 1 && attempts[0].path == path && !attempts[0].hasPidl &&
          attempts[0].verb == (asAdmin ? L"runas" : L"") &&
          !attempts[0].hasArguments && !attempts[0].hasDirectory,
          "launch gives Windows the original shortcut with its own arguments and working directory");
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 4 && std::wstring_view(argv[1]) == L"--probe") {
        wchar_t directory[MAX_PATH]{};
        return GetCurrentDirectoryW(MAX_PATH, directory) &&
               !_wcsicmp(directory, argv[2]) && std::wstring_view(argv[3]) == L"saved argument with spaces" ? 0 : 1;
    }
    Check(argc >= 2, "fixture directory supplied");
    wchar_t self[MAX_PATH]{};
    Check(GetModuleFileNameW(nullptr, self, MAX_PATH) > 0, "fixture executable available");
    const std::wstring directory = std::wstring(argv[1]) + L"\\saved working folder";
    Check(CreateDirectoryW(directory.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS,
          "saved working folder available");
    const std::wstring fixture = std::wstring(argv[1]) + L"\\powershell.exe - Fixture.LNK";
    Check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)), "COM initializes for shortcut fixture");
    {
        winrt::com_ptr<IShellLinkW> link;
        Check(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))),
              "Windows creates a shortcut");
        const auto arguments = L"--probe \"" + directory + L"\" \"saved argument with spaces\"";
        Check(SUCCEEDED(link->SetPath(self)) && SUCCEEDED(link->SetArguments(arguments.c_str())) &&
              SUCCEEDED(link->SetWorkingDirectory(directory.c_str())) &&
              SUCCEEDED(link.as<IPersistFile>()->Save(fixture.c_str(), TRUE)), "shortcut saves its arguments and Start in");
    }

    runNativeFixture = true;
    OpenResult(fixture, false, true);
    runNativeFixture = false;
    CheckOriginalShortcut(fixture, false);
    Check(nativeExitCode == 0 && recorded == std::vector{fixture}, "Windows runs the shortcut with the saved values");

    ITEMIDLIST identity{};
    Expect({ERROR_CANCELLED});
    LaunchAppAsync(L"Executable", self, &identity, true);
    Check(attempts.size() == 1 && attempts[0].verb == L"runas", "declining file elevation ends the Apps launch");
    Expect({ERROR_ACCESS_DENIED});
    LaunchAppAsync(L"Executable", self, &identity, true);
    Check(attempts.size() == 1 && attempts[0].verb == L"runas", "denied elevation does not fall back");
    Expect({ERROR_FILE_NOT_FOUND, ERROR_CANCELLED});
    LaunchAppAsync(L"Executable", self, &identity, true);
    Check(attempts.size() == 2 && attempts[1].hasPidl && attempts[1].verb == L"runas",
          "genuine path failure can try elevated shell identity, whose cancellation ends the request");
    Expect({ERROR_FILE_NOT_FOUND, ERROR_SUCCESS});
    LaunchAppAsync(L"Executable", self, &identity, false);
    Check(attempts.size() == 2 && attempts[1].hasPidl && attempts[1].verb == L"open",
          "ordinary missing-path fallback can still open the shell identity");
    Expect({ERROR_NO_ASSOCIATION});
    LaunchAppAsync(L"Shell app", L"", &identity, true);
    Check(attempts.size() == 1 && attempts[0].hasPidl && attempts[0].verb == L"runas",
          "failed elevated shell identity never opens normally");

    std::vector<std::wstring> shortcuts{fixture};
    for (int i = 2; i < argc; ++i) shortcuts.emplace_back(argv[i]);
    for (const auto& shortcut : shortcuts) {
        Check(GetFileAttributesW(shortcut.c_str()) != INVALID_FILE_ATTRIBUTES, "test shortcut exists");
        Expect({ERROR_CANCELLED});
        OpenResult(shortcut, false, true);
        CheckOriginalShortcut(shortcut, false);
        Check(recorded.empty(), "canceled implicit elevation does not record the file as opened");
        Expect({ERROR_CANCELLED});
        LaunchAppAsync(L"Desktop shortcut", shortcut, &identity, true);
        CheckOriginalShortcut(shortcut, true);
    }
    CoUninitialize();
    std::printf("PASS: %u shortcut and launch checks\n", checks);
}
