// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 2004 Martin Scharpf. All Rights Reserved.
//


#include "vncSecurityEditor.h"

#include "vncAccessControl.h"
#include "vncSecurityEditorProps.h"

#include <array>

typedef PSECURITY_DESCRIPTOR (*vncGetSDFn)(void);
typedef BOOL (*vncSetSDFn)(PSECURITY_DESCRIPTOR pSD);
vncGetSDFn vncGetSDdll = nullptr;
vncSetSDFn vncSetSDdll = nullptr;

HINSTANCE g_hInst;

STDMETHODIMP vncSecurityInfo::QueryInterface(const REFIID iid, void** ppv)
{
    if ((IID_IUnknown == iid) || (IID_ISecurityInformation == iid))
    {
        *ppv = static_cast<ISecurityInformation*>(this);
    }
    else
    {
        return (*ppv = nullptr), E_NOINTERFACE;
    }
    reinterpret_cast<IUnknown*>(*ppv)->AddRef();
    return S_OK;
}
STDMETHODIMP_(ULONG) vncSecurityInfo::AddRef() { return static_cast<ULONG>(++m_cRefs); }
STDMETHODIMP_(ULONG) vncSecurityInfo::Release()
{
    ULONG n = static_cast<ULONG>(--m_cRefs);
    if (0 == n)
    {
        delete this;
    }
    return n;
}

STDMETHODIMP
vncSecurityInfo::GetObjectInformation(SI_OBJECT_INFO* const poi)
{
    // We want to edit the DACL (PERMS).
    poi->dwFlags = SI_EDIT_PERMS | SI_NO_ACL_PROTECT;

    // this determines the module used to discover stringtable entries
    poi->hInstance = g_hInst;
    poi->pszServerName = const_cast<LPWSTR>(L""); // Todo(?): Here we need the DC??
    // then also set dwFlags |= SI_SERVER_IS_DC
    poi->pszObjectName = const_cast<wchar_t*>(m_pszObjectName);
    poi->pszPageTitle = const_cast<wchar_t*>(m_pszPageTitle);

    if (m_pszPageTitle)
    {
        poi->dwFlags |= SI_PAGE_TITLE;
    }

    return S_OK;
}

STDMETHODIMP
vncSecurityInfo::GetSecurity([[maybe_unused]] const SECURITY_INFORMATION ri, PSECURITY_DESCRIPTOR* ppsd, [[maybe_unused]] const BOOL bDefault)
{
    vncAccessControl vncAC;
    return (*ppsd = vncAC.GetSD()) ? S_OK : E_FAIL;
}

STDMETHODIMP
vncSecurityInfo::SetSecurity([[maybe_unused]] const SECURITY_INFORMATION ri, void* const psd)
{
    vncAccessControl vncAC;
    return vncAC.SetSD(reinterpret_cast<PSECURITY_DESCRIPTOR>(psd)) ? S_OK : E_FAIL;
}

STDMETHODIMP
vncSecurityInfo::PropertySheetPageCallback([[maybe_unused]] const HWND hwnd, [[maybe_unused]] const UINT msg, [[maybe_unused]] const SI_PAGE_TYPE pt)
{
    // this is effectively a pass-through from the PropertySheet callback,
    // which we don't care about here.
    return S_OK;
}

STDMETHODIMP
vncSecurityInfo::GetAccessRights(const GUID*, [[maybe_unused]] const DWORD dwFlags, SI_ACCESS** ppAccess, ULONG* pcAccesses, ULONG* piDefaultAccess)
{
    // here's where we hand back the permissions->strings mapping
    *ppAccess = const_cast<SI_ACCESS*>(g_vncAccess);
    *pcAccesses = sizeof g_vncAccess / sizeof *g_vncAccess;
    *piDefaultAccess = 0;
    return S_OK;
}

STDMETHODIMP
vncSecurityInfo::MapGeneric(const GUID*, [[maybe_unused]] UCHAR* const pAceFlags, ACCESS_MASK* const pMask)
{
    // here's where we hand back the generic permissions mapping
    ::MapGenericMask(pMask, const_cast<GENERIC_MAPPING*>(&g_vncGenericMapping));
    return S_OK;
}

STDMETHODIMP
vncSecurityInfo::GetInheritTypes(SI_INHERIT_TYPE** ppInheritTypes, ULONG* pcInheritTypes)
{
    // We don't need inheritance here.
    *ppInheritTypes = nullptr;
    *pcInheritTypes = 0;
    return S_OK;
}

AUTHSSP_API void vncEditSecurity(const HWND hwnd, const HINSTANCE hInstance)
{
    if (CheckAclUI())
    {
        g_hInst = hInstance;
        // Convert ISecurityInformation implementation into property pages
        vncSecurityInfo* psi = new vncSecurityInfo(L"UltraVNC Server", L"UltraVNC Server");
        psi->AddRef();

        std::array<HPROPSHEETPAGE, 1U> hpsp;
        hpsp[0U] = ::CreateSecurityPage(psi);
        psi->Release(); // does "delete this"!

        // Wrap the property page in a modal dialog by calling PropertySheet
        PROPSHEETHEADER psh;
        ::ZeroMemory(&psh, sizeof psh);
        psh.dwSize = sizeof psh;
        psh.hwndParent = hwnd;
        psh.pszCaption = _T("UltraVNC Security Editor");
        psh.nPages = sizeof hpsp / sizeof *hpsp.data();
        psh.phpage = hpsp.data();

        ::PropertySheet(&psh);
    }
    else
    {
        ::MessageBox(nullptr,
                   _T("aclui.dll (function EditSecurity()) not available\n")
                   _T("with this Operatingsystem/Servicepack.\n")
                   _T("Use ACL import/export utility instead."),
                   //sz_ID_WINVNC_ERROR,
                   _T("Error"), MB_OK | MB_ICONEXCLAMATION);
    }
}

bool CheckAclUI()
{
    HMODULE hModule = ::LoadLibrary(_T("aclui.dll"));
    if (hModule)
    {
        FARPROC test = nullptr;
        test = ::GetProcAddress(hModule, "EditSecurity");
        ::FreeLibrary(hModule);
        if (test)
        {
            return true;
        }
    }
    return false;
}
