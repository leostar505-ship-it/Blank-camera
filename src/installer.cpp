#include "common.h"
#include "guids.h"
#include <knownfolders.h>
#include <shlobj.h>
#include <cstdio>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace
{
fs::path InstallFolder()
{
    PWSTR raw = nullptr;
    winrt::check_hresult(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &raw));
    fs::path folder = fs::path(raw) / L"BlackCamera";
    CoTaskMemFree(raw);
    return folder;
}

bool IsRegistered()
{
    std::wstring key = std::wstring(L"Software\\Classes\\CLSID\\") + CLSID_BlackCameraText;
    return RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), nullptr, RRF_RT_ANY, nullptr, nullptr, nullptr) != ERROR_FILE_NOT_FOUND;
}

HRESULT CallDll(const fs::path& dll, const char* name)
{
    HMODULE library = LoadLibraryW(dll.c_str());
    if (!library) return HRESULT_FROM_WIN32(GetLastError());
    auto function = reinterpret_cast<HRESULT(STDAPICALLTYPE*)()>(GetProcAddress(library, name));
    HRESULT result = function ? function() : E_NOINTERFACE;
    FreeLibrary(library);
    return result;
}

HRESULT OpenCamera(IMFVirtualCamera** camera)
{
    return MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, MFVirtualCameraLifetime_System,
        MFVirtualCameraAccess_AllUsers, CameraName, CLSID_BlackCameraText, nullptr, 0, camera);
}

int Fail(const wchar_t* step, HRESULT result)
{
    wprintf(L"%ls failed (0x%08X).\n", step, static_cast<unsigned>(result));
    return 1;
}

int Install()
{
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    fs::path from = fs::path(self).parent_path() / L"BlackCameraSource.dll";
    fs::path folder = InstallFolder();
    fs::path to = folder / L"BlackCameraSource.dll";

    if (!fs::exists(from))
    {
        wprintf(L"BlackCameraSource.dll must be next to BlackCamera.exe.\n");
        return 1;
    }

    std::error_code error;
    fs::create_directories(folder, error);
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, error);
    if (error && !(IsRegistered() && fs::exists(to) && fs::file_size(to) == fs::file_size(from)))
    {
        wprintf(L"Could not copy the camera file. Close apps using the camera, or restart, then retry.\n");
        return 1;
    }

    HRESULT result = CallDll(to, "DllRegisterServer");
    if (SUCCEEDED(result))
    {
        winrt::com_ptr<IMFVirtualCamera> camera;
        result = OpenCamera(camera.put());
        if (SUCCEEDED(result)) result = camera->Start(nullptr);
    }
    if (FAILED(result))
    {
        CallDll(to, "DllUnregisterServer");
        fs::remove_all(folder, error);
        return Fail(L"Install", result);
    }
    wprintf(L"Black Camera is installed.\n");
    return 0;
}

int Uninstall()
{
    fs::path folder = InstallFolder();
    if (!IsRegistered() && !fs::exists(folder))
    {
        wprintf(L"Black Camera is not installed.\n");
        return 0;
    }

    if (IsRegistered())
    {
        winrt::com_ptr<IMFVirtualCamera> camera;
        HRESULT result = OpenCamera(camera.put());
        if (SUCCEEDED(result)) result = camera->Remove();
        if (FAILED(result)) return Fail(L"Removing the camera", result);
        result = CallDll(folder / L"BlackCameraSource.dll", "DllUnregisterServer");
        if (FAILED(result)) return Fail(L"Unregistering", result);
    }

    std::error_code error;
    fs::remove_all(folder, error);
    if (error)
    {
        wprintf(L"The camera file is still in use. Close apps using the camera, or restart, then run uninstall again.\n");
        return 1;
    }
    wprintf(L"Black Camera is uninstalled.\n");
    return 0;
}
}

int wmain(int count, wchar_t** arguments)
{
    std::wstring command = count == 2 ? arguments[1] : L"";
    if (command != L"install" && command != L"uninstall")
    {
        wprintf(L"Usage: BlackCamera.exe install | uninstall\n");
        return 1;
    }
    if (!IsUserAnAdmin())
    {
        wprintf(L"Run this as administrator.\n");
        return 1;
    }
    winrt::init_apartment();
    HRESULT result = MFStartup(MF_VERSION);
    if (FAILED(result)) return Fail(L"Media Foundation startup", result);
    int code = command == L"install" ? Install() : Uninstall();
    MFShutdown();
    return code;
}
