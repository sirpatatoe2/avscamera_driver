//
//    Copyright (C) Microsoft.  All rights reserved.
//
//////////////////////////////////////////////////////////////////////////
//
// dllmain.cpp : Implements DLL exports and COM class factory
//
// THIS CODE AND INFORMATION IS PROVIDED "AS IS" WITHOUT WARRANTY OF
// ANY KIND, EITHER EXPRESSED OR IMPLIED, INCLUDING BUT NOT LIMITED TO
// THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
// PARTICULAR PURPOSE.
//
// Copyright (c) Microsoft Corporation. All rights reserved.
//
// Note: This source file implements the class factory for the transform,
//       plus the following DLL functions:
//       - DllMain
//       - DllCanUnloadNow
//       - DllRegisterServer
//       - DllUnregisterServer
//       - DllGetClassObject
//
//////////////////////////////////////////////////////////////////////////

#include "stdafx.h"

#ifdef MF_WPP
#include "dllmain.tmh"    //--REF_ANALYZER_DONT_REMOVE--
#endif

volatile long CDMFTModuleLifeTimeManager::s_lObjectCount = 0;

HRESULT RegisterObject(HMODULE hModule, REFGUID guid, PCWSTR pszDescription, PCWSTR pszThreadingModel);
HRESULT UnregisterObject(const GUID& guid);

long g_cRefModule = 0;
HMODULE g_hModule = NULL;

void DllAddRef()
{
    InterlockedIncrement(&g_cRefModule);
}

void DllRelease()
{
    InterlockedDecrement(&g_cRefModule);
}

typedef HRESULT (*PFNCREATEINSTANCE)(REFIID riid, void **ppvObject);

struct CLASS_OBJECT_INIT
{
    const CLSID *pClsid;
    PFNCREATEINSTANCE pfnCreate;
};

const CLASS_OBJECT_INIT c_rgClassObjectInit[] =
{
    { &CLSID_AvsCameraDMFT, MFT_CreateInstance },
};

class CClassFactory : public IClassFactory
{
public:

    static HRESULT CreateInstance(
        REFCLSID clsid,
        const CLASS_OBJECT_INIT *pClassObjectInits,
        size_t cClassObjectInits,
        REFIID riid,
        void **ppv)
    {
        if (ppv == nullptr)
        {
            return E_POINTER;
        }

        *ppv = nullptr;

        HRESULT hr = CLASS_E_CLASSNOTAVAILABLE;

        for (size_t i = 0; i < cClassObjectInits; i++)
        {
            if (clsid == *pClassObjectInits[i].pClsid)
            {
                IClassFactory *pClassFactory =
                    new (std::nothrow) CClassFactory(pClassObjectInits[i].pfnCreate);

                if (pClassFactory)
                {
                    hr = pClassFactory->QueryInterface(riid, ppv);
                    pClassFactory->Release();
                }
                else
                {
                    hr = E_OUTOFMEMORY;
                }

                break;
            }
        }

        return hr;
    }

    // IUnknown methods
    IFACEMETHODIMP QueryInterface(REFIID riid, void **ppv)
    {
        if (ppv == nullptr)
        {
            return E_POINTER;
        }

        *ppv = nullptr;

        if (riid == __uuidof(IUnknown) ||
            riid == __uuidof(IClassFactory))
        {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }

        return E_NOINTERFACE;
    }

    IFACEMETHODIMP_(ULONG) AddRef()
    {
        return InterlockedIncrement(&m_cRef);
    }

    IFACEMETHODIMP_(ULONG) Release()
    {
        long cRef = InterlockedDecrement(&m_cRef);

        if (cRef == 0)
        {
            delete this;
        }

        return cRef;
    }

    // IClassFactory methods
    IFACEMETHODIMP CreateInstance(
        IUnknown *punkOuter,
        REFIID riid,
        void **ppv)
    {
        if (ppv == nullptr)
        {
            return E_POINTER;
        }

        *ppv = nullptr;

        if (punkOuter)
        {
            return CLASS_E_NOAGGREGATION;
        }

        return m_pfnCreate(riid, ppv);
    }

    IFACEMETHODIMP LockServer(BOOL fLock)
    {
        if (fLock)
        {
            DllAddRef();
        }
        else
        {
            DllRelease();
        }

        return S_OK;
    }

private:

    CClassFactory(PFNCREATEINSTANCE pfnCreate)
        : m_cRef(1), m_pfnCreate(pfnCreate)
    {
        DllAddRef();
    }

    ~CClassFactory()
    {
        DllRelease();
    }

    long m_cRef;
    PFNCREATEINSTANCE m_pfnCreate;
};

//
// Standard DLL functions
//

IFACEMETHODIMP_(BOOL) WINAPI DllMain(
    HINSTANCE hInstance,
    DWORD dwReason,
    void*)
{
    if (dwReason == DLL_PROCESS_ATTACH)
    {
        g_hModule = (HMODULE)hInstance;
        DisableThreadLibraryCalls(hInstance);

#ifdef MF_WPP
        WPP_INIT_TRACING(L"MultiPinMft");
#endif
    }
    else if (dwReason == DLL_PROCESS_DETACH)
    {
#ifdef MF_WPP
        WPP_CLEANUP();
#endif
    }

    return TRUE;
}

