#include <windows.h>
#include <objbase.h>
#include <cstdio>
#include <cstdlib>
#include "WebView2EnvironmentOptions.h"

static HANDLE doneEvent = nullptr;
static HRESULT environmentResult = E_FAIL;
static bool callbackCalled = false;

using CreateEnvFunc = HRESULT (STDMETHODCALLTYPE*) (PCWSTR, PCWSTR,
                                                     ICoreWebView2EnvironmentOptions*,
                                                     ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);

int main()
{
    CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);

    HMODULE lib = LoadLibraryA ("WebView2Loader.dll");
    if (lib == nullptr)
    {
        std::printf ("LoadLibrary failed: %lu\n", GetLastError());
        return 1;
    }

    auto create = (CreateEnvFunc)
        GetProcAddress (lib, "CreateCoreWebView2EnvironmentWithOptions");
    if (create == nullptr)
    {
        std::printf ("GetProcAddress failed: %lu\n", GetLastError());
        return 1;
    }

    wchar_t temp[MAX_PATH] {};
    GetTempPathW (MAX_PATH, temp);
    wcscat (temp, L"mitosis-webview-probe");

    doneEvent = CreateEventW (nullptr, TRUE, FALSE, nullptr);

    Microsoft::WRL::ComPtr<ICoreWebView2EnvironmentOptions> options;
    if (std::getenv ("NO_OPTIONS") == nullptr)
    {
        auto opts = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
        opts->put_TargetCompatibleBrowserVersion (L"158.0.4370.26");
        options = opts;
    }

    auto handler = Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler> (
        [] (HRESULT result, ICoreWebView2Environment*) -> HRESULT
        {
            environmentResult = result;
            callbackCalled = true;
            SetEvent (doneEvent);
            return S_OK;
        });

    const HRESULT hr = create (nullptr, temp, options.Get(), handler.Get());
    std::printf ("create hr = 0x%08lX\n", (unsigned long) hr);

    if (SUCCEEDED (hr))
    {
        const DWORD wait = WaitForSingleObject (doneEvent, 15000);
        std::printf ("wait = %lu, callback = %d, environment hr = 0x%08lX\n",
                     (unsigned long) wait, callbackCalled ? 1 : 0,
                     (unsigned long) environmentResult);
    }

    CoUninitialize();
    return 0;
}
