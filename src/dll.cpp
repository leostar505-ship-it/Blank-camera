#include "source.h"
#include "guids.h"
#include <string>

namespace
{
HMODULE module;

struct Factory : winrt::implements<Factory, IClassFactory>
{
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** result) noexcept override
    {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        return CreateBlackCameraActivator(riid, result);
    }

    STDMETHODIMP LockServer(BOOL) noexcept override { return S_OK; }
};

std::wstring ClassKey()
{
    return std::wstring(L"Software\\Classes\\CLSID\\") + CLSID_BlackCameraText;
}

HRESULT SetText(const std::wstring& key, const wchar_t* name, const wchar_t* value)
{
    DWORD bytes = static_cast<DWORD>((wcslen(value) + 1) * sizeof(wchar_t));
    return HRESULT_FROM_WIN32(RegSetKeyValueW(HKEY_LOCAL_MACHINE, key.c_str(), name, REG_SZ, value, bytes));
}
}

BOOL APIENTRY DllMain(HMODULE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) module = instance;
    return TRUE;
}

STDAPI DllCanUnloadNow()
{
    return winrt::get_module_lock() ? S_FALSE : S_OK;
}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, LPVOID* result)
{
    if (!result) return E_POINTER;
    *result = nullptr;
    if (clsid != CLSID_BlackCamera) return CLASS_E_CLASSNOTAVAILABLE;
    return winrt::make_self<Factory>()->QueryInterface(riid, result);
}

STDAPI DllRegisterServer()
{
    wchar_t path[MAX_PATH];
    if (!GetModuleFileNameW(module, path, MAX_PATH)) return HRESULT_FROM_WIN32(GetLastError());
    std::wstring key = ClassKey() + L"\\InprocServer32";
    CHECK(SetText(key, nullptr, path));
    return SetText(key, L"ThreadingModel", L"Both");
}

STDAPI DllUnregisterServer()
{
    LSTATUS status = RegDeleteTreeW(HKEY_LOCAL_MACHINE, ClassKey().c_str());
    return status == ERROR_FILE_NOT_FOUND ? S_OK : HRESULT_FROM_WIN32(status);
}