IFACEMETHODIMP DllCanUnloadNow()
{
    HRESULT hr =
        ((g_cRefModule == 0) &&
         (CDMFTModuleLifeTimeManager::GetDMFTObjCount() == 0))
        ? S_OK
        : S_FALSE;

    DMFTRACE(
        DMFT_GENERAL,
        TRACE_LEVEL_INFORMATION,
        "%!FUNC! returning %d %d %!HRESULT!",
        g_cRefModule,
        CDMFTModuleLifeTimeManager::GetDMFTObjCount(),
        hr);

    return hr;
}

_Check_return_
STDAPI DllGetClassObject(
    _In_ REFCLSID clsid,
    _In_ REFIID riid,
    _Outptr_ LPVOID FAR* ppv)
{
    if (ppv == nullptr)
    {
        return E_POINTER;
    }

    *ppv = nullptr;

    return CClassFactory::CreateInstance(
        clsid,
        c_rgClassObjectInit,
        ARRAYSIZE(c_rgClassObjectInit),
        riid,
        ppv);
}

IFACEMETHODIMP DllRegisterServer()
{
    assert(g_hModule != NULL);

    return RegisterObject(
        g_hModule,
        CLSID_AvsCameraDMFT,
        TEXT("Multiple MFTs"),
        TEXT("Both"));
}

IFACEMETHODIMP DllUnregisterServer()
{
    return UnregisterObject(CLSID_AvsCameraDMFT);
}

// Converts a CLSID into a string with the form "CLSID\{clsid}"
IFACEMETHODIMP CreateObjectKeyName(
    REFGUID guid,
    _Out_writes_(cchMax) PWSTR pszName,
    DWORD cchMax)
{
    if (pszName == nullptr)
    {
        return E_POINTER;
    }

    const DWORD chars_in_guid = 39;
    OLECHAR szCLSID[chars_in_guid];

    HRESULT hr = StringFromGUID2(guid, szCLSID, chars_in_guid);

    if (SUCCEEDED(hr))
    {
        hr = StringCchPrintf(
            pszName,
            cchMax,
            TEXT("Software\\Classes\\CLSID\\%ls"),
            szCLSID);
    }

    return hr;
}

// Creates a registry key and sets its value.
IFACEMETHODIMP CreateRegKeyAndValue(
    HKEY hKey,
    PCWSTR pszSubKeyName,
    PCWSTR pszValueName,
    PCWSTR pszData,
    PHKEY phkResult)
{
    if (phkResult == nullptr || pszData == nullptr)
    {
        return E_POINTER;
    }

    *phkResult = NULL;

    LONG lRet = RegCreateKeyExW(
        hKey,
        pszSubKeyName,
        0,
        NULL,
        REG_OPTION_NON_VOLATILE,
        KEY_ALL_ACCESS,
        NULL,
        phkResult,
        NULL);

    if (lRet == ERROR_SUCCESS)
    {
        lRet = RegSetValueExW(
            *phkResult,
            pszValueName,
            0,
            REG_SZ,
            (const BYTE*)pszData,
            ((DWORD)wcslen(pszData) + 1) * sizeof(WCHAR));

        if (lRet != ERROR_SUCCESS)
        {
            RegCloseKey(*phkResult);
            *phkResult = NULL;
        }
    }

    return HRESULT_FROM_WIN32(lRet);
}

// Creates the registry entries for a COM object.
HRESULT RegisterObject(
    HMODULE hModule,
    const GUID& guid,
    const TCHAR *pszDescription,
    const TCHAR *pszThreadingModel)
{
    HKEY hKey = NULL;
    HKEY hSubkey = NULL;
    TCHAR achTemp[MAX_PATH] = {};

    HRESULT hr = CreateObjectKeyName(
        guid,
        achTemp,
        MAX_PATH);

    if (SUCCEEDED(hr))
    {
        hr = CreateRegKeyAndValue(
            HKEY_LOCAL_MACHINE,
            achTemp,
            NULL,
            pszDescription,
            &hKey);
    }

    if (SUCCEEDED(hr))
    {
        DWORD cch = GetModuleFileName(
            hModule,
            achTemp,
            MAX_PATH);

        if (cch == 0)
        {
            hr = HRESULT_FROM_WIN32(GetLastError());
        }
        else if (cch >= MAX_PATH)
        {
            hr = HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
        }
    }

    if (SUCCEEDED(hr))
    {
        hr = CreateRegKeyAndValue(
            hKey,
            L"InProcServer32",
            NULL,
            achTemp,
            &hSubkey);

        if (hSubkey != NULL)
        {
            RegCloseKey(hSubkey);
            hSubkey = NULL;
        }
    }

    if (SUCCEEDED(hr))
    {
        hr = CreateRegKeyAndValue(
            hKey,
            L"InProcServer32",
            L"ThreadingModel",
            pszThreadingModel,
            &hSubkey);

        if (hSubkey != NULL)
        {
            RegCloseKey(hSubkey);
            hSubkey = NULL;
        }
    }

    if (hKey != NULL)
    {
        RegCloseKey(hKey);
    }

    return hr;
}

// Deletes the registry entries for a COM object.
HRESULT UnregisterObject(const GUID& guid)
{
    WCHAR achTemp[MAX_PATH] = {};

    HRESULT hr = CreateObjectKeyName(
        guid,
        achTemp,
        MAX_PATH);

    if (SUCCEEDED(hr))
    {
        LONG lRes = RegDeleteTree(
            HKEY_LOCAL_MACHINE,
            achTemp);

        hr = HRESULT_FROM_WIN32(lRes);
    }

    return hr;
}