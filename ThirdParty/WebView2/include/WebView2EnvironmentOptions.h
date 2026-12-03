// MinGW-compatible replacement for the Microsoft.Web.WebView2 NuGet
// WebView2EnvironmentOptions.h.
//
// The upstream header is built on Microsoft::WRL::RuntimeClass/Implements,
// which MinGW-w64 does not provide. JUCE only needs a minimal
// ICoreWebView2EnvironmentOptions implementation (the v1 interface) and a
// WRL-style `Make` factory, so this header provides exactly that with plain
// COM.
#pragma once

#include <windows.h>
#include <objbase.h>
#include <wrl/client.h>

#include <atomic>
#include <cstring>
#include <string>
#include <utility>

#include "WebView2.h"

// The WebView2 loader rejects an empty target version with E_INVALIDARG.
// Keep the SDK version as the default, like the Microsoft header does.
#ifndef CORE_WEBVIEW_TARGET_PRODUCT_VERSION
 #define CORE_WEBVIEW_TARGET_PRODUCT_VERSION L"158.0.4370.26"
#endif

namespace Microsoft { namespace WRL {

template <typename T, typename... Args>
ComPtr<typename T::InterfaceType> Make (Args&&... args)
{
    ComPtr<typename T::InterfaceType> result;
    result.Attach (new T (std::forward<Args> (args)...));
    return result;
}

// Minimal replacement for the Microsoft WRL `Callback` helper (wrl/event.h),
// which MinGW-w64 does not ship. Supports the lambda form used by JUCE:
//   Callback<ISomeHandler> ([...] (Args...) -> HRESULT { ... })
template <typename Handler, typename Fn, typename... Args>
class CallbackImpl final : public Handler
{
public:
    explicit CallbackImpl (Fn fn) : fn_ (std::move (fn)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface (REFIID riid, void** ppv) override
    {
        if (ppv == nullptr)
            return E_POINTER;

        *ppv = nullptr;

        if (IsEqualIID (riid, IID_IUnknown)
            || IsEqualIID (riid, __uuidof (Handler)))
        {
            *ppv = static_cast<Handler*> (this);
            AddRef();
            return S_OK;
        }

        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return ++refCount;
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const auto count = --refCount;
        if (count == 0)
            delete this;
        return count;
    }

    HRESULT STDMETHODCALLTYPE Invoke (Args... args) override
    {
        return fn_ (std::forward<Args> (args)...);
    }

private:
    ~CallbackImpl() = default;

    std::atomic<ULONG> refCount { 0 };
    Fn fn_;
};

template <typename Handler, typename Fn, typename... Args>
ComPtr<Handler> makeCallback (Fn fn, HRESULT (STDMETHODCALLTYPE Handler::*) (Args...))
{
    ComPtr<Handler> result;
    result.Attach (new CallbackImpl<Handler, Fn, Args...> (std::move (fn)));
    return result;
}

template <typename Handler, typename Fn>
ComPtr<Handler> Callback (Fn fn)
{
    return makeCallback<Handler> (std::move (fn), &Handler::Invoke);
}

}} // namespace Microsoft::WRL

class CoreWebView2EnvironmentOptions : public ICoreWebView2EnvironmentOptions
{
public:
    using InterfaceType = ICoreWebView2EnvironmentOptions;

    CoreWebView2EnvironmentOptions() = default;

    HRESULT STDMETHODCALLTYPE QueryInterface (REFIID riid, void** ppv) override
    {
        if (ppv == nullptr)
            return E_POINTER;

        *ppv = nullptr;

        if (IsEqualIID (riid, IID_IUnknown)
            || IsEqualIID (riid, IID_ICoreWebView2EnvironmentOptions))
        {
            *ppv = static_cast<ICoreWebView2EnvironmentOptions*> (this);
            AddRef();
            return S_OK;
        }

        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return ++refCount;
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const auto count = --refCount;
        if (count == 0)
            delete this;
        return count;
    }

    HRESULT STDMETHODCALLTYPE get_AdditionalBrowserArguments (LPWSTR* value) override
    {
        return copyString (additionalBrowserArguments, value);
    }

    HRESULT STDMETHODCALLTYPE put_AdditionalBrowserArguments (LPCWSTR value) override
    {
        additionalBrowserArguments = value != nullptr ? value : L"";
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE get_Language (LPWSTR* value) override
    {
        return copyString (language, value);
    }

    HRESULT STDMETHODCALLTYPE put_Language (LPCWSTR value) override
    {
        language = value != nullptr ? value : L"";
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE get_TargetCompatibleBrowserVersion (LPWSTR* value) override
    {
        return copyString (targetCompatibleBrowserVersion, value);
    }

    HRESULT STDMETHODCALLTYPE put_TargetCompatibleBrowserVersion (LPCWSTR value) override
    {
        targetCompatibleBrowserVersion = value != nullptr ? value : L"";
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE get_AllowSingleSignOnUsingOSPrimaryAccount (BOOL* allow) override
    {
        if (allow == nullptr)
            return E_POINTER;
        *allow = allowSingleSignOn;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE put_AllowSingleSignOnUsingOSPrimaryAccount (BOOL allow) override
    {
        allowSingleSignOn = allow;
        return S_OK;
    }

private:
    ~CoreWebView2EnvironmentOptions() = default;

    static HRESULT copyString (const std::wstring& source, LPWSTR* value)
    {
        if (value == nullptr)
            return E_POINTER;

        const auto size = (source.size() + 1) * sizeof (wchar_t);
        auto* copy = static_cast<LPWSTR> (CoTaskMemAlloc (size));

        if (copy == nullptr)
            return E_OUTOFMEMORY;

        std::memcpy (copy, source.c_str(), size);
        *value = copy;
        return S_OK;
    }

    std::atomic<ULONG> refCount { 0 };
    std::wstring additionalBrowserArguments, language;
    std::wstring targetCompatibleBrowserVersion { CORE_WEBVIEW_TARGET_PRODUCT_VERSION };
    BOOL allowSingleSignOn = FALSE;
};
