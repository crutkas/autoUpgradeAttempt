#pragma once

#include <Windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <string>

#include <common/logger/logger.h>
#include <common/utils/winapi_error.h>

// Launches a module that ships as its own MSIX package. See doc/devdocs/modules/msix-packaging.md.
namespace module_msix
{
    // Returns %LOCALAPPDATA%\Microsoft\WindowsApps\<alias>, or an empty string when the alias is missing,
    // e.g. turned off in Settings > Apps > Advanced app settings > App execution aliases.
    inline std::wstring find_execution_alias(const std::wstring& alias)
    {
        std::wstring path;
        PWSTR local_app_data = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &local_app_data)))
        {
            path = std::wstring(local_app_data) + L"\\Microsoft\\WindowsApps\\" + alias;
        }

        CoTaskMemFree(local_app_data);

        // std::filesystem can't follow the alias's reparse point.
        if (!path.empty() && GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            path.clear();
        }

        return path;
    }

    // Activates the package's app by AUMID. This can't run the app as administrator.
    inline HANDLE activate(const std::wstring& aumid, const std::wstring& args)
    {
        HANDLE process = nullptr;
        const HRESULT init_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

        IApplicationActivationManager* manager = nullptr;
        HRESULT hr = CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&manager));
        if (SUCCEEDED(hr))
        {
            DWORD pid = 0;
            hr = manager->ActivateApplication(aumid.c_str(), args.c_str(), AO_NONE, &pid);
            if (SUCCEEDED(hr))
            {
                process = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                Logger::info(L"Activated {} (PID {}) without elevation", aumid, pid);
            }

            manager->Release();
        }

        if (FAILED(hr))
        {
            Logger::error(L"Activating {} failed. HRESULT: {:#x}", aumid, static_cast<uint32_t>(hr));
        }

        if (SUCCEEDED(init_hr))
        {
            CoUninitialize();
        }

        return process;
    }

    // Starts the app through its execution alias, with runas when run_as_admin is set. A program outside the
    // package can't start an exe in the package folder by path, and runas on the alias is what elevates a
    // packaged full-trust app. Falls back to AUMID activation, unelevated, when the alias is missing.
    // Returns the process handle, owned by the caller, or nullptr.
    inline HANDLE launch(const std::wstring& alias, const std::wstring& aumid, const std::wstring& args, bool run_as_admin)
    {
        const std::wstring alias_path = find_execution_alias(alias);
        if (alias_path.empty())
        {
            if (run_as_admin)
            {
                Logger::warn(L"Execution alias {} not found. Activating {} unelevated; it can't run as administrator.", alias, aumid);
            }
            else
            {
                Logger::warn(L"Execution alias {} not found. Activating {}.", alias, aumid);
            }

            return activate(aumid, args);
        }

        SHELLEXECUTEINFOW sei{ sizeof(sei) };
        sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
        sei.lpFile = alias_path.c_str();
        sei.lpParameters = args.c_str();
        sei.nShow = SW_SHOWNORMAL;
        if (run_as_admin)
        {
            sei.lpVerb = L"runas";
        }

        if (!ShellExecuteExW(&sei))
        {
            Logger::error(L"Starting {} failed. {}", alias, get_last_error_or_default(GetLastError()));
            return nullptr;
        }

        Logger::trace(L"Started {} (PID {}){}", alias, GetProcessId(sei.hProcess), run_as_admin ? L" as administrator" : L"");
        return sei.hProcess;
    }
}
