// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
//


#define _WINSOCK_DEPRECATED_NO_WARNINGS
#pragma warning(disable : 4996) // Suppress deprecated API warnings

#include "stdhdrs.h"

#include "ClientConnection.h"
#include "ViewerBounds.h"
#include "ViewerText.h"
#include "SessionDialog.h"
#include "AuthDialog.h"
#include "CredentialManager.h"
#include "Exception.h"
#include "LowLevelHook.h"
#include "omnithread/omnithread.h"
#include "SessionDialog.h"
#include "ViewerBounds.h"
#include "vncviewer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

extern "C" {
#include "vncauth.h"
}

#include <thread>
#include <memory>
#include <new>

#include <rdr/FdInStream.h>
#include <rdr/ZlibInStream.h>
#include <rdr/ZlibOutStream.h>
#include <rdr/ZstdInStream.h>

#include <memory>
#include <thread>

#ifdef _XZ
#include <rdr/xzInStream.h>

#endif
#include "common/win32_helpers.h"
#include "display.h"
#include "Snapshot.h"

#include <DSMPlugin/DSMPlugin.h> // sf@2002
#include <rdr/Exception.h>
#include <rdr/MemInStream.h>
#include <rdr/MemOutStream.h>
#include <rdr/xzOutStream.h>
#include <rfb/dh.h>
#include <sodium.h> // For X25519 key exchange (MS-Logon III)

#include <CommCtrl.h>

#ifndef WM_MOUSEHWHEEL
#define WM_MOUSEHWHEEL 0x020E
#endif
#include "common/win32_helpers.h"

#include <LMaccess.h>
#include <LMalert.h>
#include <LMat.h>
#include <shellapi.h>

using namespace helper;

#include "rfb/HighResolutionWheel.h"
#include "UltraVNCHelperFunctions.h"

#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

extern HINSTANCE m_hInstResDLL;

// [v1.0.2-jp1 fix]
#pragma comment(lib, "imm32.lib")

#define INITIALNETBUFSIZE 4096
#ifdef _XZ
#define MAX_ENCODINGS (LASTENCODING + 68)
#else
#define MAX_ENCODINGS (LASTENCODING + 53)
#endif
#define VWR_WND_CLASS_NAME _T("VNCviewer")
#define VWR_WND_CLASS_NAME_VIEWER _T("VNCviewerwindow")
#define SESSION_MRU_KEY_NAME _T("Software\\ORL\\VNCviewer\\MRU")


const UINT FileTransferSendPacketMessage = RegisterWindowMessage(_T("UltraVNC.Viewer.FileTransferSendPacketMessage"));
const UINT PrintJobReceivedMessage = RegisterWindowMessage(_T("UltraVNC.Viewer.PrintJobReceived"));
extern bool g_passwordfailed;
const UINT RebuildToolbarMessage = RegisterWindowMessage(_T("UltraVNC.Viewer.RebuildToolbar"));
extern bool g_ConnectionLossAlreadyReported;
extern bool paintbuzy;
extern HWND hFTWnd;

#if !defined(FAILED)
#define FAILED(hr) (((HRESULT)(hr)) < 0)
#endif

/*
 * Macro to compare pixel formats.
 */

#define PF_EQ(x, y)                                                                                                                \
    ((x.bitsPerPixel == y.bitsPerPixel) && (x.depth == y.depth) && ((x.bigEndian == y.bigEndian) || (x.bitsPerPixel == 8)) &&      \
     (x.trueColour == y.trueColour) &&                                                                                             \
     (!x.trueColour || ((x.redMax == y.redMax) && (x.greenMax == y.greenMax) && (x.blueMax == y.blueMax) &&                        \
                        (x.redShift == y.redShift) && (x.greenShift == y.greenShift) && (x.blueShift == y.blueShift))))

const rfbPixelFormat vnc8bitFormat{ 8, 8, 0, 1, 7, 7, 3, 0, 3, 6, 0, 0 };       // 256 colors
const rfbPixelFormat vnc8bitFormat_64{ 8, 6, 0, 1, 3, 3, 3, 4, 2, 0, 0, 0 };    // 64 colors
const rfbPixelFormat vnc8bitFormat_8{ 8, 3, 0, 1, 1, 1, 1, 2, 1, 0, 0, 0 };     // 8 colors
const rfbPixelFormat vnc8bitFormat_8Grey{ 8, 8, 0, 1, 7, 7, 3, 0, 3, 6, 1, 0 }; // 8 colors-Dark Scale
const rfbPixelFormat vnc8bitFormat_4Grey{ 8, 6, 0, 1, 3, 3, 3, 4, 2, 0, 1, 0 }; // 4 colors-Grey Scale
const rfbPixelFormat vnc8bitFormat_2Grey{ 8, 3, 0, 1, 1, 1, 1, 2, 1, 0, 1, 0 }; // 2 colors-Grey Scale

const rfbPixelFormat vnc16bitFormat{ 16, 16, 0, 1, 63, 31, 31, 0, 6, 11, 0, 0 };
const rfbPixelFormat vnc32bitFormat{ 32, 24, 0, 1, 255, 255, 255, 0, 8, 16, 0, 0 };

#define KEYMAP_LALT_FLAG (KEYMAP_LALT << 28)
#define KEYMAP_RALT_FLAG (KEYMAP_RALT << 28)
#define KEYMAP_RCONTROL_FLAG (KEYMAP_RCONTROL << 28)

//static LRESULT CALLBACK ClientConnection::WndProc(HWND hwnd, UINT iMsg, WPARAM wParam, LPARAM lParam);
extern HWND currentHWND;
extern std::array<wchar_t, 64U> sz_L1;
extern std::array<wchar_t, 64U> sz_L2;
extern std::array<wchar_t, 64U> sz_L3;
extern std::array<wchar_t, 64U> sz_L4;
extern std::array<wchar_t, 64U> sz_L5;
extern std::array<wchar_t, 64U> sz_L6;
extern std::array<wchar_t, 64U> sz_L7;
extern std::array<wchar_t, 64U> sz_L8;
extern std::array<wchar_t, 64U> sz_L9;
extern std::array<wchar_t, 64U> sz_L10;
extern std::array<wchar_t, 64U> sz_L11;
extern std::array<wchar_t, 64U> sz_L12;
extern std::array<wchar_t, 64U> sz_L13;
extern std::array<wchar_t, 64U> sz_L14;
extern std::array<wchar_t, 64U> sz_L15;
extern std::array<wchar_t, 64U> sz_L16;
extern std::array<wchar_t, 64U> sz_L17;
extern std::array<wchar_t, 64U> sz_L18;
extern std::array<wchar_t, 64U> sz_L19;
extern std::array<wchar_t, 64U> sz_L20;
extern std::array<wchar_t, 64U> sz_L21;
extern std::array<wchar_t, 64U> sz_L22;
extern std::array<wchar_t, 64U> sz_L23;
extern std::array<wchar_t, 64U> sz_L24;
extern std::array<wchar_t, 64U> sz_L25;
extern std::array<wchar_t, 64U> sz_L26;
extern std::array<wchar_t, 64U> sz_L27;
extern std::array<wchar_t, 64U> sz_L28;
extern std::array<wchar_t, 64U> sz_L29;
extern std::array<wchar_t, 64U> sz_L30;
extern std::array<wchar_t, 64U> sz_L31;
extern std::array<wchar_t, 64U> sz_L32;
extern std::array<wchar_t, 64U> sz_L33;
extern std::array<wchar_t, 64U> sz_L34;
extern std::array<wchar_t, 64U> sz_L35;
extern std::array<wchar_t, 64U> sz_L36;
extern std::array<wchar_t, 64U> sz_L37;
extern std::array<wchar_t, 64U> sz_L38;
extern std::array<wchar_t, 64U> sz_L39;
extern std::array<wchar_t, 64U> sz_L40;
extern std::array<wchar_t, 64U> sz_L41;
extern std::array<wchar_t, 64U> sz_L42;
extern std::array<wchar_t, 64U> sz_L43;
extern std::array<wchar_t, 64U> sz_L44;
extern std::array<wchar_t, 64U> sz_L45;
extern std::array<wchar_t, 64U> sz_L46;
extern std::array<wchar_t, 64U> sz_L47;
extern std::array<wchar_t, 64U> sz_L48;
extern std::array<wchar_t, 64U> sz_L49;
extern std::array<wchar_t, 64U> sz_L50;
extern std::array<wchar_t, 128U> sz_L51;
extern std::array<wchar_t, 64U> sz_L52;
extern std::array<wchar_t, 64U> sz_L53;
extern std::array<wchar_t, 64U> sz_L54;
extern std::array<wchar_t, 64U> sz_L55;
extern std::array<wchar_t, 64U> sz_L56;
extern std::array<wchar_t, 64U> sz_L57;
extern std::array<wchar_t, 64U> sz_L58;
extern std::array<wchar_t, 64U> sz_L59;
extern std::array<wchar_t, 64U> sz_L60;
extern std::array<wchar_t, 64U> sz_L61;
extern std::array<wchar_t, 64U> sz_L62;
extern std::array<wchar_t, 64U> sz_L63;
extern std::array<wchar_t, 64U> sz_L64;
extern std::array<wchar_t, 64U> sz_L65;
extern std::array<wchar_t, 64U> sz_L66;
extern std::array<wchar_t, 64U> sz_L67;
extern std::array<wchar_t, 64U> sz_L68;
extern std::array<wchar_t, 64U> sz_L69;
extern std::array<wchar_t, 64U> sz_L70;
extern std::array<wchar_t, 64U> sz_L71;
extern std::array<wchar_t, 64U> sz_L72;
extern std::array<wchar_t, 64U> sz_L73;
extern std::array<wchar_t, 64U> sz_L74;
extern std::array<wchar_t, 64U> sz_L75;
extern std::array<wchar_t, 64U> sz_L76;
extern std::array<wchar_t, 128U> sz_L77;
extern std::array<wchar_t, 64U> sz_L78;
extern std::array<wchar_t, 64U> sz_L79;
extern std::array<wchar_t, 64U> sz_L80;
extern std::array<wchar_t, 128U> sz_L81;
extern std::array<wchar_t, 64U> sz_L82;
extern std::array<wchar_t, 64U> sz_L83;
extern std::array<wchar_t, 64U> sz_L84;
extern std::array<wchar_t, 64U> sz_L85;
extern std::array<wchar_t, 64U> sz_L86;
extern std::array<wchar_t, 64U> sz_L87;
extern std::array<wchar_t, 64U> sz_L88;
extern std::array<wchar_t, 64U> sz_L89;
extern std::array<wchar_t, 64U> sz_L90;
extern std::array<wchar_t, 64U> sz_L91;
extern std::array<wchar_t, 64U> sz_L92;
extern std::array<wchar_t, 64U> sz_L93;
extern std::array<wchar_t, 64U> sz_L94;

extern std::array<wchar_t, 64U> sz_F1;
extern std::array<wchar_t, 128U> sz_F5;
extern std::array<wchar_t, 64U> sz_F6;
extern bool command_line;

void ClientConnection::QuietException_helper(const wchar_t* const info) { throw QuietException(info); }

// *************************************************************************
//  A Client connection involves two threads - the main one which sets up
//  connections and processes window messages and inputs, and a
//  client-specific one which receives, decodes and draws output data
//  from the remote server.
//  This first section contains bits which are generally called by the main
//  program thread.
// *************************************************************************
// adzm - 2010-07 - Extended clipboard
//ClientConnection::ClientConnection()
//	: fis(0), zis(0), zstdis(0), m_clipboard(ClipboardSettings::defaultViewerCaps)
//{
//	m_keymap = NULL;
//	m_keymapJap = NULL;
//	//adzm - 2009-06-21
//	m_pPluginInterface = NULL;
//	//adzm 2010-05-10
//	m_pIntegratedPluginInterface = NULL;
//	SB_HORZ_BOOL=true;
//	SB_VERT_BOOL=true;
//}

BOOL CALLBACK DialogProc(HWND hWnd, UINT Message, WPARAM wParam, LPARAM lParam);

// adzm - 2010-07 - Extended clipboard
ClientConnection::ClientConnection(VNCviewerApp* pAppLocal)
    : fis{ nullptr }, zis{ nullptr }, zstdis{ nullptr }, m_clipboard(ClipboardSettings::defaultViewerCaps)
{ Init(pAppLocal); }

// adzm - 2010-07 - Extended clipboard
ClientConnection::ClientConnection(VNCviewerApp* pAppLocal, SOCKET sock)
    : fis{ nullptr }, zis{ nullptr }, zstdis{ nullptr }, m_clipboard(ClipboardSettings::defaultViewerCaps)
{
    Init(pAppLocal);
    if (m_opts->autoDetect)
    {
        m_opts->m_Use8Bit = rfbPFFullColors; //true;
    }
    m_sock = sock;
    m_serverInitiated = true;
    //WE write port and ip in m_port and m_host
    //Using IPv4 a.b.c.d  IPv6  xxxx:xxxx:xxxx:xxxx:xxxx:xxxx:xxxx:xxxx

    if (m_opts->m_ipv6)
    {
        struct sockaddr_storage svraddr;
        int sasize = sizeof(svraddr);
        std::memset(&svraddr, 0, sizeof(svraddr));
        if (getpeername(sock, reinterpret_cast<struct sockaddr*>(&svraddr), &sasize) != SOCKET_ERROR)
        {
            if (svraddr.ss_family == AF_INET)
            {
                struct sockaddr_in* s = reinterpret_cast<struct sockaddr_in*>(&svraddr);
                m_port = ntohs(s->sin_port);
                ::_sntprintf_s(m_host.data(), m_host.size(), _TRUNCATE, _T("%u.%u.%u.%u"),
                               static_cast<unsigned int>(s->sin_addr.S_un.S_un_b.s_b1),
                               static_cast<unsigned int>(s->sin_addr.S_un.S_un_b.s_b2),
                               static_cast<unsigned int>(s->sin_addr.S_un.S_un_b.s_b3),
                               static_cast<unsigned int>(s->sin_addr.S_un.S_un_b.s_b4));
            }
            else
            {
#undef Byte
                struct sockaddr_in6* s = reinterpret_cast<struct sockaddr_in6*>(&svraddr);
                m_port = ntohs(s->sin6_port);
                ::_sntprintf_s(m_host.data(), m_host.size(), _TRUNCATE,
                               _T("%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x"),
                               s->sin6_addr.u.Byte[0U], s->sin6_addr.u.Byte[1U], s->sin6_addr.u.Byte[2U], s->sin6_addr.u.Byte[3U],
                               s->sin6_addr.u.Byte[4U], s->sin6_addr.u.Byte[5U], s->sin6_addr.u.Byte[6U], s->sin6_addr.u.Byte[7U],
                               s->sin6_addr.u.Byte[8U], s->sin6_addr.u.Byte[9U], s->sin6_addr.u.Byte[10U], s->sin6_addr.u.Byte[11U],
                               s->sin6_addr.u.Byte[12U], s->sin6_addr.u.Byte[13U], s->sin6_addr.u.Byte[14U],
                               s->sin6_addr.u.Byte[15U]);
            }
        }
        else
        {
            ::_tcscpy_s(m_host.data(), m_host.size(), sz_L1.data());
            m_port = 0;
        }
    }
    else
    {
        struct sockaddr_in svraddr;
        int sasize = sizeof(svraddr);
        if (getpeername(sock, reinterpret_cast<struct sockaddr*>(&svraddr), &sasize) != SOCKET_ERROR)
        {
            ::_sntprintf_s(m_host.data(), m_host.size(), _TRUNCATE, _T("%u.%u.%u.%u"),
                           static_cast<unsigned int>(svraddr.sin_addr.S_un.S_un_b.s_b1),
                           static_cast<unsigned int>(svraddr.sin_addr.S_un.S_un_b.s_b2),
                           static_cast<unsigned int>(svraddr.sin_addr.S_un.S_un_b.s_b3),
                           static_cast<unsigned int>(svraddr.sin_addr.S_un.S_un_b.s_b4));
            m_port = svraddr.sin_port;
        }
        else
        {
            ::_tcscpy_s(m_host.data(), m_host.size(), sz_L1.data());
            m_port = 0;
        }
    }
}

// adzm - 2010-07 - Extended clipboard
ClientConnection::ClientConnection(VNCviewerApp* pAppLocal, LPTSTR host, int port)
    : fis{ nullptr }, zis{ nullptr }, zstdis{ nullptr }, m_clipboard(ClipboardSettings::defaultViewerCaps)
{
    Init(pAppLocal);
    if (m_opts->autoDetect)
    {
        m_opts->m_Use8Bit = rfbPFFullColors; //true;
    }
    ::_tcsncpy_s(m_host.data(), m_host.size(), host, MAX_HOST_NAME_LEN);
    m_port = port;
    ::_tcsncpy_s(m_proxyhost.data(), m_proxyhost.size(), m_opts->m_proxyhost.data(), m_proxyhost.size());
    m_proxyport = m_opts->m_proxyport;
    m_connectionType = m_opts->m_connectionType;
}

typedef LONG(WINAPI* RtlGetVersionPtr)(PRTL_OSVERSIONINFOW);
bool GetRealOSVersion(OSVERSIONINFOW& osInfo)
{
    HMODULE hMod = ::GetModuleHandleW(L"ntdll.dll");
    if (!hMod)
        return false;

    RtlGetVersionPtr fxPtr = reinterpret_cast<RtlGetVersionPtr>(::GetProcAddress(hMod, "RtlGetVersion"));
    if (!fxPtr)
        return false;

    osInfo.dwOSVersionInfoSize = sizeof(osInfo);
    return fxPtr(&osInfo) == 0;
}

void ClientConnection::Init(VNCviewerApp* pAppLocal)
{
    InitializeCriticalSection(&crit);
    m_hSessionDialog = nullptr;
    new_ultra_server = false;
    m_supportsUnicodeTextChat = false;
    Pressed_Cancel = false;
    saved_set = false;
    m_hwndcn = nullptr;
    m_desktopName = nullptr;
    m_desktopName_viewonly = nullptr;
    m_serverName[0] = '\0';
    m_port = -1;
    m_proxyport = -1;
    m_host[0] = '\0';
    m_proxyhost[0] = '\0';
    //	m_proxy = 0;
    m_serverInitiated = false;
    m_netbuf = nullptr;
    m_netbufsize = 0;
    m_zlibbuf = nullptr;
    m_zlibbufsize = 0;
    // adzm - 2010-07 - Fix clipboard hangs
    m_pApp = pApp;
    m_dormant = 0;
    m_hBitmapDC = nullptr;
    //m_hBitmap = NULL;
    m_hPalette = nullptr;
    m_encPasswd[0] = '\0';
    m_encPasswdMs[0] = '\0'; // act: add mspasswd storage
    m_ms_user[0] = '\0';     // act: add msuser storage
    m_cmdlnUser[0] = '\0';   // act: add user option on command line
    m_clearPasswd[0] = '\0'; // Modif sf@2002
    m_usedSavedVncPassword = false;
    m_lastVeNCryptSubType = 0;
    m_veNCryptDesc[0] = '\0';
    m_saslMech[0] = '\0';
    // static window
    m_BytesSend = 0;
    m_BytesRead = 0;

    m_keymap = new KeyMap;
    m_keymapJap = new KeyMapJap;

    // We take the initial conn options from the application defaults
    m_opts = &m_pApp->m_options;

    // Pass the connection option(s) to module(s)
    m_keymap->SetKeyMapOption1(false);
    m_keymap->SetKeyMapOption2(true);

    m_sock = INVALID_SOCKET;
    //adzm 2010-09
    m_nQueueBufferLength = 0;
    //adzm 2010-08-01
    m_LastSentTick = 0;
    m_bKillThread = false;
    m_running = false;
    m_wheelGeneration = 0;
    m_wheelConnectionActive = false;
    m_pendingFormatChange = false;

    // sf@2002 - v1.1.2 - Data Stream Modification Plugin handling
    m_nTO = 1;
    m_pDSMPlugin = new CDSMPlugin();
    m_fUsePlugin = false;
    m_connectionType = DIRECT_TCP;
    m_pNetRectBuf = nullptr;
    m_fReadFromNetRectBuf = false; //
    m_nNetRectBufOffset = 0;
    m_nReadSize = 0;
    m_nNetRectBufSize = 0;
    m_pZRLENetRectBuf = nullptr;
    m_fReadFromZRLENetRectBuf = false; //
    m_nZRLENetRectBufOffset = 0;
    m_nZRLEReadSize = 0;
    m_nZRLENetRectBufSize = 0;
#ifdef _XZ
    m_pXZNetRectBuf = nullptr;
    m_fReadFromXZNetRectBuf = false; //
    m_nXZNetRectBufOffset = 0;
    m_nXZReadSize = 0;
    m_nXZNetRectBufSize = 0;
#endif

    //adzm - 2009-06-21
    m_pPluginInterface = nullptr;
    //adzm 2010-05-10
    m_pIntegratedPluginInterface = nullptr;

    // ZlibHex
    ultraVncZRaw = new UltraVncZ();
    ultraVncZEncoded = new UltraVncZ();

    // Initialise a few fields that will be properly set when the
    // connection has been negotiated
    m_fullwinwidth = m_fullwinheight = 0;
    m_si.framebufferWidth = m_si.framebufferHeight = 0;

    m_hScrollPos = 0;
    m_vScrollPos = 0;

    m_waitingOnEmulateTimer = false;
    m_emulatingMiddleButton = false;

    oldPointerX = oldPointerY = oldButtonMask = 0;

    // Create a buffer for various network operations
    CheckBufferSize(INITIALNETBUFSIZE);

    m_pApp->RegisterConnection(this);

    kbitsPerSecond = 0;
    avg_kbitsPerSecond = 0;
    m_lLastChangeTimeTimeout = 0;
    m_lLastChangeTime = static_cast<int>(timeGetTime());
    // timeGetTime Fisr time switch is unstable... wait 30 seconds
    // 0 because we want the first encoding switching to occur quickly
    // (in Auto mode, ZRLE is used: pointless over a LAN)

    m_fScalingDone = false;
    m_FullScreen = false;
    offsetXExtSDisplay = 0;
    offsetYExtSDisplay = 0;
    widthExtSDisplay = 0;
    heightExtSDisplay = 0;
    extSDisplay = false;

    zis = new rdr::ZlibInStream;
    zstdis = new rdr::ZstdInStream;
#ifdef _XZ
    xzis = new rdr::xzInStream;
#endif

    // tight cusorhandling
    prevCursorSet = false;
    rcCursorX = 0;
    rcCursorY = 0;

    // Modif sf@2002 - File Transfer
    m_pFileTransfer = new FileTransfer(m_pApp, this);
    m_filezipbuf = nullptr;
    m_filezipbufsize = 0;
    m_filechunkbuf = nullptr;
    m_filechunkbufsize = 0;

    // Modif sf@2002 - Text Chat
    m_pTextChat = new TextChat(m_pApp, this);

    // Modif sf@2002 - Scaling
    m_pendingScaleChange = false;
    m_pendingCacheInit = false;
    m_nServerScale = 1;
    m_reconnectcounter = 3;
    m_Is_Listening = 0;

    // MS-Logon
    m_ms_logon_I_legacy = false;

    // sf@2002 - File Transfer on server
    m_fServerKnowsFileTransfer = false;

    // Xen VNC Proxy (xvp) VM power-control support
    m_fServerSupportsXvp = false;

    // Auto Mode
    m_nConfig = 0;

    // sf@2002 - Options window flag
    m_fOptionsOpen = false;

    m_hwndcn = nullptr;
    m_hbands = nullptr;
    m_hwndTB = nullptr;
    m_hwndTBwin = nullptr;
    m_hwndMain = nullptr;
    m_hwndStatus = nullptr;
    m_TrafficMonitor = nullptr;
    m_logo_wnd = nullptr;
    m_button_wnd = nullptr;
    // m_ToolbarEnable=true;
    m_remote_mouse_disable = false;
    m_SWselect = false;

    EncodingStatusWindow = -1;
    OldEncodingStatusWindow = -2;

    m_nStatusTimer = 0;
    //	m_FTtimer = 0;
    //	flash=NULL;

    m_hmemdc = nullptr;
    m_DIBbits = nullptr;
    m_DIBbitsCache = nullptr;
    m_membitmap = nullptr;
    m_pSessionRecorder = nullptr;
    m_recBuffer = nullptr;
    m_recBufSize = 0;
    m_BigToolbar = false;
    m_proxyhost[0] = _T('\0');
    KillEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    KillUpdateThreadEvent = CreateEvent(nullptr, FALSE, TRUE, nullptr);
    newtick = 0;
    oldtick = 0;

    m_zipbuf = nullptr;
    m_filezipbuf = nullptr;
    m_filechunkbuf = nullptr;
    m_zlibbuf = nullptr;
    rcSource = nullptr;
    rcMask = nullptr;
    zywrle_level = 1;
#ifdef _XZ
    xzyw_level = 1;
    xzyw = 0;
#endif

    m_autoReconnect = m_opts->m_autoReconnect;
    ThreadSocketTimeout = nullptr;
    m_statusThread = nullptr;
    m_SavedAreaBIB = nullptr;
    m_bClosedByUser = false;
    m_bReachedAuth = false;
    m_server_wants_keepalives = false;
    hbmToolbig = reinterpret_cast<HBITMAP>(::LoadImage(m_hInstResDLL, _T("tlbarbig.bmp"), IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_LOADMAP3DCOLORS));
    hbmToolsmall =
        (HBITMAP)::LoadImage(m_hInstResDLL, _T("tlbarsmall.bmp"), IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_LOADMAP3DCOLORS);
    hbmToolbigX =
        (HBITMAP)::LoadImage(m_hInstResDLL, _T("tlbarbigx.bmp"), IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_LOADMAP3DCOLORS);
    hbmToolsmallX =
        reinterpret_cast<HBITMAP>(::LoadImage(m_hInstResDLL, _T("tlbarsmallx.bmp"), IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_LOADMAP3DCOLORS));
    rcth = nullptr;

    // adzm - 2010-07 - Extended clipboard
    m_hPopupMenuClipboard = nullptr;
    m_hPopupMenuDisplay = nullptr;
    m_hPopupMenuKeyboard = nullptr;
    m_hPopupMenuClipboardFormats = nullptr;

    m_keepalive_timer = 0;
    m_idle_timer = 0;
    m_idle_time = 5000;
    m_fullupdate_timer = 2999;
    m_emulate3ButtonsTimer = 0;
    // adzm 2010-09
    m_flushMouseMoveTimer = 0;

    m_settingClipboardViewer = false;
    LoadClipboardPreferences();

    //adzm 2010-09
    m_fPluginStreamingIn = false;
    m_fPluginStreamingOut = false;

    //adzm 2010-10
    m_PendingMouseMove.dwMinimumMouseMoveInterval = static_cast<DWORD>(m_opts->m_throttleMouse);
    directx_used = false;
    directx_output = new ViewerDirectxClass;
#ifdef _Gii
    mytouch = new vnctouch;
    mytouch->Set_ClientConnect(this);
#endif

    ultraVncZlib = new UltraVncZ();
    desktopsize_requested = true;
    ShowToolbar = -1;
    ExtDesktop = false;
    tbWM_Set = false;

    OSVERSIONINFO osvi{ sizeof(OSVERSIONINFO) };
    GetVersionEx(&osvi);

    typedef BOOL(WINAPI * PFN_GetDpiForMonitor)(HMONITOR, MONITOR_DPI_TYPE, UINT*, UINT*);
    PFN_GetDpiForMonitor getDpiForMonitor = nullptr;
    HMODULE hShcore = nullptr;
    HMODULE hUser32In = nullptr;

    OSVERSIONINFOW osInfo{};
    GetRealOSVersion(osInfo);

    if (((osInfo.dwMajorVersion == 6) && (osInfo.dwMinorVersion == 3)) || (osInfo.dwMajorVersion > 6))
    {
        hShcore = ::LoadLibraryEx(_T("Shcore.dll"), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (hShcore)
        {
            // GetDpiForMonitor, Windows 8.1 [desktop apps only]
            getDpiForMonitor = reinterpret_cast<PFN_GetDpiForMonitor>(::GetProcAddress(hShcore, "GetDpiForMonitor"));
        }
    }

    if (getDpiForMonitor)
    {
        HMONITOR monitor = MonitorFromWindow(m_hwndMain, MONITOR_DEFAULTTONEAREST);
        if (monitor)
        {
            UINT xScale{ 96U }, yScale = 96;
            HRESULT hr = getDpiForMonitor(monitor, MDT_DEFAULT, &xScale, &yScale);
            if (FAILED(hr)) // Ensure function call succeeded
            {
                m_Dpi = 96;
            }
            else
            {
                m_Dpi = xScale;
            }
        }
        else
        {
            m_Dpi = 96;
        }
    }
    else
    {
        m_Dpi = static_cast<UINT>(::GetDeviceCaps(::GetDC(m_hwndMain), LOGPIXELSX));
    }
    if (hShcore)
    {
        ::FreeLibrary(hShcore);
    }


    m_DpiOld = m_Dpi;
    vnclog.Print(2, _T("DPI %d\n"), m_Dpi);
    m_FullScreenNotDone = false;

    // AdjustWindowRectExForDpi   Windows 10, version 1607 [desktop apps only]
    hUser32In = ::LoadLibraryEx(_T("user32.dll"), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    adjustWindowRectExForDpi = nullptr;
    if (hUser32In)
    {
        adjustWindowRectExForDpi = reinterpret_cast<PFN_AdjustWindowRectExForDpi>(::GetProcAddress(hUser32In, "AdjustWindowRectExForDpi"));
    }
}

// helper functions for setting socket timeouts during File Transfer
bool ClientConnection::SetSendTimeout(const int msecs)
{
    int timeout = msecs < 0 ? m_opts->m_FTTimeout * 1000 : msecs;
    if (setsockopt(m_sock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<char*>(&timeout), sizeof(timeout)) == SOCKET_ERROR)
    {
        return false;
    }
    return true;
}

bool ClientConnection::SetRecvTimeout(const int msecs)
{
    int timeout = msecs < 0 ? m_opts->m_FTTimeout * 1000 : msecs;
    if (setsockopt(m_sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char*>(&timeout), sizeof(timeout)) == SOCKET_ERROR)
    {
        return false;
    }
    return true;
}

//
// Run() creates the connection if necessary, does the initial negotiations
// and then starts the thread running which does the output (update) processing.
// If Run throws an Exception, the caller must delete the ClientConnection object.
//

void ClientConnection::Run()
{
    havetobekilled = false;
    forcedexit = false;
    // Get the host name and port if we haven't got it
    if (m_port == -1)
    {
        GetConnectDetails();
        // sf@2002 - DSM Plugin loading if required
        LoadDSMPlugin(false);
    }
    else
    {
        LoadDSMPlugin(false);
        // sf@2003 - Take command line quickoption into account
        //HandleQuickOption();
    }

    // add user option on command line
    if ((std::strlen(m_pApp->m_options.m_cmdlnUser.data()) > 0) && !m_pApp->m_options.m_NoMoreCommandLineUserPassword)
    { // Fix by Act
        ::strncpy_s(m_cmdlnUser.data(), m_cmdlnUser.size(), m_pApp->m_options.m_cmdlnUser.data(), _TRUNCATE);
    }

    // Modif sf@2002 - bit of a hack...and unsafe
    if ((std::strlen(m_pApp->m_options.m_clearPassword.data()) > 0) && !m_pApp->m_options.m_NoMoreCommandLineUserPassword)
    {
        ::strncpy_s(m_clearPasswd.data(), m_clearPasswd.size(), m_pApp->m_options.m_clearPassword.data(), _TRUNCATE);
    }

    if (saved_set)
    {
        saved_set = FALSE;
        Save_Latest_Connection();
    }

    // sf@2007 - Autoreconnect - Must be done after windows creation, otherwise ReadServerInit does not initialise the title bar...
    // Apply the auto-reconnect behaviour to the initial connection as well:
    // keep retrying while the reconnect counter allows and the user has not
    // cancelled in the status window.  This covers both a host that is not
    // up yet (e.g. PC still booting) and a rejected login, which retries so
    // the user gets the password prompt again.  A CancelException means the
    // user cancelled a prompt or pressed Cancel - that is never retried.
    reconnectcounter = m_reconnectcounter;
    while (true)
    {
        m_bReachedAuth = false;
        try
        {
            DoConnection();
            break;
        }
        catch (CancelException&)
        {
            throw;
        }
        catch (Exception& e)
        {
            vnclog.Print(2, _T("Initial connection exception (session %p): %s\n"), this, e.GetInfo());
            if (m_Is_Listening || Pressed_Cancel || forcedexit || m_autoReconnect == 0 || reconnectcounter <= 0)
                throw;
            reconnectcounter--;
            if (m_bReachedAuth)
            {
                // Drop the rejected credentials so the retry prompts for a
                // fresh password instead of resubmitting the wrong one.
                // Normal auto-reconnect reuses the cached m_encPasswd/m_encPasswdMs,
                // but here the cached password was rejected so it must be cleared.
                m_clearPasswd[0] = '\0';
                memset(m_encPasswd, 0, sizeof(m_encPasswd));
                memset(m_encPasswdMs, 0, sizeof(m_encPasswdMs));
                m_usedSavedVncPassword = false;
                // A wrong password may also have been saved to Credential Manager
                // (this session or earlier); remove it or the retry reads it back.
                CredentialManager::DeleteVncPassword(m_host, m_port);
                CredentialManager::DeleteMsLogonPassword(m_host, m_port);
            }
            vnclog.Print(0, _T("Initial connection failed, retrying in %ds (%d attempt(s) left)\n"), m_autoReconnect,
                         reconnectcounter);
            if (m_hwndStatus)
            {
                wchar_t szText[256];
                _snwprintf_s(szText, 256, _TRUNCATE, L"Connection failed, retrying in %ds (%d attempt(s) left)", m_autoReconnect,
                             reconnectcounter);
                SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText);
                UpdateWindow(m_hwndStatus);
            }
            // Interruptible wait: Cancel must stop the retry at once instead
            // of running to the end of the countdown and throwing again.
            for (DWORD waited = 0; waited < (DWORD)m_autoReconnect * 1000 && !Pressed_Cancel && !forcedexit; waited += 100)
                Sleep(100);
            if (Pressed_Cancel || forcedexit)
                throw QuietException(L"Connection attempt cancelled");
            // The failed attempt may leave an unconnected socket behind
            StopSocketTimeout();
            if (m_sock != INVALID_SOCKET)
            {
                closesocket(m_sock);
                m_sock = INVALID_SOCKET;
            }
            ResetEvent(KillEvent);
        }
    }

    setTitle();



    //adzm 2009-06-21 - if we are connected now, show the window
    ::ShowWindow(m_hwndcn, SW_SHOW);

    // adzm - 2010-07 - Fix clipboard hangs - watch the clipboard now that our message pump will not be blocking on connection
    WatchClipboard();

    Createdib();
    SizeWindow(false); // saved Size/Pos set

    // This starts the worker thread.
    // The rest of the processing continues in run_undetached.
    LowLevelHook::Initialize(m_hwndMain);
    start_undetached();

    ::EndDialog(m_hwndStatus, 0);
}

// sf@2007 - Autoreconnect
void ClientConnection::DoConnection(bool reconnect)
{
    ResetWheelInput();
    m_extendedMouseButtons.store(false, std::memory_order_release);
    m_extButtonMask.store(0, std::memory_order_release);
    omni_mutex_lock l(m_bitmapdcMutex);
    if (m_pDSMPlugin->IsEnabled())
    {
        if (!m_opts->m_NoStatus && !m_hwndStatus)
            GTGBS_ShowConnectWindow();
        int somethingwrong_counter = 0;
        while (!m_hwndStatus)
        {
            Sleep(100);
            somethingwrong_counter++;
            if (somethingwrong_counter > 50)
                break;
        }
        if (m_hwndStatus)
            SetDlgItemText(m_hwndStatus, IDC_PLUGIN_STATUS, _T("Encryption**"));
        if (m_hwndStatus)
            UpdateWindow(m_hwndStatus);
    }
    havetobekilled = true;
    // Connect if we're not already connected
    if (m_sock == INVALID_SOCKET)
    {
        if (_tcslen(m_proxyhost) > 0 && m_connectionType == REPEATER_SERVER)
            ConnectProxy();
        else
            Connect();
    }

    SetSocketOptions();

    SetDSMPluginStuff(); // The Plugin is now activated BEFORE the protocol negociation
                         // so ALL the communication data travel through the DSMPlugin

    if ((::_tcscmp(m_proxyhost.data(), _T("")) != 0) && (m_connectionType == REPEATER_SERVER))
    {
        NegotiateProxy();
    }

    NegotiateProtocolVersion();

    std::vector<CARD32> current_auth;
    Authenticate(current_auth);

    //	if (flash) {flash->Killflash();}
    SendClientInit();

    ReadServerInit(reconnect);

    //CreateLocalFramebuffer();

    SetupPixelFormat();

    SetFormatAndEncodings();

    {
        omni_mutex_lock lock(m_wheelMutex);
        m_wheelConnectionActive = true;
    }

    reconnectcounter = m_reconnectcounter;
    vnclog.Print(2, _T("Connection initialized (session %p, reconnect %d, retry budget %d)\n"), this, reconnect, reconnectcounter);

    havetobekilled = false;
    
}

DWORD WINAPI ReconnectThreadProc(const LPVOID lpParameter)
{
    ClientConnection* cc = (ClientConnection*)lpParameter;
    // Interruptible wait: abort the reconnect when the user closed the
    // viewer (forcedexit) or pressed Cancel - otherwise we would reconnect
    // into a window that is being destroyed, or outlive the
    // ClientConnection object after the WM_CLOSE handler stopped waiting
    // for us.
    for (DWORD waited = 0; waited < (DWORD)cc->m_autoReconnect * 1000 && !cc->forcedexit && !cc->Pressed_Cancel; waited += 100)
        Sleep(100);
    if (cc->forcedexit || cc->Pressed_Cancel)
        return 0;
    try
    {
        cc->DoConnection(true);
        if (cc->forcedexit || cc->Pressed_Cancel)
            return 0; // WM_CLOSE is tearing the window down; leave m_bKillThread set
        cc->m_bKillThread = false;
        cc->m_running = true;
        cc->m_pendingFormatChange = true;
        //adzm 2010-09 - Not sure about this one, but honestly i've never had the reconnect stuff work reliably for me, so I'll just
        //let this call into the internal function rather than deal with messages
        if (cc->m_nServerScale > 1)
            cc->SendServerScale(cc->m_nServerScale);
        cc->Internal_SendAppropriateFramebufferUpdateRequest();
    }
    catch (CancelException&)
    {
        // User cancelled a prompt during the reconnect - do not retry,
        // close the (now dead) session window quietly.
        PostMessage(cc->m_hwndMain, WM_CLOSE, 0, 1);
    }
    catch (Exception& e)
    {
        vnclog.Print(2, _T("Reconnect exception (session %p, retry budget %d): %s\n"), cc, cc->reconnectcounter, e.GetInfo());
        if (cc->forcedexit)
            return 0;
        if (cc->Pressed_Cancel)
        {
            PostMessage(cc->m_hwndMain, WM_CLOSE, 0, 1);
            return 0;
        }
        if (cc->m_autoReconnect == 0)
            e.Report();
        cc->reconnectcounter--;
        if (cc->reconnectcounter < 0)
            cc->reconnectcounter = 0;
        if (cc->reconnectcounter == 0)
            vnclog.Print(0, _T("Reconnect attempts exhausted, closing viewer (%s)\n"), e.GetInfo());
        //Seems is needed, countdown stop
        PostMessage(cc->m_hwndMain, WM_CLOSE, cc->reconnectcounter, 1);
    }
    return 0;
}

void ClientConnection::Reconnect()
{
    for (DWORD waited = 0; waited < (DWORD)m_autoReconnect * 1000 && !forcedexit && !Pressed_Cancel; waited += 100)
        Sleep(100);
    if (forcedexit || Pressed_Cancel)
        return;
    try
    {
        DoConnection();
        if (forcedexit || Pressed_Cancel)
            return;
        m_bKillThread = false;
        m_running = true;

        //adzm 2010-09 - Not sure about this one, but honestly i've never had the reconnect stuff work reliably for me, so I'll just
        //let this call into the internal function rather than deal with messages
        if (m_nServerScale > 1)
            SendServerScale(m_nServerScale);
        Internal_SendAppropriateFramebufferUpdateRequest();
    }
    catch (CancelException&)
    {
        // User cancelled a prompt during the reconnect - do not retry,
        // close the (now dead) session window quietly.
        PostMessage(m_hwndMain, WM_CLOSE, 0, 1);
    }
    catch (Exception& e)
    {
        vnclog.Print(2, _T("Reconnect exception (session %p, retry budget %d): %s\n"), this, reconnectcounter, e.GetInfo());
        if (forcedexit)
            return;
        if (Pressed_Cancel)
        {
            PostMessage(m_hwndMain, WM_CLOSE, 0, 1);
            return;
        }
        if (m_autoReconnect == 0)
            e.Report();
        reconnectcounter--;
        if (reconnectcounter < 0)
            reconnectcounter = 0;
        if (reconnectcounter == 0)
            vnclog.Print(0, _T("Reconnect attempts exhausted, closing viewer (%s)\n"), e.GetInfo());
        PostMessage(m_hwndMain, WM_CLOSE, reconnectcounter, 1);
    }
}

HWND ClientConnection::GTGBS_ShowConnectWindow()
{
    DWORD threadID;
    if (m_statusThread)
    {
        ::CloseHandle(m_statusThread);
    }
    m_statusThread = nullptr;
    m_statusThread =
        ::CreateThread(nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(ClientConnection::GTGBS_ShowStatusWindow), reinterpret_cast<LPVOID>(this), 0, &threadID);
    if (m_statusThread)
    {
        ::ResumeThread(m_statusThread);
    }
    while (!m_hwndStatus)
    {
        ::Sleep(100);
    }
    return static_cast<HWND>(nullptr);
}

////////////////////////////////////////////////////////

void ClientConnection::CreateButtons(const BOOL mini, const BOOL ultra)
{
    if (ultra)
    {
        int nr_buttons{ 15 };
        TBADDBITMAP tbab;
        TBBUTTON tbButtons[] = {
            { 0, ID_BUTTON_CAD, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 0 },
            { 1, ID_BUTTON_FULLSCREEN, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 1 },
            { 2, ID_BUTTON_PROPERTIES, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 2 },
            { 3, ID_BUTTON_REFRESH, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 3 },
            { 4, ID_BUTTON_STRG_ESC, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 4 },
            { 5, ID_BUTTON_SEP, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 5 },
            { 6, ID_BUTTON_INFO, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 6 },
            { 7, ID_BUTTON_END, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 7 },
            { 8, ID_BUTTON_DBUTTON, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 8 },
            { 9, ID_BUTTON_DINPUT, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 9 },
            { 10, ID_BUTTON_FTRANS, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 10 },
            { 11, ID_BUTTON_SW, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 11 },
            { 12, ID_BUTTON_DESKTOP, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 12 },
            { 13, ID_BUTTON_TEXTCHAT, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 13 },
            { 14, ID_BUTTON_TYPECLIP, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 14 },
        };
        static wchar_t* szTips[15U] = {
            sz_L2.data(),  sz_L3.data(),  sz_L4.data(),  sz_L5.data(),  sz_L6.data(),
            sz_L7.data(),  sz_L8.data(),  sz_L9.data(),  sz_L10.data(), sz_L11.data(),
            sz_L12.data(), sz_L13.data(), sz_L14.data(), sz_L15.data(), L"Type clipboard as keystrokes (Ctrl+Alt+Shift+V)",
        };
        int stdidx;
        HWND m_hwndTT;
        UINT buttonmap, minibuttonmap;
        int row, col;
        TOOLINFO ti;
        int id{ 0 };
        RECT clr;
        ::InitCommonControls();
        ::GetClientRect(m_hwndMain, &clr);
        m_TBr.left = 0;
        m_TBr.right = clr.right;
        m_TBr.top = 0;
        m_TBr.bottom = 28;
        if (hbmToolbig && hbmToolsmall && hbmToolbigX && hbmToolsmallX)
        {
            if (m_remote_mouse_disable)
            {
                if (mini)
                {
                    m_hwndTB = ::CreateToolbarEx(m_hwndTBwin,
                                                 WS_CHILD | TBSTYLE_WRAPABLE | WS_VISIBLE | TBSTYLE_TOOLTIPS | CCS_NORESIZE |
                                                     TBSTYLE_FLAT | TBSTYLE_TRANSPARENT,
                                                 IDR_TOOLBAR, nr_buttons, nullptr, (UINT_PTR)hbmToolsmallX, (LPCTBBUTTON)&tbButtons,
                                                 nr_buttons, 10, 10, 10, 10, sizeof(TBBUTTON));
                }
                else
                {
                    m_hwndTB = ::CreateToolbarEx(m_hwndTBwin,
                                                 WS_CHILD | TBSTYLE_WRAPABLE | WS_VISIBLE | TBSTYLE_TOOLTIPS | CCS_NORESIZE |
                                                     TBSTYLE_FLAT | TBSTYLE_TRANSPARENT,
                                                 IDR_TOOLBAR, nr_buttons, nullptr, (UINT_PTR)hbmToolbigX, (LPCTBBUTTON)&tbButtons,
                                                 nr_buttons, 20, 20, 20, 20, sizeof(TBBUTTON));
                }
            }
            else
            {
                if (mini)
                {
                    m_hwndTB = ::CreateToolbarEx(m_hwndTBwin,
                                                 WS_CHILD | TBSTYLE_WRAPABLE | WS_VISIBLE | TBSTYLE_TOOLTIPS | CCS_NORESIZE |
                                                     TBSTYLE_FLAT | TBSTYLE_TRANSPARENT,
                                                 IDR_TOOLBAR, nr_buttons, nullptr, (UINT_PTR)hbmToolsmall, (LPCTBBUTTON)&tbButtons,
                                                 nr_buttons, 10, 10, 10, 10, sizeof(TBBUTTON));
                }
                else
                {
                    m_hwndTB = ::CreateToolbarEx(m_hwndTBwin,
                                                 WS_CHILD | TBSTYLE_WRAPABLE | WS_VISIBLE | TBSTYLE_TOOLTIPS | CCS_NORESIZE |
                                                     TBSTYLE_FLAT | TBSTYLE_TRANSPARENT,
                                                 IDR_TOOLBAR, nr_buttons, nullptr, (UINT_PTR)hbmToolbig, (LPCTBBUTTON)&tbButtons,
                                                 nr_buttons, 20, 20, 20, 20, sizeof(TBBUTTON));
                }
            }
        }
        else
        {
            //old
            //buttonmap=IDB_BITMAP1;
            //minibuttonmap=IDB_BITMAP7;
            // BW
            //buttonmap=IDB_BITMAP16;
            //minibuttonmap=IDB_BITMAP18;
            // new color
            buttonmap = IDB_BITMAPl;
            minibuttonmap = IDB_BITMAPs;
            if (m_remote_mouse_disable)
            {
                //old
                //buttonmap=IDB_BITMAP8;
                //minibuttonmap=IDB_BITMAP9;
                //BW
                //buttonmap=IDB_BITMAP17;
                //minibuttonmap=IDB_BITMAP15;
                // new color
                buttonmap = IDB_BITMAPlx;
                minibuttonmap = IDB_BITMAPsx;
            }
            if (mini)
            {
                m_hwndTB = ::CreateToolbarEx(m_hwndTBwin
                                             //,WS_CHILD|WS_BORDER|WS_VISIBLE|TBSTYLE_TOOLTIPS|TBSTYLE_WRAPABLE|TB_AUTOSIZE
                                             ,
                                             WS_CHILD | TBSTYLE_WRAPABLE | WS_VISIBLE | TBSTYLE_TOOLTIPS | CCS_NORESIZE |
                                                 TBSTYLE_FLAT | TBSTYLE_TRANSPARENT,
                                             IDR_TOOLBAR, nr_buttons, (HINSTANCE)m_hInstResDLL, minibuttonmap,
                                             (LPCTBBUTTON)&tbButtons, nr_buttons, 10, 10, 10, 10, sizeof(TBBUTTON));
            }
            else
            {
                m_hwndTB = ::CreateToolbarEx(m_hwndTBwin
                                             //,WS_CHILD|WS_BORDER|WS_VISIBLE|TBSTYLE_TOOLTIPS|TBSTYLE_WRAPABLE|TB_AUTOSIZE
                                             ,
                                             WS_CHILD | TBSTYLE_WRAPABLE | WS_VISIBLE | TBSTYLE_TOOLTIPS | CCS_NORESIZE |
                                                 TBSTYLE_FLAT | TBSTYLE_TRANSPARENT,
                                             IDR_TOOLBAR, nr_buttons, (HINSTANCE)m_hInstResDLL, buttonmap, (LPCTBBUTTON)&tbButtons,
                                             nr_buttons, 20, 20, 20, 20, sizeof(TBBUTTON));
            }
        }

        tbab.hInst = m_hInstResDLL;
        tbab.nID = IDB_BITMAPl;
        stdidx = static_cast<int>(::SendMessage(m_hwndTB, TB_ADDBITMAP, 6, reinterpret_cast<LPARAM>(&tbab)));
        RECT tbrect;
        RECT wrect;
        RECT trect;
        ::SendMessage(m_hwndTB, TB_SETROWS, static_cast<WPARAM>(MAKEWPARAM(2, true)), reinterpret_cast<LPARAM>(static_cast<LPRECT>(&trect)));

        ::GetClientRect(m_hwndTB, &tbrect);
        ::GetClientRect(m_hwndTBwin, &wrect);

        m_hwndTT = ::CreateWindowW(TOOLTIPS_CLASSW, nullptr, TTS_ALWAYSTIP, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                                   CW_USEDEFAULT, nullptr, (HMENU) nullptr, (HINSTANCE)m_hInstResDLL, nullptr);

        // 6 May 2008 jdp make topmost so they display in fullscreen mode
        ::SetWindowPos(m_hwndTT, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        DWORD buttonWidth = LOWORD(::SendMessage(m_hwndTB, TB_GETBUTTONSIZE, static_cast<WPARAM>(0), static_cast<LPARAM>(0)));
        DWORD buttonHeight = HIWORD(::SendMessage(m_hwndTB, TB_GETBUTTONSIZE, static_cast<WPARAM>(0), static_cast<LPARAM>(0)));

        for (row = 0; row < 1; ++row)
            for (col = 0; col < nr_buttons; ++col)
            {
                ti.cbSize = sizeof(TOOLINFO);
                ti.uFlags = 0;
                ti.hwnd = m_hwndTB;
                ti.hinst = m_hInstResDLL;
                ti.uId = static_cast<UINT>(id);
                ti.lpszText = reinterpret_cast<LPTSTR>(szTips[id++]);
                ti.rect.left = static_cast<LONG>(col * buttonWidth);
                ti.rect.top = static_cast<LONG>(row * buttonHeight);
                ti.rect.right = static_cast<LONG>(ti.rect.left + buttonWidth);
                ti.rect.bottom = static_cast<LONG>(ti.rect.top + buttonHeight);

                ::SendMessage(m_hwndTT, TTM_ADDTOOL, 0, reinterpret_cast<LPARAM>(reinterpret_cast<LPTOOLINFO>(&ti)));
            }
        ::SendMessage(m_hwndTB, TB_SETTOOLTIPS, (WPARAM)(HWND)m_hwndTT, (LPARAM)0);
        ::SendMessage(m_hwndTT, TTM_SETTIPBKCOLOR, (WPARAM)(COLORREF)0x00404040, (LPARAM)0);
        ::SendMessage(m_hwndTT, TTM_SETTIPTEXTCOLOR, (WPARAM)(COLORREF)0x00F5B28D, (LPARAM)0);
        ::SendMessage(m_hwndTT, TTM_SETDELAYTIME, (WPARAM) static_cast<DWORD>(TTDT_INITIAL),
                      (LPARAM) static_cast<INT>(MAKELONG(200, 0)));

        ::ShowWindow(m_hwndTB, SW_SHOW);
        ::ShowWindow(m_hwndTBwin, SW_SHOW);
    }
    else
    {
        int nr_buttons{ 10 };
        int nr_bitmaps{ 15 }; // the icon strip, not the button count
        TBADDBITMAP tbab;
        TBBUTTON tbButtons[] = {
            { 0, ID_BUTTON_CAD, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 0 },
            { 1, ID_BUTTON_FULLSCREEN, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 1 },
            { 2, ID_BUTTON_PROPERTIES, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 2 },
            { 3, ID_BUTTON_REFRESH, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 3 },
            { 4, ID_BUTTON_STRG_ESC, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 4 },
            { 5, ID_BUTTON_SEP, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 5 },
            { 6, ID_BUTTON_INFO, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 6 },
            { 7, ID_BUTTON_END, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 7 },
            { 8, ID_BUTTON_DBUTTON, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 8 },
            { 14, ID_BUTTON_TYPECLIP, TBSTATE_ENABLED, TBSTYLE_BUTTON, 0L, 9 },
        };
        static wchar_t* szTips[10U] = {
            sz_L2.data(), sz_L3.data(), sz_L4.data(), sz_L5.data(),  sz_L6.data(),
            sz_L7.data(), sz_L8.data(), sz_L9.data(), sz_L10.data(), L"Type clipboard as keystrokes (Ctrl+Alt+Shift+V)",
        };
        int stdidx;
        HWND m_hwndTT;
        int row, col;
        TOOLINFO ti;
        int id{ 0 };
        RECT clr;
        ::InitCommonControls();
        ::GetClientRect(m_hwndMain, &clr);
        m_TBr.left = 0;
        m_TBr.right = clr.right;
        m_TBr.top = 0;
        m_TBr.bottom = 28;
        if (mini)
        {
            m_hwndTB = ::CreateToolbarEx(m_hwndTBwin
                                         //,WS_CHILD|WS_BORDER|WS_VISIBLE|TBSTYLE_TOOLTIPS|TBSTYLE_WRAPABLE|TB_AUTOSIZE
                                         ,
                                         WS_CHILD | TBSTYLE_WRAPABLE | WS_VISIBLE | TBSTYLE_TOOLTIPS | CCS_NORESIZE | TBSTYLE_FLAT |
                                             TBSTYLE_TRANSPARENT,
                                         IDR_TOOLBAR, nr_bitmaps, (HINSTANCE)m_hInstResDLL, IDB_BITMAPs, (LPCTBBUTTON)&tbButtons,
                                         nr_buttons, 12, 8, 12, 8, sizeof(TBBUTTON));
        }
        else
        {
            m_hwndTB = ::CreateToolbarEx(m_hwndTBwin
                                         //,WS_CHILD|WS_BORDER|WS_VISIBLE|TBSTYLE_TOOLTIPS|TBSTYLE_WRAPABLE|TB_AUTOSIZE
                                         ,
                                         WS_CHILD | TBSTYLE_WRAPABLE | WS_VISIBLE | TBSTYLE_TOOLTIPS | CCS_NORESIZE | TBSTYLE_FLAT |
                                             TBSTYLE_TRANSPARENT,
                                         IDR_TOOLBAR, nr_bitmaps, (HINSTANCE)m_hInstResDLL, IDB_BITMAPl, (LPCTBBUTTON)&tbButtons,
                                         nr_buttons, 20, 20, 20, 20, sizeof(TBBUTTON));
        }

        tbab.hInst = m_hInstResDLL;
        tbab.nID = IDB_BITMAPl;
        stdidx = static_cast<int>(::SendMessage(m_hwndTB, TB_ADDBITMAP, 6, reinterpret_cast<LPARAM>(&tbab)));
        RECT tbrect;
        RECT wrect;
        RECT trect;
        ::SendMessage(m_hwndTB, TB_SETROWS, static_cast<WPARAM>(MAKEWPARAM(2, true)), reinterpret_cast<LPARAM>(static_cast<LPRECT>(&trect)));

        ::GetClientRect(m_hwndTB, &tbrect);
        ::GetClientRect(m_hwndTBwin, &wrect);

        m_hwndTT = ::CreateWindowW(TOOLTIPS_CLASSW, nullptr, TTS_ALWAYSTIP, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                                   CW_USEDEFAULT, nullptr, (HMENU) nullptr, (HINSTANCE)m_hInstResDLL, nullptr);

        // 6 May 2008 jdp make topmost so they display in fullscreen mode
        ::SetWindowPos(m_hwndTT, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

        DWORD buttonWidth = LOWORD(::SendMessage(m_hwndTB, TB_GETBUTTONSIZE, static_cast<WPARAM>(0), static_cast<LPARAM>(0)));
        DWORD buttonHeight = HIWORD(::SendMessage(m_hwndTB, TB_GETBUTTONSIZE, static_cast<WPARAM>(0), static_cast<LPARAM>(0)));

        for (row = 0; row < 1; ++row)
            for (col = 0; col < nr_buttons; ++col)
            {
                ti.cbSize = sizeof(TOOLINFO);
                ti.uFlags = 0;
                ti.hwnd = m_hwndTB;
                ti.hinst = m_hInstResDLL;
                ti.uId = static_cast<UINT>(id);
                ti.lpszText = reinterpret_cast<LPTSTR>(szTips[id++]);
                ti.rect.left = static_cast<LONG>(col * buttonWidth);
                ti.rect.top = static_cast<LONG>(row * buttonHeight);
                ti.rect.right = static_cast<LONG>(ti.rect.left + buttonWidth);
                ti.rect.bottom = static_cast<LONG>(ti.rect.top + buttonHeight);

                ::SendMessage(m_hwndTT, TTM_ADDTOOL, 0, reinterpret_cast<LPARAM>(reinterpret_cast<LPTOOLINFO>(&ti)));
            }
        ::SendMessage(m_hwndTB, TB_SETTOOLTIPS, (WPARAM)(HWND)m_hwndTT, (LPARAM)0);
        ::SendMessage(m_hwndTT, TTM_SETTIPBKCOLOR, (WPARAM)(COLORREF)0x0000ff00, (LPARAM)0);
        ::SendMessage(m_hwndTT, TTM_SETTIPTEXTCOLOR, (WPARAM)(COLORREF)0x00000000, (LPARAM)0);
        ::SendMessage(m_hwndTT, TTM_SETDELAYTIME, (WPARAM) static_cast<DWORD>(TTDT_INITIAL),
                      (LPARAM) static_cast<INT>(MAKELONG(200, 0)));

        ::ShowWindow(m_hwndTB, SW_SHOW);
        ::ShowWindow(m_hwndTBwin, SW_SHOW);
    }
}

void ClientConnection::RebuildToolbar(const HWND hwnd)
{
    if (m_opts->m_ShowToolbar)
    {
        RECT rect;
        ::GetWindowRect(hwnd, &rect);
        m_winwidth = rect.right - rect.left;
        m_winheight = rect.bottom - rect.top;
        if (m_winwidth > 140 + 85 + 14 * 24)
        {
            ::DestroyWindow(m_hwndTB);
            m_BigToolbar = true;
            CreateButtons(false, m_fServerKnowsFileTransfer);
        }
        else
        {
            m_BigToolbar = false;
            ::DestroyWindow(m_hwndTB);
            CreateButtons(true, m_fServerKnowsFileTransfer);
        }
    }
}

void ClientConnection::GTGBS_CreateToolbar()
{
    RECT clr;
    WNDCLASS wndclass;
    // Load icon and cursors from main executable, not language DLL
    extern HINSTANCE hInstance;

    wndclass.style = 0;
    wndclass.lpfnWndProc = ClientConnection::WndProcTBwin;
    wndclass.cbClsExtra = 0;
    wndclass.cbWndExtra = 0;
    wndclass.hInstance = m_hInstResDLL;
    wndclass.hIcon = ::LoadIcon(hInstance, MAKEINTRESOURCE(IDR_TRAY));
    switch (m_opts->m_localCursor)
    {
    case NOCURSOR:
        wndclass.hCursor = ::LoadCursor(hInstance, MAKEINTRESOURCE(IDC_NOCURSOR));
        break;
    case NORMALCURSOR:
        wndclass.hCursor = ::LoadCursor(nullptr, IDC_ARROW);
        break;
    case DOTCURSOR:
    default:
        wndclass.hCursor = ::LoadCursor(hInstance, MAKEINTRESOURCE(IDC_DOTCURSOR));
    }
    //wndclass.hbrBackground	= (HBRUSH) GetStockObject(BLACK_BRUSH);
    wndclass.hbrBackground = reinterpret_cast<HBRUSH>((COLOR_BTNFACE + 1));
    wndclass.lpszMenuName = static_cast<const TCHAR*>(nullptr);
    wndclass.lpszClassName = VWR_WND_CLASS_NAME;

    ::RegisterClass(&wndclass);

    const DWORD winstyle = WS_CHILD;

    ::GetClientRect(m_hwndMain, &clr);
    m_hwndTBwin = ::CreateWindowEx(
        //WS_EX_TOPMOST  ,
        0, VWR_WND_CLASS_NAME, _T("VNC ToolBar"), winstyle, 0, 0, clr.right - clr.left, 28,
        //m_hwnd,                // Parent handle
        m_hwndMain,
        nullptr, // Menu handle
        m_hInstResDLL, nullptr);
    helper::SafeSetWindowUserData(m_hwndTBwin, reinterpret_cast<LONG_PTR>(this));
    ::ShowWindow(m_hwndTBwin, SW_HIDE);
    //////////////////////////////////////////////////
    if ((clr.right - clr.left) > 140 + 85 + 14 * 24)
    {
        CreateButtons(false, m_fServerKnowsFileTransfer);
    }
    else
    {
        CreateButtons(true, m_fServerKnowsFileTransfer);
    }
    //////////////////////////////////////////////////
    RECT r;

    ::GetClientRect(m_hwndTBwin, &r);
    /*m_TrafficMonitor = CreateWindowEx(WS_EX_NOPARENTNOTIFY | WS_EX_CLIENTEDGE,
                                            "Static",
                                            NULL,
                                            WS_CHILD | WS_VISIBLE ,
                                            clr.right - clr.left-45,
                                            ((r.bottom-r.top) / 2) - 8,
                                            35,
                                            22,
                                            m_hwndTBwin,
                                            NULL,
                                            m_hInstResDLL,
                                            NULL);*/

    // Load bitmaps from main executable, not language DLL
    extern HINSTANCE hInstance;
    m_bitmapNONE = ::LoadImage(hInstance, MAKEINTRESOURCE(IDB_STAT_NONE), IMAGE_BITMAP, 22, 20, LR_SHARED);
    m_bitmapFRONT = ::LoadImage(hInstance, MAKEINTRESOURCE(IDB_STAT_FRONT), IMAGE_BITMAP, 22, 20, LR_SHARED);
    m_bitmapBACK = ::LoadImage(hInstance, MAKEINTRESOURCE(IDB_STAT_BACK), IMAGE_BITMAP, 22, 20, LR_SHARED);
    if (m_TrafficMonitor)
    {
        HDC hdc = ::GetDC(m_TrafficMonitor);
        HDC hdcBits;
        hdcBits = ::CreateCompatibleDC(hdc);
        HGDIOBJ hbrOld = ::SelectObject(hdcBits, m_bitmapNONE);
        ::BitBlt(hdc, 0, 0, 22, 22, hdcBits, 0, 0, SRCCOPY);
        ::SelectObject(hdcBits, hbrOld);
        ::DeleteDC(hdcBits);
        ::ReleaseDC(m_TrafficMonitor, hdc);
    }

    ///////////////////////////////////////////////////
    m_logo_wnd =
        ::CreateWindow(_T("combobox"), _T(""), WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_SIMPLE | CBS_AUTOHSCROLL | WS_VSCROLL,
                       clr.right - clr.left - 45 - 70, 4, 70, 28, m_hwndTBwin, (HMENU)9999, m_hInstResDLL, nullptr);
    m_button_wnd =
        ::CreateWindow(_T("button"), _T(""), WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
                       clr.right - clr.left - 45 - 70 - 200, 4, 20, 20, m_hwndTBwin, (HMENU)9998, m_hInstResDLL, nullptr);
    std::array<TCHAR, 256U> valname;
    MRU* m_pMRU;
    m_pMRU = new MRU(SESSION_MRU_KEY_NAME, 98);
    //adzm 2009-06-21 - show the proxy in the 'recent' box
    if ((m_connectionType == REPEATER_SERVER) && (::_tcslen(m_proxyhost.data()) > 0))
    {
        std::array<TCHAR, MAX_HOST_NAME_LEN> proxyname;
        ::_sntprintf_s(proxyname.data(), proxyname.size(), _TRUNCATE, _T("%s:%li (%s:%li)"), m_host.data(), m_port,
                       m_proxyhost.data(), m_proxyport);
        ::SendMessageW(m_logo_wnd, CB_ADDSTRING, 0, (LPARAM)proxyname.data());
    }
    for (int i{ 0 }; i < m_pMRU->NumItems(); ++i)
    {
        m_pMRU->GetItem(i, valname.data(), 255);
        [[maybe_unused]] const int pos = static_cast<int>(::SendMessageW(m_logo_wnd, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(valname.data())));
    }
    ::SendMessage(m_logo_wnd, CB_SETCURSEL, 0, 0);
    if (m_pMRU)
    {
        delete m_pMRU;
    }
}
//////////////////////////////////////////////////////////

void ClientConnection::CreateDisplay()
{
    const DWORD winstyle = WS_CHILD;

    RECT Rmain;
    RECT Rtb;
    ::GetClientRect(m_hwndMain, &Rmain);
    ::GetClientRect(m_hwndTBwin, &Rtb);

    WNDCLASS wndclass;

    // Load icon and cursors from main executable, not language DLL
    extern HINSTANCE hInstance;
    wndclass.style = 0;
    wndclass.lpfnWndProc = ClientConnection::WndProchwnd;
    wndclass.cbClsExtra = 0;
    wndclass.cbWndExtra = 0;
    wndclass.hInstance = m_hInstResDLL;
    wndclass.hIcon = ::LoadIcon(hInstance, MAKEINTRESOURCE(IDR_TRAY));
    switch (m_opts->m_localCursor)
    {
    case NOCURSOR:
        wndclass.hCursor = ::LoadCursor(hInstance, MAKEINTRESOURCE(IDC_NOCURSOR));
        break;
    case NORMALCURSOR:
        wndclass.hCursor = ::LoadCursor(nullptr, IDC_ARROW);
        break;
    case DOTCURSOR:
    default:
        wndclass.hCursor = ::LoadCursor(hInstance, MAKEINTRESOURCE(IDC_DOTCURSOR));
    }
    //wndclass.hbrBackground	= (HBRUSH) GetStockObject(BLACK_BRUSH);
    wndclass.hbrBackground = nullptr; //(HBRUSH)(COLOR_WINDOW+1);
    wndclass.lpszMenuName = static_cast<const TCHAR*>(nullptr);
    wndclass.lpszClassName = VWR_WND_CLASS_NAME_VIEWER;

    ::RegisterClass(&wndclass);

    m_hwndcn = ::CreateWindow(VWR_WND_CLASS_NAME_VIEWER, _T("UltraVNC Viewer"), winstyle, 0, Rtb.top + Rtb.bottom,
                              CW_USEDEFAULT, // x-size
                              CW_USEDEFAULT, // y-size
                                             //NULL,                // Parent handle
                              m_hwndMain,
                              nullptr, // Menu handle
                              m_hInstResDLL, (LPVOID)this);

    //ShowWindow(m_hwnd, SW_HIDE);
    //ShowWindow(m_hwndcn, SW_SHOW);
    //adzm 2009-06-21 - let's not show until connected.
    ::SetTimer(m_hwndcn, m_fullupdate_timer, 30000, nullptr);
    // record which client created this window
    helper::SafeSetWindowUserData(m_hwndcn, reinterpret_cast<LONG_PTR>(this));

    //	SendMessage(m_hwnd,WM_CREATE,0,0);

    // Create a memory DC which we'll use for drawing to
    // the local framebuffer
    m_hBitmapDC = ::CreateCompatibleDC(nullptr);

    // Set a suitable palette up
    if (::GetDeviceCaps(m_hBitmapDC, RASTERCAPS) & RC_PALETTE)
    {
        vnclog.Print(3, _T("Palette-based display - %d entries, %d reserved\n"), ::GetDeviceCaps(m_hBitmapDC, SIZEPALETTE),
                     ::GetDeviceCaps(m_hBitmapDC, NUMRESERVED));
        std::array<BYTE, sizeof(LOGPALETTE) + 216 * sizeof(PALETTEENTRY)> buf;
        LOGPALETTE* plp = reinterpret_cast<LOGPALETTE*>(buf.data());
        int pepos{ 0 };
        for (int r{ 5 }; r >= 0; --r)
        {
            for (int g{ 5 }; g >= 0; --g)
            {
                for (int b{ 5 }; b >= 0; --b)
                {
                    plp->palPalEntry[pepos].peRed = static_cast<BYTE>(r * 255 / 5);
                    plp->palPalEntry[pepos].peGreen = static_cast<BYTE>(g * 255 / 5);
                    plp->palPalEntry[pepos].peBlue = static_cast<BYTE>(b * 255 / 5);
                    plp->palPalEntry[pepos].peFlags = 0;
                    ++pepos;
                }
            }
        }
        plp->palVersion = 0x300;
        plp->palNumEntries = 216;
        m_hPalette = ::CreatePalette(plp);
    }

    // Add stuff to System menu
    HMENU hsysmenu = GetSystemMenu(m_hwndMain, FALSE);
    wchar_t menuText[160];
    const auto menuLabel = [&](UINT id, const wchar_t* fallback) -> const wchar_t* {
        if (LoadStringW(m_hInstResDLL, id, menuText, _countof(menuText)) > 0)
            return menuText;
        return fallback;
    };
    if (!m_opts->m_restricted)
    {
        // Modif sf@2002
        AppendMenu(hsysmenu, MF_SEPARATOR, nullptr, nullptr);
        AppendMenu(hsysmenu, MF_STRING, ID_FILETRANSFER, sz_L16);
        AppendMenu(hsysmenu, MF_STRING, ID_TEXTCHAT, sz_L17);
        AppendMenu(hsysmenu, MF_SEPARATOR, nullptr, nullptr);
        AppendMenu(hsysmenu, MF_STRING, ID_DBUTTON, sz_L18);
        AppendMenu(hsysmenu, MF_SEPARATOR, nullptr, nullptr);
        AppendMenu(hsysmenu, MF_STRING, ID_SW, menuLabel(IDS_VIEWER_SYSMENU_TAKE_SNAPSHOT, L"Take Snapshot  \tCtrl+Alt+Shift+S"));
        AppendMenu(hsysmenu, MF_STRING, ID_RECORD, L"Record Session...");
        // AppendMenu(hsysmenu, MF_STRING, ID_BUTTON,	_T("Show Toolbar Buttons"));
        AppendMenu(hsysmenu, MF_SEPARATOR, nullptr, nullptr);
        AppendMenu(hsysmenu, MF_STRING, ID_DINPUT, sz_L19); // disable remote input
        AppendMenu(hsysmenu, MF_STRING, ID_INPUT, sz_L20);  // enable remote input
        // this seems logically placed here
        AppendMenu(hsysmenu, MF_STRING, ID_VIEWONLYTOGGLE, sz_L93); // Todo: translate

        AppendMenu(hsysmenu, MF_SEPARATOR, nullptr, nullptr);



        // adzm - 2010-07 - Extended clipboard

        m_hPopupMenuClipboard = CreatePopupMenu();
        {
            AppendMenu(m_hPopupMenuClipboard, MF_STRING, ID_ENABLE_CLIPBOARD,
                       menuLabel(IDS_VIEWER_SYSMENU_ENABLE_AUTOMATIC_SYNCHRONIZATION, L"Enable Automatic Synchronization"));
            AppendMenu(m_hPopupMenuClipboard, MF_SEPARATOR, nullptr, nullptr);

            m_hPopupMenuClipboardFormats = CreatePopupMenu();
            {
                AppendMenu(m_hPopupMenuClipboardFormats, MF_STRING, ID_CLIPBOARD_TEXT,
                           menuLabel(IDS_VIEWER_SYSMENU_TEXT_UNICODE, L"Text (Unicode)"));
                AppendMenu(m_hPopupMenuClipboardFormats, MF_STRING, ID_CLIPBOARD_RTF,
                           menuLabel(IDS_VIEWER_SYSMENU_RICH_TEXT_RTF, L"Rich Text (RTF)"));
                AppendMenu(m_hPopupMenuClipboardFormats, MF_STRING, ID_CLIPBOARD_HTML, menuLabel(IDS_VIEWER_SYSMENU_HTML, L"HTML"));
                AppendMenu(m_hPopupMenuClipboardFormats, MF_STRING, ID_CLIPBOARD_DIB,
                           menuLabel(IDS_VIEWER_SYSMENU_IMAGE_SEND_OR_REQUEST_ONLY, L"Image (Send or Request only)"));
            }
            AppendMenu(m_hPopupMenuClipboard, MF_POPUP, (UINT_PTR)m_hPopupMenuClipboardFormats,
                       menuLabel(IDS_VIEWER_SYSMENU_AUTOMATICALLY_SYNCHRONIZED_FORMATS, L"Automatically Synchronized Formats"));
            AppendMenu(m_hPopupMenuClipboard, MF_SEPARATOR, nullptr, nullptr);
            AppendMenu(m_hPopupMenuClipboard, MF_STRING, ID_CLIPBOARD_ENABLE_FILES,
                       menuLabel(IDS_PASTE_ENABLE, L"Ctrl+V sends files directly (this session)"));
            AppendMenu(m_hPopupMenuClipboard, MF_STRING, ID_CLIPBOARD_PASTE_FILES,
                       menuLabel(IDS_PASTE_NOW, L"Paste files to remote folder..."));
            AppendMenu(m_hPopupMenuClipboard, MF_STRING, ID_CLIPBOARD_SEND,
                       menuLabel(IDS_VIEWER_SYSMENU_SEND_ALL_FORMATS_NOW, L"Send All Formats Now..."));
            AppendMenu(m_hPopupMenuClipboard, MF_STRING, ID_CLIPBOARD_RECV,
                       menuLabel(IDS_VIEWER_SYSMENU_REQUEST_ALL_FORMATS_NOW, L"Request All Formats Now..."));
        }
        AppendMenu(hsysmenu, MF_POPUP, (UINT_PTR)m_hPopupMenuClipboard, menuLabel(IDS_VIEWER_SYSMENU_CLIPBOARD, L"Clipboard"));

        AppendMenu(hsysmenu, MF_SEPARATOR, nullptr, nullptr);
        m_hPopupMenuDisplay = CreatePopupMenu();
        {
            AppendMenu(m_hPopupMenuDisplay, MF_STRING, ID_FULLSCREEN, menuLabel(IDS_VIEWER_SYSMENU_FULL_SCREEN, L"Full Screen"));
            AppendMenu(m_hPopupMenuDisplay, MF_SEPARATOR, nullptr, nullptr);
            AppendMenu(m_hPopupMenuDisplay, MF_STRING, ID_AUTOSCALING, menuLabel(IDS_VIEWER_SYSMENU_AUTO_SCALING, L"Auto Scaling"));
            // Modif sf@2002
            AppendMenu(m_hPopupMenuDisplay, MF_STRING, ID_HALFSCREEN, menuLabel(IDS_VIEWER_SYSMENU_HALF_SCREEN, L"Half Screen"));
            AppendMenu(m_hPopupMenuDisplay, MF_STRING, ID_FUZZYSCREEN, menuLabel(IDS_VIEWER_SYSMENU_FUZZY_SCREEN, L"Fuzzy Screen"));
            AppendMenu(m_hPopupMenuDisplay, MF_STRING, ID_NORMALSCREEN2,
                       menuLabel(IDS_VIEWER_SYSMENU_NORMAL_SCREEN, L"Normal Screen"));
            AppendMenu(m_hPopupMenuDisplay, MF_SEPARATOR, nullptr, nullptr);
            AppendMenu(m_hPopupMenuDisplay, MF_STRING, ID_MAXCOLORS, menuLabel(IDS_VIEWER_SYSMENU_MAX_COLORS, L"Max Colors"));
            AppendMenu(m_hPopupMenuDisplay, MF_STRING, ID_256COLORS, menuLabel(IDS_VIEWER_SYSMENU_256_COLORS, L"256 Colors"));
        }
        AppendMenu(hsysmenu, MF_POPUP, (UINT_PTR)m_hPopupMenuDisplay, menuLabel(IDS_VIEWER_SYSMENU_DISPLAY, L"Display"));

        AppendMenu(hsysmenu, MF_SEPARATOR, nullptr, nullptr);
        m_hPopupMenuKeyboard = CreatePopupMenu();
        {
            AppendMenu(m_hPopupMenuKeyboard, MF_STRING, ID_CONN_CTLALTDEL, _T("Ctrl+Alt+Del"));
            AppendMenu(m_hPopupMenuKeyboard, MF_STRING, ID_CONN_CTLESC, _T("Ctrl+Esc"));
            AppendMenu(m_hPopupMenuKeyboard, MF_STRING, ID_CONN_CTLDOWN, _T("Ctrl+Down"));
            AppendMenu(m_hPopupMenuKeyboard, MF_STRING, ID_CONN_CTLUP, _T("Ctrl+Up"));
            AppendMenu(m_hPopupMenuKeyboard, MF_STRING, ID_CONN_ALTDOWN, _T("Alt+Down"));
            AppendMenu(m_hPopupMenuKeyboard, MF_STRING, ID_CONN_ALTUP, _T("Alt+Up"));
        }
        AppendMenu(hsysmenu, MF_POPUP, (UINT_PTR)m_hPopupMenuKeyboard, menuLabel(IDS_VIEWER_SYSMENU_KEYBOARD, L"Keyboard"));
        // Top level of the window menu, so the Ctrl+Alt+Shift+V accelerator
        // arrives as WM_SYSCOMMAND like the other window-menu commands.
        AppendMenu(hsysmenu, MF_STRING, ID_CONN_TYPECLIPBOARD,
                   menuLabel(IDS_VIEWER_SYSMENU_TYPE_CLIPBOARD_AS_KEYSTROKES, L"Type Clipboard as Keystrokes	Ctrl+Alt+Shift+V"));

        // Xen VNC Proxy (xvp) VM power control
        m_hPopupMenuXvp = CreatePopupMenu();
        {
            AppendMenu(m_hPopupMenuXvp, MF_STRING, ID_XVP_SHUTDOWN, menuLabel(IDS_VIEWER_SYSMENU_SHUTDOWN_VM, L"Shutdown VM"));
            AppendMenu(m_hPopupMenuXvp, MF_STRING, ID_XVP_REBOOT, menuLabel(IDS_VIEWER_SYSMENU_REBOOT_VM, L"Reboot VM"));
            AppendMenu(m_hPopupMenuXvp, MF_STRING, ID_XVP_RESET, menuLabel(IDS_VIEWER_SYSMENU_RESET_VM, L"Reset VM"));
        }
        AppendMenu(hsysmenu, MF_POPUP, (UINT_PTR)m_hPopupMenuXvp, menuLabel(IDS_VIEWER_SYSMENU_VM_POWER_XVP, L"VM Power (xvp)"));

        // group connection options together
        AppendMenu(hsysmenu, MF_SEPARATOR, nullptr, nullptr);
        AppendMenu(hsysmenu, MF_STRING, IDC_OPTIONBUTTON, menuLabel(IDS_VIEWER_SYSMENU_OPTIONS, L"Options"));
        AppendMenu(hsysmenu, MF_STRING, ID_CONN_ABOUT, menuLabel(IDS_VIEWER_SYSMENU_ABOUT, L"About"));
        AppendMenu(hsysmenu, MF_STRING, ID_REQUEST_REFRESH, menuLabel(IDS_VIEWER_SYSMENU_REQUEST_REFRESH, L"Request Refresh"));
        AppendMenu(hsysmenu, MF_SEPARATOR, nullptr, nullptr);
        AppendMenu(hsysmenu, MF_STRING, ID_NEWCONN, menuLabel(IDS_VIEWER_SYSMENU_NEW_CONNECTION, L"New Connection"));
        AppendMenu(hsysmenu, MF_STRING | (m_serverInitiated ? MF_GRAYED : 0), ID_CONN_SAVE_AS,
                   menuLabel(IDS_VIEWER_SYSMENU_SAVE_AS, L"Save As"));
        AppendMenu(hsysmenu, MF_STRING, ID_CLEAR_SAVED_PASSWORD,
                   menuLabel(IDS_VIEWER_SYSMENU_CLEAR_SAVED_PASSWORD, L"Clear Saved Password"));
    }
    AppendMenu(hsysmenu, MF_SEPARATOR, nullptr, nullptr);
    AppendMenu(hsysmenu, MF_STRING, IDD_APP_ABOUT, menuLabel(IDS_VIEWER_SYSMENU_ABOUT, L"About"));
    if (m_opts->m_listening)
    {
        AppendMenu(hsysmenu, MF_SEPARATOR, nullptr, nullptr);
        AppendMenu(hsysmenu, MF_STRING, ID_CLOSEDAEMON, menuLabel(IDS_VIEWER_SYSMENU_CLOSE_DAEMON, L"Close Daemon"));
    }
    DrawMenuBar(m_hwndMain);
    TheAccelKeys.SetWindowHandle(m_opts->m_NoHotKeys ? 0 : m_hwndMain);

    ::AppendMenu(hsysmenu, MF_SEPARATOR, 0, nullptr);
    m_hPopupMenuKeyboard = ::CreatePopupMenu();
    {
        ::AppendMenu(m_hPopupMenuKeyboard, MF_STRING, ID_CONN_CTLALTDEL, _T("Ctrl+Alt+Del"));
        ::AppendMenu(m_hPopupMenuKeyboard, MF_STRING, ID_CONN_CTLESC, _T("Ctrl+Esc"));
        ::AppendMenu(m_hPopupMenuKeyboard, MF_STRING, ID_CONN_CTLDOWN, _T("Ctrl+Down"));
        ::AppendMenu(m_hPopupMenuKeyboard, MF_STRING, ID_CONN_CTLUP, _T("Ctrl+Up"));
        ::AppendMenu(m_hPopupMenuKeyboard, MF_STRING, ID_CONN_ALTDOWN, _T("Alt+Down"));
        ::AppendMenu(m_hPopupMenuKeyboard, MF_STRING, ID_CONN_ALTUP, _T("Alt+Up"));
    }
    ::AppendMenu(hsysmenu, MF_POPUP, (UINT_PTR)m_hPopupMenuKeyboard, _T("Keyboard"));
    // Top level of the window menu, so the Ctrl+Alt+Shift+V accelerator
    // arrives as WM_SYSCOMMAND like the other window-menu commands.
    ::AppendMenu(hsysmenu, MF_STRING, ID_CONN_TYPECLIPBOARD, _T("Type Clipboard as Keystrokes	Ctrl+Alt+Shift+V"));

    // Xen VNC Proxy (xvp) VM power control
    m_hPopupMenuXvp = ::CreatePopupMenu();
    {
        ::AppendMenu(m_hPopupMenuXvp, MF_STRING, ID_XVP_SHUTDOWN, _T("Shutdown VM"));
        ::AppendMenu(m_hPopupMenuXvp, MF_STRING, ID_XVP_REBOOT, _T("Reboot VM"));
        ::AppendMenu(m_hPopupMenuXvp, MF_STRING, ID_XVP_RESET, _T("Reset VM"));
    }
    ::AppendMenu(hsysmenu, MF_POPUP, (UINT_PTR)m_hPopupMenuXvp, _T("VM Power (xvp)"));

    // group connection options together
    ::AppendMenu(hsysmenu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenu(hsysmenu, MF_STRING, IDC_OPTIONBUTTON, _T("Options"));
    ::AppendMenu(hsysmenu, MF_STRING, ID_CONN_ABOUT, _T("About"));
    ::AppendMenu(hsysmenu, MF_STRING, ID_REQUEST_REFRESH, _T("Request Refresh"));
    ::AppendMenu(hsysmenu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenu(hsysmenu, MF_STRING, ID_NEWCONN, _T("New Connection"));
    ::AppendMenu(hsysmenu, MF_STRING | (m_serverInitiated ? MF_GRAYED : 0), ID_CONN_SAVE_AS, _T("Save As"));
    ::AppendMenu(hsysmenu, MF_STRING, ID_CLEAR_SAVED_PASSWORD, _T("Clear Saved Password"));
}
::AppendMenu(hsysmenu, MF_SEPARATOR, 0, nullptr);
::AppendMenu(hsysmenu, MF_STRING, IDD_APP_ABOUT, _T("About"));
if (m_opts->m_listening)
{
    ::AppendMenu(hsysmenu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenu(hsysmenu, MF_STRING, ID_CLOSEDAEMON, _T("Close Daemon"));
}
::DrawMenuBar(m_hwndMain);
TheAccelKeys.SetWindowHandle(m_opts->m_NoHotKeys ? 0 : m_hwndMain);

// adzm - 2010-07 - Extended clipboard
UpdateMenuItems();

// adzm - 2010-07 - Fix clipboard hangs - we don't do this immediately anymore
//WatchClipboard();

//Added by: Lars Werner (http://lars.werner.no)
if (TitleBar.GetSafeHwnd() == nullptr)
{
    TitleBar.Create(m_hInstResDLL, m_hwndMain, !m_opts->m_Directx, m_opts);
}
}

// adzm - 2010-07 - Fix clipboard hangs
void ClientConnection::WatchClipboard()
{
    // Set up clipboard watching
    // We want to know when the clipboard changes, so
    // insert ourselves in the viewer chain. But doing
    // this will cause us to be notified immediately of
    // the current state.
    // We don't want to send that.
    //m_initialClipboardSeen = false;
    // Register as a clipboard format listener instead of joining the legacy
    // clipboard viewer chain.  A viewer that exits without calling
    // ChangeClipboardChain (crash, kill) breaks the chain for every window
    // behind it, which is what made clipboard sync stop working when several
    // vncviewer windows were opened and closed.  Format listeners get
    // WM_CLIPBOARDUPDATE directly from the system and cannot break each other.
    m_settingClipboardViewer = true;
    BOOL added = AddClipboardFormatListener(m_hwndcn);
    vnclog.Print(6, _T("AddClipboardFormatListener for 0x%08x returned %d. Last error 0x%08x"), m_hwndcn, added, GetLastError());
    m_settingClipboardViewer = false;
}

// adzm - 2010-07 - Extended clipboard
void ClientConnection::UpdateMenuItems()
{
    // system menu
    HMENU hsysmenu = ::GetSystemMenu(m_hwndMain, FALSE);

    ::CheckMenuItem(hsysmenu, ID_DBUTTON, MF_BYCOMMAND | (m_opts->m_ShowToolbar ? MF_CHECKED : MF_UNCHECKED));

    ::CheckMenuItem(hsysmenu, ID_VIEWONLYTOGGLE, MF_BYCOMMAND | (m_opts->m_ViewOnly ? MF_CHECKED : MF_UNCHECKED));

    ::EnableMenuItem(hsysmenu, ID_CONN_TYPECLIPBOARD, m_opts->m_ViewOnly ? MF_DISABLED : MF_ENABLED);

    if (m_hwndTB)
    {
        ::SendMessage(m_hwndTB, TB_ENABLEBUTTON, static_cast<WPARAM>(ID_BUTTON_TYPECLIP), MAKELONG(!m_opts->m_ViewOnly, 0));
    }

    // display menu
    ::CheckMenuItem(m_hPopupMenuDisplay, ID_AUTOSCALING, MF_BYCOMMAND | (m_opts->m_fAutoScaling ? MF_CHECKED : MF_UNCHECKED));

    const bool allowFilePaste = m_fServerKnowsFileTransfer && !m_opts->m_ViewOnly && !m_opts->m_DisableClipboard && m_pFileTransfer;
    EnableMenuItem(m_hPopupMenuClipboard, ID_CLIPBOARD_ENABLE_FILES, MF_BYCOMMAND | (allowFilePaste ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(m_hPopupMenuClipboard, ID_CLIPBOARD_PASTE_FILES,
                   MF_BYCOMMAND | (allowFilePaste && IsClipboardFormatAvailable(CF_HDROP) ? MF_ENABLED : MF_GRAYED));
    CheckMenuItem(m_hPopupMenuClipboard, ID_CLIPBOARD_ENABLE_FILES,
                  MF_BYCOMMAND | (m_pFileTransfer && m_pFileTransfer->pasteShortcut ? MF_CHECKED : MF_UNCHECKED));
    // clipboard menu
    CheckMenuItem(m_hPopupMenuClipboard, ID_ENABLE_CLIPBOARD,
                  MF_BYCOMMAND | (m_opts->m_DisableClipboard ? MF_UNCHECKED : MF_CHECKED));
    // don't allow text format to be interacted with
    CheckMenuItem(m_hPopupMenuClipboardFormats, ID_CLIPBOARD_TEXT, MF_BYCOMMAND | MF_CHECKED | MF_GRAYED | MF_DISABLED);

    ::CheckMenuItem(m_hPopupMenuClipboardFormats, ID_CLIPBOARD_RTF,
                    MF_BYCOMMAND | ((m_clipboard.settings.m_nLimitRTF > 0) ? MF_CHECKED : MF_UNCHECKED));

    ::CheckMenuItem(m_hPopupMenuClipboardFormats, ID_CLIPBOARD_HTML,
                    MF_BYCOMMAND | ((m_clipboard.settings.m_nLimitHTML > 0) ? MF_CHECKED : MF_UNCHECKED));

    ::CheckMenuItem(m_hPopupMenuClipboardFormats, ID_CLIPBOARD_DIB, MF_BYCOMMAND | MF_UNCHECKED | MF_GRAYED | MF_DISABLED);

    ::EnableMenuItem(m_hPopupMenuClipboard, ID_ENABLE_CLIPBOARD, m_opts->m_ViewOnly ? MF_DISABLED : MF_ENABLED);

    // don't allow text format to be interacted with
    ::EnableMenuItem(m_hPopupMenuClipboardFormats, ID_CLIPBOARD_TEXT, MF_DISABLED);
    ::EnableMenuItem(m_hPopupMenuClipboardFormats, ID_CLIPBOARD_RTF,
                     (m_opts->m_ViewOnly || m_opts->m_DisableClipboard || !m_clipboard.settings.m_bSupportsEx ||
                      !(m_clipboard.settings.m_remoteCaps & clipRTF))
                         ? MF_DISABLED
                         : MF_ENABLED);

    ::EnableMenuItem(m_hPopupMenuClipboardFormats, ID_CLIPBOARD_HTML,
                     (m_opts->m_ViewOnly || m_opts->m_DisableClipboard || !m_clipboard.settings.m_bSupportsEx ||
                      !(m_clipboard.settings.m_remoteCaps & clipHTML))
                         ? MF_DISABLED
                         : MF_ENABLED);

    ::EnableMenuItem(m_hPopupMenuClipboardFormats, ID_CLIPBOARD_DIB, MF_DISABLED);

    ::EnableMenuItem(m_hPopupMenuClipboard, ID_CLIPBOARD_RECV, (!m_clipboard.settings.m_bSupportsEx) ? MF_DISABLED : MF_ENABLED);
}

//
// sf@2002 - DSMPlugin loading and initialization if required
//
void ClientConnection::LoadDSMPlugin(bool fForceReload)
{
    if (m_opts->m_fUseDSMPlugin)
    {
        // sf@2007 - Autoreconnect stuff - Reload/Reset of the plugin
        if (m_pDSMPlugin->IsLoaded() && fForceReload)
        {
            m_pDSMPlugin->UnloadPlugin();
            //unloaded, interface doesn't exist anymore
            m_pPluginInterface = nullptr;
            m_pIntegratedPluginInterface = nullptr;
            m_pDSMPlugin->SetEnabled(false);
        }

        if (!m_pDSMPlugin->IsLoaded())
        {
            {
                std::array<char, MAX_PATH> _plug;
                ::WideCharToMultiByte(CP_ACP, 0, m_opts->m_szDSMPluginFilename.data(), -1, _plug.data(), _plug.size(), nullptr,
                                      nullptr);
                m_pDSMPlugin->LoadPlugin(_plug.data(), m_opts->m_listening);
            }
            if (m_pDSMPlugin->IsLoaded())
            {
                if (m_pDSMPlugin->InitPlugin())
                {
                    //detect old_plugin
                    if (!m_pDSMPlugin->SupportsMultithreaded())
                    { //PGM
                        m_opts->m_oldplugin = true;
                    } //PGM
                    else
                    { //PGM
                        m_opts->m_oldplugin = false;
                    } //PGM

                    m_pDSMPlugin->SetEnabled(true);
                    m_pDSMPlugin->DescribePlugin();
                }
                else
                {
                    m_pDSMPlugin->SetEnabled(false);
                    yesUVNCMessageBox(m_hInstResDLL, m_hwndMain, sz_F1.data(), sz_F6.data(), MB_ICONEXCLAMATION);
                    return;
                }
            }
            else
            {
                m_pDSMPlugin->SetEnabled(false);
                yesUVNCMessageBox(m_hInstResDLL, m_hwndMain, sz_F5.data(), sz_F6.data(), MB_ICONEXCLAMATION);
                return;
            }
        }
    }
    return;
}

//
// Get & Set the VNC password for the DSMPlugin if necessary
//
void ClientConnection::SetDSMPluginStuff()
{
    //adzm - 2009-06-21
    if (m_pPluginInterface)
    {
        delete m_pPluginInterface;
        m_pPluginInterface = nullptr;
        //adzm 2010-05-10
        m_pIntegratedPluginInterface = nullptr;
    }

    if (m_pDSMPlugin->IsEnabled())
    {
        vnclog.Print(0, _T("DSMPlugin enabled\n"));
        std::array<char, 256 + 16> szParams;
        //strcpy_s(szParams,m_pDSMPlugin->GetPluginParams());
        // Does the plugin need the VNC password to do its job?
        if (!::_stricmp(m_pDSMPlugin->GetPluginParams(), "VNCPasswordNeeded"))
        {
            // Yes. The user must enter the VNC password
            // He won't be prompted again for password if ms_logon is not used.
            if (std::strlen(m_clearPasswd.data()) == 0) // Possibly set using -password command line
            {
                AuthDialog ad;
                ad.SetStatusWindow(m_hwndStatus, m_opts->m_ClassName.data());
                if (ad.DoDialog(dtPass, m_host.data(), m_port))
                {
                    ::strncpy_s(m_clearPasswd.data(), m_clearPasswd.size(), ad.m_passwd.data(), 254);
                }
            }
            ::strcpy_s(szParams.data(), sizeof(szParams), m_clearPasswd.data());
        }
        else
        {
            ::strcpy_s(szParams.data(), szParams.size(), "NoPassword");
        }

        // The second parameter tells the plugin the kind of program is using it
        // (in UltraVNC Viewer : "viewer")
        ::strcat_s(szParams.data(), szParams.size(), ",");
        ::strcat_s(szParams.data(), szParams.size(), "viewer");

        // Initialize the DSM Plugin with params
        if (!m_pDSMPlugin->SetPluginParams(nullptr, szParams.data()))
        {
            m_pDSMPlugin->SetEnabled(false);
            m_fUsePlugin = false;
            vnclog.Print(0, _T("DSMPlugin cannot be configured\n"));
            throw WarningException(sz_L41.data(), IDS_L41);
        }
        // If all went well
        m_fUsePlugin = true;

        //adzm - 2009-06-21
        if (m_pDSMPlugin->SupportsMultithreaded())
        {
            //adzm 2010-05-10
            if (m_pDSMPlugin->SupportsIntegrated())
            {
                m_pIntegratedPluginInterface = m_pDSMPlugin->CreateIntegratedPluginInterface();
                m_pPluginInterface = m_pIntegratedPluginInterface;
            }
            else
            {
                m_pIntegratedPluginInterface = nullptr;
                m_pPluginInterface = m_pDSMPlugin->CreatePluginInterface();
            }
        }
        else
        {
            m_pIntegratedPluginInterface = nullptr;
            m_pPluginInterface = nullptr;
        }
    }
    else
    {
        vnclog.Print(0, _T("DSMPlugin not enabled\n"));
    }
}

//
//
//
void ClientConnection::HandleQuickOption()
{
    switch (m_opts->m_quickoption)
    {
    case 1:
        m_opts->m_PreferredEncodings.clear();
        //if (new_ultra_server) m_opts->m_PreferredEncodings.push_back(rfbEncodingUltra2);
        //else
        m_opts->m_PreferredEncodings.push_back(rfbEncodingHextile);
        m_opts->m_Use8Bit = rfbPFFullColors; //false;
        m_opts->m_fEnableCache = false;
        m_opts->autoDetect = true;
        break;

        void ClientConnection::GetConnectDetails()
        {
            if (m_opts->m_configSpecified)
            {
                LoadConnection(m_opts->m_configFilename, false);
            }
            else
            {
                if (!command_line)
                    LoadConnection(m_opts->getDefaultOptionsFileName(), true, true);

                // Loop to handle language changes (return code -2)
                int dialogResult;
                do
                {
                    SessionDialog sessdlg(m_opts, this, m_pDSMPlugin); //sf@2002
                    dialogResult = sessdlg.DoDialog();

                    if (dialogResult == -2)
                    {
                        // Language changed, reload dialog
                        continue;
                    }

                    if (!dialogResult)
                        QuietException_helper(sz_L42);

                    _tcsncpy_s(m_host, sessdlg.m_host_dialog, MAX_HOST_NAME_LEN);
                    m_port = sessdlg.m_port;
                    _tcsncpy_s(m_proxyhost, sessdlg.m_proxyhost, MAX_HOST_NAME_LEN);
                    m_proxyport = sessdlg.m_proxyport;
                    m_connectionType = sessdlg.m_connectionType;
                    if (m_opts->autoDetect)
                        m_opts->m_Use8Bit = rfbPFFullColors;

                    break; // Exit loop if connection established
                } while (dialogResult == -2);
            }
            // This is a bit of a hack:
            // The config file may set various things in the app-level defaults which
            // we don't want to be used except for the first connection. So we clear them
            // in the app defaults here.
            if (!command_line)
            {
                m_pApp->m_options.m_host_options[0] = '\0';
                m_pApp->m_options.m_port = -1;
                m_pApp->m_options.m_proxyhost[0] = '\0';
                m_pApp->m_options.m_proxyport = -1;
                m_pApp->m_options.m_connectionSpecified = false;
                m_pApp->m_options.m_configSpecified = false;
            }
        }
        DWORD WINAPI ClientConnection::SocketTimeout(LPVOID lpParam)
        {
            ClientConnection* cc = static_cast<ClientConnection*>(lpParam);
            while (cc->havetobekilled && !cc->forcedexit)
            {
                Sleep(100);
            }

            if (cc->havetobekilled)
            {
                closesocket(cc->m_sock);
                cc->m_sock = INVALID_SOCKET;
            }
            return 0;
        }

        void ClientConnection::StopSocketTimeout()
        {
            havetobekilled = false;
            if (ThreadSocketTimeout)
            {
                WaitForSingleObject(ThreadSocketTimeout, INFINITE);
                CloseHandle(ThreadSocketTimeout);
                ThreadSocketTimeout = nullptr;
            }
        }

        void ClientConnection::Connect()
        {
            if (m_opts->m_ipv6)
            {
                bool IsIpv4 = false;
                bool IsIpv6 = false;
                struct sockaddr_in6 Ipv6Addr;
                struct sockaddr_in Ipv4Addr;
                memset(&Ipv6Addr, 0, sizeof(Ipv6Addr));
                memset(&Ipv4Addr, 0, sizeof(Ipv4Addr));

                LPSOCKADDR sockaddr_ip;
                char ipstringbuffer[46];
                DWORD ipbufferlength = 46;

                // Unicode variables for GetAddrInfoW
                ADDRINFOW hintW, *infoW = nullptr;
                memset(&hintW, 0, sizeof(hintW));

                //test if m_host is a IPv4 or IPv6 ip address - using Unicode APIs
                hintW.ai_family = AF_UNSPEC;
                hintW.ai_flags = AI_NUMERICHOST;

                if (GetAddrInfoW(m_host, nullptr, &hintW, &infoW) == 0)
                {
                    if (infoW->ai_family == AF_INET6)
                    {
                        IsIpv6 = true;
                        InetPtonW(AF_INET6, m_host, &(Ipv6Addr.sin6_addr));
                        Ipv6Addr.sin6_family = AF_INET6;
                        Ipv6Addr.sin6_port = htons(m_port);
                    }
                    if (infoW->ai_family == AF_INET)
                    {
                        IsIpv4 = true;
                        InetPtonW(AF_INET, m_host, &(Ipv4Addr.sin_addr));
                        Ipv4Addr.sin_family = AF_INET;
                        Ipv4Addr.sin_port = htons(m_port);
                    }
                    FreeAddrInfoW(infoW);
                }
                // Use dns to find the corresponding ip address
                // It can be IPv4 IPv6 or both
                if (!IsIpv4 && !IsIpv6)
                {
                    ADDRINFOW* serverinfoW = nullptr;
                    memset(&hintW, 0, sizeof(hintW));
                    hintW.ai_family = AF_UNSPEC;
                    hintW.ai_socktype = SOCK_STREAM;
                    hintW.ai_protocol = IPPROTO_TCP;
                    struct sockaddr_in6* pIpv6Addr;
                    struct sockaddr_in* pIpv4Addr;
                    if (GetAddrInfoW(m_host, nullptr, &hintW, &serverinfoW) == 0)
                    {
                        ADDRINFOW* p;
                        for (p = serverinfoW; p != nullptr; p = p->ai_next)
                        {
                            switch (p->ai_family)
                            {
                            case AF_INET:
                                IsIpv4 = true;
                                pIpv4Addr = (struct sockaddr_in*)p->ai_addr;
                                memcpy(&Ipv4Addr, pIpv4Addr, sizeof(Ipv4Addr));
                                Ipv4Addr.sin_family = AF_INET;
                                Ipv4Addr.sin_port = htons(m_port);
                                break;
                            case AF_INET6:
                                IsIpv6 = true;
                                pIpv6Addr = (struct sockaddr_in6*)p->ai_addr;
                                memcpy(&Ipv6Addr, pIpv6Addr, sizeof(Ipv6Addr));
                                Ipv6Addr.sin6_family = AF_INET6;
                                Ipv6Addr.sin6_port = htons(m_port);

                                sockaddr_ip = (LPSOCKADDR)p->ai_addr;
                                ipbufferlength = 46;
                                memset(ipstringbuffer, 0, 46);
                                WSAAddressToStringA(sockaddr_ip, (DWORD)p->ai_addrlen, nullptr, ipstringbuffer, &ipbufferlength);

                                break;
                            default:
                                break;
                            }
                        }
                        FreeAddrInfoW(serverinfoW);
                    }
                }

                if (!m_opts->m_NoStatus && !m_hwndStatus)
                    GTGBS_ShowConnectWindow();
                int escapecounter = 0;
                while (!m_hwndStatus)
                {
                    Sleep(100);
                    escapecounter++;
                    if (escapecounter > 50)
                        break;
                }
                if (m_hwndStatus)
                {
                    SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L43);
                    Sleep(100);
                }
                if (m_hwndStatus)
                {
                    SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L45);
                    Sleep(100);
                }
                if (m_hwndStatus)
                    UpdateWindow(m_hwndStatus);

                if (!IsIpv4 && !IsIpv6)
                {
                    SetEvent(KillEvent);
                    if (m_hwndStatus)
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L46);
                    throw WarningException(sz_L46, IDS_L46);
                }
                if (IsIpv6 && IsIpv4)
                {
                    wchar_t szText[256];
                    _snwprintf_s(szText, 256, _TRUNCATE, L"IPv4: %hs\nIPv6: %hs \n", inet_ntoa(Ipv4Addr.sin_addr), ipstringbuffer);
                    if (m_hwndStatus)
                    {
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText);
                        Sleep(100);
                    }
                }
                else if (IsIpv6)
                {
                    wchar_t szText[256];
                    _snwprintf_s(szText, 256, _TRUNCATE, L"IPv6: %hs \n", ipstringbuffer);
                    if (m_hwndStatus)
                    {
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText);
                        Sleep(100);
                    }
                }
                else if (IsIpv4)
                {
                    wchar_t szText[256];
                    _snwprintf_s(szText, 256, _TRUNCATE, L"IPv4: %hs \n", inet_ntoa(Ipv4Addr.sin_addr));
                    if (m_hwndStatus)
                    {
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText);
                        Sleep(100);
                    }
                }

                if (IsIpv6)
                {
                    if (m_sock != nullptr && m_sock != INVALID_SOCKET)
                        closesocket(m_sock);
                    m_sock = socket(PF_INET6, SOCK_STREAM, 0);
                    if (m_sock == INVALID_SOCKET && !IsIpv4)
                    {
                        if (m_hwndStatus)
                            SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L44);
                        throw WarningException(sz_L44);
                    }
                    if (m_sock != INVALID_SOCKET)
                    {
                        int res;
                        wchar_t szText[256];
                        _snwprintf_s(szText, 256, _TRUNCATE, L"IPv6: %s \n", sz_L47);
                        if (m_hwndStatus)
                            SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText);
                        if (m_hwndStatus)
                            ShowWindow(m_hwndStatus, SW_SHOW);
                        if (m_hwndStatus)
                            UpdateWindow(m_hwndStatus);
                        if (m_hwndStatus)
                            SetDlgItemInt(m_hwndStatus, IDC_PORT, m_port, FALSE);

                        DWORD threadID;
                        if (ThreadSocketTimeout)
                        {
                            havetobekilled = false; //force SocketTimeout thread to quit
                            WaitForSingleObject(ThreadSocketTimeout, INFINITE);
                            CloseHandle(ThreadSocketTimeout);
                            ThreadSocketTimeout = nullptr;
                        }
                        havetobekilled = true;
                        ThreadSocketTimeout = CreateThread(nullptr, 0, SocketTimeout, this, 0, &threadID);
                        res = connect(m_sock, (LPSOCKADDR)&Ipv6Addr, sizeof(Ipv6Addr));
                        if (res == SOCKET_ERROR && !IsIpv4)
                        {
                            int a = WSAGetLastError();
                            vnclog.Print(0, _T("socket error %i\n"), a);
                            if (a == 6)
                                Sleep(5000);
                            if (m_hwndStatus)
                                SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L48);
                            SetEvent(KillEvent);
                            if (!Pressed_Cancel)
                                throw WarningException(sz_L48, IDS_L48);
                            else
                                QuietException_helper(sz_L48);
                        }
                        if (res != SOCKET_ERROR)
                        {
                            vnclog.Print(0, _T("Connected to %s port %d\n"), m_host, m_port);
                            if (m_hwndStatus)
                                SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L49);
                            if (m_hwndStatus)
                                SetDlgItemTextW(m_hwndStatus, IDC_VNCSERVER, m_host);
                            if (m_hwndStatus)
                                ShowWindow(m_hwndStatus, SW_SHOW);
                            if (m_hwndStatus)
                                UpdateWindow(m_hwndStatus);
                            return;
                        }
                        _snwprintf_s(szText, 256, _TRUNCATE, L"IPv6: %s \n", sz_L48);
                        if (m_hwndStatus)
                        {
                            SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText);
                            Sleep(100);
                        }
                    }
                }
                if (IsIpv4)
                {
                    int res;
                    if (m_sock != nullptr && m_sock != INVALID_SOCKET)
                        closesocket(m_sock);
                    m_sock = socket(PF_INET, SOCK_STREAM, 0);
                    if (m_sock == INVALID_SOCKET)
                    {
                        if (m_hwndStatus)
                            SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L44);
                        throw WarningException(sz_L44);
                    }
                    wchar_t szText[256];
                    _snwprintf_s(szText, 256, _TRUNCATE, L"IPv4: %s \n", sz_L47);
                    if (m_hwndStatus)
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText);
                    if (m_hwndStatus)
                        ShowWindow(m_hwndStatus, SW_SHOW);
                    if (m_hwndStatus)
                        UpdateWindow(m_hwndStatus);
                    DWORD threadID;
                    if (ThreadSocketTimeout)
                    {
                        havetobekilled = false; //force SocketTimeout thread to quit
                        WaitForSingleObject(ThreadSocketTimeout, INFINITE);
                        CloseHandle(ThreadSocketTimeout);
                        ThreadSocketTimeout = nullptr;
                    }
                    havetobekilled = true;
                    ThreadSocketTimeout = CreateThread(nullptr, 0, SocketTimeout, this, 0, &threadID);
                    res = connect(m_sock, (LPSOCKADDR)&Ipv4Addr, sizeof(Ipv4Addr));

                    if (res == SOCKET_ERROR)
                    {
                        int a = WSAGetLastError();
                        vnclog.Print(0, _T("socket error %i\n"), a);
                        if (a == 6)
                            Sleep(5000);
                        if (m_hwndStatus)
                            SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L48);
                        SetEvent(KillEvent);
                        if (!Pressed_Cancel)
                            throw WarningException(sz_L48, IDS_L48);
                        else
                            QuietException_helper(sz_L48);
                    }
                    vnclog.Print(0, _T("Connected to %s port %d\n"), m_host, m_port);
                    if (m_hwndStatus)
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L49);
                    if (m_hwndStatus)
                        SetDlgItemTextW(m_hwndStatus, IDC_VNCSERVER, m_host);
                    if (m_hwndStatus)
                        ShowWindow(m_hwndStatus, SW_SHOW);
                    if (m_hwndStatus)
                        UpdateWindow(m_hwndStatus);
                }
            }
            else
            {
                struct sockaddr_in thataddr;
                int res;
                if (!m_opts->m_NoStatus && !m_hwndStatus)
                    GTGBS_ShowConnectWindow();

                m_sock = socket(PF_INET, SOCK_STREAM, 0);
                if (m_hwndStatus)
                    SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L43);
                if (m_sock == INVALID_SOCKET)
                {
                    if (m_hwndStatus)
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L44);
                    throw WarningException(sz_L44);
                }


                if (m_hwndStatus)
                    SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L45);
                if (m_hwndStatus)
                    UpdateWindow(m_hwndStatus);

                // The host may be specified as a dotted address "a.b.c.d"
                // Try that first
                char _mhost2[250];
                WideCharToMultiByte(CP_UTF8, 0, m_host, -1, _mhost2, 250, nullptr, nullptr);
                thataddr.sin_addr.s_addr = inet_addr(_mhost2);

                // If it wasn't one of those, do gethostbyname
                if (thataddr.sin_addr.s_addr == INADDR_NONE)
                {
                    LPHOSTENT lphost;
                    lphost = gethostbyname(_mhost2);

                    if (lphost == nullptr)
                    {
                        //if(myDialog!=0)DestroyWindow(myDialog);
                        SetEvent(KillEvent);
                        if (m_hwndStatus)
                            SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L46);
                        throw WarningException(sz_L46);
                    };
                    thataddr.sin_addr.s_addr = ((LPIN_ADDR)lphost->h_addr)->s_addr;
                };

                if (m_hwndStatus)
                    SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L47);
                if (m_hwndStatus)
                    ShowWindow(m_hwndStatus, SW_SHOW);
                if (m_hwndStatus)
                    UpdateWindow(m_hwndStatus);
                if (m_hwndStatus)
                    SetDlgItemInt(m_hwndStatus, IDC_PORT, m_port, FALSE);
                thataddr.sin_family = AF_INET;
                thataddr.sin_port = htons(m_port);

                DWORD threadID;
                if (ThreadSocketTimeout)
                {
                    havetobekilled = false; //force SocketTimeout thread to quit
                    WaitForSingleObject(ThreadSocketTimeout, INFINITE);
                    CloseHandle(ThreadSocketTimeout);
                    ThreadSocketTimeout = nullptr;
                }
                havetobekilled = true;
                ThreadSocketTimeout = CreateThread(nullptr, 0, SocketTimeout, this, 0, &threadID);

                res = connect(m_sock, (LPSOCKADDR)&thataddr, sizeof(thataddr));
                if (res == SOCKET_ERROR)
                {
                    if (m_hwndStatus)
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L48);
                    throw WarningException(sz_L48, IDS_L48);
                }
                vnclog.Print(0, _T("Connected to %s port %d\n"), m_host, m_port);
                if (m_hwndStatus)
                    SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L49);
                if (m_hwndStatus)
                    SetDlgItemTextW(m_hwndStatus, IDC_VNCSERVER, m_host);
                if (m_hwndStatus)
                    ShowWindow(m_hwndStatus, SW_SHOW);
                if (m_hwndStatus)
                    UpdateWindow(m_hwndStatus);
            }
        }

        void ClientConnection::ConnectProxy()
        {
            if (m_opts->m_ipv6)
            {
                bool IsIpv4 = false;
                bool IsIpv6 = false;
                struct sockaddr_in6 Ipv6Addr;
                struct sockaddr_in Ipv4Addr;
                memset(&Ipv6Addr, 0, sizeof(Ipv6Addr));
                memset(&Ipv4Addr, 0, sizeof(Ipv4Addr));
                struct addrinfo hint, *info = 0;
                memset(&hint, 0, sizeof(hint));

                LPSOCKADDR sockaddr_ip;
                char ipstringbuffer[46];
                DWORD ipbufferlength = 46;


                // Unicode variables for GetAddrInfoW
                ADDRINFOW hintW, *infoW = nullptr;
                memset(&hintW, 0, sizeof(hintW));

                //test if m_proxyhost is a IPv4 or IPv6 ip address - using Unicode APIs
                hintW.ai_family = AF_UNSPEC;
                hintW.ai_flags = AI_NUMERICHOST;
                if (GetAddrInfoW(m_proxyhost, nullptr, &hintW, &infoW) == 0)
                {
                    if (infoW->ai_family == AF_INET6)
                    {
                        IsIpv6 = true;
                        InetPtonW(AF_INET6, m_proxyhost, &(Ipv6Addr.sin6_addr));
                        Ipv6Addr.sin6_family = AF_INET6;
                        Ipv6Addr.sin6_port = htons(m_proxyport);
                    }
                    if (infoW->ai_family == AF_INET)
                    {
                        IsIpv4 = true;
                        InetPtonW(AF_INET, m_proxyhost, &(Ipv4Addr.sin_addr));
                        Ipv4Addr.sin_family = AF_INET;
                        Ipv4Addr.sin_port = htons(m_proxyport);
                    }
                    FreeAddrInfoW(infoW);
                }
                // Use dns to find the corresponding ip address
                // It can be IPv4 IPv6 or both
                if (!IsIpv4 && !IsIpv6)
                {
                    ADDRINFOW* serverinfoW = nullptr;
                    memset(&hintW, 0, sizeof(hintW));
                    hintW.ai_family = AF_UNSPEC;
                    hintW.ai_socktype = SOCK_STREAM;
                    hintW.ai_protocol = IPPROTO_TCP;
                    struct sockaddr_in6* pIpv6Addr;
                    struct sockaddr_in* pIpv4Addr;
                    if (GetAddrInfoW(m_proxyhost, nullptr, &hintW, &serverinfoW) == 0)
                    {
                        ADDRINFOW* p;
                        for (p = serverinfoW; p != nullptr; p = p->ai_next)
                        {
                            switch (p->ai_family)
                            {
                            case AF_INET:
                                IsIpv4 = true;
                                pIpv4Addr = (struct sockaddr_in*)p->ai_addr;
                                memcpy(&Ipv4Addr, pIpv4Addr, sizeof(Ipv4Addr));
                                Ipv4Addr.sin_family = AF_INET;
                                Ipv4Addr.sin_port = htons(m_proxyport);
                                break;
                            case AF_INET6:
                                IsIpv6 = true;
                                pIpv6Addr = (struct sockaddr_in6*)p->ai_addr;
                                memcpy(&Ipv6Addr, pIpv6Addr, sizeof(Ipv6Addr));
                                Ipv6Addr.sin6_family = AF_INET6;
                                Ipv6Addr.sin6_port = htons(m_proxyport);

                                sockaddr_ip = (LPSOCKADDR)p->ai_addr;
                                ipbufferlength = 46;
                                memset(ipstringbuffer, 0, 46);
                                WSAAddressToStringA(sockaddr_ip, (DWORD)p->ai_addrlen, nullptr, ipstringbuffer, &ipbufferlength);

                                break;
                            default:
                                break;
                            }
                        }
                        FreeAddrInfoW(serverinfoW);
                    }
                }

                if (!m_opts->m_NoStatus && !m_hwndStatus)
                    GTGBS_ShowConnectWindow();
                int escapecounter = 0;
                while (!m_hwndStatus)
                {
                    Sleep(100);
                    escapecounter++;
                    if (escapecounter > 50)
                        break;
                }
                if (m_hwndStatus)
                {
                    SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L43);
                    Sleep(100);
                }
                if (m_hwndStatus)
                {
                    SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L45);
                    Sleep(100);
                }
                if (m_hwndStatus)
                    UpdateWindow(m_hwndStatus);

                if (!IsIpv4 && !IsIpv6)
                {
                    SetEvent(KillEvent);
                    if (m_hwndStatus)
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L46);
                    throw WarningException(sz_L46);
                }
                if (IsIpv6 && IsIpv4)
                {
                    wchar_t szText[256];
                    _snwprintf_s(szText, 256, _TRUNCATE, L"IPv4: %hs\nIPv6: %hs \n", inet_ntoa(Ipv4Addr.sin_addr), ipstringbuffer);
                    if (m_hwndStatus)
                    {
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText);
                        Sleep(100);
                    }
                }
                else if (IsIpv6)
                {
                    wchar_t szText[256];
                    _snwprintf_s(szText, 256, _TRUNCATE, L"IPv6: %hs \n", ipstringbuffer);
                    if (m_hwndStatus)
                    {
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText);
                        Sleep(100);
                    }
                }
                else if (IsIpv4)
                {
                    wchar_t szText[256];
                    _snwprintf_s(szText, 256, _TRUNCATE, L"IPv4: %hs \n", inet_ntoa(Ipv4Addr.sin_addr));
                    if (m_hwndStatus)
                    {
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText);
                        Sleep(100);
                    }
                }

                if (IsIpv6)
                {
                    if (m_sock != nullptr && m_sock != INVALID_SOCKET)
                        closesocket(m_sock);
                    m_sock = socket(PF_INET6, SOCK_STREAM, 0);
                    if (m_sock == INVALID_SOCKET && !IsIpv4)
                    {
                        if (m_hwndStatus)
                            SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L44);
                        throw WarningException(sz_L44);
                    }
                    if (m_sock != INVALID_SOCKET)
                    {
                        int res;
                        wchar_t szText[256];
                        _snwprintf_s(szText, 256, _TRUNCATE, L"IPv6: %s \n", sz_L47);
                        if (m_hwndStatus)
                            SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText);
                        if (m_hwndStatus)
                            ShowWindow(m_hwndStatus, SW_SHOW);
                        if (m_hwndStatus)
                            UpdateWindow(m_hwndStatus);
                        if (m_hwndStatus)
                            SetDlgItemInt(m_hwndStatus, IDC_PORT, m_proxyport, FALSE);

                        DWORD threadID;
                        if (ThreadSocketTimeout)
                        {
                            havetobekilled = false; //force SocketTimeout thread to quit
                            WaitForSingleObject(ThreadSocketTimeout, INFINITE);
                            CloseHandle(ThreadSocketTimeout);
                            ThreadSocketTimeout = nullptr;
                        }
                        havetobekilled = true;
                        ThreadSocketTimeout = CreateThread(nullptr, 0, SocketTimeout, this, 0, &threadID);
                        res = connect(m_sock, (LPSOCKADDR)&Ipv6Addr, sizeof(Ipv6Addr));
                        if (res == SOCKET_ERROR && !IsIpv4)
                        {
                            if (m_hwndStatus)
                                SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L48);
                            throw WarningException(sz_L48, IDS_L48);
                        }
                        if (res != SOCKET_ERROR)
                        {
                            vnclog.Print(0, _T("Connected to %s port %d\n"), m_proxyhost, m_proxyport);
                            if (m_hwndStatus)
                                SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L49);
                            if (m_hwndStatus)
                                SetDlgItemTextW(m_hwndStatus, IDC_VNCSERVER, m_proxyhost);
                            if (m_hwndStatus)
                                ShowWindow(m_hwndStatus, SW_SHOW);
                            if (m_hwndStatus)
                                UpdateWindow(m_hwndStatus);
                            return;
                        }
                        _snwprintf_s(szText, 256, _TRUNCATE, L"IPv6: %s \n", sz_L48);
                        if (m_hwndStatus)
                        {
                            SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText);
                            Sleep(100);
                        }
                    }
                }
                if (IsIpv4)
                {
                    int res;
                    if (m_sock != nullptr && m_sock != INVALID_SOCKET)
                        closesocket(m_sock);
                    m_sock = socket(PF_INET, SOCK_STREAM, 0);
                    if (m_sock == INVALID_SOCKET)
                    {
                        if (m_hwndStatus)
                            SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L44);
                        throw WarningException(sz_L44);
                    }
                    wchar_t szText[256];
                    _snwprintf_s(szText, 256, _TRUNCATE, L"IPv4: %s \n", sz_L47);
                    if (m_hwndStatus)
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText);
                    if (m_hwndStatus)
                        ShowWindow(m_hwndStatus, SW_SHOW);
                    if (m_hwndStatus)
                        UpdateWindow(m_hwndStatus);
                    if (m_hwndStatus)
                        SetDlgItemInt(m_hwndStatus, IDC_PORT, m_proxyport, FALSE);

                    DWORD threadID;
                    if (ThreadSocketTimeout)
                    {
                        havetobekilled = false; //force SocketTimeout thread to quit
                        WaitForSingleObject(ThreadSocketTimeout, INFINITE);
                        CloseHandle(ThreadSocketTimeout);
                        ThreadSocketTimeout = nullptr;
                    }
                    havetobekilled = true;
                    ThreadSocketTimeout = CreateThread(nullptr, 0, SocketTimeout, this, 0, &threadID);
                    res = connect(m_sock, (LPSOCKADDR)&Ipv4Addr, sizeof(Ipv4Addr));

                    if (res == SOCKET_ERROR)
                    {
                        if (m_hwndStatus)
                            SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L48);
                        throw WarningException(sz_L48, IDS_L48);
                    }

                    vnclog.Print(0, _T("Connected to %s port %d\n"), m_proxyhost, m_proxyport);
                    if (m_hwndStatus)
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L49);
                    if (m_hwndStatus)
                        SetDlgItemTextW(m_hwndStatus, IDC_VNCSERVER, m_proxyhost);
                    if (m_hwndStatus)
                        ShowWindow(m_hwndStatus, SW_SHOW);
                    if (m_hwndStatus)
                        UpdateWindow(m_hwndStatus);
                }
            }
            else
            {
                struct sockaddr_in thataddr;
                int res;
                if (!m_opts->m_NoStatus && !m_hwndStatus)
                    GTGBS_ShowConnectWindow();

                m_sock = socket(PF_INET, SOCK_STREAM, 0);
                if (m_hwndStatus)
                    SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L43);
                if (m_sock == INVALID_SOCKET)
                {
                    if (m_hwndStatus)
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L44);
                    throw WarningException(sz_L44);
                }


                if (m_hwndStatus)
                    SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L45);
                if (m_hwndStatus)
                    UpdateWindow(m_hwndStatus);

                // The host may be specified as a dotted address "a.b.c.d"
                // Try that first
                char _mproxyA[250];
                WideCharToMultiByte(CP_UTF8, 0, m_proxyhost, -1, _mproxyA, 250, nullptr, nullptr);
                thataddr.sin_addr.s_addr = inet_addr(_mproxyA);

                // If it wasn't one of those, do gethostbyname
                if (thataddr.sin_addr.s_addr == INADDR_NONE)
                {
                    LPHOSTENT lphost;
                    lphost = gethostbyname(_mproxyA);

                    if (lphost == nullptr)
                    {
                        //if(myDialog!=0)DestroyWindow(myDialog);
                        SetEvent(KillEvent);
                        if (m_hwndStatus)
                            SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L46);
                        throw WarningException(sz_L46);
                    };
                    thataddr.sin_addr.s_addr = ((LPIN_ADDR)lphost->h_addr)->s_addr;
                };

                if (m_hwndStatus)
                    SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L47);
                if (m_hwndStatus)
                    ShowWindow(m_hwndStatus, SW_SHOW);
                if (m_hwndStatus)
                    UpdateWindow(m_hwndStatus);
                if (m_hwndStatus)
                    SetDlgItemInt(m_hwndStatus, IDC_PORT, m_proxyport, FALSE);
                thataddr.sin_family = AF_INET;
                thataddr.sin_port = htons(m_proxyport);

                DWORD threadID;
                if (ThreadSocketTimeout)
                {
                    havetobekilled = false; //force SocketTimeout thread to quit
                    WaitForSingleObject(ThreadSocketTimeout, INFINITE);
                    CloseHandle(ThreadSocketTimeout);
                    ThreadSocketTimeout = nullptr;
                }
                havetobekilled = true;
                ThreadSocketTimeout = CreateThread(nullptr, 0, SocketTimeout, this, 0, &threadID);

                res = connect(m_sock, (LPSOCKADDR)&thataddr, sizeof(thataddr));
                if (res == SOCKET_ERROR)
                {
                    if (m_hwndStatus)
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L48);
                    throw WarningException(sz_L48, IDS_L48);
                }
                vnclog.Print(0, _T("Connected to %s port %d\n"), m_proxyhost, m_proxyport);
                if (m_hwndStatus)
                    SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L49);
                if (m_hwndStatus)
                    SetDlgItemTextW(m_hwndStatus, IDC_VNCSERVER, m_proxyhost);
                if (m_hwndStatus)
                    ShowWindow(m_hwndStatus, SW_SHOW);
                if (m_hwndStatus)
                    UpdateWindow(m_hwndStatus);
            }
        }

    default: // 0 can be set by noauto command line option. Do not chnage any setting in this case
        /* sf@2005
        m_opts->m_PreferredEncoding = rfbEncodingZRLE;
        m_opts->m_Use8Bit = rfbPF256Colors; //false;
        m_opts->m_fEnableCache = true;
        m_opts->autoDetect = false;
        */
        break;
    }
}

void ClientConnection::GetConnectDetails()
{
    rfbProtocolVersionMsg pv;

    /* if the connection is immediately closed, don't report anything, so
        that pmw's monitor can make test connections */

    bool fNotEncrypted = false;
    if (m_hwndStatus)
        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L89);
    if (m_hwndStatus)
        UpdateWindow(m_hwndStatus);
    try
    {
        //ReadExact(pv, sz_rfbProtocolVersionMsg);
        //adzm 2009-06-21
        ReadExactProtocolVersion(pv, sz_rfbProtocolVersionMsg, fNotEncrypted);
    }
    //adzm 2009-07-05
    catch (rdr::EndOfStream& c)
    {
        SetEvent(KillEvent);
        vnclog.Print(0, _T("Error reading protocol version: %s\n"), c.str());
        if (!Pressed_Cancel)
        {
            if (m_fUsePlugin && m_pIntegratedPluginInterface == nullptr)
                throw WarningException(
                    L"Connection failed - Error reading Protocol Version\r\n\r\n"
                    L"Possible causes:\r\n"
                    L"- You've forgotten to select a DSMPlugin and the Server uses a DSMPlugin\r\n"
                    L"- The selected DSMPlugin is not compatible with the one running on the Server\r\n"
                    L"- The selected DSMPlugin is not correctly configured (also possibly on the Server)\r\n"
                    L"- The password you've possibly entered is incorrect\r\n"
                    L"- Another viewer using a DSMPlugin is already connected to the Server (more than one is forbidden)\r\n",
                    1003);
            else if (!m_opts->m_fAutoAcceptNoDSM && !m_opts->m_HideEndOfStreamError)
                throw WarningException(L"Connection failed - End of Stream\r\n\r\n"
                                       L"Possible causes:\r\r"
                                       L"- Another user is already listening on this ID\r\n"
                                       L"- Bad connection\r\n",
                                       1004);
        }
        wchar_t c_str_wide[256];
        MultiByteToWideChar(CP_UTF8, 0, c.str(), -1, c_str_wide, 256);
        QuietException_helper(c_str_wide);
    }
    catch (Exception& c)
    {
        SetEvent(KillEvent);
        vnclog.Print(0, _T("Error reading protocol version: %s\n"), c.GetInfo());
        if (!Pressed_Cancel)
        {
            if (m_fUsePlugin && m_pIntegratedPluginInterface == nullptr)
                throw WarningException(
                    L"Connection failed - Error reading Protocol Version\r\n\n\r"
                    L"Possible causes:\r\r"
                    L"- You've forgotten to select a DSMPlugin and the Server uses a DSMPlugin\r\n"
                    L"- The selected DSMPlugin is not compatible with the one running on the Server\r\n"
                    L"- The selected DSMPlugin is not correctly configured (also possibly on the Server)\r\n"
                    L"- The password you've possibly entered is incorrect\r\n"
                    L"- Another viewer using a DSMPlugin is already connected to the Server (more than one is forbidden)\r\n"

                );
            else
                throw WarningException(L"Connection failed - Error reading Protocol Version\r\n\r\n"
                                       L"Possible causes:\r\r"
                                       L"- You've forgotten to select a DSMPlugin and the Server uses a DSMPlugin\r\n"
                                       L"- Viewer and Server are not compatible (they use different RFB protocols)\r\n"
                                       L"- Bad connection\r\n",
                                       1004);
        }

        QuietException_helper(c.GetInfo());
    }

    pv[sz_rfbProtocolVersionMsg] = 0;

    //adzm 2009-06-21 - warn if we are trying to connect to an unencrypted server. but still allow it if desired.
    //adzm 2010-05-10
    //1096 !m_pIntegratedPluginInterface is NEEDED
    if (m_fUsePlugin && fNotEncrypted && !m_pIntegratedPluginInterface)
    {
        //adzm 2010-05-12
        if (m_opts->m_fRequireEncryption)
        {
            throw WarningException(L"The insecure connection was refused.");
        }
        else
        {
            //SetSocketOptions / fDSMMode?
            m_fUsePlugin = false;

            //adzm - 2009-06-21 - I don't set the plugin to be disabled here, just rely on m_fUsePlugin.

            //adzm - 2009-06-21
            if (m_pPluginInterface)
            {
                delete m_pPluginInterface;
                m_pPluginInterface = nullptr;
                //adzm 2010-05-10
                m_pIntegratedPluginInterface = nullptr;
            }

            //adzm 2009-07-19 - Auto-accept the connection if it is unencrypted if that option is specified
            if (!m_opts->m_fAutoAcceptNoDSM)
            {
                BOOL bCheckboxChecked;
                bool yes = yesnoUVNCMessageBox(m_hInstResDLL, m_hwndMain, str50275, str50276, str50277, str50278, str50279,
                                               bCheckboxChecked);
                if (!yes)
                {
                    Pressed_Cancel = true;
                    throw WarningException(L"You refused the insecure connection.");
                }
            }
        }
    }

    // Loop to handle language changes (return code -2)
    int dialogResult;
    do
    {
        SessionDialog sessdlg(m_opts, this, m_pDSMPlugin); //sf@2002
        dialogResult = sessdlg.DoDialog();

        if (dialogResult == -2)
        {
            // Language changed, reload dialog
            continue;
        }

        WriteExact(pv, sz_rfbProtocolVersionMsg);
        if (m_minorVersion == 14 || m_minorVersion == 16 || m_minorVersion == 18) // adzm 2010-09
        {
            int size;
            ReadExact((char*)&size, sizeof(int));
            char mytext[1025]; //10k
            //block
            if (size < 0 || size > 1024)
            {
                throw WarningException(L"Buffer too big, ");
            }

            ReadExact(mytext, size);
            mytext[size] = 0;

            //adzm 2009-06-21 - auto-accept if specified
            if (!m_opts->m_fAutoAcceptIncoming)
            {
                BOOL bCheckboxChecked;
                {
                    wchar_t _mytextW[256];
                    MultiByteToWideChar(CP_UTF8, 0, mytext, -1, _mytextW, 256);
                    int yes = yesnoUVNCMessageBox(m_hInstResDLL, m_hwndMain, str50282, _mytextW, str50280, str50281, L"",
                                                  bCheckboxChecked);
                    if (!yes)
                    {
                        int nummer = 0;
                        WriteExact((char*)&nummer, sizeof(int));
                        Pressed_Cancel = true;
                        throw WarningException(L"You refused the connection");
                    }
                    else
                    {
                        int nummer = 1;
                        WriteExact((char*)&nummer, sizeof(int));
                    }
                }
            }
            else
            {
                int nummer = 1;
                WriteExact((char*)&nummer, sizeof(int));
            }

            m_minorVersion -= 10;
        }

        ::_tcsncpy_s(m_host.data(), m_host.size(), sessdlg.m_host_dialog.data(), sessdlg.m_host_dialog.size());
        m_port = sessdlg.m_port;
        ::_tcsncpy_s(m_proxyhost.data(), m_proxyhost.size(), sessdlg.m_proxyhost.data(), m_proxyhost.size());
        m_proxyport = sessdlg.m_proxyport;
        m_connectionType = sessdlg.m_connectionType;
        if (m_opts->autoDetect)
        {
            m_opts->m_Use8Bit = rfbPFFullColors;
        }

        break; // Exit loop if connection established
    } while (dialogResult == -2);
}
// This is a bit of a hack:
// The config file may set various things in the app-level defaults which
// we don't want to be used except for the first connection. So we clear them
// in the app defaults here.
if (!command_line)
{
    m_pApp->m_options.m_host_options[0U] = '\0';
    m_pApp->m_options.m_port = -1;
    m_pApp->m_options.m_proxyhost[0U] = '\0';
    m_pApp->m_options.m_proxyport = -1;
    m_pApp->m_options.m_connectionSpecified = false;
    m_pApp->m_options.m_configSpecified = false;
}
}
DWORD WINAPI SocketTimeout(const LPVOID lpParam)
{
    SOCKET* sock;
    sock = (SOCKET*)lpParam;

    while (havetobekilled && !forcedexit)
    {
        ::Sleep(100);
    }

    if (havetobekilled)
    {
        closesocket(*sock);
        *sock = INVALID_SOCKET;
    }
    return 0;
}

void ClientConnection::Connect()
{
    if (m_opts->m_ipv6)
    {
        bool IsIpv4{ false };
        bool IsIpv6{ false };
        struct sockaddr_in6 Ipv6Addr;
        struct sockaddr_in Ipv4Addr;
        std::memset(&Ipv6Addr, 0, sizeof(Ipv6Addr));
        std::memset(&Ipv4Addr, 0, sizeof(Ipv4Addr));

        LPSOCKADDR sockaddr_ip;
        std::array<char, 46U> ipstringbuffer;
        DWORD ipbufferlength{ 46U };

        // Unicode variables for GetAddrInfoW
        ADDRINFOW hintW, *infoW = nullptr;
        std::memset(&hintW, 0, sizeof(hintW));

        //test if m_host is a IPv4 or IPv6 ip address - using Unicode APIs
        hintW.ai_family = AF_UNSPEC;
        hintW.ai_flags = AI_NUMERICHOST;

        if (::GetAddrInfoW(m_host.data(), nullptr, &hintW, &infoW) == 0)
        {
            if (infoW->ai_family == AF_INET6)
            {
                IsIpv6 = true;
                ::InetPtonW(AF_INET6, m_host.data(), &(Ipv6Addr.sin6_addr));
                Ipv6Addr.sin6_family = AF_INET6;
                Ipv6Addr.sin6_port = htons(m_port);
            }
            if (infoW->ai_family == AF_INET)
            {
                IsIpv4 = true;
                ::InetPtonW(AF_INET, m_host.data(), &(Ipv4Addr.sin_addr));
                Ipv4Addr.sin_family = AF_INET;
                Ipv4Addr.sin_port = htons(m_port);
            }
            ::FreeAddrInfoW(infoW);
        }
        // Use dns to find the corresponding ip address
        // It can be IPv4 IPv6 or both
        if (!IsIpv4 && !IsIpv6)
        {
            ADDRINFOW* serverinfoW = nullptr;
            std::memset(&hintW, 0, sizeof(hintW));
            hintW.ai_family = AF_UNSPEC;
            hintW.ai_socktype = SOCK_STREAM;
            hintW.ai_protocol = IPPROTO_TCP;
            struct sockaddr_in6* pIpv6Addr;
            struct sockaddr_in* pIpv4Addr;
            if (::GetAddrInfoW(m_host.data(), nullptr, &hintW, &serverinfoW) == 0)
            {
                ADDRINFOW* p;
                for (p = serverinfoW; p != nullptr; p = p->ai_next)
                {
                    switch (p->ai_family)
                    {
                    case AF_INET:
                        IsIpv4 = true;
                        pIpv4Addr = reinterpret_cast<struct sockaddr_in*>(p->ai_addr);
                        std::memcpy(&Ipv4Addr, pIpv4Addr, sizeof(Ipv4Addr));
                        Ipv4Addr.sin_family = AF_INET;
                        Ipv4Addr.sin_port = htons(m_port);
                        break;
                    case AF_INET6:
                        IsIpv6 = true;
                        pIpv6Addr = reinterpret_cast<struct sockaddr_in6*>(p->ai_addr);
                        std::memcpy(&Ipv6Addr, pIpv6Addr, sizeof(Ipv6Addr));
                        Ipv6Addr.sin6_family = AF_INET6;
                        Ipv6Addr.sin6_port = htons(m_port);

                        sockaddr_ip = reinterpret_cast<LPSOCKADDR>(p->ai_addr);
                        ipbufferlength = 46;
                        std::memset(ipstringbuffer.data(), 0, 46);
                        ::WSAAddressToStringA(sockaddr_ip, static_cast<DWORD>(p->ai_addrlen), nullptr, ipstringbuffer.data(),
                                              &ipbufferlength);

                        break;
                    default:
                        break;
                    }
                }
                ::FreeAddrInfoW(serverinfoW);
            }
        }

        CARD32 authScheme = rfbInvalidAuth;
        CARD32 authResult = 0;
        CARD32 reasonLen = 0;

        // adzm 2010-09
        if (m_minorVersion < 7)
        {
            ReadExact((char*)&authScheme, sizeof(authScheme));
            authScheme = Swap32IfLE(authScheme);

            // adzm 2010-10 - TRanslate legacy constants into new 3.8-era constants
            switch (authScheme)
            {
            case rfbLegacy_SecureVNCPlugin:
                authScheme = rfbUltraVNC_SecureVNCPluginAuth_new;
                break;
            case rfbLegacy_MsLogon:
                authScheme = rfbUltraVNC_MsLogonIIAuth;
                break;
            }
        }
        else
        {
            CARD8 authAllowedLength = 0;
            ReadExact((char*)&authAllowedLength, sizeof(authAllowedLength));
            if (authAllowedLength == 0)
            {
                authScheme = rfbConnFailed;
            }
            else
            {
                CARD8 authAllowed[256];
                ReadExact((char*)authAllowed, authAllowedLength);

                std::vector<CARD8> auth_supported;
                for (int i = 0; i < authAllowedLength; i++)
                {
                    if (std::find(current_auth.begin(), current_auth.end(), (CARD32)authAllowed[i]) != current_auth.end())
                    {
                        // only once max per scheme
                        continue;
                    }

                    switch (authAllowed[i])
                    {
                    case rfbClientInitExtraMsgSupportNew:
                        brfbClientInitExtraMsgSupportNew = true;
                        break;
                    case rfbUltraVNC:
                        // Only an UltraVNC server advertises this type. Mark the
                        // capability even when another scheme (e.g. VeNCrypt, kept
                        // first by token auth) is selected, or file transfer and
                        // chat stay hidden on a server that supports them.
                        new_ultra_server = true;
                        m_fServerKnowsFileTransfer = true;
                        auth_supported.push_back(authAllowed[i]);
                        break;
                    case rfbClientInitExtraMsgSupport:
                    case rfbUltraVNC_SecureVNCPluginAuth:
                    case rfbUltraVNC_SecureVNCPluginAuth_new:
                    case rfbUltraVNC_SCPrompt: // adzm 2010-10
                    case rfbUltraVNC_SessionSelect:
                    case rfbUltraVNC_MsLogonIVAuth:
                    case rfbUltraVNC_MsLogonIIIAuth:
                    case rfbUltraVNC_MsLogonIIAuth:
                    case rfbVeNCypt:
                    case rfbRSAAES_256:
                    case rfbRSAAES:
                    case rfbRSAAESne_256:
                    case rfbRSAAESne:
                    case rfbAppleDH:
                    case rfbXvpAuth:
                    case rfbVncAuth:
                    case rfbNoAuth:
                        auth_supported.push_back(authAllowed[i]);
                        break;
                    }
                }

                if (!auth_supported.empty())
                {
                    std::vector<CARD8> auth_priority;
                    // If the user supplied a token, prefer native VeNCrypt TLS token auth.
                    if (m_opts->m_fUseTokenTLS || m_opts->m_token[0] != '\0')
                        auth_priority.push_back(rfbVeNCypt);
                    auth_priority.push_back(rfbUltraVNC);
                    auth_priority.push_back(rfbUltraVNC_SecureVNCPluginAuth_new);
                    auth_priority.push_back(rfbUltraVNC_SecureVNCPluginAuth);
                    auth_priority.push_back(rfbUltraVNC_SCPrompt); // adzm 2010-10
                    auth_priority.push_back(rfbClientInitExtraMsgSupport);
                    auth_priority.push_back(rfbUltraVNC_SessionSelect);
                    auth_priority.push_back(rfbUltraVNC_MsLogonIVAuth);  // Prefer AEAD version
                    auth_priority.push_back(rfbUltraVNC_MsLogonIIIAuth); // Prefer secure X25519 version
                    auth_priority.push_back(rfbUltraVNC_MsLogonIIAuth);  // Fallback to legacy 31-bit DH
                    if (!m_opts->m_fUseTokenTLS && m_opts->m_token[0] == '\0')
                        auth_priority.push_back(rfbVeNCypt);
                    // When set, prefer password-only VNC auth over user/pass
                    // schemes like RSA-AES and AppleDH (macOS Screen Sharing).
                    if (m_opts->m_fPreferVncAuth)
                        auth_priority.push_back(rfbVncAuth);
                    auth_priority.push_back(rfbRSAAES_256);
                    auth_priority.push_back(rfbRSAAES);
                    auth_priority.push_back(rfbRSAAESne_256);
                    auth_priority.push_back(rfbRSAAESne);
                    auth_priority.push_back(rfbAppleDH);
                    auth_priority.push_back(rfbXvpAuth);
                    auth_priority.push_back(rfbVncAuth);
                    auth_priority.push_back(rfbNoAuth);

                    for (std::vector<CARD8>::iterator best_auth_it = auth_priority.begin(); best_auth_it != auth_priority.end();
                         best_auth_it++)
                    {
                        if (std::find(auth_supported.begin(), auth_supported.end(), (CARD32)(*best_auth_it)) !=
                            auth_supported.end())
                        {
                            authScheme = *best_auth_it;
                            break;
                        }
                    }
                }

                if (authScheme == rfbInvalidAuth)
                {
                    throw WarningException(L"No supported authentication methods!");
                }
                CARD8 authSchemeMsg = (CARD8)authScheme;
                WriteExact((char*)&authSchemeMsg, sizeof(authSchemeMsg));
                if (authScheme == rfbClientInitExtraMsgSupport)
                {
                    rfbClientInitExtraMsg msg;
                    size_t wlen = wcslen(m_opts->m_InfoMsg);
                    if (wlen > 0 && wlen <= 127)
                    { // Max 127 wchars = 254 bytes (textLength is CARD8)
                        msg.textLength = (CARD8)(wlen * sizeof(wchar_t));
                        WriteExact((char*)&msg, sz_rfbClientInitExtraMsg);
                        WriteExact((char*)m_opts->m_InfoMsg, msg.textLength);
                    }
                    else
                    {
                        msg.textLength = 0;
                        WriteExact((char*)&msg, sz_rfbClientInitExtraMsg);
                    }
                }
            }
        }

        // Check if SecureVNC plugin is already active
        bool bSecureVNCPluginActive =
            std::find(current_auth.begin(), current_auth.end(), rfbUltraVNC_SecureVNCPluginAuth) != current_auth.end();
        if (!bSecureVNCPluginActive)
            bSecureVNCPluginActive =
                std::find(current_auth.begin(), current_auth.end(), rfbUltraVNC_SecureVNCPluginAuth_new) != current_auth.end();

        current_auth.push_back(authScheme);

        if (m_hwndStatus)
            SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L90);

        // If plugin is configured but server doesn't use it, handle unencrypted connection
        if (!bSecureVNCPluginActive && m_fUsePlugin && m_pIntegratedPluginInterface && authScheme != rfbConnFailed &&
            authScheme != rfbUltraVNC_SecureVNCPluginAuth && authScheme != rfbUltraVNC_SecureVNCPluginAuth_new &&
            authScheme != rfbUltraVNC && authScheme != rfbClientInitExtraMsgSupport)
        {
            //adzm 2010-05-12
            if (m_opts->m_fRequireEncryption)
            {
                throw WarningException(L"The insecure connection was refused.");
            }
            else
            {
                m_fUsePlugin = false;

                //adzm - 2009-06-21
                if (m_pPluginInterface)
                {
                    delete m_pPluginInterface;
                    m_pPluginInterface = nullptr;
                    //adzm 2010-05-10
                    m_pIntegratedPluginInterface = nullptr;
                }

                //adzm 2009-07-19 - Auto-accept the connection if it is unencrypted if that option is specified
                if (!m_opts->m_fAutoAcceptNoDSM)
                {
                    BOOL bCheckboxChecked;
                    bool yes = yesnoUVNCMessageBox(m_hInstResDLL, m_hwndMain, str50275, str50276, str50277, str50278, str50279,
                                                   bCheckboxChecked);
                    if (!yes)
                    {
                        Pressed_Cancel = true;
                        throw WarningException(L"You refused the insecure connection.");
                    }
                }
            }
        }

        // Perform the actual authentication exchange based on the selected scheme
        switch (authScheme)
        {
        case rfbConnFailed:
            ReadExact((char*)&reasonLen, 4);
            reasonLen = Swap32IfLE(reasonLen);
            /* Security fix: validate reasonLen before addition to prevent UINT overflow */
            if (reasonLen > 4095) /* 4KB max for error text - more than enough for any message */
                throw ErrorException(sz_L70);
            CheckBufferSize(reasonLen + 1);
            ReadString(m_netbuf, reasonLen);
            vnclog.Print(0, _T("Connection failed: %hs\n"), m_netbuf);
            {
                std::vector<wchar_t> _wnetbuf2(reasonLen + 1);
                MultiByteToWideChar(CP_ACP, 0, m_netbuf, -1, _wnetbuf2.data(), (int)_wnetbuf2.size());
                throw WarningException(_wnetbuf2.data());
            }
            break;
        case rfbNoAuth:
            if (m_hwndStatus)
                SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L92);
            vnclog.Print(0, _T("No authentication needed\n"));
            {
                BOOL bCheckboxChecked;
                if (!m_Is_Listening && !m_pApp->m_options.m_AllowUntrustedServers &&
                    yesnoUVNCMessageBox(m_hInstResDLL, m_hwndMain, str50286, str50283, str50284, str50285, str50279,
                                        bCheckboxChecked) == false)
                {
                    Pressed_Cancel = true;
                    throw WarningException(L"You refused a untrusted server.");
                }
                if (bCheckboxChecked)
                    SaveAllowUntrustedServers();

                if (m_minorVersion < 8)
                {
                    current_auth.push_back(authScheme);
                    return;
                }
            }
            break;
        case rfbUltraVNC:
            new_ultra_server = true;
            m_fServerKnowsFileTransfer = true;
            break;
        case rfbClientInitExtraMsgSupport:
            break;
        case rfbVncAuth:
            AuthVnc();
            break;
        case rfbUltraVNC_MsLogonIAuth:
            m_ms_logon_I_legacy = true;
            AuthMsLogonI();
            break;
        case rfbUltraVNC_MsLogonIIAuth:
            vnclog.Print(0, _T("WARNING: Using legacy MS-Logon II (31-bit DH) - upgrade server for MS-Logon III\n"));
            if (!m_pIntegratedPluginInterface)
            {
                vnclog.Print(0, _T("WARNING: Session data is UNENCRYPTED - use RSA-AES plugin for sensitive environments\n"));
            }
            AuthMsLogonII();
            break;
        case rfbUltraVNC_MsLogonIIIAuth:
            vnclog.Print(0, _T("Using secure MS-Logon III (X25519)\n"));
            if (!m_pIntegratedPluginInterface)
            {
                vnclog.Print(0, _T("WARNING: MS-Logon III secures authentication, but VNC session data is UNENCRYPTED\n"));
                vnclog.Print(0, _T("         Use RSA-AES plugin for full session encryption on untrusted networks\n"));
            }
            AuthMsLogonIII();
            break;
        case rfbUltraVNC_MsLogonIVAuth:
            vnclog.Print(0, _T("Using secure MS-Logon IV (X25519 + XChaCha20-Poly1305)\n"));
            if (!m_pIntegratedPluginInterface)
            {
                vnclog.Print(0, _T("WARNING: MS-Logon IV secures authentication, but VNC session data is UNENCRYPTED\n"));
                vnclog.Print(0, _T("         Use RSA-AES plugin for full session encryption on untrusted networks\n"));
            }
            AuthMsLogonIV();
            break;
        case rfbUltraVNC_SecureVNCPluginAuth:
            if (bSecureVNCPluginActive)
            {
                vnclog.Print(0, _T("Cannot layer multiple SecureVNC plugin authentication schemes\n"), authScheme);
                throw WarningException(L"Cannot layer multiple SecureVNC plugin authentication schemes\n");
            }
            AuthSecureVNCPlugin_old();
            break;
        case rfbUltraVNC_SecureVNCPluginAuth_new:
            if (bSecureVNCPluginActive)
            {
                vnclog.Print(0, _T("Cannot layer multiple SecureVNC plugin authentication schemes\n"), authScheme);
                throw WarningException(L"Cannot layer multiple SecureVNC plugin authentication schemes\n");
            }
            AuthSecureVNCPlugin();
            break;
        case rfbUltraVNC_SCPrompt:
            AuthSCPrompt();
            break;
        case rfbUltraVNC_SessionSelect:
            AuthSessionSelect();
            break;
        case rfbRSAAES:
            AuthRSAAES(128, true);
            break;
        case rfbRSAAES_256:
            AuthRSAAES(256, true);
            break;
        case rfbRSAAESne:
            AuthRSAAES(128, false);
            break;
        case rfbRSAAESne_256:
            AuthRSAAES(256, false);
            break;
        case rfbVeNCypt:
            AuthVeNCrypt();
            break;
        case rfbAppleDH:
            vnclog.Print(0, _T("Using AppleDH authentication (macOS Screen Sharing)\n"));
            if (!m_pIntegratedPluginInterface)
            {
                vnclog.Print(0, _T("WARNING: AppleDH protects credentials only - session data is UNENCRYPTED\n"));
            }
            AuthAppleDH();
            break;
        case rfbXvpAuth:
            vnclog.Print(0, _T("Using xvp authentication (Xen VNC Proxy)\n"));
            if (!m_pIntegratedPluginInterface)
            {
                vnclog.Print(0, _T("WARNING: xvp authentication is unencrypted - session data is plaintext\n"));
            }
            AuthXvp();
            break;
        default:
            vnclog.Print(0, _T("Unknown authentication scheme: %d\n"), (int)authScheme);
            throw ErrorException(L"Unknown authentication scheme");
            break;
        }

        DWORD threadID;
        if (ThreadSocketTimeout)
        {
            havetobekilled = false; //force SocketTimeout thread to quit
            ::WaitForSingleObject(ThreadSocketTimeout, 5000);
            ::CloseHandle(ThreadSocketTimeout);
            ThreadSocketTimeout = nullptr;
        }
        ThreadSocketTimeout = ::CreateThread(nullptr, 0, SocketTimeout, (LPVOID)&m_sock, 0, &threadID);
        res = connect(m_sock, (LPSOCKADDR)&Ipv6Addr, sizeof(Ipv6Addr));
        if ((res == SOCKET_ERROR) && !IsIpv4)
        {
            int a = ::WSAGetLastError();
            vnclog.Print(0, _T("socket error %i\n"), a);
            if (a == 6)
            {
                ::Sleep(5000);
            }
            if (m_hwndStatus)
            {
                ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L48.data());
            }
            ::SetEvent(KillEvent);
            if (!Pressed_Cancel)
            {
                throw WarningException(sz_L48.data(), IDS_L48);
            }
            else
            {
                QuietException_helper(sz_L48.data());
            }
        }
        if (res != SOCKET_ERROR)
        {
            vnclog.Print(0, _T("Connected to %s port %d\n"), m_host.data(), m_port);
            if (m_hwndStatus)
            {
                ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L49.data());
            }
            if (m_hwndStatus)
            {
                ::SetDlgItemTextW(m_hwndStatus, IDC_VNCSERVER, m_host.data());
            }
            if (m_hwndStatus)
            {
                ::ShowWindow(m_hwndStatus, SW_SHOW);
            }
            if (m_hwndStatus)
            {
                ::UpdateWindow(m_hwndStatus);
            }
            return;
        }
        ::_snwprintf_s(szText.data(), 256, _TRUNCATE, L"IPv6: %s \n", sz_L48.data());
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText.data());
            ::Sleep(100);
        }
    }
}
if (IsIpv4)
{
    int res;
    if ((m_sock != 0) && (m_sock != INVALID_SOCKET))
    {
        closesocket(m_sock);
    }
    m_sock = socket(PF_INET, SOCK_STREAM, 0);
    if (m_sock == INVALID_SOCKET)
    {
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L44.data());
        }
        throw WarningException(sz_L44.data());
    }
    std::array<wchar_t, 256U> szText;
    ::_snwprintf_s(szText.data(), 256, _TRUNCATE, L"IPv4: %s \n", sz_L47.data());
    if (m_hwndStatus)
    {
        ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText.data());
    }
    if (m_hwndStatus)
    {
        ::ShowWindow(m_hwndStatus, SW_SHOW);
    }
    if (m_hwndStatus)
    {
        ::UpdateWindow(m_hwndStatus);
    }
    DWORD threadID;
    if (ThreadSocketTimeout)
    {
        havetobekilled = false; //force SocketTimeout thread to quit
        ::WaitForSingleObject(ThreadSocketTimeout, 5000);
        ::CloseHandle(ThreadSocketTimeout);
        ThreadSocketTimeout = nullptr;
    }
    ThreadSocketTimeout = ::CreateThread(nullptr, 0, SocketTimeout, (LPVOID)&m_sock, 0, &threadID);
    res = connect(m_sock, (LPSOCKADDR)&Ipv4Addr, sizeof(Ipv4Addr));

    if (res == SOCKET_ERROR)
    {
        int a = ::WSAGetLastError();
        vnclog.Print(0, _T("socket error %i\n"), a);
        if (a == 6)
        {
            ::Sleep(5000);
        }
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L48.data());
        }
        ::SetEvent(KillEvent);
        if (!Pressed_Cancel)
        {
            throw WarningException(sz_L48.data(), IDS_L48);
        }
        else
        {
            QuietException_helper(sz_L48.data());
        }
    }
    vnclog.Print(0, _T("Connected to %s port %d\n"), m_host.data(), m_port);
    if (m_hwndStatus)
    {
        ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L49.data());
    }
    if (m_hwndStatus)
    {
        ::SetDlgItemTextW(m_hwndStatus, IDC_VNCSERVER, m_host.data());
    }
    if (m_hwndStatus)
    {
        ::ShowWindow(m_hwndStatus, SW_SHOW);
    }
    if (m_hwndStatus)
    {
        ::UpdateWindow(m_hwndStatus);
    }
}
}
else
{
    struct sockaddr_in thataddr;
    int res;
    if (!m_opts->m_NoStatus && !m_hwndStatus)
    {
        GTGBS_ShowConnectWindow();
    }

    void ClientConnection::AuthSecureVNCPlugin()
    {
        if (m_pIntegratedPluginInterface == nullptr)
        {
            if (m_hwndStatus)
                SetDlgItemTextW(m_hwndStatus, IDC_STATUS, ViewerText(IDS_VIEWER_SECURE_FAILED).c_str());
            SetEvent(KillEvent);
            throw ErrorException(ViewerText(IDS_VIEWER_SECURE_FAILED).c_str());
        }


        if (strlen(m_clearPasswd) > 0)
        {
            strcpy_s(passwd, 256, m_clearPasswd);
        }
        else if (strlen((const char*)m_encPasswd) > 0)
        {
            char* pw = vncDecryptPasswd(m_encPasswd);
            strcpy_s(passwd, pw);
            free(pw);
        }
        m_pIntegratedPluginInterface->SetPasswordData(nullptr, 0);

        int nSequenceNumber = 0;
        bool bExpectChallenge = true;
        bool bTriedNoPassword = false;
        bool bSuccess = false;
        bool bCancel = false;
        char passphraseused = 0;
        do
        {
            WORD wChallengeLength = 0;

            ReadExact((char*)&wChallengeLength, sizeof(wChallengeLength));

            BYTE* pChallengeData = new BYTE[wChallengeLength];

            ReadExact((char*)pChallengeData, wChallengeLength);
            ReadExact(&passphraseused, 1);

            bool bPasswordOK = false;
            bool bPassphraseRequired = false;
            bSuccess = false;
            int counter = 0;
            do
            {
                bSuccess = m_pIntegratedPluginInterface->HandleChallenge(pChallengeData, wChallengeLength, nSequenceNumber,
                                                                         bPasswordOK, bPassphraseRequired);
                if (bSuccess && !bPasswordOK)
                {
                    if (!bTriedNoPassword && strlen(passwd) > 0)
                    {
                        m_pIntegratedPluginInterface->SetPasswordData((const BYTE*)passwd, strlen(passwd));
                        bTriedNoPassword = true;
                    }
                }
                counter++;
                if (counter > 3)
                    bSuccess = false;
            } while (bSuccess && !bPasswordOK && !bCancel);

            delete[] pChallengeData;

            if (bSuccess && !bCancel)
            {
                BYTE* pResponseData = nullptr;
                int nResponseLength = 0;

                m_pIntegratedPluginInterface->GetResponse(pResponseData, nResponseLength, nSequenceNumber, bExpectChallenge);

                WORD wResponseLength = (WORD)nResponseLength;

                WriteExact((char*)&wResponseLength, sizeof(wResponseLength));

                WriteExact((char*)pResponseData, nResponseLength);

                if (m_pIntegratedPluginInterface)
                {
                    m_pIntegratedPluginInterface->SetHandshakeComplete();
                    {
                        wchar_t _wdcs3[256];
                        MultiByteToWideChar(CP_UTF8, 0, m_pIntegratedPluginInterface->DescribeCurrentSettings(), -1, _wdcs3, 256);
                        if (m_hwndStatus)
                            SetDlgItemTextW(m_hwndStatus, IDC_PLUGIN_STATUS, _wdcs3);
                    }
                }

                if (passphraseused != 2)
                {
                    WORD lengt = 0;

                    AuthDialog ad;
                    //adzm 2010-05-12 - passphrase
                    ad.m_bPassphraseMode = (bool)passphraseused;
                    bPassphraseRequired = (bool)passphraseused;
                    if (strlen(passwd) > 0)
                    {
                        //password was passed via commandline
                        lengt = (WORD)strlen(passwd);
                    }
                    else
                    {
                        ad.SetStatusWindow(m_hwndStatus, m_opts->m_ClassName);
                        if (ad.DoDialog(dtPass, m_host, m_port))
                        {
                            strncpy_s(passwd, 256, ad.m_passwd, 254);
                            if (!bPassphraseRequired && strlen(passwd) > 8)
                            {
                                passwd[8] = '\0';
                            }
                            lengt = (WORD)strlen(passwd);
                        }
                        else
                        {
                            bCancel = true; // cancel
                        }
                    }


                    WriteExact((char*)&lengt, sizeof(lengt));
                    WriteExact((char*)passwd, lengt);
                    vncEncryptPasswd(m_encPasswd, passwd);
                }

                m_pIntegratedPluginInterface->FreeMemory(pResponseData);
            }

            nSequenceNumber++;
        } while (bExpectChallenge && bSuccess);

        if (bCancel)
        {
            // cancelled
            if (m_hwndStatus)
                SetDlgItemTextW(m_hwndStatus, IDC_STATUS, ViewerText(IDS_L54).c_str());
            SetEvent(KillEvent);
            Pressed_Cancel = true;
            throw CancelException(ViewerText(IDS_L54).c_str());
        }
        else if (!bSuccess)
        {
            // other failure
            wchar_t _wles3[256];
            MultiByteToWideChar(CP_UTF8, 0, m_pIntegratedPluginInterface->GetLastErrorString(), -1, _wles3, 256);
            if (m_hwndStatus)
                SetDlgItemTextW(m_hwndStatus, IDC_STATUS, _wles3);
            SetEvent(KillEvent);
            throw ErrorException(_wles3);
        }
    }

    // The host may be specified as a dotted address "a.b.c.d"
    // Try that first
    std::array<char, 250U> _mhost2;
    ::WideCharToMultiByte(CP_UTF8, 0, m_host.data(), -1, _mhost2.data(), 250, nullptr, nullptr);
    thataddr.sin_addr.s_addr = inet_addr(_mhost2.data());

    void ClientConnection::AuthSecureVNCPlugin_old()
    {
        if (!m_pIntegratedPluginInterface)
        {
            if (m_hwndStatus)
                SetDlgItemTextW(m_hwndStatus, IDC_STATUS, ViewerText(IDS_VIEWER_SECURE_FAILED).c_str());
            SetEvent(KillEvent);
            throw ErrorException(ViewerText(IDS_VIEWER_SECURE_FAILED).c_str());
        }

        if (lphost == nullptr)
        {
            //if(myDialog!=0)DestroyWindow(myDialog);
            ::SetEvent(KillEvent);
            if (m_hwndStatus)
            {
                ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L46.data());
            }
            throw WarningException(sz_L46.data());
        };
        thataddr.sin_addr.s_addr = ((LPIN_ADDR)lphost->h_addr)->s_addr;
    };

    if (strlen(m_clearPasswd) > 0)
    {
        strcpy_s(passwd, 256, m_clearPasswd);
    }
    else if (strlen((const char*)m_encPasswd) > 0)
    {
        char* pw = vncDecryptPasswd(m_encPasswd);
        strcpy_s(passwd, pw);
        free(pw);
    }
    m_pIntegratedPluginInterface->SetPasswordData(nullptr, 0);

    int nSequenceNumber = 0;
    bool bExpectChallenge = true;
    bool bTriedNoPassword = false;
    bool bSuccess = false;
    bool bCancel = false;
    do
    {
        WORD wChallengeLength = 0;

        ReadExact((char*)&wChallengeLength, sizeof(wChallengeLength));

        BYTE* pChallengeData = new BYTE[wChallengeLength];

        ReadExact((char*)pChallengeData, wChallengeLength);

        bool bPasswordOK = false;
        bool bPassphraseRequired = false;
        bSuccess = false;
        do
        {
            bSuccess = m_pIntegratedPluginInterface->HandleChallenge(pChallengeData, wChallengeLength, nSequenceNumber, bPasswordOK,
                                                                     bPassphraseRequired);
            if (bSuccess && !bPasswordOK)
            {
                if (!bTriedNoPassword && strlen(passwd) > 0)
                {
                    m_pIntegratedPluginInterface->SetPasswordData((const BYTE*)passwd, strlen(passwd));
                    bTriedNoPassword = true;
                }
                else
                {
                    bTriedNoPassword = true;
                    if (m_hwndStatus)
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, ViewerText(IDS_VIEWER_UPGRADE).c_str());
                    Sleep(3000);
                    if (m_hwndStatus)
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, ViewerText(IDS_VIEWER_KEY_WARNING).c_str());
                    Sleep(3000);
                    if (m_hwndStatus)
                        SetDlgItemTextW(m_hwndStatus, IDC_STATUS, ViewerText(IDS_VIEWER_KEY_RISK).c_str());
                    AuthDialog ad;
                    //adzm 2010-05-12 - passphrase
                    ad.m_bPassphraseMode = bPassphraseRequired;

                    if (ad.DoDialog(dtPassUpgrade, m_host, m_port))
                    {
                        strncpy_s(passwd, 256, ad.m_passwd, 254);
                        if (!bPassphraseRequired && strlen(passwd) > 8)
                        {
                            passwd[8] = '\0';
                        }

                        m_pIntegratedPluginInterface->SetPasswordData((const BYTE*)passwd, strlen(passwd));
                    }
                    else
                    {
                        bCancel = true; // cancel
                    }
                }
            }
        } while (bSuccess && !bPasswordOK && !bCancel);

        delete[] pChallengeData;

        if (bSuccess && !bCancel)
        {
            BYTE* pResponseData = nullptr;
            int nResponseLength = 0;

            m_pIntegratedPluginInterface->GetResponse(pResponseData, nResponseLength, nSequenceNumber, bExpectChallenge);

            WORD wResponseLength = (WORD)nResponseLength;

            WriteExact((char*)&wResponseLength, sizeof(wResponseLength));

            WriteExact((char*)pResponseData, nResponseLength);

            if (m_pIntegratedPluginInterface)
            {
                if (m_hwndStatus)
                    SetDlgItemTextW(m_hwndStatus, IDC_PLUGIN_STATUS, ViewerText(IDS_VIEWER_ENCRYPTION_READY).c_str());
            }

            m_pIntegratedPluginInterface->FreeMemory(pResponseData);
        }

        nSequenceNumber++;
    } while (bExpectChallenge && bSuccess);

    if (bCancel)
    {
        // cancelled
        if (m_hwndStatus)
            SetDlgItemTextW(m_hwndStatus, IDC_STATUS, ViewerText(IDS_L54).c_str());
        SetEvent(KillEvent);
        Pressed_Cancel = true;
        throw CancelException(ViewerText(IDS_L54).c_str());
    }
    else if (!bSuccess)
    {
        // other failure
        wchar_t _wles2[256];
        MultiByteToWideChar(CP_UTF8, 0, m_pIntegratedPluginInterface->GetLastErrorString(), -1, _wles2, 256);
        if (m_hwndStatus)
            SetDlgItemTextW(m_hwndStatus, IDC_PLUGIN_STATUS, _wles2);
        SetEvent(KillEvent);
        throw ErrorException(_wles2);
    }
}

void ClientConnection::ConnectProxy()
{
    if (m_opts->m_ipv6)
    {
        bool IsIpv4{ false };
        bool IsIpv6{ false };
        struct sockaddr_in6 Ipv6Addr;
        struct sockaddr_in Ipv4Addr;
        std::memset(&Ipv6Addr, 0, sizeof(Ipv6Addr));
        std::memset(&Ipv4Addr, 0, sizeof(Ipv4Addr));
        struct addrinfo hint, *info = 0;
        std::memset(&hint, 0, sizeof(hint));

        LPSOCKADDR sockaddr_ip;
        std::array<char, 46U> ipstringbuffer;
        DWORD ipbufferlength{ 46U };


        // Unicode variables for GetAddrInfoW
        ADDRINFOW hintW, *infoW = nullptr;
        std::memset(&hintW, 0, sizeof(hintW));

        //test if m_proxyhost is a IPv4 or IPv6 ip address - using Unicode APIs
        hintW.ai_family = AF_UNSPEC;
        hintW.ai_flags = AI_NUMERICHOST;
        if (::GetAddrInfoW(m_proxyhost.data(), nullptr, &hintW, &infoW) == 0)
        {
            if (infoW->ai_family == AF_INET6)
            {
                IsIpv6 = true;
                ::InetPtonW(AF_INET6, m_proxyhost.data(), &(Ipv6Addr.sin6_addr));
                Ipv6Addr.sin6_family = AF_INET6;
                Ipv6Addr.sin6_port = htons(m_proxyport);
            }
            if (infoW->ai_family == AF_INET)
            {
                IsIpv4 = true;
                ::InetPtonW(AF_INET, m_proxyhost.data(), &(Ipv4Addr.sin_addr));
                Ipv4Addr.sin_family = AF_INET;
                Ipv4Addr.sin_port = htons(m_proxyport);
            }
            ::FreeAddrInfoW(infoW);
        }
        // Use dns to find the corresponding ip address
        // It can be IPv4 IPv6 or both
        if (!IsIpv4 && !IsIpv6)
        {
            ADDRINFOW* serverinfoW = nullptr;
            std::memset(&hintW, 0, sizeof(hintW));
            hintW.ai_family = AF_UNSPEC;
            hintW.ai_socktype = SOCK_STREAM;
            hintW.ai_protocol = IPPROTO_TCP;
            struct sockaddr_in6* pIpv6Addr;
            struct sockaddr_in* pIpv4Addr;
            if (::GetAddrInfoW(m_proxyhost.data(), nullptr, &hintW, &serverinfoW) == 0)
            {
                ADDRINFOW* p;
                for (p = serverinfoW; p != nullptr; p = p->ai_next)
                {
                    switch (p->ai_family)
                    {
                    case AF_INET:
                        IsIpv4 = true;
                        pIpv4Addr = (struct sockaddr_in*)p->ai_addr;
                        std::memcpy(&Ipv4Addr, pIpv4Addr, sizeof(Ipv4Addr));
                        Ipv4Addr.sin_family = AF_INET;
                        Ipv4Addr.sin_port = htons(m_proxyport);
                        break;
                    case AF_INET6:
                        IsIpv6 = true;
                        pIpv6Addr = (struct sockaddr_in6*)p->ai_addr;
                        std::memcpy(&Ipv6Addr, pIpv6Addr, sizeof(Ipv6Addr));
                        Ipv6Addr.sin6_family = AF_INET6;
                        Ipv6Addr.sin6_port = htons(m_proxyport);

                        sockaddr_ip = (LPSOCKADDR)p->ai_addr;
                        ipbufferlength = 46;
                        std::memset(ipstringbuffer.data(), 0, 46);
                        ::WSAAddressToStringA(sockaddr_ip, static_cast<DWORD>(p->ai_addrlen), nullptr, ipstringbuffer.data(),
                                              &ipbufferlength);

                        break;
                    default:
                        break;
                    }
                }
                ::FreeAddrInfoW(serverinfoW);
            }
        }

        if (!m_opts->m_NoStatus && !m_hwndStatus)
        {
            GTGBS_ShowConnectWindow();
        }
        int escapecounter{ 0 };
        while (!m_hwndStatus)
        {
            ::Sleep(100);
            ++escapecounter;
            if (escapecounter > 50)
            {
                break;
            }
        }
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L43.data());
            ::Sleep(100);
        }
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L45.data());
            ::Sleep(100);
        }
        if (m_hwndStatus)
        {
            ::UpdateWindow(m_hwndStatus);
        }

        if (!IsIpv4 && !IsIpv6)
        {
            ::SetEvent(KillEvent);
            if (m_hwndStatus)
            {
                ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L46.data());
            }
            throw WarningException(sz_L46.data());
        }
        if (IsIpv6 && IsIpv4)
        {
            std::array<wchar_t, 256U> szText;
            ::_snwprintf_s(szText.data(), 256, _TRUNCATE, L"IPv4: %hs\nIPv6: %hs \n", inet_ntoa(Ipv4Addr.sin_addr),
                           ipstringbuffer.data());
            if (m_hwndStatus)
            {
                ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText.data());
                ::Sleep(100);
            }
        }
        else if (IsIpv6)
        {
            std::array<wchar_t, 256U> szText;
            ::_snwprintf_s(szText.data(), 256, _TRUNCATE, L"IPv6: %hs \n", ipstringbuffer.data());
            if (m_hwndStatus)
            {
                ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText.data());
                ::Sleep(100);
            }
        }
        else if (IsIpv4)
        {
            std::array<wchar_t, 256U> szText;
            ::_snwprintf_s(szText.data(), 256, _TRUNCATE, L"IPv4: %hs \n", inet_ntoa(Ipv4Addr.sin_addr));
            if (m_hwndStatus)
            {
                ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText.data());
                ::Sleep(100);
            }
        }

        if (IsIpv6)
        {
            if ((m_sock != 0) && (m_sock != INVALID_SOCKET))
            {
                closesocket(m_sock);
            }
            m_sock = socket(PF_INET6, SOCK_STREAM, 0);
            if ((m_sock == INVALID_SOCKET) && !IsIpv4)
            {
                if (m_hwndStatus)
                {
                    ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L44.data());
                }
                throw WarningException(sz_L44.data());
            }
            if (m_sock != INVALID_SOCKET)
            {
                int res;
                std::array<wchar_t, 256U> szText;
                ::_snwprintf_s(szText.data(), 256, _TRUNCATE, L"IPv6: %s \n", sz_L47.data());
                if (m_hwndStatus)
                {
                    ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText.data());
                }
                if (m_hwndStatus)
                {
                    ::ShowWindow(m_hwndStatus, SW_SHOW);
                }
                if (m_hwndStatus)
                {
                    ::UpdateWindow(m_hwndStatus);
                }
                if (m_hwndStatus)
                {
                    ::SetDlgItemInt(m_hwndStatus, IDC_PORT, m_proxyport, FALSE);
                }

                DWORD threadID;
                if (ThreadSocketTimeout)
                {
                    havetobekilled = false; //force SocketTimeout thread to quit
                    ::WaitForSingleObject(ThreadSocketTimeout, 5000);
                    ::CloseHandle(ThreadSocketTimeout);
                    ThreadSocketTimeout = nullptr;
                }
                ThreadSocketTimeout = ::CreateThread(nullptr, 0, SocketTimeout, (LPVOID)&m_sock, 0, &threadID);
                res = connect(m_sock, (LPSOCKADDR)&Ipv6Addr, sizeof(Ipv6Addr));
                if ((res == SOCKET_ERROR) && !IsIpv4)
                {
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L48.data());
                    }
                    throw WarningException(sz_L48.data(), IDS_L48);
                }
                if (res != SOCKET_ERROR)
                {
                    vnclog.Print(0, _T("Connected to %s port %d\n"), m_proxyhost.data(), m_proxyport);
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L49.data());
                    }
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextW(m_hwndStatus, IDC_VNCSERVER, m_proxyhost.data());
                    }
                    if (m_hwndStatus)
                    {
                        ::ShowWindow(m_hwndStatus, SW_SHOW);
                    }
                    if (m_hwndStatus)
                    {
                        ::UpdateWindow(m_hwndStatus);
                    }
                    return;
                }
                ::_snwprintf_s(szText.data(), 256, _TRUNCATE, L"IPv6: %s \n", sz_L48.data());
                if (m_hwndStatus)
                {
                    ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText.data());
                    ::Sleep(100);
                }
            }
        }
        if (IsIpv4)
        {
            int res;
            if ((m_sock != 0) && (m_sock != INVALID_SOCKET))
            {
                closesocket(m_sock);
            }
            m_sock = socket(PF_INET, SOCK_STREAM, 0);
            if (m_sock == INVALID_SOCKET)
            {
                if (m_hwndStatus)
                {
                    ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L44.data());
                }
                throw WarningException(sz_L44.data());
            }
            std::array<wchar_t, 256U> szText;
            ::_snwprintf_s(szText.data(), 256, _TRUNCATE, L"IPv4: %s \n", sz_L47.data());
            if (m_hwndStatus)
            {
                ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, szText.data());
            }
            if (m_hwndStatus)
            {
                ::ShowWindow(m_hwndStatus, SW_SHOW);
            }
            if (m_hwndStatus)
            {
                ::UpdateWindow(m_hwndStatus);
            }
            if (m_hwndStatus)
            {
                ::SetDlgItemInt(m_hwndStatus, IDC_PORT, m_proxyport, FALSE);
            }

            DWORD threadID;
            if (ThreadSocketTimeout)
            {
                havetobekilled = false; //force SocketTimeout thread to quit
                ::WaitForSingleObject(ThreadSocketTimeout, 5000);
                ::CloseHandle(ThreadSocketTimeout);
                ThreadSocketTimeout = nullptr;
            }
            ThreadSocketTimeout = ::CreateThread(nullptr, 0, SocketTimeout, (LPVOID)&m_sock, 0, &threadID);
            res = connect(m_sock, (LPSOCKADDR)&Ipv4Addr, sizeof(Ipv4Addr));

            if (res == SOCKET_ERROR)
            {
                if (m_hwndStatus)
                {
                    ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L48.data());
                }
                throw WarningException(sz_L48.data(), IDS_L48);
            }

            vnclog.Print(0, _T("Connected to %s port %d\n"), m_proxyhost.data(), m_proxyport);
            if (m_hwndStatus)
            {
                ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L49.data());
            }
            if (m_hwndStatus)
            {
                ::SetDlgItemTextW(m_hwndStatus, IDC_VNCSERVER, m_proxyhost.data());
            }
            if (m_hwndStatus)
            {
                ::ShowWindow(m_hwndStatus, SW_SHOW);
            }
            if (m_hwndStatus)
            {
                ::UpdateWindow(m_hwndStatus);
            }
        }
    }
    else
    {
        struct sockaddr_in thataddr;
        int res;
        if (!m_opts->m_NoStatus && !m_hwndStatus)
        {
            GTGBS_ShowConnectWindow();
        }

        m_sock = socket(PF_INET, SOCK_STREAM, 0);
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L43.data());
        }
        if (m_sock == INVALID_SOCKET)
        {
            if (m_hwndStatus)
            {
                ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L44.data());
            }
            throw WarningException(sz_L44.data());
        }


        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L45.data());
        }
        if (m_hwndStatus)
        {
            ::UpdateWindow(m_hwndStatus);
        }

        // The host may be specified as a dotted address "a.b.c.d"
        // Try that first
        std::array<char, 250U> _mproxyA;
        ::WideCharToMultiByte(CP_UTF8, 0, m_proxyhost.data(), -1, _mproxyA.data(), 250, nullptr, nullptr);
        thataddr.sin_addr.s_addr = inet_addr(_mproxyA.data());

        // If it wasn't one of those, do gethostbyname
        if (thataddr.sin_addr.s_addr == INADDR_NONE)
        {
            LPHOSTENT lphost;
            lphost = gethostbyname(_mproxyA.data());

            if (lphost == nullptr)
            {
                //if(myDialog!=0)DestroyWindow(myDialog);
                ::SetEvent(KillEvent);
                if (m_hwndStatus)
                {
                    ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L46.data());
                }
                throw WarningException(sz_L46.data());
            };
            thataddr.sin_addr.s_addr = ((LPIN_ADDR)lphost->h_addr)->s_addr;
        };

        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L47.data());
        }
        if (m_hwndStatus)
        {
            ::ShowWindow(m_hwndStatus, SW_SHOW);
        }
        if (m_hwndStatus)
        {
            ::UpdateWindow(m_hwndStatus);
        }
        if (m_hwndStatus)
        {
            ::SetDlgItemInt(m_hwndStatus, IDC_PORT, m_proxyport, FALSE);
        }
        thataddr.sin_family = AF_INET;
        thataddr.sin_port = htons(m_proxyport);

        DWORD threadID;
        if (ThreadSocketTimeout)
        {
            havetobekilled = false; //force SocketTimeout thread to quit
            ::WaitForSingleObject(ThreadSocketTimeout, 5000);
            ::CloseHandle(ThreadSocketTimeout);
            ThreadSocketTimeout = nullptr;
        }
        ThreadSocketTimeout = ::CreateThread(nullptr, 0, SocketTimeout, (LPVOID)&m_sock, 0, &threadID);

        res = connect(m_sock, (LPSOCKADDR)&thataddr, sizeof(thataddr));
        if (res == SOCKET_ERROR)
        {
            if (m_hwndStatus)
            {
                ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L48.data());
            }
            throw WarningException(sz_L48.data(), IDS_L48);
        }
        vnclog.Print(0, _T("Connected to %s port %d\n"), m_proxyhost.data(), m_proxyport);
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L49.data());
        }
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_VNCSERVER, m_proxyhost.data());
        }
        if (m_hwndStatus)
        {
            ::ShowWindow(m_hwndStatus, SW_SHOW);
        }
        if (m_hwndStatus)
        {
            ::UpdateWindow(m_hwndStatus);
        }
    }
}

void ClientConnection::SetSocketOptions()
{
    // Disable Nagle's algorithm
    BOOL nodelayval = TRUE;
    if (setsockopt(m_sock, IPPROTO_TCP, TCP_NODELAY, (const char*)&nodelayval, sizeof(BOOL)))
    {
        throw WarningException(sz_L50.data());
    }

    // adzm 2010-10
    if (fis)
    {
        delete fis;
        fis = nullptr;
    }
    fis = new rdr::FdInStream(m_sock);
    fis->SetDSMMode(m_pDSMPlugin->IsEnabled()); // sf@2003 - Special DSM mode for ZRLE encoding
}

void ClientConnection::NegotiateProtocolVersion()
{
    rfbProtocolVersionMsg pv;

    /* if the connection is immediately closed, don't report anything, so
        that pmw's monitor can make test connections */

    bool fNotEncrypted{ false };
    if (m_hwndStatus)
    {
        ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L89.data());
    }
    if (m_hwndStatus)
    {
        ::UpdateWindow(m_hwndStatus);
    }
    try
    {
        //ReadExact(pv, sz_rfbProtocolVersionMsg);
        //adzm 2009-06-21
        ReadExactProtocolVersion(pv, sz_rfbProtocolVersionMsg, fNotEncrypted);
    }
    //adzm 2009-07-05
    catch (rdr::EndOfStream& c)
    {
        ::SetEvent(KillEvent);
        vnclog.Print(0, _T("Error reading protocol version: %s\n"), c.str());
        if (!Pressed_Cancel)
        {
            if (m_fUsePlugin && (m_pIntegratedPluginInterface == nullptr))
            {
                throw WarningException(
                    L"Connection failed - Error reading Protocol Version\r\n\r\n"
                    L"Possible causes:\r\n"
                    L"- You've forgotten to select a DSMPlugin and the Server uses a DSMPlugin\r\n"
                    L"- The selected DSMPlugin is not compatible with the one running on the Server\r\n"
                    L"- The selected DSMPlugin is not correctly configured (also possibly on the Server)\r\n"
                    L"- The password you've possibly entered is incorrect\r\n"
                    L"- Another viewer using a DSMPlugin is already connected to the Server (more than one is forbidden)\r\n",
                    1003);
            }
            else if (!m_opts->m_fAutoAcceptNoDSM && !m_opts->m_HideEndOfStreamError)
            {
                throw WarningException(L"Connection failed - End of Stream\r\n\r\n"
                                       L"Possible causes:\r\r"
                                       L"- Another user is already listening on this ID\r\n"
                                       L"- Bad connection\r\n",
                                       1004);
            }
        }
        std::array<wchar_t, 256U> c_str_wide;
        ::MultiByteToWideChar(CP_UTF8, 0, c.str(), -1, c_str_wide.data(), 256);
        QuietException_helper(c_str_wide.data());
    }
    catch (Exception& c)
    {
        ::SetEvent(KillEvent);
        vnclog.Print(0, _T("Error reading protocol version: %s\n"), c.GetInfo());
        if (!Pressed_Cancel)
        {
            if (m_fUsePlugin && (m_pIntegratedPluginInterface == nullptr))
            {
                throw WarningException(
                    L"Connection failed - Error reading Protocol Version\r\n\n\r"
                    L"Possible causes:\r\r"
                    L"- You've forgotten to select a DSMPlugin and the Server uses a DSMPlugin\r\n"
                    L"- The selected DSMPlugin is not compatible with the one running on the Server\r\n"
                    L"- The selected DSMPlugin is not correctly configured (also possibly on the Server)\r\n"
                    L"- The password you've possibly entered is incorrect\r\n"
                    L"- Another viewer using a DSMPlugin is already connected to the Server (more than one is forbidden)\r\n"

                );
            }
            else
            {
                throw WarningException(L"Connection failed - Error reading Protocol Version\r\n\r\n"
                                       L"Possible causes:\r\r"
                                       L"- You've forgotten to select a DSMPlugin and the Server uses a DSMPlugin\r\n"
                                       L"- Viewer and Server are not compatible (they use different RFB protocols)\r\n"
                                       L"- Bad connection\r\n",
                                       1004);
            }
        }

        QuietException_helper(c.GetInfo());
    }

    pv[sz_rfbProtocolVersionMsg] = 0;

    //adzm 2009-06-21 - warn if we are trying to connect to an unencrypted server. but still allow it if desired.
    //adzm 2010-05-10
    //1096 !m_pIntegratedPluginInterface is NEEDED
    if (m_fUsePlugin && fNotEncrypted && !m_pIntegratedPluginInterface)
    {
        //adzm 2010-05-12
        if (m_opts->m_fRequireEncryption)
        {
            throw WarningException(L"The insecure connection was refused.");
        }
        else
        {
            //SetSocketOptions / fDSMMode?
            m_fUsePlugin = false;

            //adzm - 2009-06-21 - I don't set the plugin to be disabled here, just rely on m_fUsePlugin.

            //adzm - 2009-06-21
            if (m_pPluginInterface)
            {
                delete m_pPluginInterface;
                m_pPluginInterface = nullptr;
                //adzm 2010-05-10
                m_pIntegratedPluginInterface = nullptr;
            }

            //adzm 2009-07-19 - Auto-accept the connection if it is unencrypted if that option is specified
            if (!m_opts->m_fAutoAcceptNoDSM)
            {
                BOOL bCheckboxChecked;
                bool yes = yesnoUVNCMessageBox(m_hInstResDLL, m_hwndMain, str50275.data(), str50276.data(), str50277.data(),
                                               str50278.data(), str50279.data(), bCheckboxChecked);
                if (!yes)
                {
                    throw WarningException(L"You refused the insecure connection.");
                }
            }
        }
    }

    /*
    // sf@2005 - Cleanup scrambled chars before parsing -> Restore original RFB protocol header first chars
    if (m_fUsePlugin)
    {
        pv[0] = rfbProtocolVersionFormat[0];
        pv[1] = rfbProtocolVersionFormat[1];
        pv[2] = rfbProtocolVersionFormat[2];
        pv[3] = rfbProtocolVersionFormat[3];
    }
    */

    if (sscanf_s(pv, rfbProtocolVersionFormat, &m_majorVersion, &m_minorVersion) != 2)
    {
        ::SetEvent(KillEvent);
        if (m_fUsePlugin && (m_pIntegratedPluginInterface == nullptr))
        {
            throw WarningException(
                L"Connection failed - Invalid protocol !\r\n\r\n"
                L"Possible causes:\r\r"
                L"- You've forgotten to select a DSMPlugin and the Server uses a DSMPlugin\r\n"
                L"- The selected DSMPlugin is not compatible with the one running on the Server\r\n"
                L"- The selected DSMPlugin is not correctly configured (also possibly on the Server)\r\n"
                L"- The password you've possibly entered is incorrect\r\n"
                L"- Another viewer using a DSMPlugin is already connected to the Server (more than one is forbidden)\r\n");
        }
        else
        {
            throw WarningException(L"Connection failed - Invalid protocol !\r\n\r\n"
                                   L"Possible causes:\r\r"
                                   L"- You've forgotten to select a DSMPlugin and the Server uses a DSMPlugin\r\n"
                                   L"- Viewer and Server are not compatible (they use different RFB protocols)\r\n");
        }
    }

    vnclog.Print(0, _T("RFB server supports protocol version %d.%d\n"), m_majorVersion, m_minorVersion);

    // UltraVNC specific functionnalities
    // - MS-Logon
    // - File Transfer (TODO: change Minor version in next eSVNC release so it's compatible with Ultra)
    // Minor = 4 means that server supports File Transfer and requires MS-Logon
    // Minor = 6 means that server support File Transfer and requires normal VNC login
    if (m_minorVersion == 4)
    {
        m_ms_logon_I_legacy = true;
        m_fServerKnowsFileTransfer = true;
    }
    else if (m_minorVersion == 6) // 6 because 5 already used in TightVNC Viewer for some reason
    {
        m_fServerKnowsFileTransfer = true;
    }
    else if (m_minorVersion == 7) // adzm 2010-09 - RFB 3.8
    {
        // adzm2010-10 - RFB3.8 - m_fServerKnowsFileTransfer set during rfbUltraVNC auth
    }
    else if (m_minorVersion == 8) // adzm 2010-09 - RFB 3.8
    {
        // adzm2010-10 - RFB3.8 - m_fServerKnowsFileTransfer set during rfbUltraVNC auth
    }
    // Added for SC so we can do something before actual data transfer start
    else if (m_minorVersion == 14)
    {
        m_ms_logon_I_legacy = true;
        m_fServerKnowsFileTransfer = true;
    }
    else if (m_minorVersion == 16)
    {
        m_fServerKnowsFileTransfer = true;
    }
    else if (m_minorVersion == 18) // adzm 2010-09 - RFB 3.8
    {
        m_fServerKnowsFileTransfer = true;
    }

    else if ((m_majorVersion == 3) && (m_minorVersion < 3))
    {
        /* if server is 3.2 we can't use the new authentication */
        vnclog.Print(0, _T("Can't use IDEA authentication\n"));
        /* This will be reported later if authentication is requested*/
    }
    else if ((m_majorVersion == 3) && (m_minorVersion == 3))
    {
        /* if server is 3.2 we can't use the new authentication */
        vnclog.Print(0, _T("RFB version 3.3, Legacy \n"));
        /* This will be reported later if authentication is requested*/
    }
    else
    {
        /* any other server version, just tell the server what we want */
        m_majorVersion = rfbProtocolMajorVersion;
        m_minorVersion = rfbProtocolMinorVersion; // always 4 for Ultra Viewer
    }

    ::sprintf_s(pv, rfbProtocolVersionFormat, m_majorVersion, m_minorVersion);
    if (m_Is_Listening)
    {
        std::array<wchar_t, MAX_PATH> szFileName;
        if (::GetModuleFileNameW(nullptr, szFileName.data(), szFileName.size()))
        {
            wchar_t* p = std::wcsrchr(szFileName.data(), L'\\');
            if (p != nullptr)
            {
                *p = L'\0';
                ::wcscat_s(szFileName.data(), szFileName.size(), L"\\sound.wav");
                if (::GetFileAttributesW(szFileName.data()) != INVALID_FILE_ATTRIBUTES)
                {
                    ::PlaySoundW(szFileName.data(), nullptr, SND_ASYNC);
                }
            }
        }
    }

    WriteExact(pv, sz_rfbProtocolVersionMsg);
    if ((m_minorVersion == 14) || (m_minorVersion == 16) || (m_minorVersion == 18)) // adzm 2010-09
    {
        int size;
        ReadExact((char*)&size, sizeof(int));
        std::array<char, 1025U> mytext; //10k
        //block
        if ((size < 0) || (size > 1024))
        {
            throw WarningException(L"Buffer too big, ");
        }

        ReadExact(mytext.data(), size);
        mytext[size] = 0;

        //adzm 2009-06-21 - auto-accept if specified
        if (!m_opts->m_fAutoAcceptIncoming)
        {
            BOOL bCheckboxChecked;
            {
                std::array<wchar_t, 256U> _mytextW;
                ::MultiByteToWideChar(CP_UTF8, 0, mytext.data(), -1, _mytextW.data(), 256);
                int yes = yesnoUVNCMessageBox(m_hInstResDLL, m_hwndMain, str50282.data(), _mytextW.data(), str50280.data(),
                                              str50281.data(), L"", bCheckboxChecked);
                if (!yes)
                {
                    int nummer{ 0 };
                    WriteExact((char*)&nummer, sizeof(int));
                    throw WarningException(L"You refused the connection");
                }
                else
                {
                    int nummer{ 1 };
                    WriteExact((char*)&nummer, sizeof(int));
                }
            }
        }
        else
        {
            int nummer{ 1 };
            WriteExact((char*)&nummer, sizeof(int));
        }

        m_minorVersion -= 10;
    }

    vnclog.Print(0, _T("Connected to RFB server, using protocol version %d.%d\n"), rfbProtocolMajorVersion, m_minorVersion);

    if ((m_minorVersion >= 7) && m_pIntegratedPluginInterface)
    {
        m_fPluginStreamingIn = true;
        m_fPluginStreamingOut = true;
    }
}

void ClientConnection::NegotiateProxy()
{
    rfbProtocolVersionMsg pv;

    /* if the connection is immediately closed, don't report anything, so
        that pmw's monitor can make test connections */

    if (m_hwndStatus)
    {
        ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L89.data());
    }
    try
    {
        ReadExactProxy(pv, sz_rfbProtocolVersionMsg);
    }
    catch (Exception& c)
    {
        vnclog.Print(0, _T("Error reading protocol version: %s\n"), c.GetInfo());
        if (m_fUsePlugin)
        {
            throw WarningException(
                L"Proxy Connection failed - Error reading Protocol Version\r\n\n\r"
                L"Possible causes:\r\r"
                L"- You've forgotten to select a DSMPlugin and the Server uses a DSMPlugin\r\n"
                L"- The selected DSMPlugin is not compatible with the one running on the Server\r\n"
                L"- The selected DSMPlugin is not correctly configured (also possibly on the Server)\r\n"
                L"- The password you've possibly entered is incorrect\r\n"
                L"- Another viewer using a DSMPlugin is already connected to the Server (more than one is forbidden)\r\n");
        }
        else
        {
            throw WarningException(L"Proxy Connection failed - Error reading Protocol Version\r\n\n\r"
                                   L"Possible causes:\r\r"
                                   L"- You've forgotten to select a DSMPlugin and the Server uses a DSMPlugin\r\n"
                                   L"- Viewer and Server are not compatible (they use different RFB protocols)\r\n"
                                   L"- Bad connection\r\n");
        }
    }

    pv[sz_rfbProtocolVersionMsg] = 0;

    /*
    // sf@2005 - Cleanup scrambled chars before parsing -> Restore original RFB protocol header first chars
    if (m_fUsePlugin)
    {
        pv[0] = rfbProtocolVersionFormat[0];
        pv[1] = rfbProtocolVersionFormat[1];
        pv[2] = rfbProtocolVersionFormat[2];
        pv[3] = rfbProtocolVersionFormat[3];
    }
    */

    if (sscanf_s(pv, rfbProtocolVersionFormat, &m_majorVersion, &m_minorVersion) != 2)
    {
        if (m_fUsePlugin)
        {
            throw WarningException(
                L"Proxy Connection failed - Invalid protocol !\r\n\r\n"
                L"Possible causes:\r\r"
                L"- You've forgotten to select a DSMPlugin and the Server uses a DSMPlugin\r\n"
                L"- The selected DSMPlugin is not compatible with the one running on the Server\r\n"
                L"- The selected DSMPlugin is not correctly configured (also possibly on the Server)\r\n"
                L"- The password you've possibly entered is incorrect\r\n"
                L"- Another viewer using a DSMPlugin is already connected to the Server (more than one is forbidden)\r\n");
        }
        else
        {
            throw WarningException(L"Proxy Connection failed - Invalid protocol !\r\n\r\n"
                                   L"Possible causes:\r\r"
                                   L"- You've forgotten to select a DSMPlugin and the Server uses a DSMPlugin\r\n"
                                   L"- Viewer and Server are not compatible (they use different RFB protocols)\r\n");
        }
    }

    vnclog.Print(0, _T("Connected to proxy \n"), m_majorVersion, m_minorVersion);

    if ((m_majorVersion == 0) && (m_minorVersion == 0))
    {
        std::array<TCHAR, MAX_HOST_NAME_LEN> tmphost;
        std::array<TCHAR, 256U> tmphost2;
        //adzm 2010-09
        ::ZeroMemory(tmphost.data(), sizeof(tmphost));
        ::ZeroMemory(tmphost2.data(), sizeof(tmphost2));
        ::_tcscpy_s(tmphost.data(), tmphost.size(), m_host.data());
        if (::_tcscmp(tmphost.data(), _T("")) != 0)
        {
            ::_tcscat_s(tmphost.data(), tmphost.size(), _T(":"));
            ::_tcscat_s(tmphost.data(), tmphost.size(), _itow(m_port, tmphost2.data(), 10));
        }
        {
            std::array<char, MAX_HOST_NAME_LEN> _tmpA{ 0 };
            ::WideCharToMultiByte(CP_UTF8, 0, tmphost.data(), -1, _tmpA.data(), _tmpA.size(), nullptr, nullptr);
            WriteExactProxy(_tmpA.data(), _tmpA.size());
        }

        vnclog.Print(0, _T("Connected to RFB server, using protocol version %d.%d\n"), rfbProtocolMajorVersion, m_minorVersion);
    }
}

void ClientConnection::Authenticate(std::vector<CARD32>& current_auth)
{
    // The TCP connect and protocol negotiation succeeded; from here on a
    // failure means authentication failed, which is the only case the
    // initial-connect retry loop reconnects for (password re-entry).
    m_bReachedAuth = true;
    if (current_auth.size() > 5)
    {
        vnclog.Print(0, _T("Cannot layer more than two authentication schemes\n"));
        throw ErrorException(L"Cannot layer more than two authentication schemes\n");
    }

    CARD32 authScheme = rfbInvalidAuth;
    CARD32 authResult = 0;
    CARD32 reasonLen = 0;

    // adzm 2010-09
    if (m_minorVersion < 7)
    {
        ReadExact((char*)&authScheme, sizeof(authScheme));
        authScheme = Swap32IfLE(authScheme);

        // adzm 2010-10 - TRanslate legacy constants into new 3.8-era constants
        switch (authScheme)
        {
        case rfbLegacy_SecureVNCPlugin:
            authScheme = rfbUltraVNC_SecureVNCPluginAuth_new;
            break;
        case rfbLegacy_MsLogon:
            authScheme = rfbUltraVNC_MsLogonIIAuth;
            break;
        }
    }
    else
    {
        CARD8 authAllowedLength = 0;
        ReadExact((char*)&authAllowedLength, sizeof(authAllowedLength));
        if (authAllowedLength == 0)
        {
            authScheme = rfbConnFailed;
        }
        else
        {
            std::array<CARD8, 256U> authAllowed;
            ReadExact((char*)authAllowed.data(), authAllowedLength);

            std::vector<CARD8> auth_supported;
            for (int i{ 0 }; i < authAllowedLength; ++i)
            {
                if (std::find(current_auth.begin(), current_auth.end(), (CARD32)authAllowed[i]) != current_auth.end())
                {
                    // only once max per scheme
                    continue;
                }

                switch (authAllowed[i])
                {
                case rfbClientInitExtraMsgSupportNew:
                    brfbClientInitExtraMsgSupportNew = true;
                    break;
                case rfbClientInitExtraMsgSupport:
                case rfbUltraVNC:
                case rfbUltraVNC_SecureVNCPluginAuth:
                case rfbUltraVNC_SecureVNCPluginAuth_new:
                case rfbUltraVNC_SCPrompt: // adzm 2010-10
                case rfbUltraVNC_SessionSelect:
                case rfbUltraVNC_MsLogonIVAuth:
                case rfbUltraVNC_MsLogonIIIAuth:
                case rfbUltraVNC_MsLogonIIAuth:
                case rfbVeNCypt:
                case rfbRSAAES_256:
                case rfbRSAAES:
                case rfbRSAAESne_256:
                case rfbRSAAESne:
                case rfbAppleDH:
                case rfbXvpAuth:
                case rfbVncAuth:
                case rfbNoAuth:
                    auth_supported.push_back(authAllowed[i]);
                    break;
                }
            }

            if (!auth_supported.empty())
            {
                std::vector<CARD8> auth_priority;
                // If the user supplied a token, prefer native VeNCrypt TLS token auth.
                if (m_opts->m_fUseTokenTLS || (m_opts->m_token[0U] != '\0'))
                {
                    auth_priority.push_back(rfbVeNCypt);
                }
                auth_priority.push_back(rfbUltraVNC);
                auth_priority.push_back(rfbUltraVNC_SecureVNCPluginAuth_new);
                auth_priority.push_back(rfbUltraVNC_SecureVNCPluginAuth);
                auth_priority.push_back(rfbUltraVNC_SCPrompt); // adzm 2010-10
                auth_priority.push_back(rfbClientInitExtraMsgSupport);
                auth_priority.push_back(rfbUltraVNC_SessionSelect);
                auth_priority.push_back(rfbUltraVNC_MsLogonIVAuth);  // Prefer AEAD version
                auth_priority.push_back(rfbUltraVNC_MsLogonIIIAuth); // Prefer secure X25519 version
                auth_priority.push_back(rfbUltraVNC_MsLogonIIAuth);  // Fallback to legacy 31-bit DH
                if (!m_opts->m_fUseTokenTLS && (m_opts->m_token[0U] == '\0'))
                {
                    auth_priority.push_back(rfbVeNCypt);
                }
                auth_priority.push_back(rfbRSAAES_256);
                auth_priority.push_back(rfbRSAAES);
                auth_priority.push_back(rfbRSAAESne_256);
                auth_priority.push_back(rfbRSAAESne);
                auth_priority.push_back(rfbAppleDH);
                auth_priority.push_back(rfbXvpAuth);
                auth_priority.push_back(rfbVncAuth);
                auth_priority.push_back(rfbNoAuth);

                for (std::vector<CARD8>::iterator best_auth_it = auth_priority.begin(); best_auth_it != auth_priority.end();
                     ++best_auth_it)
                {
                    if (std::find(auth_supported.begin(), auth_supported.end(), (CARD32)(*best_auth_it)) != auth_supported.end())
                    {
                        authScheme = *best_auth_it;
                        break;
                    }
                }
            }

            if (authScheme == rfbInvalidAuth)
            {
                throw WarningException(L"No supported authentication methods!");
            }
            CARD8 authSchemeMsg = (CARD8)authScheme;
            WriteExact((char*)&authSchemeMsg, sizeof(authSchemeMsg));
            if (authScheme == rfbClientInitExtraMsgSupport)
            {
                rfbClientInitExtraMsg msg;
                std::size_t wlen = std::wcslen(m_opts->m_InfoMsg.data());
                if ((wlen > 0) && (wlen <= 127))
                { // Max 127 wchars = 254 bytes (textLength is CARD8)
                    msg.textLength = (CARD8)(wlen * sizeof(wchar_t));
                    WriteExact((char*)&msg, sz_rfbClientInitExtraMsg);
                    WriteExact((char*)m_opts->m_InfoMsg.data(), msg.textLength);
                }
                else
                {
                    msg.textLength = 0;
                    WriteExact((char*)&msg, sz_rfbClientInitExtraMsg);
                }
            }
        }
    }

    // Check if SecureVNC plugin is already active
    bool bSecureVNCPluginActive =
        std::find(current_auth.begin(), current_auth.end(), rfbUltraVNC_SecureVNCPluginAuth) != current_auth.end();
    if (!bSecureVNCPluginActive)
    {
        bSecureVNCPluginActive =
            std::find(current_auth.begin(), current_auth.end(), rfbUltraVNC_SecureVNCPluginAuth_new) != current_auth.end();
    }

    current_auth.push_back(authScheme);

    if (m_hwndStatus)
    {
        ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L90.data());
    }

    // If plugin is configured but server doesn't use it, handle unencrypted connection
    if (!bSecureVNCPluginActive && m_fUsePlugin && m_pIntegratedPluginInterface && (authScheme != rfbConnFailed) &&
        (authScheme != rfbUltraVNC_SecureVNCPluginAuth) && (authScheme != rfbUltraVNC_SecureVNCPluginAuth_new) &&
        (authScheme != rfbUltraVNC) && (authScheme != rfbClientInitExtraMsgSupport))
    {
        //adzm 2010-05-12
        if (m_opts->m_fRequireEncryption)
        {
            throw WarningException(L"The insecure connection was refused.");
        }
        else
        {
            m_fUsePlugin = false;

            //adzm - 2009-06-21
            if (m_pPluginInterface)
            {
                delete m_pPluginInterface;
                m_pPluginInterface = nullptr;
                //adzm 2010-05-10
                m_pIntegratedPluginInterface = nullptr;
            }

            //adzm 2009-07-19 - Auto-accept the connection if it is unencrypted if that option is specified
            if (!m_opts->m_fAutoAcceptNoDSM)
            {
                BOOL bCheckboxChecked;
                bool yes = yesnoUVNCMessageBox(m_hInstResDLL, m_hwndMain, str50275.data(), str50276.data(), str50277.data(),
                                               str50278.data(), str50279.data(), bCheckboxChecked);
                if (!yes)
                {
                    throw WarningException(L"You refused the insecure connection.");
                }
            }
        }
    }

    // Perform the actual authentication exchange based on the selected scheme
    switch (authScheme)
    {
    case rfbConnFailed:
        ReadExact((char*)&reasonLen, 4);
        reasonLen = Swap32IfLE(reasonLen);
        /* Security fix: validate reasonLen before addition to prevent UINT overflow */
        if (reasonLen > 4095)
        { /* 4KB max for error text - more than enough for any message */
            throw ErrorException(sz_L70.data());
        }
        CheckBufferSize(reasonLen + 1);
        ReadString(m_netbuf, reasonLen);
        vnclog.Print(0, _T("Connection failed: %hs\n"), m_netbuf);
        {
            std::vector<wchar_t> _wnetbuf2(reasonLen + 1);
            ::MultiByteToWideChar(CP_ACP, 0, m_netbuf, -1, _wnetbuf2.data(), static_cast<int>(_wnetbuf2.size()));
            throw WarningException(_wnetbuf2.data());
        }
        break;
    case rfbNoAuth:
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L92.data());
        }
        vnclog.Print(0, _T("No authentication needed\n"));
        {
            BOOL bCheckboxChecked;
            if (!m_Is_Listening && !m_pApp->m_options.m_AllowUntrustedServers &&
                (yesnoUVNCMessageBox(m_hInstResDLL, m_hwndMain, str50286.data(), str50283.data(), str50284.data(), str50285.data(),
                                     str50279.data(), bCheckboxChecked) == false))
            {
                throw WarningException(L"You refused a untrusted server.");
            }
            if (bCheckboxChecked)
            {
                SaveAllowUntrustedServers();
            }

            if (m_minorVersion < 8)
            {
                current_auth.push_back(authScheme);
                return;
            }
        }
        break;
    case rfbUltraVNC:
        new_ultra_server = true;
        m_fServerKnowsFileTransfer = true;
        break;
    case rfbClientInitExtraMsgSupport:
        break;
    case rfbVncAuth:
        AuthVnc();
        break;
    case rfbUltraVNC_MsLogonIAuth:
        m_ms_logon_I_legacy = true;
        AuthMsLogonI();
        break;
    case rfbUltraVNC_MsLogonIIAuth:
        vnclog.Print(0, _T("WARNING: Using legacy MS-Logon II (31-bit DH) - upgrade server for MS-Logon III\n"));
        if (!m_pIntegratedPluginInterface)
        {
            vnclog.Print(0, _T("WARNING: Session data is UNENCRYPTED - use RSA-AES plugin for sensitive environments\n"));
        }
        AuthMsLogonII();
        break;
    case rfbUltraVNC_MsLogonIIIAuth:
        vnclog.Print(0, _T("Using secure MS-Logon III (X25519)\n"));
        if (!m_pIntegratedPluginInterface)
        {
            vnclog.Print(0, _T("WARNING: MS-Logon III secures authentication, but VNC session data is UNENCRYPTED\n"));
            vnclog.Print(0, _T("         Use RSA-AES plugin for full session encryption on untrusted networks\n"));
        }
        AuthMsLogonIII();
        break;
    case rfbUltraVNC_MsLogonIVAuth:
        vnclog.Print(0, _T("Using secure MS-Logon IV (X25519 + XChaCha20-Poly1305)\n"));
        if (!m_pIntegratedPluginInterface)
        {
            vnclog.Print(0, _T("WARNING: MS-Logon IV secures authentication, but VNC session data is UNENCRYPTED\n"));
            vnclog.Print(0, _T("         Use RSA-AES plugin for full session encryption on untrusted networks\n"));
        }
        AuthMsLogonIV();
        break;
    case rfbUltraVNC_SecureVNCPluginAuth:
        if (bSecureVNCPluginActive)
        {
            vnclog.Print(0, _T("Cannot layer multiple SecureVNC plugin authentication schemes\n"), authScheme);
            throw WarningException(L"Cannot layer multiple SecureVNC plugin authentication schemes\n");
        }
        AuthSecureVNCPlugin_old();
        break;
    case rfbUltraVNC_SecureVNCPluginAuth_new:
        if (bSecureVNCPluginActive)
        {
            vnclog.Print(0, _T("Cannot layer multiple SecureVNC plugin authentication schemes\n"), authScheme);
            throw WarningException(L"Cannot layer multiple SecureVNC plugin authentication schemes\n");
        }
        AuthSecureVNCPlugin();
        break;
    case rfbUltraVNC_SCPrompt:
        AuthSCPrompt();
        break;
    case rfbUltraVNC_SessionSelect:
        AuthSessionSelect();
        break;
    case rfbRSAAES:
        AuthRSAAES(128, true);
        break;
    case rfbRSAAES_256:
        AuthRSAAES(256, true);
        break;
    case rfbRSAAESne:
        AuthRSAAES(128, false);
        break;
    case rfbRSAAESne_256:
        AuthRSAAES(256, false);
        break;
    case rfbVeNCypt:
        AuthVeNCrypt();
        break;
    case rfbAppleDH:
        vnclog.Print(0, _T("Using AppleDH authentication (macOS Screen Sharing)\n"));
        if (!m_pIntegratedPluginInterface)
        {
            vnclog.Print(0, _T("WARNING: AppleDH protects credentials only - session data is UNENCRYPTED\n"));
        }
        AuthAppleDH();
        break;
    case rfbXvpAuth:
        vnclog.Print(0, _T("Using xvp authentication (Xen VNC Proxy)\n"));
        if (!m_pIntegratedPluginInterface)
        {
            vnclog.Print(0, _T("WARNING: xvp authentication is unencrypted - session data is plaintext\n"));
        }
        AuthXvp();
        break;
    default:
        vnclog.Print(0, _T("Unknown authentication scheme: %d\n"), static_cast<int>(authScheme));
        throw ErrorException(L"Unknown authentication scheme");
        break;
    }

    // Read the authentication response
    ReadExact((char*)&authResult, sizeof(authResult));
    authResult = Swap32IfLE(authResult);

    if (m_pIntegratedPluginInterface && (authScheme == rfbUltraVNC_SecureVNCPluginAuth))
    {
        m_pIntegratedPluginInterface->SetHandshakeComplete();
        {
            std::array<wchar_t, 256U> _wdcs;
            ::MultiByteToWideChar(CP_UTF8, 0, m_pIntegratedPluginInterface->DescribeCurrentSettings(), -1, _wdcs.data(), 256);
            if (m_hwndStatus)
            {
                ::SetDlgItemTextW(m_hwndStatus, IDC_PLUGIN_STATUS, _wdcs.data());
            }
        }
    }

    switch (authResult)
    {
    case rfbVncAuthOK:
        if (m_hwndStatus)
        {
            vnclog.Print(0, _T("VNC authentication succeeded\n"));
        }
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L55.data());
        }

        g_passwordfailed = false;

        // The versioned subtype-300 request asks for a session-token response.
        if ((authScheme == rfbVeNCypt) && ((m_lastVeNCryptSubType & 0xFFFF) == secTypeTokenTLS))
        {
            std::array<std::uint8_t, 3U> response{};
            ReadExact((char*)response.data(), sizeof(response));
            std::uint16_t tokenLen = (static_cast<std::uint16_t>(response[1U]) << 8) | response[2U];
            if ((response[0U] & uvncTokenResponseSession) && (tokenLen > 0) && (tokenLen <= 64))
            {
                ReadExact(m_opts->m_sessionToken.data(), tokenLen);
                m_opts->m_sessionToken[tokenLen] = '\0';
                vnclog.Print(0, _T("VeNCrypt: received %u-byte session token\n"), static_cast<unsigned>(tokenLen));
            }
            else
            {
                m_opts->m_sessionToken[0U] = '\0';
            }
        }
        break;
    case rfbVncAuthFailed:
    case rfbVncAuthFailedEx:
        vnclog.Print(0, _T("VNC authentication failed!"));
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L56.data());
        }

        // If a cached session token was rejected, clear it so the next reconnect
        // prompts for a fresh primary token.
        if ((authScheme == rfbVeNCypt) && ((m_lastVeNCryptSubType & 0xFFFF) == secTypeTokenTLS) &&
            ((m_lastVeNCryptSubType & 0x80000000) != 0))
        {
            m_opts->m_sessionToken[0U] = '\0';
            vnclog.Print(0, _T("VeNCrypt: session token rejected, cleared for next reconnect\n"));
        }

        if (m_usedSavedVncPassword)
        {
            std::array<wchar_t, 512U> msg;
            ::_snwprintf_s(
                msg.data(), msg.size(), _TRUNCATE,
                L"Authentication failed for %s:%d.\n\nDo you want to remove the saved credentials from Credential Manager?",
                m_host.data(), m_port);
            if (::MessageBoxW(m_hwndMain, msg.data(), L"UltraVNC Viewer - Authentication",
                              MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES)
            {
                CredentialManager::DeleteVncPassword(m_host.data(), m_port);
                CredentialManager::DeleteMsLogonPassword(m_host.data(), m_port);
                vnclog.Print(0, _T("Removed saved credentials from Credential Manager for %s:%d\n"), m_host.data(), m_port);
            }
        }

        if ((m_minorVersion >= 7) || (authResult == rfbVncAuthFailedEx))
        {
            vnclog.Print(0, _T("VNC authentication failed! Extended information available."));
            //adzm 2010-05-11 - Send an explanatory message for the failure (if any)
            ReadExact((char*)&reasonLen, 4);
            reasonLen = Swap32IfLE(reasonLen);

            /* Security fix: validate reasonLen before addition to prevent UINT overflow */
            if (reasonLen > 4095)
            { /* 4KB max for error text */
                throw ErrorException(sz_L70.data());
            }
            CheckBufferSize(reasonLen + 1);
            ReadString(m_netbuf, reasonLen);

            vnclog.Print(0, _T("VNC authentication failed! Extended information: %hs\n"), m_netbuf);
            std::vector<wchar_t> _wnetbuf(reasonLen + 1);
            ::MultiByteToWideChar(CP_ACP, 0, m_netbuf, -1, _wnetbuf.data(), static_cast<int>(_wnetbuf.size()));
            if (m_hwndStatus)
            {
                ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, _wnetbuf.data());
            }
            throw WarningException(_wnetbuf.data());
        }
        else
        {
            vnclog.Print(0, _T("VNC authentication failed!"));
            ::SetEvent(KillEvent);
            throw WarningException(sz_L57.data(), IDS_L57);
        }
        break;
    case rfbVncAuthTooMany:
        ::SetEvent(KillEvent);
        throw WarningException(sz_L58.data());
        break;
    case rfbLegacy_MsLogon:
        if (m_minorVersion >= 7)
        {
            vnclog.Print(0, _T("Invalid auth response for protocol version.\n"));
            throw ErrorException(L"Invalid auth response");
        }
        if ((authScheme != rfbUltraVNC_SecureVNCPluginAuth) || !m_pIntegratedPluginInterface)
        {
            vnclog.Print(0, _T("Invalid auth continue response for auth scheme.\n"));
            throw ErrorException(L"Invalid auth continue response for auth scheme");
        }
        //adzm 2010-05-10
        AuthMsLogonII();
        break;
    case rfbVncAuthContinue:
        if (m_minorVersion < 7)
        {
            vnclog.Print(0, _T("Invalid auth continue response for protocol version.\n"));
            throw ErrorException(L"Invalid auth continue response");
        }
        if (current_auth.size() > 5)
        { // arbitrary
            vnclog.Print(0, _T("Cannot layer more than six authentication schemes\n"), authScheme);
            throw ErrorException(L"Cannot layer more than six authentication schemes\n");
        }
        Authenticate(current_auth);
        break;
    default:
        vnclog.Print(0, _T("Unknown VNC authentication result: %d\n"), static_cast<int>(authResult));
        //				if (flash) {flash->Killflash();}
        throw ErrorException(sz_L59.data(), IDS_L59);
        break;
    }

    return;
}

void ClientConnection::AuthSecureVNCPlugin()
{
    if (m_pIntegratedPluginInterface == nullptr)
    {
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS,
                              L"SecureVNC Plugin authentication failed (SecureVNC Plugin interface available)");
        }
        ::SetEvent(KillEvent);
        throw ErrorException(L"SecureVNC Plugin authentication failed (no plugin interface available)");
    }

    std::array<char, 256U> passwd;
    passwd[0U] = '\0';

    if (std::strlen(m_clearPasswd.data()) > 0)
    {
        ::strcpy_s(passwd.data(), 256, m_clearPasswd.data());
    }
    else if (std::strlen((const char*)m_encPasswd.data()) > 0)
    {
        char* pw = vncDecryptPasswd(m_encPasswd.data());
        ::strcpy_s(passwd.data(), passwd.size(), pw);
        std::free(pw);
    }
    m_pIntegratedPluginInterface->SetPasswordData(nullptr, 0);

    int nSequenceNumber{ 0 };
    bool bExpectChallenge{ true };
    bool bTriedNoPassword{ false };
    bool bSuccess{ false };
    bool bCancel{ false };
    char passphraseused{ 0 };
    do
    {
        WORD wChallengeLength{ 0U };

        ReadExact((char*)&wChallengeLength, sizeof(wChallengeLength));

        BYTE* pChallengeData = new BYTE[wChallengeLength];

        ReadExact((char*)pChallengeData, wChallengeLength);
        ReadExact(&passphraseused, 1);

        bool bPasswordOK{ false };
        bool bPassphraseRequired{ false };
        bSuccess = false;
        int counter{ 0 };
        do
        {
            bSuccess = m_pIntegratedPluginInterface->HandleChallenge(pChallengeData, wChallengeLength, nSequenceNumber, bPasswordOK,
                                                                     bPassphraseRequired);
            if (bSuccess && !bPasswordOK)
            {
                if (!bTriedNoPassword && (std::strlen(passwd.data()) > 0))
                {
                    m_pIntegratedPluginInterface->SetPasswordData((const BYTE*)passwd.data(), std::strlen(passwd.data()));
                    bTriedNoPassword = true;
                }
            }
            ++counter;
            if (counter > 3)
            {
                bSuccess = false;
            }
        } while (bSuccess && !bPasswordOK && !bCancel);

        delete[] pChallengeData;

        if (bSuccess && !bCancel)
        {
            BYTE* pResponseData{ nullptr };
            int nResponseLength{ 0 };

            m_pIntegratedPluginInterface->GetResponse(pResponseData, nResponseLength, nSequenceNumber, bExpectChallenge);

            WORD wResponseLength = static_cast<WORD>(nResponseLength);

            WriteExact((char*)&wResponseLength, sizeof(wResponseLength));

            WriteExact((char*)pResponseData, nResponseLength);

            if (m_pIntegratedPluginInterface)
            {
                m_pIntegratedPluginInterface->SetHandshakeComplete();
                {
                    std::array<wchar_t, 256U> _wdcs3;
                    ::MultiByteToWideChar(CP_UTF8, 0, m_pIntegratedPluginInterface->DescribeCurrentSettings(), -1, _wdcs3.data(),
                                          256);
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextW(m_hwndStatus, IDC_PLUGIN_STATUS, _wdcs3.data());
                    }
                }
            }

            if (passphraseused != 2)
            {
                WORD lengt{ 0U };

                AuthDialog ad;
                //adzm 2010-05-12 - passphrase
                ad.m_bPassphraseMode = static_cast<bool>(passphraseused);
                bPassphraseRequired = static_cast<bool>(passphraseused);
                if (std::strlen(passwd.data()) > 0)
                {
                    //password was passed via commandline
                    lengt = static_cast<WORD>(std::strlen(passwd.data()));
                }
                else
                {
                    ad.SetStatusWindow(m_hwndStatus, m_opts->m_ClassName.data());
                    if (ad.DoDialog(dtPass, m_host.data(), m_port))
                    {
                        ::strncpy_s(passwd.data(), 256, ad.m_passwd.data(), 254);
                        if (!bPassphraseRequired && (std::strlen(passwd.data()) > 8))
                        {
                            passwd[8U] = '\0';
                        }
                        lengt = static_cast<WORD>(std::strlen(passwd.data()));
                    }
                    else
                    {
                        bCancel = true; // cancel
                    }
                }


                WriteExact((char*)&lengt, sizeof(lengt));
                WriteExact((char*)passwd.data(), lengt);
                vncEncryptPasswd(m_encPasswd.data(), passwd.data());
            }

            m_pIntegratedPluginInterface->FreeMemory(pResponseData);
        }

        ++nSequenceNumber;
    } while (bExpectChallenge && bSuccess);

    if (bCancel)
    {
        // cancelled
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, L"Authentication cancelled");
        }
        ::SetEvent(KillEvent);
        throw ErrorException(L"Authentication cancelled");
    }
    else if (!bSuccess)
    {
        // other failure
        std::array<wchar_t, 256U> _wles3;
        ::MultiByteToWideChar(CP_UTF8, 0, m_pIntegratedPluginInterface->GetLastErrorString(), -1, _wles3.data(), 256);
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, _wles3.data());
        }
        ::SetEvent(KillEvent);
        throw ErrorException(_wles3.data());
    }
}


void ClientConnection::AuthSecureVNCPlugin_old()
{
    if (!m_pIntegratedPluginInterface)
    {
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS,
                              L"SecureVNC Plugin authentication failed (SecureVNC Plugin interface available)");
        }
        ::SetEvent(KillEvent);
        throw ErrorException(L"SecureVNC Plugin authentication failed (no plugin interface available)");
    }

    std::array<char, 256U> passwd;
    passwd[0U] = '\0';

    if (std::strlen(m_clearPasswd.data()) > 0)
    {
        ::strcpy_s(passwd.data(), 256, m_clearPasswd.data());
    }
    else if (std::strlen((const char*)m_encPasswd.data()) > 0)
    {
        char* pw = vncDecryptPasswd(m_encPasswd.data());
        ::strcpy_s(passwd.data(), passwd.size(), pw);
        std::free(pw);
    }
    m_pIntegratedPluginInterface->SetPasswordData(nullptr, 0);

    int nSequenceNumber{ 0 };
    bool bExpectChallenge{ true };
    bool bTriedNoPassword{ false };
    bool bSuccess{ false };
    bool bCancel{ false };
    do
    {
        WORD wChallengeLength{ 0U };

        ReadExact((char*)&wChallengeLength, sizeof(wChallengeLength));

        BYTE* pChallengeData = new BYTE[wChallengeLength];

        ReadExact((char*)pChallengeData, wChallengeLength);

        bool bPasswordOK{ false };
        bool bPassphraseRequired{ false };
        bSuccess = false;
        do
        {
            bSuccess = m_pIntegratedPluginInterface->HandleChallenge(pChallengeData, wChallengeLength, nSequenceNumber, bPasswordOK,
                                                                     bPassphraseRequired);
            if (bSuccess && !bPasswordOK)
            {
                if (!bTriedNoPassword && (std::strlen(passwd.data()) > 0))
                {
                    m_pIntegratedPluginInterface->SetPasswordData((const BYTE*)passwd.data(), std::strlen(passwd.data()));
                    bTriedNoPassword = true;
                }
                else
                {
                    bTriedNoPassword = true;
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, L"WARNING: Server should be upgraded");
                    }
                    ::Sleep(3000);
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, L"Using the vncpasswd as encryption key");
                    }
                    ::Sleep(3000);
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, L"is not save. Password can be hacked!");
                    }
                    AuthDialog ad;
                    //adzm 2010-05-12 - passphrase
                    ad.m_bPassphraseMode = bPassphraseRequired;

                    if (ad.DoDialog(dtPassUpgrade, m_host.data(), m_port))
                    {
                        ::strncpy_s(passwd.data(), 256, ad.m_passwd.data(), 254);
                        if (!bPassphraseRequired && (std::strlen(passwd.data()) > 8))
                        {
                            passwd[8U] = '\0';
                        }

                        m_pIntegratedPluginInterface->SetPasswordData((const BYTE*)passwd.data(), std::strlen(passwd.data()));
                    }
                    else
                    {
                        bCancel = true; // cancel
                    }
                }
            }
        } while (bSuccess && !bPasswordOK && !bCancel);

        delete[] pChallengeData;

        if (bSuccess && !bCancel)
        {
            BYTE* pResponseData{ nullptr };
            int nResponseLength{ 0 };

            m_pIntegratedPluginInterface->GetResponse(pResponseData, nResponseLength, nSequenceNumber, bExpectChallenge);

            WORD wResponseLength = static_cast<WORD>(nResponseLength);

            WriteExact((char*)&wResponseLength, sizeof(wResponseLength));

            WriteExact((char*)pResponseData, nResponseLength);

            if (m_pIntegratedPluginInterface)
            {
                if (m_hwndStatus)
                {
                    ::SetDlgItemTextW(m_hwndStatus, IDC_PLUGIN_STATUS, L"Encryption initialized.");
                }
            }

            m_pIntegratedPluginInterface->FreeMemory(pResponseData);
        }

        ++nSequenceNumber;
    } while (bExpectChallenge && bSuccess);

    if (bCancel)
    {
        // cancelled
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, L"Authentication cancelled");
        }
        ::SetEvent(KillEvent);
        throw ErrorException(L"Authentication cancelled");
    }
    else if (!bSuccess)
    {
        // other failure
        std::array<wchar_t, 256U> _wles2;
        ::MultiByteToWideChar(CP_UTF8, 0, m_pIntegratedPluginInterface->GetLastErrorString(), -1, _wles2.data(), 256);
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_PLUGIN_STATUS, _wles2.data());
        }
        ::SetEvent(KillEvent);
        throw ErrorException(_wles2.data());
    }
}

// marscha@2006: Try to better hide the windows password.
// I know that this is no breakthrough in modern cryptography.
// It's just a patch/kludge/workaround.
//
// WARNING: MS-Logon II uses 31-bit DH which is cryptographically weak (FINDING-002).
// Use MS-Logon III (X25519) or RSA-AES plugin for production deployments.
void ClientConnection::AuthMsLogonII()
{
    vnclog.Print(0, _T("SECURITY WARNING: MS-Logon II uses weak 31-bit DH - credentials vulnerable to eavesdropping\n"));
    std::array<char, 8U> gen;
    std::array<char, 8U> mod;
    std::array<char, 8U> pub;
    std::array<char, 8U> resp;
    std::array<char, 256U> user{ 0 };
    std::array<char, 64U> passwd{ 0 };
    std::array<unsigned char, 8U> key;

    //act: clearPasswd must NOT be cleared, because of use of user command line
    //line commented:	memset(m_clearPasswd, 0, sizeof(m_clearPasswd)); // ??

    ReadExact(gen.data(), sizeof(gen));
    ReadExact(mod.data(), sizeof(mod));
    ReadExact(resp.data(), sizeof(resp));

    DH dh(bytesToInt64(gen.data()), bytesToInt64(mod.data()));
    int64ToBytes(dh.createInterKey(), pub.data());

    WriteExact(pub.data(), sizeof(pub));

    int64ToBytes(dh.createEncryptionKey(bytesToInt64(resp.data())), (char*)key.data());
    vnclog.Print(100, _T("After DH: g=%I64u, m=%I64u, i=%I64u, key=%I64u\n"), bytesToInt64(gen.data()), bytesToInt64(mod.data()),
                 bytesToInt64(pub.data()), bytesToInt64((char*)key.data()));
    // get username and passwd
    // m_clearPasswd is not from commandline only, but also filled by dsm
    // Need to be both &&

    if ((std::strlen(m_cmdlnUser.data()) > 0) && (std::strlen(m_pApp->m_options.m_clearPassword.data()) > 0) &&
        !m_pApp->m_options.m_NoMoreCommandLineUserPassword)
    {
        vnclog.Print(0, _T("Command line MS-Logon.\n"));
        ::strncpy_s(m_clearPasswd.data(), m_clearPasswd.size(), m_pApp->m_options.m_clearPassword.data(), _TRUNCATE);
        ::strncpy_s(passwd.data(), 64, m_clearPasswd.data(), _TRUNCATE);
        ::strncpy_s(user.data(), 254, m_cmdlnUser.data(), _TRUNCATE);
        vncEncryptPasswdMs(m_encPasswdMs.data(), passwd.data());
        ::strcpy_s(m_ms_user.data(), m_ms_user.size(), user.data());
    }
    else if (std::strlen(reinterpret_cast<const char*>(m_encPasswdMs.data())) > 0)
    {
        char* pw = vncDecryptPasswdMs(m_encPasswdMs.data());
        ::strcpy_s(passwd.data(), passwd.size(), pw);
        std::free(pw);
        ::strcpy_s(user.data(), user.size(), m_ms_user.data());
    }
    else
    {
        // Try Windows Credential Manager first
        std::array<char, 256U> savedDomain{ 0 };
        m_usedSavedVncPassword = CredentialManager::ReadMsLogonPassword(m_host.data(), m_port, savedDomain.data(), 256, user.data(),
                                                                        sizeof(user), passwd.data(), sizeof(passwd));
        if (m_usedSavedVncPassword)
        {
            vnclog.Print(0, _T("Using saved MS-Logon credentials from Credential Manager for %s:%d\n"), m_host.data(), m_port);
            vncEncryptPasswdMs(m_encPasswdMs.data(), passwd.data());
            ::strcpy_s(m_ms_user.data(), m_ms_user.size(), user.data());
        }
        else
        {
            AuthDialog ad;
            ad.SetStatusWindow(m_hwndStatus, m_opts->m_ClassName.data());
            // adzm 2010-10 - RFB3.8 - the 'MS-Logon' param woudl always be true here
            if (ad.DoDialog(dtUserPass, m_host.data(), m_port))
            {
                ::strncpy_s(passwd.data(), passwd.size(), ad.m_passwd.data(), 63);
                passwd[63U] = '\0';
                ::strncpy_s(user.data(), user.size(), ad.m_user.data(), 254);
                vncEncryptPasswdMs(m_encPasswdMs.data(), passwd.data());
                ::strcpy_s(m_ms_user.data(), m_ms_user.size(), user.data());

                if (ad.m_savePassword)
                {
                    CredentialManager::WriteMsLogonPassword(m_host.data(), m_port, "", user.data(), passwd.data());
                    vnclog.Print(0, _T("MS-Logon credentials saved to Credential Manager for %s:%d\n"), m_host.data(), m_port);
                }
            }
            else
            {
                QuietException_helper(sz_L54.data());
            }
        }
        //user = domain + "\\" + user;
    }
    vncEncryptBytes2((unsigned char*)user.data(), sizeof(user), key.data());
    vncEncryptBytes2((unsigned char*)passwd.data(), sizeof(passwd), key.data());

    WriteExactQueue(user.data(), sizeof(user));
    WriteExact(passwd.data(), sizeof(passwd));
}

void ClientConnection::AuthMsLogonI()
{
    if (!m_ms_logon_I_legacy)
    {
        vnclog.Print(0, _T("AuthMsLogonI should not be called!\n"));
        throw WarningException(L"AuthMsLogonI should not be called!\n");
    }

    std::array<CARD8, CHALLENGESIZE> challenge;
    std::array<CARD8, CHALLENGESIZEMS> challengems;

    // rdv@2002 - v1.1.x
    std::array<char, 256U> passwd;
    std::array<char, 256U> domain;
    std::array<char, 256U> user;

    std::memset(passwd.data(), 0, sizeof(char) * 256);
    std::memset(domain.data(), 0, sizeof(char) * 256);
    std::memset(user.data(), 0, sizeof(char) * 256);

    // We NOT ignore the clear password in case of ms_logon !
    // finally done !! : Add ms_user & ms_password command line params
    // act: add user option on command line
    if (m_ms_logon_I_legacy)
    { // mslogon required
        // if user cmd line option is not specified, cmd line passwd must be cleared
        // the same if user is provided and not password
        if (std::strlen(m_cmdlnUser.data()) > 0)
        {
            if (std::strlen(m_clearPasswd.data()) > 0)
            { //user and password are not empty
                ::strcpy_s(user.data(), 256, m_cmdlnUser.data());
                ::strcpy_s(passwd.data(), 256, m_clearPasswd.data());
            }
            else
            {
                std::memset(m_cmdlnUser.data(), 0, sizeof(m_cmdlnUser));
            } // user without password
        }
        else
        {
            std::memset(m_clearPasswd.data(), 0, sizeof(m_clearPasswd));
        }
    }

    // Was the password already specified in a config file or entered for DSMPlugin?
    // Modif sf@2002 - A clear password can be transmitted via the UltraVNC Viewer command line
    if (std::strlen(m_clearPasswd.data()) > 0)
    {
        ::strcpy_s(passwd.data(), 256, m_clearPasswd.data());
        if (m_ms_logon_I_legacy)
        {
            ::strcpy_s(user.data(), 256, m_cmdlnUser.data());
        }
    }
    else if (std::strlen(reinterpret_cast<const char*>(m_encPasswd.data())) > 0)
    {
        char* pw = vncDecryptPasswd(m_encPasswd.data());
        ::strcpy_s(passwd.data(), passwd.size(), pw);
        std::free(pw);
    }
    else if (std::strlen((const char*)m_encPasswdMs.data()) > 0)
    {
        char* pw = vncDecryptPasswdMs(m_encPasswdMs.data());
        ::strcpy_s(passwd.data(), passwd.size(), pw);
        std::free(pw);
        ::strcpy_s(user.data(), user.size(), m_ms_user.data());
    }
    else
    {
        // Try Windows Credential Manager first
        m_usedSavedVncPassword = CredentialManager::ReadMsLogonPassword(m_host.data(), m_port, domain.data(), sizeof(domain),
                                                                        user.data(), sizeof(user), passwd.data(), sizeof(passwd));
        if (m_usedSavedVncPassword)
        {
            vnclog.Print(0, _T("Using saved MS-Logon I credentials from Credential Manager for %s:%d\n"), m_host.data(), m_port);
            if (m_ms_logon_I_legacy)
            {
                vncEncryptPasswdMs(m_encPasswdMs.data(), passwd.data());
                ::strcpy_s(m_ms_user.data(), m_ms_user.size(), user.data());
            }
        }
        else
        {
            AuthDialog ad;
            ad.SetStatusWindow(m_hwndStatus, m_opts->m_ClassName.data());
            ///////////////ppppppppppppppppppppppppppppppppppppppppp // adzm 2010-10 - what?
            if (ad.DoDialog(dtUserPassNotEncryption, m_host.data(), m_port))
            {
                //					flash = new BmpFlasher;
                ::strncpy_s(passwd.data(), 256, ad.m_passwd.data(), 254);
                ::strncpy_s(user.data(), 256, ad.m_user.data(), 254);
                ::strncpy_s(domain.data(), 256, ad.m_domain.data(), 254);
                if ((std::strlen(user.data()) == 0) || !m_ms_logon_I_legacy) //need longer passwd for ms
                {
                    if (std::strlen(passwd.data()) == 0)
                    {
                        //								if (flash) {flash->Killflash();}
                        vnclog.Print(0, _T("Password had zero length\n"));
                        throw WarningException(sz_L53.data());
                    }
                    if (std::strlen(passwd.data()) > 8)
                    {
                        passwd[8U] = '\0';
                    }
                }
                if (m_ms_logon_I_legacy)
                {
                    vncEncryptPasswdMs(m_encPasswdMs.data(), passwd.data());
                    ::strcpy_s(m_ms_user.data(), m_ms_user.size(), user.data());
                }

                if (ad.m_savePassword)
                {
                    CredentialManager::WriteMsLogonPassword(m_host.data(), m_port, domain.data(), user.data(), passwd.data());
                    vnclog.Print(0, _T("MS-Logon I credentials saved to Credential Manager for %s:%d\n"), m_host.data(), m_port);
                }
            }
            else
            {
                //					if (flash) {flash->Killflash();}
                QuietException_helper(sz_L54.data());
            }
        }
    }

    // sf@2002
    // m_ms_logon = false;
    if (m_ms_logon_I_legacy)
    {
        ReadExact((char*)challengems.data(), challengems.size());
    }
    ReadExact((char*)challenge.data(), challenge.size());

    // MS-Logon
    if (m_ms_logon_I_legacy)
    {
        int i{ 0 };
        for (i = 0; i < 32; ++i)
        {
            challengems[i] = m_encPasswdMs[i] ^ challengems[i];
        }
        WriteExact((char*)user.data(), sizeof(char) * 256);
        WriteExact((char*)domain.data(), sizeof(char) * 256);
        WriteExact((char*)challengems.data(), challengems.size());
        vncEncryptBytes(challenge.data(), passwd.data());

        /* Lose the plain-text password from memory */
        const int nLen = static_cast<int>(std::strlen(passwd.data()));
        for (i = 0; i < nLen; ++i)
        {
            passwd[i] = '\0';
        }

        WriteExact((char*)challenge.data(), challenge.size());
    }
}

// MS-Logon III: X25519 key exchange, but credentials are still encrypted with
// DES-CBC (vncEncryptBytes2) using the first 8 bytes of the derived key.
// Prefer MS-Logon IV (XChaCha20-Poly1305 AEAD) when the server offers it.
void ClientConnection::AuthMsLogonIII()
{
    // X25519 key exchange
    std::array<unsigned char, crypto_scalarmult_BYTES> client_pk;
    std::array<unsigned char, crypto_scalarmult_BYTES> client_sk;
    std::array<unsigned char, crypto_scalarmult_BYTES> server_pk;
    std::array<unsigned char, crypto_scalarmult_BYTES> shared_secret;

    // Credentials buffers
    std::array<char, 256U> user{ 0 };
    std::array<char, 64U> passwd{ 0 };

    // Generate X25519 keypair
    if (crypto_box_keypair(client_pk.data(), client_sk.data()) != 0)
    {
        throw ErrorException(L"Failed to generate X25519 keypair");
    }

    // Read server public key
    ReadExact((char*)server_pk.data(), sizeof(server_pk));

    // Compute shared secret
    if (crypto_scalarmult(shared_secret.data(), client_sk.data(), server_pk.data()) != 0)
    {
        throw ErrorException(L"X25519 key exchange failed");
    }

    // Send client public key
    WriteExact((char*)client_pk.data(), sizeof(client_pk));

    // Derive credential key material from the shared secret using SHA-256
    std::array<unsigned char, 32U> aes_key;
    crypto_hash_sha256(aes_key.data(), shared_secret.data(), sizeof(shared_secret));

    // Zero out shared secret
    sodium_memzero(shared_secret.data(), sizeof(shared_secret));
    sodium_memzero(client_sk.data(), sizeof(client_sk));

    // Get credentials (same flow as MS-Logon II)
    if ((std::strlen(m_cmdlnUser.data()) > 0) && (std::strlen(m_pApp->m_options.m_clearPassword.data()) > 0) &&
        !m_pApp->m_options.m_NoMoreCommandLineUserPassword)
    {
        vnclog.Print(0, _T("Command line MS-Logon III.\n"));
        ::strncpy_s(m_clearPasswd.data(), m_clearPasswd.size(), m_pApp->m_options.m_clearPassword.data(), _TRUNCATE);
        ::strncpy_s(passwd.data(), passwd.size(), m_clearPasswd.data(), _TRUNCATE);
        ::strncpy_s(user.data(), user.size(), m_cmdlnUser.data(), _TRUNCATE);
        vncEncryptPasswdMs(m_encPasswdMs.data(), passwd.data());
        ::strcpy_s(m_ms_user.data(), m_ms_user.size(), user.data());
    }
    else if (std::strlen((const char*)m_encPasswdMs.data()) > 0)
    {
        char* pw = vncDecryptPasswdMs(m_encPasswdMs.data());
        ::strcpy_s(passwd.data(), passwd.size(), pw);
        std::free(pw);
        ::strcpy_s(user.data(), user.size(), m_ms_user.data());
    }
    else
    {
        // Try Windows Credential Manager first
        std::array<char, 256U> savedDomain{ 0 };
        m_usedSavedVncPassword = CredentialManager::ReadMsLogonPassword(m_host.data(), m_port, savedDomain.data(), 256, user.data(),
                                                                        sizeof(user), passwd.data(), sizeof(passwd));
        if (m_usedSavedVncPassword)
        {
            vnclog.Print(0, _T("Using saved MS-Logon III credentials from Credential Manager for %s:%d\n"), m_host.data(), m_port);
            vncEncryptPasswdMs(m_encPasswdMs.data(), passwd.data());
            ::strcpy_s(m_ms_user.data(), m_ms_user.size(), user.data());
        }
        else
        {
            AuthDialog ad;
            ad.SetStatusWindow(m_hwndStatus, m_opts->m_ClassName.data());
            if (ad.DoDialog(dtUserPass, m_host.data(), m_port))
            {
                ::strncpy_s(passwd.data(), passwd.size(), ad.m_passwd.data(), 63);
                passwd[63U] = '\0';
                ::strncpy_s(user.data(), user.size(), ad.m_user.data(), 254);
                vncEncryptPasswdMs(m_encPasswdMs.data(), passwd.data());
                ::strcpy_s(m_ms_user.data(), m_ms_user.size(), user.data());

                if (ad.m_savePassword)
                {
                    CredentialManager::WriteMsLogonPassword(m_host.data(), m_port, "", user.data(), passwd.data());
                    vnclog.Print(0, _T("MS-Logon III credentials saved to Credential Manager for %s:%d\n"), m_host.data(), m_port);
                }
            }
            else
            {
                QuietException_helper(sz_L54.data());
            }
        }
    }

    // Encrypt credentials with DES-CBC (legacy wire format; key truncated to 8 bytes).
    // MS-Logon IV replaces this with XChaCha20-Poly1305 AEAD.
    std::array<unsigned char, 8U> key;
    std::memcpy(key.data(), aes_key.data(), 8); // Use first 8 bytes for compatibility with existing encryption
    vncEncryptBytes2((unsigned char*)user.data(), sizeof(user), key.data());
    vncEncryptBytes2((unsigned char*)passwd.data(), sizeof(passwd), key.data());

    WriteExactQueue(user.data(), sizeof(user));
    WriteExact(passwd.data(), sizeof(passwd));

    // Clean up
    sodium_memzero(aes_key.data(), sizeof(aes_key));
    sodium_memzero(key.data(), sizeof(key));
}

// MS-Logon IV: X25519 key exchange + XChaCha20-Poly1305 AEAD on credentials.
// Wire format: server_pk{ 32 } -> client_pk(32) -> user_ct(256+16) -> passwd_ct(64+16).
// Key and per-message nonces are derived from the shared secret, so nothing
// extra travels on the wire beyond the ciphertexts and their tags.
void ClientConnection::AuthMsLogonIV()
{
    // X25519 key exchange
    std::array<unsigned char, crypto_scalarmult_BYTES> client_pk;
    std::array<unsigned char, crypto_scalarmult_BYTES> client_sk;
    std::array<unsigned char, crypto_scalarmult_BYTES> server_pk;
    std::array<unsigned char, crypto_scalarmult_BYTES> shared_secret;

    // Credentials buffers
    std::array<char, 256U> user{ 0 };
    std::array<char, 64U> passwd{ 0 };

    // Generate X25519 keypair
    if (crypto_box_keypair(client_pk.data(), client_sk.data()) != 0)
    {
        throw ErrorException(L"Failed to generate X25519 keypair");
    }

    // Read server public key
    ReadExact((char*)server_pk.data(), sizeof(server_pk));

    // Compute shared secret
    if (crypto_scalarmult(shared_secret.data(), client_sk.data(), server_pk.data()) != 0)
    {
        throw ErrorException(L"X25519 key exchange failed");
    }

    // Send client public key
    WriteExact((char*)client_pk.data(), sizeof(client_pk));

    // Derive AEAD key and per-message nonces from the shared secret
    std::array<unsigned char, crypto_aead_xchacha20poly1305_ietf_KEYBYTES> enc_key;
    std::array<unsigned char, crypto_aead_xchacha20poly1305_ietf_NPUBBYTES> nonce_user;
    std::array<unsigned char, crypto_aead_xchacha20poly1305_ietf_NPUBBYTES> nonce_pass;
    crypto_generichash(enc_key.data(), sizeof(enc_key), (const unsigned char*)"uvnc-mslogon4-key", 17, shared_secret.data(),
                       sizeof(shared_secret));
    crypto_generichash(nonce_user.data(), sizeof(nonce_user), (const unsigned char*)"uvnc-mslogon4-user", 18, shared_secret.data(),
                       sizeof(shared_secret));
    crypto_generichash(nonce_pass.data(), sizeof(nonce_pass), (const unsigned char*)"uvnc-mslogon4-passwd", 20,
                       shared_secret.data(), sizeof(shared_secret));

    // Zero out shared secret
    sodium_memzero(shared_secret.data(), sizeof(shared_secret));
    sodium_memzero(client_sk.data(), sizeof(client_sk));

    // Get credentials (same flow as MS-Logon II/III)
    if ((std::strlen(m_cmdlnUser.data()) > 0) && (std::strlen(m_pApp->m_options.m_clearPassword.data()) > 0) &&
        !m_pApp->m_options.m_NoMoreCommandLineUserPassword)
    {
        vnclog.Print(0, _T("Command line MS-Logon IV.\n"));
        ::strncpy_s(m_clearPasswd.data(), m_clearPasswd.size(), m_pApp->m_options.m_clearPassword.data(), _TRUNCATE);
        ::strncpy_s(passwd.data(), passwd.size(), m_clearPasswd.data(), _TRUNCATE);
        ::strncpy_s(user.data(), user.size(), m_cmdlnUser.data(), _TRUNCATE);
        vncEncryptPasswdMs(m_encPasswdMs.data(), passwd.data());
        ::strcpy_s(m_ms_user.data(), m_ms_user.size(), user.data());
    }
    else if (std::strlen((const char*)m_encPasswdMs.data()) > 0)
    {
        char* pw = vncDecryptPasswdMs(m_encPasswdMs.data());
        ::strcpy_s(passwd.data(), passwd.size(), pw);
        std::free(pw);
        ::strcpy_s(user.data(), user.size(), m_ms_user.data());
    }
    else
    {
        // Try Windows Credential Manager first
        std::array<char, 256U> savedDomain{ 0 };
        m_usedSavedVncPassword = CredentialManager::ReadMsLogonPassword(m_host.data(), m_port, savedDomain.data(), 256, user.data(),
                                                                        sizeof(user), passwd.data(), sizeof(passwd));
        if (m_usedSavedVncPassword)
        {
            vnclog.Print(0, _T("Using saved MS-Logon IV credentials from Credential Manager for %s:%d\n"), m_host.data(), m_port);
            vncEncryptPasswdMs(m_encPasswdMs.data(), passwd.data());
            ::strcpy_s(m_ms_user.data(), m_ms_user.size(), user.data());
        }
        else
        {
            AuthDialog ad;
            ad.SetStatusWindow(m_hwndStatus, m_opts->m_ClassName.data());
            if (ad.DoDialog(dtUserPass, m_host.data(), m_port))
            {
                ::strncpy_s(passwd.data(), passwd.size(), ad.m_passwd.data(), 63);
                passwd[63U] = '\0';
                ::strncpy_s(user.data(), user.size(), ad.m_user.data(), 254);
                vncEncryptPasswdMs(m_encPasswdMs.data(), passwd.data());
                ::strcpy_s(m_ms_user.data(), m_ms_user.size(), user.data());

                if (ad.m_savePassword)
                {
                    CredentialManager::WriteMsLogonPassword(m_host.data(), m_port, "", user.data(), passwd.data());
                    vnclog.Print(0, _T("MS-Logon IV credentials saved to Credential Manager for %s:%d\n"), m_host.data(), m_port);
                }
            }
            else
            {
                QuietException_helper(sz_L54.data());
            }
        }
    }

    // Encrypt credentials with XChaCha20-Poly1305 AEAD (ciphertext + 16-byte tag)
    std::array<unsigned char, 256 + crypto_aead_xchacha20poly1305_ietf_ABYTES> user_ct;
    std::array<unsigned char, 64 + crypto_aead_xchacha20poly1305_ietf_ABYTES> passwd_ct;
    crypto_aead_xchacha20poly1305_ietf_encrypt(user_ct.data(), nullptr, (const unsigned char*)user.data(), sizeof(user), nullptr, 0,
                                               nullptr, nonce_user.data(), enc_key.data());
    crypto_aead_xchacha20poly1305_ietf_encrypt(passwd_ct.data(), nullptr, (const unsigned char*)passwd.data(), sizeof(passwd),
                                               nullptr, 0, nullptr, nonce_pass.data(), enc_key.data());

    WriteExactQueue((char*)user_ct.data(), sizeof(user_ct));
    WriteExact((char*)passwd_ct.data(), sizeof(passwd_ct));

    // Clean up
    sodium_memzero(enc_key.data(), sizeof(enc_key));
    sodium_memzero(user.data(), sizeof(user));
    sodium_memzero(passwd.data(), sizeof(passwd));
}

void ClientConnection::AuthVnc()
{
    std::array<CARD8, CHALLENGESIZE> challenge;

    if ((m_majorVersion == 3) && (m_minorVersion < 3))
    {
        /* if server is 3.2 we can't use the new authentication */
        vnclog.Print(0, _T("Can't use IDEA authentication\n"));
        yesUVNCMessageBox(m_hInstResDLL, m_hwndMain, sz_L51.data(), sz_L52.data(), MB_ICONSTOP);
        throw WarningException(L"Can't use IDEA authentication any more!");
    }
    // rdv@2002 - v1.1.x
    std::array<char, 256U> passwd;
    std::memset(passwd.data(), 0, sizeof(char) * 256);
    // Was the password already specified in a config file or entered for DSMPlugin?
    // Modif sf@2002 - A clear password can be transmitted via the UltraVNC Viewer command line
    if (std::strlen(m_clearPasswd.data()) > 0)
    {
        ::strcpy_s(passwd.data(), 256, m_clearPasswd.data());
    }
    else if (std::strlen((const char*)m_encPasswd.data()) > 0)
    {
        char* pw = vncDecryptPasswd(m_encPasswd.data());
        ::strcpy_s(passwd.data(), passwd.size(), pw);
        std::free(pw);
    }
    else
    {
        // Try Windows Credential Manager first
        m_usedSavedVncPassword = CredentialManager::ReadVncPassword(m_host.data(), m_port, passwd.data(), 256);
        if (m_usedSavedVncPassword)
        {
            vnclog.Print(0, _T("Using saved password from Credential Manager for %s:%d\n"), m_host.data(), m_port);
            if (std::strlen(passwd.data()) > 8)
            {
                passwd[8U] = '\0';
            }
            vncEncryptPasswd(m_encPasswd.data(), passwd.data());
        }
        else
        {
            AuthDialog ad;
            ad.SetStatusWindow(m_hwndStatus, m_opts->m_ClassName.data());
            if (ad.DoDialog(dtPass, m_host.data(), m_port))
            {
                ::strcpy_s(passwd.data(), 256, ad.m_passwd.data());
                if (std::strlen(passwd.data()) == 0)
                {
                    vnclog.Print(0, _T("Password had zero length\n"));
                    throw WarningException(sz_L53.data());
                }
                if (std::strlen(passwd.data()) > 8)
                {
                    passwd[8U] = '\0';
                }
                vncEncryptPasswd(m_encPasswd.data(), passwd.data());

                if (ad.m_savePassword)
                {
                    CredentialManager::WriteVncPassword(m_host.data(), m_port, passwd.data());
                    vnclog.Print(0, _T("Password saved to Credential Manager for %s:%d\n"), m_host.data(), m_port);
                }
            }
            else
            {
                QuietException_helper(sz_L54.data());
            }
        }
    }
    ReadExact((char*)challenge.data(), challenge.size());
    vncEncryptBytes(challenge.data(), passwd.data());
    /* Lose the plain-text password from memory */
    const int nLen = static_cast<int>(std::strlen(passwd.data()));
    for (int i{ 0 }; i < nLen; ++i)
    {
        passwd[i] = '\0';
    }
    WriteExact((char*)challenge.data(), challenge.size());
}

void ClientConnection::AuthXvp()
{
    // xvp (Xen VNC Proxy, security type 22): the client sends the username
    // and target VM name, then standard VNC authentication follows.
    // Username convention: "user" or "user@target" (target may be empty
    // for proxies that listen on a per-VM port).
    std::array<char, 256U> user{};
    std::array<char, 256U> target{};

    AuthDialog ad;
    ad.SetStatusWindow(m_hwndStatus, m_opts->m_ClassName.data());
    if (ad.DoDialog(dtUserPass, m_host.data(), m_port))
    {
        ::strncpy_s(user.data(), sizeof(user), ad.m_user.data(), _TRUNCATE);
        char* sep = std::strchr(user.data(), '@');
        if (sep)
        {
            *sep = '\0';
            ::strncpy_s(target.data(), sizeof(target), sep + 1, _TRUNCATE);
        }
        ::strncpy_s(m_clearPasswd.data(), m_clearPasswd.size(), ad.m_passwd.data(), _TRUNCATE);
        if (std::strlen(ad.m_passwd.data()) == 0)
        {
            vnclog.Print(0, _T("Password had zero length\n"));
            throw WarningException(sz_L53.data());
        }
    }
    else
    {
        QuietException_helper(sz_L54.data());
    }

    int ulen = static_cast<int>(std::strlen(user.data()));
    int tlen = static_cast<int>(std::strlen(target.data()));
    if (ulen > 255)
    {
        ulen = 255;
    }
    if (tlen > 255)
    {
        tlen = 255;
    }

    std::array<CARD8, 2U> credlen;
    credlen[0U] = (CARD8)ulen;
    credlen[1U] = (CARD8)tlen;
    WriteExact((char*)credlen.data(), sizeof(credlen));
    if (ulen)
    {
        WriteExact(user.data(), ulen);
    }
    if (tlen)
    {
        WriteExact(target.data(), tlen);
    }

    vnclog.Print(0, _T("xvp: sent credentials for user '%hs'%hs%hs\n"), user.data(), tlen ? " target '" : "",
                 tlen ? target.data() : "");

    // Continue as standard VNC authentication (DES challenge)
    AuthVnc();
}

void ClientConnection::SendXvpMsg(CARD8 code)
{
    if (!m_fServerSupportsXvp)
    {
        vnclog.Print(0, _T("xvp: server does not support the xvp extension\n"));
        return;
    }
    rfbXvpMsg xvp;
    xvp.type = rfbXvp;
    xvp.pad = 0;
    xvp.version = 1;
    xvp.code = code;
    WriteExactQueue((char*)&xvp, sz_rfbXvpMsg, rfbXvp);
    FlushWriteQueue(true, 5);
}

void ClientConnection::AuthSCPrompt()
{
    if (m_minorVersion < 7)
    {
        vnclog.Print(0, _T("Invalid auth continue response for protocol version.\n"));
        throw ErrorException(L"Invalid auth continue response");
    }
    /// SHOW Messagebox
    int size;
    ReadExact((char*)&size, sizeof(int));
    std::array<char, 1025U> mytext; //10k
    //block
    if ((size < 0) || (size > 1024))
    {
        throw WarningException(L"Buffer too big, ");
    }

    ReadExact(mytext.data(), size);
    mytext[size] = 0;

    //adzm 2009-06-21 - auto-accept if specified
    int accepted{ 0 };
    BOOL bCheckboxChecked;
    if (!m_opts->m_fAutoAcceptIncoming)
    {
        {
            std::array<wchar_t, 256U> _mytextW2;
            ::MultiByteToWideChar(CP_UTF8, 0, mytext.data(), -1, _mytextW2.data(), 256);
            int yes = yesnoUVNCMessageBox(m_hInstResDLL, m_hwndMain, str50282.data(), _mytextW2.data(), str50280.data(),
                                          str50281.data(), L"", bCheckboxChecked);
            if (yes)
            {
                accepted = 1;
            }
        }
    }
    else
    {
        accepted = 1;
    }

    WriteExact((char*)&accepted, sizeof(accepted));
}

void ClientConnection::AuthSessionSelect()
{
    if (m_minorVersion < 7)
    {
        vnclog.Print(0, _T("Invalid auth continue response for protocol version.\n"));
        throw ErrorException(L"Invalid auth continue response");
    }

    INITCOMMONCONTROLSEX InitCtrls;
    extern HINSTANCE m_hInstResDLL;
    InitCtrls.dwICC = ICC_LISTVIEW_CLASSES | ICC_INTERNET_CLASSES;
    InitCtrls.dwSize = sizeof(INITCOMMONCONTROLSEX);
    const BOOL bRet = ::InitCommonControlsEx(&InitCtrls);
    int tt = ::DialogBoxParam(m_hInstResDLL, MAKEINTRESOURCE(IDD_SESSIONSELECTOR), nullptr, (DLGPROC)DialogProc, (LONG_PTR)this);
    WriteExact((char*)&tt, sizeof(int));
}

void ClientConnection::SendClientInit()
{
    rfbClientInitMsg ci{};
    // adzm 2010-09
    ci.flags = clientInitNotShare;
    if (m_opts->m_Shared)
    {
        ci.flags |= clientInitShared;
    }
    if (brfbClientInitExtraMsgSupportNew)
    {
        ci.flags |= clientInitExtraMsgSupport;
        ci.flags |= clientInitExtraMsgUnicode; // Signal Unicode support
    }

    WriteExact((char*)&ci, sz_rfbClientInitMsg); // sf@2002 - RSM Plugin
    if (brfbClientInitExtraMsgSupportNew)
    {
        brfbClientInitExtraMsgSupportNew = false;
        rfbClientInitExtraMsg msg;
        // Send Unicode (UTF-16LE) directly - no lossy CP_UTF8 conversion
        std::size_t wlen = std::wcslen(m_opts->m_InfoMsg.data());
        if ((wlen > 0) && (wlen <= 127))
        { // Max 127 wchars = 254 bytes
            msg.textLength = (CARD8)(wlen * sizeof(wchar_t));
            WriteExact((char*)&msg, sz_rfbClientInitExtraMsg);
            WriteExact((char*)m_opts->m_InfoMsg.data(), msg.textLength);
        }
        else
        {
            msg.textLength = 0;
            WriteExact((char*)&msg, sz_rfbClientInitExtraMsg);
        }
    }
}

void ClientConnection::ReadServerInit(const bool reconnect)
{
    ReadExact((char*)&m_si, sz_rfbServerInitMsg);

    m_si.framebufferWidth = Swap16IfLE(m_si.framebufferWidth);
    m_si.framebufferHeight = Swap16IfLE(m_si.framebufferHeight);
    m_si.format.redMax = Swap16IfLE(m_si.format.redMax);
    m_si.format.greenMax = Swap16IfLE(m_si.format.greenMax);
    m_si.format.blueMax = Swap16IfLE(m_si.format.blueMax);
    m_si.nameLength = Swap32IfLE(m_si.nameLength);

#if 0
    if ((m_si.format.redShift == 0) && ( m_si.format.greenShift == 11) && (m_si.format.blueShift == 22)) {
		m_si.format.depth = 24;
		m_si.format.redMax = m_si.format.greenMax = m_si.format.blueMax = 255;
		m_si.format.redShift = 16;
		m_si.format.greenShift = 8;
		m_si.format.blueShift = 0;
	}
#endif
    checkParemeters();

    m_desktopName = new TCHAR[2024U];
    m_desktopName_viewonly = new TCHAR[2024U];
    if (m_si.nameLength > 2024)
    {
        BOOL bCheckboxChecked;
        bool yes = yesnoUVNCMessageBox(m_hInstResDLL, nullptr, str50289.data(), str50290.data(), str50293.data(), str50294.data(),
                                       L"", bCheckboxChecked);
        if (!yes)
        {
            exit(0);
        }
        m_si.nameLength = 2024;
    }
    {
        std::array<char, 2025U> _dn{ 0 };
        ReadString(_dn.data(), m_si.nameLength);
        _dn[m_si.nameLength < 2024 ? m_si.nameLength : 2024] = 0;
        ::MultiByteToWideChar(CP_UTF8, 0, _dn.data(), -1, m_desktopName, 2024);
    }
    m_desktopName[256U] = '\0';
    ::_tcscpy_s(m_serverName.data(), m_serverName.size(), m_desktopName);
    ::_tcscat_s(m_desktopName, 2024, _T(" "));

    ::_tcscpy_s(m_desktopName_viewonly, 2024, m_desktopName);
    ::_tcscat_s(m_desktopName_viewonly, 2024, _T("viewonly"));

    if (m_opts->m_ViewOnly)
    {
        ::SetWindowText(m_hwndMain, m_desktopName_viewonly);
    }
    else
    {
        ::SetWindowText(m_hwndMain, m_desktopName);
    }

    vnclog.Print(0, _T("Desktop name \"%s\"\n"), m_desktopName);
    vnclog.Print(0, _T("Geometry %d x %d depth %d\n"), m_si.framebufferWidth, m_si.framebufferHeight, m_si.format.depth);

    //SetWindowText(m_hwndMain, m_desktopName);
    //adzm 2009-06-21 - if we decide to connect even though it is unencrypted, do not show the plugin info
    if (m_pDSMPlugin->IsEnabled() && m_fUsePlugin)
    {
        {
            std::array<wchar_t, 255U> _szMess;
            ::_snwprintf_s(_szMess.data(), 255, _TRUNCATE, L"--- %hs-v%hs ", m_pDSMPlugin->GetPluginName(),
                           m_pDSMPlugin->GetPluginVersion());
            ::_tcscat_s(m_desktopName, 2024, _szMess.data());
        }
    }
    ::_tcscpy_s(m_desktopName_viewonly, 2024, m_desktopName);
    ::_tcscat_s(m_desktopName_viewonly, 2024, _T("viewonly"));
}

void ClientConnection::setTitle()
{
    if (m_opts->m_ViewOnly)
    {
        ::SetWindowText(m_hwndMain, m_desktopName_viewonly);
    }
    else
    {
        ::SetWindowText(m_hwndMain, m_desktopName);
    }
    SizeWindow();
}

bool ClientConnection::IsOnlyOneMonitor()
{
    RECT windowRect;
    ::GetWindowRect(m_hwndMain, &windowRect);
    HMONITOR hMonitor = ::MonitorFromWindow(m_hwndMain, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    mi.cbSize = sizeof(MONITORINFO);
    GetMonitorInfo(hMonitor, &mi);
    return ((windowRect.top >= mi.rcMonitor.top) && (windowRect.bottom <= mi.rcMonitor.bottom) &&
            (windowRect.left >= mi.rcMonitor.left) && (windowRect.right <= mi.rcMonitor.right)) ||
           ((windowRect.right - windowRect.left) >= (mi.rcMonitor.right - mi.rcMonitor.left)) ||
           ((windowRect.bottom - windowRect.top) >= (mi.rcMonitor.bottom - mi.rcMonitor.top)); // or Bigger
}

void ClientConnection::SizeWindow(const bool noPosChange, const bool noSizeChange)
{
    int uni_screenWidth = extSDisplay ? widthExtSDisplay : m_si.framebufferWidth;
    int uni_screenHeight = extSDisplay ? heightExtSDisplay : m_si.framebufferHeight;

    bool pos_set{ false };
    bool size_set{ false };
    UINT showFlag = (std::wcslen(m_opts->m_ClassName.data()) > 0) ? 0 : SWP_SHOWWINDOW;
    // Find how large the desktop work area is
    RECT workrect;
    tempdisplayclass tdc;
    tdc.Init();

    // Auto sizeMultimon
    const int monact = tdc.getSelectedScreen(m_hwndMain, false);
    int monactwidth = tdc.monarray[monact].width;
    const int monactheight = tdc.monarray[monact].height;
    int minwidth;
    int minheight;
    if (m_opts->m_scaling && (!m_opts->m_fAutoScaling || m_fScalingDone))
    {
        minwidth = m_si.framebufferWidth * (m_opts->m_scale_num / m_opts->m_scale_den);
        minheight = m_si.framebufferHeight * (m_opts->m_scale_num / m_opts->m_scale_den);
    }
    else
    {
        minwidth = m_si.framebufferWidth;
        minheight = m_si.framebufferHeight;
    }
    bool sizeMultimon = ((minwidth > monactwidth) || (minheight > monactheight)) && !m_opts->m_FullScreen &&
                        (!m_opts->m_fAutoScaling || m_opts->m_fAutoScalingEven) && !m_opts->m_Directx;

    int mon = tdc.getSelectedScreen(m_hwndMain, ((m_opts->m_allowMonitorSpanning || sizeMultimon) && !m_opts->m_showExtend));
    workrect.left = tdc.monarray[mon].wl;
    workrect.right = tdc.monarray[mon].wr;
    workrect.top = tdc.monarray[mon].wt;
    workrect.bottom = tdc.monarray[mon].wb;
    //SystemParametersInfo(SPI_GETWORKAREA, 0, &workrect, 0);
    int workwidth;
    int workheight;
    if (m_opts->m_FullScreen)
    {
        workwidth = tdc.monarray[mon].width;
        workheight = tdc.monarray[mon].height;
    }
    else
    {
        workwidth = workrect.right - workrect.left;
        workheight = workrect.bottom - workrect.top;
    }
    if ((workwidth > 4320) || (workheight > 4320) || (workwidth < 0) || (workheight < 0))
    {
        workrect = { 0, 0, 1027, 768 };
    }

    vnclog.Print(2, _T("Screen work area is %d x %d\n"), workwidth, workheight);

    // sf@2003 - AutoScaling
    // Thomas Levering
    if (m_opts->m_fAutoScaling && !m_fScalingDone)
    {
        // We save the scales values coming from options
        m_opts->m_saved_scale_num = m_opts->m_scale_num;
        m_opts->m_saved_scale_den = m_opts->m_scale_den;
        m_opts->m_saved_scaling = m_opts->m_scaling;

        // we change the scaling to fit the window
        // max windows size including borders etc..
        int horizontalRatio;
        int verticalRatio;
        if (m_opts->m_FullScreen)
        {
            horizontalRatio = static_cast<int>((((monactwidth) * 100) / uni_screenWidth));
            verticalRatio = static_cast<int>((((monactheight) * 100) / uni_screenHeight));
        }
        else
        {
            RECT testrect;
            ::SetRect(&testrect, 0, 0, uni_screenWidth, uni_screenHeight);
            if (adjustWindowRectExForDpi)
            {
                adjustWindowRectExForDpi(&testrect, ::GetWindowLong(m_hwndMain, GWL_STYLE) & static_cast<DWORD>(~WS_VSCROLL & ~WS_HSCROLL), FALSE,
                                         static_cast<DWORD>(::GetWindowLong(m_hwndMain, GWL_EXSTYLE)), m_Dpi);
            }
            else
            {
                ::AdjustWindowRectEx(&testrect, ::GetWindowLong(m_hwndMain, GWL_STYLE) & ~WS_VSCROLL & ~WS_HSCROLL, FALSE,
                                     ::GetWindowLong(m_hwndMain, GWL_EXSTYLE));
            }
            const int dx = (testrect.right - testrect.left) - (uni_screenWidth);
            int dy = (testrect.bottom - testrect.top) - (uni_screenHeight);
            if (m_opts->m_ShowToolbar)
            {
                dy = dy + m_TBr.bottom - m_TBr.top;
            }
            horizontalRatio = static_cast<int>((((workwidth - dx) * 100) / uni_screenWidth));
            verticalRatio = static_cast<int>((((workheight - dy) * 100) / uni_screenHeight));
        }
        int Ratio = min(verticalRatio, horizontalRatio);

        // Option "Limit" AutoScaling to Screen DPI
        if (m_opts->m_fAutoScalingLimit)
        {
            int Limit = (m_Dpi * 100) / 96;
            Ratio = min(Ratio, Limit);
        }

        // Option "Even" only use 100,200,300%
        if (m_opts->m_fAutoScalingEven)
        {
            if (Ratio >= 300)
            {
                Ratio = 300;
            }
            else if (Ratio >= 200)
            {
                Ratio = 200;
            }
            else if (((horizontalRatio > 190) || (verticalRatio > 170)) && (m_Dpi >= 192) && (!m_opts->m_FullScreen))
            {
                Ratio = 200;
            }
            else
            {
                Ratio = 100;
            }
        }
        vnclog.Print(2, _T("Autosize %d\n"), Ratio);
        m_opts->m_scale_num = Ratio;
        m_opts->m_scale_den = 100;
        m_opts->m_scaling = !(Ratio == 100);
        m_fScalingDone = true;
    }

    if (!m_opts->m_fAutoScaling && m_fScalingDone)
    {
        // Restore scale values to the original options values
        m_opts->m_scale_num = m_opts->m_saved_scale_num;
        m_opts->m_scale_den = m_opts->m_saved_scale_den;
        m_opts->m_scaling = m_opts->m_saved_scaling;
        m_fScalingDone = false;
    }

    // Size the window.
    // Let's find out how big a window would be needed to display the
    // whole desktop (assuming no scrollbars).

    RECT fullwinrect;

    if (m_opts->m_scaling)
    {
        ::SetRect(&fullwinrect, 0, 0, uni_screenWidth * m_opts->m_scale_num / m_opts->m_scale_den,
                  uni_screenHeight * m_opts->m_scale_num / m_opts->m_scale_den);
    }
    else
    {
        ::SetRect(&fullwinrect, 0, 0, uni_screenWidth, uni_screenHeight);
    }

    if (adjustWindowRectExForDpi)
    {
        adjustWindowRectExForDpi(&fullwinrect, ::GetWindowLong(m_hwndcn, GWL_STYLE) & static_cast<DWORD>(~WS_VSCROLL & ~WS_HSCROLL), FALSE,
                                 static_cast<DWORD>(::GetWindowLong(m_hwndcn, GWL_EXSTYLE)), m_Dpi);
    }
    else
    {
        ::AdjustWindowRectEx(&fullwinrect, ::GetWindowLong(m_hwndcn, GWL_STYLE) & ~WS_VSCROLL & ~WS_HSCROLL, FALSE,
                             ::GetWindowLong(m_hwndcn, GWL_EXSTYLE));
    }

    m_fullwinwidth = fullwinrect.right - fullwinrect.left;
    m_fullwinheight = (fullwinrect.bottom - fullwinrect.top);

    m_winwidth = min(m_fullwinwidth, workwidth);
    m_winheight = min(m_fullwinheight, workheight);

    //SetWindowPos(m_hwnd, HWND_TOP,
    if (m_opts->m_ShowToolbar)
    {
        ::SetWindowPos(m_hwndcn, m_hwndTBwin, 0, m_TBr.bottom, m_winwidth, m_winheight, showFlag);
    }
    else
    {
        ::SetWindowPos(m_hwndcn, m_hwndTBwin, 0, 0, m_winwidth, m_winheight, showFlag | SWP_NOSIZE);
        ::SetWindowPos(m_hwndTBwin, nullptr, 0, 0, 0, 0, SWP_HIDEWINDOW);
    }

    // Hauptfenster positionieren
    if (adjustWindowRectExForDpi)
    {
        adjustWindowRectExForDpi(&fullwinrect, ::GetWindowLong(m_hwndMain, GWL_STYLE) & static_cast<DWORD>(~WS_VSCROLL & ~WS_HSCROLL), FALSE,
                                 static_cast<DWORD>(::GetWindowLong(m_hwndMain, GWL_EXSTYLE)), m_Dpi);
    }
    else
    {
        ::AdjustWindowRectEx(&fullwinrect, ::GetWindowLong(m_hwndMain, GWL_STYLE) & ~WS_VSCROLL & ~WS_HSCROLL, FALSE,
                             ::GetWindowLong(m_hwndMain, GWL_EXSTYLE));
    }

    m_fullwinwidth = fullwinrect.right - fullwinrect.left;
    m_fullwinheight = (fullwinrect.bottom - fullwinrect.top);

    //m_winwidth  = min(m_fullwinwidth+16,  workwidth);
    m_winwidth = min(m_fullwinwidth, workwidth);
    //m_winheight = min(m_fullwinheight+m_TBr.bottom + m_TBr.top+16 , workheight);
    if (m_opts->m_ShowToolbar)
    {
        m_winheight = minimum(m_fullwinheight + m_TBr.bottom + m_TBr.top, workheight);
    }
    else
    {
        m_winheight = minimum(m_fullwinheight, workheight);
    }
    int temp_x{ 0 };
    int temp_y{ 0 };
    int temp_w{ 0 };
    int temp_h{ 0 };
    {
        MRU* m_pMRUxy;
        m_pMRUxy = new MRU(SESSION_MRU_KEY_NAME, 98);
        temp_x = m_pMRUxy->Get_x(m_host.data());
        temp_y = m_pMRUxy->Get_y(m_host.data());
        temp_w = m_pMRUxy->Get_w(m_host.data());
        temp_h = m_pMRUxy->Get_h(m_host.data());
        if (m_pMRUxy)
        {
            delete m_pMRUxy;
        }
    }

    //added position x y w y via commandline or x y 0 0
    if (((m_opts->m_w != 0) || (m_opts->m_h != 0) || (m_opts->m_x != 0) || (m_opts->m_y != 0)) && !pos_set && !noPosChange)
    {
        // x y w h
        if ((m_opts->m_w != 0) && (m_opts->m_h != 0))
        {
            pos_set = true;
            size_set = true;
            ::SetWindowPos(m_hwndMain, HWND_TOP, m_opts->m_x, m_opts->m_y, m_opts->m_w, m_opts->m_h, showFlag);
        }
        else if ((m_opts->m_x != 0) && (m_opts->m_y != 0))
        {
            pos_set = true;
            ::SetWindowPos(m_hwndMain, HWND_TOP, m_opts->m_x, m_opts->m_y, m_opts->m_w, m_opts->m_h, showFlag | SWP_NOSIZE);
        }
    }
    else if ((m_opts->m_SavePos || m_opts->m_SaveSize) && !pos_set && !noPosChange)
    {

        if (m_opts->m_SavePos && m_opts->m_SaveSize && (temp_w != 0) && (temp_h != 0))
        {
            pos_set = true;
            size_set = true;
            ::SetWindowPos(m_hwndMain, HWND_TOP, temp_x, temp_y, temp_w, temp_h, showFlag);
        }
        if (m_opts->m_SavePos && !m_opts->m_SaveSize)
        {
            pos_set = true;
            ::SetWindowPos(m_hwndMain, HWND_TOP, temp_x, temp_y, temp_w, temp_h, showFlag | SWP_NOSIZE);
        }
        if (!m_opts->m_SavePos && m_opts->m_SaveSize && (temp_w != 0) && (temp_h != 0))
        {
            size_set = true;
            ::SetWindowPos(m_hwndMain, HWND_TOP, temp_x, temp_y, temp_w, temp_h, showFlag | SWP_NOMOVE);
        }
    }

    //need to avoid message WM_WINDOWPOSCHANGED changing new height or width
    //called by SetWindowPos
    int act_width = m_winwidth;
    const int act_height = m_winheight;

    if (m_opts->m_allowMonitorSpanning && !m_opts->m_showExtend &&
        (m_fullwinwidth <= tdc.monarray[1U].wr - tdc.monarray[1U].wl + GetSystemMetrics(SM_CXBORDER) +
                               GetSystemMetrics(SM_CXHSCROLL))) //fit on primary -20 for border
    {
        if (!pos_set && !noPosChange)
        {
            ::SetWindowPos(m_hwndMain, HWND_TOP,
                           tdc.monarray[1U].wl + ((tdc.monarray[1U].wr - tdc.monarray[1U].wl) - m_winwidth) / 2,
                           tdc.monarray[1U].wt + ((tdc.monarray[1U].wb - tdc.monarray[1U].wt) - m_winheight) / 2, m_winwidth,
                           m_winheight, showFlag | SWP_NOSIZE);
        }
        if (!size_set && !noSizeChange)
        {
            m_winwidth = act_width;
            m_winheight = act_height;
            ::SetWindowPos(m_hwndMain, HWND_TOP,
                           tdc.monarray[1U].wl + ((tdc.monarray[1U].wr - tdc.monarray[1U].wl) - m_winwidth) / 2,
                           tdc.monarray[1U].wt + ((tdc.monarray[1U].wb - tdc.monarray[1U].wt) - m_winheight) / 2, m_winwidth,
                           m_winheight, showFlag | SWP_NOMOVE);
        }
    }
    else
    {

        if (!pos_set && !noPosChange)
        {
            ::SetWindowPos(m_hwndMain, HWND_TOP, workrect.left + (workwidth - m_winwidth) / 2,
                           workrect.top + (workheight - m_winheight) / 2, m_winwidth, m_winheight, showFlag | SWP_NOSIZE);
        }
        if (!size_set && !noSizeChange)
        {
            m_winwidth = act_width;
            m_winheight = act_height;
            ::SetWindowPos(m_hwndMain, HWND_TOP, workrect.left + (workwidth - m_winwidth) / 2,
                           workrect.top + (workheight - m_winheight) / 2, m_winwidth, m_winheight, showFlag | SWP_NOMOVE);
        }
    }

    if (std::wcslen(m_opts->m_ClassName.data()) == 0)
    {
        ::SetForegroundWindow(m_hwndMain);
    }

    if (m_opts->m_ShowToolbar)
    {
        ::MoveWindow(m_hwndTBwin, 0, 0, workwidth, m_TBr.bottom - m_TBr.top, TRUE);
    }

    if (m_opts->m_ShowToolbar)
    {
        ::MoveWindow(m_hwndTB, 0, 0, m_winwidth - 200, m_TBr.bottom - m_TBr.top, TRUE);
    }

    if (m_opts->m_ShowToolbar)
    {
        ::ShowWindow(m_hwndTB, SW_SHOW);
    }
    else
    {
        ::ShowWindow(m_hwndTB, SW_HIDE);
    }

    if (m_opts->m_ShowToolbar)
    {
        ::ShowWindow(m_hwndTBwin, SW_SHOW);
    }
    else
    {
        ::ShowWindow(m_hwndTBwin, SW_HIDE);
    }
}

// We keep a local copy of the whole screen. This is not strictly necessary
// for VNC, but makes scrolling & deiconifying much smoother.

void ClientConnection::CreateLocalFramebuffer() { omni_mutex_lock l(m_bitmapdcMutex); }

void ClientConnection::SetupPixelFormat()
{
    // Have we requested a reduction to 8-bit?
    if (m_opts->m_Use8Bit)
    {
        switch (m_opts->m_Use8Bit)
        {
        case rfbPF256Colors:
            m_myFormat = vnc8bitFormat;
            break;
        case rfbPF64Colors:
            m_myFormat = vnc8bitFormat_64;
            break;
        case rfbPF8Colors:
            m_myFormat = vnc8bitFormat_8;
            break;
        case rfbPF8GreyColors:
            m_myFormat = vnc8bitFormat_8Grey;
            break;
        case rfbPF4GreyColors:
            m_myFormat = vnc8bitFormat_4Grey;
            break;
        case rfbPF2GreyColors:
            m_myFormat = vnc8bitFormat_2Grey;
            break;
        }
        vnclog.Print(2, _T("Requesting 8-bit truecolour\n"));
        // We don't support colormaps so we'll ask the server to convert
    }
    else if (!m_si.format.trueColour)
    {
        // We'll just request a standard 16-bit truecolor
        vnclog.Print(2, _T("Requesting 16-bit truecolour\n"));
        m_myFormat = vnc16bitFormat;
    }
    else if ((m_si.format.bitsPerPixel != 8) && (m_si.format.bitsPerPixel != 16) && (m_si.format.bitsPerPixel != 32))
    {
        vnclog.Print(2, _T("Requesting 32-bit truecolour\n"));
        m_myFormat = vnc32bitFormat;
    }
    else
    {
        // Normally we just use the sever's format suggestion
        m_myFormat = m_si.format;
        m_myFormat.bigEndian = 0; // except always little endian

        // It's silly requesting more bits than our current display has, but
        // in fact it doesn't usually amount to much on the network.
        // Windows doesn't support 8-bit truecolour.
        // If our display is palette-based, we want more than 8-bit anyway,
        // unless we're going to start doing palette stuff at the server.
        // So the main use would be a 24-bit true-colour desktop being viewed
        // on a 16-bit true-colour display, and unless you have lots of images
        // and hence lots of raw-encoded stuff, the size of the pixel is not
        // going to make much difference.
        //   We therefore don't bother with any restrictions, but here's the
        // start of the code if we wanted to do it.

        if (false)
        {
            // Get a DC for the root window
            TempDC hrootdc(nullptr);
            int localBitsPerPixel = ::GetDeviceCaps(hrootdc, BITSPIXEL);
            int localRasterCaps = ::GetDeviceCaps(hrootdc, RASTERCAPS);
            vnclog.Print(2, _T("Memory DC has depth of %d and %s pallete-based.\n"), localBitsPerPixel,
                         (localRasterCaps & RC_PALETTE) ? "is" : "is not");

            // If we're using truecolor, and the server has more bits than we do
            if ((localBitsPerPixel > m_myFormat.depth) && !(localRasterCaps & RC_PALETTE))
            {
                m_myFormat.depth = localBitsPerPixel;

                // create a bitmap compatible with the current display
                // call GetDIBits twice to get the colour info.
                // set colour masks and shifts
            }
        }
    }

    // The endian will be set before sending
}

void ClientConnection::SetFormatAndEncodings()
{
    // Set pixel format to myFormat

    rfbSetPixelFormatMsg spf;
    std::memset(&spf, 0, sizeof(rfbSetPixelFormatMsg));

    spf.type = rfbSetPixelFormat;
    spf.format = m_myFormat;
    spf.format.redMax = Swap16IfLE(spf.format.redMax);
    spf.format.greenMax = Swap16IfLE(spf.format.greenMax);
    spf.format.blueMax = Swap16IfLE(spf.format.blueMax);

    WriteExactQueue(reinterpret_cast<char*>(&spf), sz_rfbSetPixelFormatMsg, rfbSetPixelFormat);

    // The number of bytes required to hold at least one pixel.
    m_minPixelBytes = (m_myFormat.bitsPerPixel + 7) >> 3;

    // Set encodings
    char buf[sz_rfbSetEncodingsMsg + MAX_ENCODINGS * 4];

    rfbSetEncodingsMsg* se = reinterpret_cast<rfbSetEncodingsMsg*>(buf);
    CARD32* encs = reinterpret_cast<CARD32*>((&buf[sz_rfbSetEncodingsMsg]));
    se->type = rfbSetEncodings;
    se->nEncodings = 0;

    bool useCompressLevel{ false };
    int i{ 0 };
    //no u2 supported, even when it was selected
    //
    if (!new_ultra_server)
    {
        for (std::vector<int>::iterator it = m_opts->m_PreferredEncodings.begin(); it != m_opts->m_PreferredEncodings.end(); ++it)
        {
            if (*it == rfbEncodingUltra2)
            {
                *it = rfbEncodingZRLE;
            }
        }
    }
    // Put the preferred encoding first, and change it if the
    // preferred encoding is not actually usable.
    std::vector<int> preferred_encodings = m_opts->m_PreferredEncodings;

    for (std::vector<int>::iterator it = preferred_encodings.begin(); it != preferred_encodings.end(); ++it)
    {
        if ((*it == rfbEncodingZlib) && m_opts->m_fEnableZstd)
        {
            preferred_encodings.insert(preferred_encodings.begin(), 1, rfbEncodingZstd);
        }
        else if ((*it == rfbEncodingTight) && m_opts->m_fEnableZstd)
        {
            preferred_encodings.insert(preferred_encodings.begin(), 1, rfbEncodingTightZstd);
        }
        else if ((*it == rfbEncodingZlibHex) && m_opts->m_fEnableZstd)
        {
            preferred_encodings.insert(preferred_encodings.begin(), 1, rfbEncodingZstdHex);
        }
        //else if (*it == rfbEncodingZRLE && m_opts->m_fEnableZstd)
        //	preferred_encodings.insert(preferred_encodings.begin(), 1, rfbEncodingZSTDRLE);
        else if ((*it == rfbEncodingZYWRLE) && m_opts->m_fEnableZstd)
        {
            preferred_encodings.insert(preferred_encodings.begin(), 1, rfbEncodingZSTDYWRLE);
        }
        break;
    }

    if (preferred_encodings.end() != std::find(preferred_encodings.begin(), preferred_encodings.end(), rfbEncodingZYWRLE))
    {
        zywrle = 1;
    }
    else
    {
        zywrle = 0;
    }
#ifdef _XZ
    if (preferred_encodings.end() != std::find(preferred_encodings.begin(), preferred_encodings.end(), rfbEncodingXZYW))
    {
        xzyw = 1;
    }
    else
    {
        xzyw = 0;
    }
#endif


    // Now we go through and put in all the other encodings in order.
    // We do rather assume that the most recent encoding is the most
    // desirable!
    for (i = LASTENCODING; i >= rfbEncodingRaw; --i)
    {
        if (m_opts->m_UseEnc[static_cast<unsigned long long>(i)] &&
            (preferred_encodings.end() == std::find(preferred_encodings.begin(), preferred_encodings.end(), i)))
        {
            preferred_encodings.push_back(i);
        }
    }

    for (std::vector<int>::iterator it = preferred_encodings.begin(); it != preferred_encodings.end(); ++it)
    {
        if ((*it == rfbEncodingZlib) || (*it == rfbEncodingTight) || (*it == rfbEncodingZlibHex)
#ifdef _XZ
            || (*it == rfbEncodingXZ) || (*it == rfbEncodingXZYW)
#endif
        )
        {
            useCompressLevel = true;
        }

        encs[se->nEncodings++] = static_cast<unsigned int>(Swap32IfLE(*it));
    }

    // Tight - Request desired compression level if applicable
    if (useCompressLevel && m_opts->m_useCompressLevel && (m_opts->m_compressLevel >= 0) && (m_opts->m_compressLevel <= 9))
    {
        encs[se->nEncodings++] = Swap32IfLE(rfbEncodingCompressLevel0 + static_cast<unsigned int>(m_opts->m_compressLevel));
    }

    // Tight - Request cursor shape updates if enabled by user
    if (m_opts->m_requestShapeUpdates)
    {
        //encs[se->nEncodings++] = Swap32IfLE(rfbEncodingXCursor);
        encs[se->nEncodings++] = Swap32IfLE(rfbEncodingRichCursor);
        if (!m_opts->m_ignoreShapeUpdates)
        {
            encs[se->nEncodings++] = Swap32IfLE(rfbEncodingPointerPos);
        } // marscha PointerPos
    }

    // Tight - Request JPEG quality level if JPEG compression was enabled by user
    if (m_opts->m_enableJpegCompression && (m_opts->m_jpegQualityLevel >= 0) && (m_opts->m_jpegQualityLevel <= 9))
    {
        encs[se->nEncodings++] = Swap32IfLE(rfbEncodingQualityLevel0 + static_cast<unsigned int>(m_opts->m_jpegQualityLevel));
    }

    // Modif sf@2002
    //Tell the server that we support the special Zlibencoding
    //removed old Xor, rfbEncodingQueueEnable just combine small updates
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingQueueEnable);

    // Tight - LastRect - SINGLE WINDOW
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingLastRect);
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingNewFBSize);
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingExtDesktopSize);

    // Modif sf@2002
    if (m_opts->m_fEnableCache)
    {
        encs[se->nEncodings++] = Swap32IfLE(rfbEncodingCacheEnable);
        // vnclog.Print(0, _T("Cache: Enable Cache sent to Server\n"));
    }

    // len = sz_rfbSetEncodingsMsg + se->nEncodings * 4;
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingServerState);
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingEnableKeepAlive);
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingEnableIdleTime);
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingFTProtocolVersion);
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingpseudoSession);
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingMonitorInfo);
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingUnicodeTextChat);
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingHighResolutionWheel);
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingChatFileTransfer);
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingXvp);

    // adzm - 2010-07 - Extended clipboard
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingExtendedClipboard);

    // all multithreaded versions of the plugins support streaming
    if (m_fUsePlugin && m_pDSMPlugin && m_pDSMPlugin->IsEnabled() && m_pDSMPlugin->SupportsMultithreaded())
    {
        encs[se->nEncodings++] = Swap32IfLE(rfbEncodingPluginStreaming);
    }

#ifdef _Gii
    if (m_opts->m_giiEnable)
    {
        encs[se->nEncodings++] = Swap32IfLE(rfbEncodingGII);
    }
#endif


    // sf@2002 - DSM Plugin
    int nEncodings = se->nEncodings;
    se->nEncodings = Swap16IfLE(se->nEncodings);
    // WriteExact((char *)buf, len);

    WriteExact(reinterpret_cast<char*>(buf), static_cast<int>(sz_rfbSetEncodingsMsg + sizeof(CARD32) * nEncodings), rfbSetEncodings);
}
void ClientConnection::Createdib()
{
    omni_mutex_lock l(m_bitmapdcMutex);
    if (!ViewerBounds::framebuffer(m_si.framebufferWidth, m_si.framebufferHeight, m_myFormat.bitsPerPixel / 8))
    {
        throw ErrorException(L"Invalid framebuffer dimensions.");
    }
    TempDC hdc(m_hwndcn);
    BitmapInfo bi;
    UINT iUsage;
    std::memset(&bi, 0, sizeof(bi));

    iUsage = m_myFormat.trueColour ? DIB_RGB_COLORS : DIB_PAL_COLORS;
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biBitCount = m_myFormat.bitsPerPixel;
    bi.bmiHeader.biSizeImage = (m_myFormat.bitsPerPixel / 8) * m_si.framebufferWidth * m_si.framebufferHeight;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biWidth = m_si.framebufferWidth;
    bi.bmiHeader.biHeight = -m_si.framebufferHeight;
    bi.bmiHeader.biCompression = (m_myFormat.bitsPerPixel > 8) ? BI_BITFIELDS : BI_RGB;
    bi.mask.red = static_cast<CARD32>(m_myFormat.redMax) << m_myFormat.redShift;
    bi.mask.green = static_cast<CARD32>(m_myFormat.greenMax) << m_myFormat.greenShift;
    bi.mask.blue = static_cast<CARD32>(m_myFormat.blueMax) << m_myFormat.blueShift;

    if (directx_used)
    {
        directx_output->DestroyD3D();
        directx_used = false;
    }
    if (m_hmemdc != nullptr)
    {
        ::DeleteDC(m_hmemdc);
        m_hmemdc = nullptr;
        m_DIBbits = nullptr;
    }
    if (m_membitmap != nullptr)
    {
        ::DeleteObject(m_membitmap);
        m_membitmap = nullptr;
    }
    m_hmemdc = ::CreateCompatibleDC(m_hBitmapDC);
    m_membitmap = ::CreateDIBSection(m_hmemdc, reinterpret_cast<BITMAPINFO*>(&bi.bmiHeader), iUsage, &m_DIBbits, nullptr, 0);
    if (!m_DIBbits)
    {
        vnclog.Print(0, _T("CreateDIBSection failed\n"));
        throw ErrorException(L"CreateDIBSection failed");
    }
    std::memset(reinterpret_cast<char*>(m_DIBbits), 128, bi.bmiHeader.biSizeImage);

    {
        ObjectSelector bb(m_hmemdc, m_membitmap);

        if ((m_myFormat.bitsPerPixel == 8) && m_myFormat.trueColour)
        {
            struct Colour
            {
                int r, g, b;
            };
            std::array<Colour, 256U> rgbQ;
            for (int i{ 0 }; i < (1 << (m_myFormat.depth)); ++i)
            {
                rgbQ[static_cast<unsigned long long>(i)].b =
                    ((((i >> m_myFormat.blueShift) & m_myFormat.blueMax) * 65535) + m_myFormat.blueMax / 2) / m_myFormat.blueMax;
                rgbQ[static_cast<unsigned long long>(i)].g = ((((i >> m_myFormat.greenShift) & m_myFormat.greenMax) * 65535) + m_myFormat.greenMax / 2) /
                            m_myFormat.greenMax;
                rgbQ[static_cast<unsigned long long>(i)].r =
                    ((((i >> m_myFormat.redShift) & m_myFormat.redMax) * 65535) + m_myFormat.redMax / 2) / m_myFormat.redMax;
            }

            for (int ii{ 0 }; ii < 256; ++ii)
            {
                bi.color[ii].rgbRed = rgbQ[ii].r >> 8;
                bi.color[ii].rgbGreen = rgbQ[ii].g >> 8;
                bi.color[ii].rgbBlue = rgbQ[ii].b >> 8;
                bi.color[ii].rgbReserved = 0;
            }
            ::SetDIBColorTable(m_hmemdc, 0, 256, bi.color);
        }
        if (m_opts->m_fEnableCache)
        {
            if (m_DIBbitsCache != nullptr)
            {
                delete[] m_DIBbitsCache;
            }
            int Pitch = m_si.framebufferWidth * m_myFormat.bitsPerPixel / 8;
            if (Pitch % 4)
            {
                Pitch += 4 - Pitch % 4;
            }

            m_DIBbitsCache = new BYTE[static_cast<unsigned long long>(Pitch * m_si.framebufferHeight)];
            vnclog.Print(0, _T("Cache: Cache buffer bitmap creation\n"));
        }
    }
    if (m_opts->m_Directx && !m_opts->m_showExtend && !m_opts->m_fKeepAspect &&
        ((m_myFormat.bitsPerPixel == 32) || (m_myFormat.bitsPerPixel == 16)))
        if (!FAILED(directx_output->InitD3D(m_hwndcn, m_hwndMain, m_si.framebufferWidth, m_si.framebufferHeight, false,
                                            m_myFormat.bitsPerPixel, m_myFormat.redShift)))
        {
            if (directx_output->m_directxformat.bitsPerPixel == m_myFormat.bitsPerPixel)
            {
                directx_used = true;
                m_myFormat.redShift = static_cast<CARD8>(directx_output->m_directxformat.redShift);
                m_myFormat.greenShift = static_cast<CARD8>(directx_output->m_directxformat.greenShift);
                m_myFormat.blueShift = static_cast<CARD8>(directx_output->m_directxformat.blueShift);

                if (m_membitmap != nullptr)
                {
                    ::DeleteObject(m_membitmap);
                    m_membitmap = nullptr;
                }
                if (m_hmemdc != nullptr)
                {
                    ::DeleteDC(m_hmemdc);
                    m_hmemdc = nullptr;
                    m_DIBbits = nullptr;
                }
            }
            else
            {
                directx_output->DestroyD3D();
                directx_used = false;
            }
        }
}
// Closing down the connection.
// Close the socket, kill the thread.
void ClientConnection::KillThread()
{
    ResetWheelInput();
    m_bKillThread = true;
    m_running = false;

    if (m_sock != INVALID_SOCKET)
    {
        shutdown(m_sock, SD_BOTH);
        closesocket(m_sock);
        m_sock = INVALID_SOCKET;
        //adzm 2010-09
        m_nQueueBufferLength = 0;
    }
    ::WaitForSingleObject(KillEvent, 6000);
}

// sf@2007 - AutoReconnect
// When we want to autoreconnect we don't really kill the working thread
// and we keep intact most of the current clientconnection data
// We close the socket and suspend the thread for a while (socket polling)
// We also need to cleanup some parts, especially those dealing with data streams
void ClientConnection::SuspendThread()
{
    ResetWheelInput();
    m_bKillThread = true;
    m_running = false;

    // Reinit encoders stuff
    delete (zis);
    delete (zstdis);
    zis = new rdr::ZlibInStream;
    zstdis = new rdr::ZstdInStream;

#ifdef _XZ
    delete (xzis);
    xzis = new rdr::xzInStream;
#endif

    // Reinit DSM stuff
    m_nTO = 1;
    LoadDSMPlugin(true);
    // What is this doing here???
    // m_fUseProxy = false; << repeater block after reconnect+

    delete[] m_pNetRectBuf;
    m_pNetRectBuf = nullptr;
    m_fReadFromNetRectBuf = false;
    m_nNetRectBufOffset = 0;
    m_nReadSize = 0;
    m_nNetRectBufSize = 0;
    delete[] m_pZRLENetRectBuf;
    m_pZRLENetRectBuf = nullptr;
    m_fReadFromZRLENetRectBuf = false;
    m_nZRLENetRectBufOffset = 0;
    m_nZRLEReadSize = 0;
    m_nZRLENetRectBufSize = 0;
#ifdef _XZ
    delete[] m_pXZNetRectBuf;
    m_pXZNetRectBuf = nullptr;
    m_fReadFromXZNetRectBuf = false;
    m_nXZNetRectBufOffset = 0;
    m_nXZReadSize = 0;
    m_nXZNetRectBufSize = 0;
#endif

    if (m_sock != INVALID_SOCKET)
    {
        shutdown(m_sock, SD_BOTH);
        closesocket(m_sock);
        m_sock = INVALID_SOCKET;
        //adzm 2010-09
        m_nQueueBufferLength = 0;
    }
    m_fPluginStreamingIn = false;
    m_fPluginStreamingOut = false;
}
void ClientConnection::CloseWindows()
{
    ::SetEvent(KillEvent);
    if (m_hwndcn)
    {
        ::SendMessage(m_hwndcn, WM_CLOSE, 0, 1);
    }
    ::SetEvent(KillEvent);
    if (m_hwndMain)
    {
        ::SendMessage(m_hwndMain, WM_CLOSE, 0, 1);
    }
}
ClientConnection::~ClientConnection()
{

    omni_mutex_lock l(m_bitmapdcMutex);
    if (m_hwndStatus)
    {
        ::EndDialog(m_hwndStatus, 0);
    }
    ::WaitForSingleObject(KillUpdateThreadEvent, 6000);
    if (m_pNetRectBuf != nullptr)
    {
        delete[] m_pNetRectBuf;
    }
    LowLevelHook::Release();

    // Modif sf@2002 - File Transfer
    if (m_pFileTransfer)
    {
        delete (m_pFileTransfer);
    }

    // Modif sf@2002 - Text Chat
    if (m_pTextChat)
    {
        delete (m_pTextChat);
    }

    //adzm - 2009-06-21
    if (m_pPluginInterface)
    {
        delete m_pPluginInterface;
        m_pPluginInterface = nullptr;
        //adzm 2010-05-10
        m_pIntegratedPluginInterface = nullptr;
    }

    // Modif sf@2002 - DSMPlugin handling
    if (m_pDSMPlugin != nullptr)
    {
        delete (m_pDSMPlugin);
    }

    if (zis)
    {
        delete zis;
    }
    if (zstdis)
    {
        delete (zstdis);
    }
#ifdef _XZ
    if (xzis)
    {
        delete (xzis);
    }
#endif
    if (fis)
    {
        delete fis;
    }

    if (ultraVncZRaw)
    {
        delete ultraVncZRaw;
    }
    if (ultraVncZEncoded)
    {
        delete ultraVncZEncoded;
    }

    if (m_pZRLENetRectBuf != nullptr)
    {
        delete[] m_pZRLENetRectBuf;
    }
#ifdef _XZ
    if (m_pXZNetRectBuf != nullptr)
    {
        delete[] m_pXZNetRectBuf;
    }
#endif


    if (m_sock != INVALID_SOCKET)
    {
        shutdown(m_sock, SD_BOTH);
        closesocket(m_sock);
        m_sock = INVALID_SOCKET;
        //adzm 2010-09
        m_nQueueBufferLength = 0;
    }

    if (m_desktopName != nullptr)
    {
        delete[] m_desktopName;
    }
    if (m_desktopName_viewonly != nullptr)
    {
        delete[] m_desktopName_viewonly;
    }
    delete[] m_netbuf;

    if (m_DIBbitsCache != nullptr)
    {
        delete[] m_DIBbitsCache;
    }
    m_DIBbitsCache = nullptr;

    if (m_hBitmapDC != nullptr)
    {
        ::DeleteDC(m_hBitmapDC);
        m_hBitmapDC = nullptr;
    }
    //	if (m_hBitmap != NULL)
    //		DeleteObject(m_hBitmap);

    if (m_hPalette != nullptr)
    {
        ::DeleteObject(m_hPalette);
    }

    if (directx_used)
    {
        directx_used = false;
        directx_output->DestroyD3D();
    }

    if (m_hmemdc != nullptr)
    {
        ::DeleteDC(m_hmemdc);
        m_hmemdc = nullptr;
        m_DIBbits = nullptr;
    }
    if (m_membitmap != nullptr)
    {
        ::DeleteObject(m_membitmap);
        m_membitmap = nullptr;
    }
    //	if (flash) delete flash;
    m_pApp->DeregisterConnection(this);
    if (m_zipbuf != nullptr)
    {
        delete[] m_zipbuf;
    }
    if (m_filezipbuf != nullptr)
    {
        delete[] m_filezipbuf;
    }
    if (m_filechunkbuf != nullptr)
    {
        delete[] m_filechunkbuf;
    }
    if (m_zlibbuf != nullptr)
    {
        delete[] m_zlibbuf;
    }
    if (m_hwndTBwin != nullptr)
    {
        ::DestroyWindow(m_hwndTBwin);
    }
    if (rcSource != nullptr)
    {
        delete[] rcSource;
    }
    if (rcMask != nullptr)
    {
        delete[] rcMask;
    }
    if (KillEvent)
    {
        ::CloseHandle(KillEvent);
    }
    if (KillUpdateThreadEvent)
    {
        ::CloseHandle(KillUpdateThreadEvent);
    }
    if (ThreadSocketTimeout)
    {
        havetobekilled = false; //force SocketTimeout thread to quit
        ::WaitForSingleObject(ThreadSocketTimeout, 5000);
        ::CloseHandle(ThreadSocketTimeout);
    }
    if (m_statusThread)
    {
        ::CloseHandle(m_statusThread);
    }
    if (m_SavedAreaBIB)
    {
        delete[] m_SavedAreaBIB;
    }
    m_SavedAreaBIB = nullptr;
    if (m_keymap)
    {
        delete m_keymap;
        m_keymap = nullptr;
    }
    if (m_keymapJap)
    {
        delete m_keymapJap;
        m_keymapJap = nullptr;
    }
#ifdef _Gii
    if (mytouch)
    {
        delete mytouch;
        mytouch = nullptr;
    }
#endif
    delete directx_output;
    delete ultraVncZlib;
    ::DeleteCriticalSection(&crit);
}

// You can specify a dx & dy outside the limits; the return value will
// tell you whether it actually scrolled.
bool ClientConnection::ScrollScreen(int dx, int dy, const bool absolute)
{
    if (absolute)
    {
        dx = dx - m_hScrollPos;
        dy = dy - m_vScrollPos;
    }
    else
    {
        dx = maximum(dx, -m_hScrollPos);
        dx = min(dx, m_hScrollMax - (m_cliwidth)-m_hScrollPos);
        dy = maximum(dy, -m_vScrollPos);
        dy = min(dy, m_vScrollMax - (m_cliheight)-m_vScrollPos);
    }
    if (dx || dy)
    {
        m_hScrollPos += dx;
        m_vScrollPos += dy;
        RECT clirect;
        RECT Rtb;
        ::GetClientRect(m_hwndMain, &clirect);
        if (m_opts->m_ShowToolbar)
        {
            ::GetClientRect(m_hwndTBwin, &Rtb);
        }
        else
        {
            Rtb.top = 0;
            Rtb.bottom = 0;
        }

        clirect.top += Rtb.top;
        clirect.bottom += Rtb.bottom;
        ::ScrollWindowEx(m_hwndcn, -dx, -dy, nullptr, &clirect, nullptr, nullptr, SW_INVALIDATE);
        UpdateScrollbars();
        ::UpdateWindow(m_hwndcn);

        return true;
    }
    return false;
}

// ProcessPointerEvent handles the delicate case of emulating 3 buttons
// on a two button mouse, then passes events off to SubProcessPointerEvent.
inline bool ClientConnection::ProcessPointerEvent(int x, int y, DWORD keyflags, const UINT msg)
{
    //adzm 2010-09 - Throttle mousemove events
    if (msg == WM_MOUSEMOVE)
    {
        if ((prevMouseX != x) || (prevMousey != y) || (prevMousekeyflags != keyflags))
        {
            prevMouseX = x;
            prevMousey = y;
            prevMousekeyflags = keyflags;
            bool bMouseKeyDown = (keyflags & (MK_LBUTTON | MK_MBUTTON | MK_RBUTTON | MK_XBUTTON1 | MK_XBUTTON2)) != 0;
            if (m_PendingMouseMove.ShouldThrottle(bMouseKeyDown))
            {
                m_PendingMouseMove.x = x;
                m_PendingMouseMove.y = y;
                m_PendingMouseMove.keyflags = keyflags;
                m_PendingMouseMove.bValid = true;

                m_flushMouseMoveTimer =
                    ::SetTimer(m_hwndcn, IDT_FLUSHMOUSEMOVETIMER, m_PendingMouseMove.dwMinimumMouseMoveInterval, nullptr);

                // this is the only time we will return false!
                return false;
            }
            else
            {
                m_PendingMouseMove.bValid = false;
                m_PendingMouseMove.dwLastSentMouseMove = ::GetTickCount();
            }
        }
        else
        {
            // Option if not UltraVNC Server, more then one Client
            if (m_opts->m_BlockSameMouse)
            {
                return false;
            }
        }
    }
    else
    {
        //adzm 2010-09 - If we are sending an input, ensure the mouse is moved to the last known spot before sending
        //the input message
        FlushThrottledMouseMove();
    }
    if (m_opts->m_Emul3Buttons)
    {
        // XXX To be done:
        // If this is a left or right press, the user may be
        // about to press the other button to emulate a middle press.
        // We need to start a timer, and if it expires without any
        // further presses, then we send the button press.
        // If a press of the other button, or any release, comes in
        // before timer has expired, we cancel timer & take different action.
        if (m_waitingOnEmulateTimer)
        {
            if ((msg == WM_LBUTTONUP) || (msg == WM_RBUTTONUP) || (std::abs(x - m_emulateButtonPressedX) > m_opts->m_Emul3Fuzz) ||
                (std::abs(y - m_emulateButtonPressedY) > m_opts->m_Emul3Fuzz))
            {
                // if button released or we moved too far then cancel.
                // First let the remote know where the button was down
                SubProcessPointerEvent(m_emulateButtonPressedX, m_emulateButtonPressedY, m_emulateKeyFlags);
                // Then tell it where we are now
                SubProcessPointerEvent(x, y, keyflags);
            }
            else if (((msg == WM_LBUTTONDOWN) && (m_emulateKeyFlags & MK_RBUTTON)) ||
                     ((msg == WM_RBUTTONDOWN) && (m_emulateKeyFlags & MK_LBUTTON)))
            {
                // Triggered an emulate; remove left and right buttons, put
                // in middle one.
                DWORD emulatekeys = keyflags & static_cast<DWORD>(~(MK_LBUTTON | MK_RBUTTON));
                emulatekeys |= MK_MBUTTON;
                SubProcessPointerEvent(x, y, emulatekeys);

                m_emulatingMiddleButton = true;
            }
            else
            {
                // handle movement normally & don't kill timer.
                // just remove the pressed button from the mask.
                const DWORD keymask = m_emulateKeyFlags & (MK_LBUTTON | MK_RBUTTON);
                DWORD emulatekeys = keyflags & ~keymask;
                SubProcessPointerEvent(x, y, emulatekeys);
                return true;
            }

            // if we reached here, we don't need the timer anymore.
            ::KillTimer(m_hwndcn, m_emulate3ButtonsTimer);
            m_waitingOnEmulateTimer = false;
        }
        else if (m_emulatingMiddleButton)
        {
            if (((keyflags & MK_LBUTTON) == 0) && ((keyflags & MK_RBUTTON) == 0))
            {
                // We finish emulation only when both buttons come back up.
                m_emulatingMiddleButton = false;
                SubProcessPointerEvent(x, y, keyflags);
            }
            else
            {
                // keep emulating.
                DWORD emulatekeys = keyflags & static_cast<DWORD>(~(MK_LBUTTON | MK_RBUTTON));
                emulatekeys |= MK_MBUTTON;
                SubProcessPointerEvent(x, y, emulatekeys);
            }
        }
        else
        {
            // Start considering emulation if we've pressed a button
            // and the other isn't pressed.
            if (((msg == WM_LBUTTONDOWN) && !(keyflags & MK_RBUTTON)) || ((msg == WM_RBUTTONDOWN) && !(keyflags & MK_LBUTTON)))
            {
                // Start timer for emulation.
                m_emulate3ButtonsTimer = ::SetTimer(m_hwndcn, IDT_EMULATE3BUTTONSTIMER, m_opts->m_Emul3Timeout, nullptr);

                if (!m_emulate3ButtonsTimer)
                {
                    vnclog.Print(0, _T("Failed to create timer for emulating 3 buttons"));
                    ::PostMessage(m_hwndMain, WM_CLOSE, 0, 1);
                    return true;
                }

                m_waitingOnEmulateTimer = true;

                // Note that we don't send the event here; we're batching it for
                // later.
                m_emulateKeyFlags = keyflags;
                m_emulateButtonPressedX = x;
                m_emulateButtonPressedY = y;
            }
            else
            {
                // just send event noramlly
                SubProcessPointerEvent(x, y, keyflags);
            }
        }
    }
    else
    {
        SubProcessPointerEvent(x, y, keyflags);
    }

    return true;
}

//adzm 2010-09 - Ensure the mouse is moved to the last known spot
bool ClientConnection::FlushThrottledMouseMove()
{
    if (m_flushMouseMoveTimer != 0)
    {
        ::KillTimer(m_hwndcn, m_flushMouseMoveTimer);
        m_flushMouseMoveTimer = 0;
    }
    if (m_PendingMouseMove.bValid)
    {
        m_PendingMouseMove.bValid = false;
        m_PendingMouseMove.dwLastSentMouseMove = ::GetTickCount();

        SubProcessPointerEvent(m_PendingMouseMove.x, m_PendingMouseMove.y, m_PendingMouseMove.keyflags);

        return true;
    }

    return false;
}

// SubProcessPointerEvent takes windows positions and flags and converts
// them into VNC ones.

inline void ClientConnection::SubProcessPointerEvent(const int x, const int y, const DWORD keyflags)
{
    int mask;

    if (m_opts->m_SwapMouse)
    {
        mask = (((keyflags & MK_LBUTTON) ? rfbButton1Mask : 0) | ((keyflags & MK_MBUTTON) ? rfbButton3Mask : 0) |
                ((keyflags & MK_RBUTTON) ? rfbButton2Mask : 0));
    }
    else
    {
        mask = (((keyflags & MK_LBUTTON) ? rfbButton1Mask : 0) | ((keyflags & MK_MBUTTON) ? rfbButton2Mask : 0) |
                ((keyflags & MK_RBUTTON) ? rfbButton3Mask : 0));
    }

    if (static_cast<short>(HIWORD(keyflags)) > 0)
    {
        mask |= rfbButton4Mask;
    }
    else if (static_cast<short>(HIWORD(keyflags)) < 0)
    {
        mask |= rfbButton5Mask;
    }

    try
    {
        int x_scaled = (x + m_hScrollPos) * m_opts->m_scale_den / m_opts->m_scale_num;
        int y_scaled = (y + m_vScrollPos) * m_opts->m_scale_den / m_opts->m_scale_num;

        if (m_opts->m_Directx)
        {
            int areaW = m_cliwidth;
            int areaH = m_opts->m_ShowToolbar ? m_cliheight - m_TBr.bottom : m_cliheight;
            if (m_opts->m_fKeepAspect)
            {
                RECT cnrect;
                ::GetClientRect(m_hwndcn, &cnrect);
                areaW = cnrect.right - cnrect.left;
                areaH = cnrect.bottom - cnrect.top;
            }
            if (m_opts->m_fKeepAspect && (areaW > 0) && (areaH > 0))
            {
                // Image is centred and letterboxed - undo offset and scale
                float ratio = min(static_cast<float>(areaW) / static_cast<float>(m_si.framebufferWidth),
                                  static_cast<float>(areaH) / static_cast<float>(m_si.framebufferHeight));
                int imgW = static_cast<int>((m_si.framebufferWidth * ratio));
                int imgH = static_cast<int>((m_si.framebufferHeight * ratio));
                if ((imgW > 0) && (imgH > 0))
                {
                    x_scaled = (x - (areaW - imgW) / 2) * m_si.framebufferWidth / imgW;
                    y_scaled = (y - (areaH - imgH) / 2) * m_si.framebufferHeight / imgH;
                    if (x_scaled < 0)
                    {
                        x_scaled = 0;
                    }
                    if (y_scaled < 0)
                    {
                        y_scaled = 0;
                    }
                    if (x_scaled > static_cast<int>(m_si.framebufferWidth) - 1)
                    {
                        x_scaled = m_si.framebufferWidth - 1;
                    }
                    if (y_scaled > static_cast<int>(m_si.framebufferHeight) - 1)
                    {
                        y_scaled = m_si.framebufferHeight - 1;
                    }
                }
                else
                {
                    x_scaled = 0;
                    y_scaled = 0;
                }
            }
            else
            {
                x_scaled = (x)*m_si.framebufferWidth / m_cliwidth;
                if (m_opts->m_ShowToolbar)
                {
                    y_scaled = (y)*m_si.framebufferHeight / (m_cliheight - m_TBr.bottom);
                }
                else
                {
                    y_scaled = (y)*m_si.framebufferHeight / m_cliheight;
                }
            }
        }

        SendPointerEvent(x_scaled, y_scaled, mask);

        if (static_cast<short>(HIWORD(keyflags)) != 0)
        {
            // Immediately send a "button-up" after mouse wheel event.
            mask &= !(rfbButton4Mask | rfbButton5Mask);
            SendPointerEvent(x_scaled, y_scaled, mask);
        }
    }
    catch (Exception& e)
    {
        if (m_autoReconnect == 0)
        {
            e.Report();
        }
        ::PostMessage(m_hwndMain, WM_CLOSE, static_cast<WPARAM>(reconnectcounter), 1);
    }
}

// Wheel state changes and sends are serialized with reconnect/reset. A server
// acknowledgment is posted to the UI thread, which also processes input.
void ClientConnection::ResetWheelInput()
{
    omni_mutex_lock lock(m_wheelMutex);
    ++m_wheelGeneration;
    m_wheelConnectionActive = false;
    m_wheelInput.Reset();
}

bool ClientConnection::WheelInputAllowed() const
{
    return m_wheelConnectionActive && m_running && !m_opts->m_ViewOnly && !m_remote_mouse_disable &&
           !(m_pFileTransfer->m_fFileTransferRunning && (m_pFileTransfer->m_fVisible || m_pFileTransfer->UsingOldProtocol())) &&
           !(m_pTextChat->m_fTextChatRunning && m_pTextChat->m_fVisible);
}

void ClientConnection::SetWheelSupport(const WPARAM generation, const bool enabled)
{
    omni_mutex_lock lock(m_wheelMutex);
    if (!m_wheelConnectionActive || (generation != m_wheelGeneration))
    {
        return;
    }
    m_wheelInput.SetPrecise(enabled);
    if (enabled && m_wheelInput.HasPending() && WheelInputAllowed())
    {
        FlushThrottledMouseMove();
        m_wheelInput.FlushPending(
            [this](const bool precise, const unsigned axis, const int delta) { SendWheelEvent(precise, axis, delta); });
        FlushWriteQueue(true, 5);
    }
}

void ClientConnection::ProcessMouseWheel(const unsigned axis, const int delta)
{
    omni_mutex_lock lock(m_wheelMutex);
    if (!delta || !WheelInputAllowed())
    {
        return;
    }
    // Put a previously throttled move before the wheel, using its scaled position.
    FlushThrottledMouseMove();
    m_wheelInput.Process(
        axis, delta, [this](const bool precise, const unsigned axis, const int delta) { SendWheelEvent(precise, axis, delta); });
}

void ClientConnection::SendWheelEvent(const bool precise, const unsigned axis, const int delta)
{
    if (precise)
    {
        // A cached position can lie beyond an edge after a framebuffer resize.
        int x = maximum(0, minimum(oldPointerX, static_cast<int>(m_si.framebufferWidth) - 1));
        int y = maximum(0, minimum(oldPointerY, static_cast<int>(m_si.framebufferHeight) - 1));
        rfbHighResolutionWheelMsg msg = MakeHighResolutionWheel(axis, delta, static_cast<unsigned int>(x), static_cast<unsigned int>(y));
        WriteExactQueue_timeout(reinterpret_cast<char*>(&msg), sz_rfbHighResolutionWheelMsg, rfbHighResolutionWheel, 5);
    }
    else
    {
        int mask = axis == rfbWheelVertical ? (delta > 0 ? rfbWheelUpMask : rfbWheelDownMask)
                                            : (delta > 0 ? rfbWheelRightMask : rfbWheelLeftMask);
        SendPointerEvent(oldPointerX, oldPointerY, oldButtonMask | mask);
        SendPointerEvent(oldPointerX, oldPointerY, oldButtonMask & ~mask);
    }
}

//
// SendPointerEvent.
//

inline void ClientConnection::SendPointerEvent(int x, int y, int buttonMask)
{
    if (m_pFileTransfer->m_fFileTransferRunning && (m_pFileTransfer->m_fVisible || m_pFileTransfer->UsingOldProtocol()))
    {
        return;
    }
    if (m_pTextChat->m_fTextChatRunning && m_pTextChat->m_fVisible)
    {
        return;
    }

    //omni_mutex_lock l(m_UpdateMutex);

    /*
    newtick=GetTickCount();
    if ((newtick-oldtick)<100) return;
    oldtick=newtick;
    */

    rfbPointerEventMsg pe;

    oldPointerX = x;
    oldPointerY = y;
    oldButtonMask = buttonMask;
    pe.type = rfbPointerEvent;
    pe.buttonMask = buttonMask;
    if (x < 0)
    {
        x = 0;
    }
    if (y < 0)
    {
        y = 0;
    }
    // tight cursor handling
    SoftCursorMove(x, y);
    pe.x = Swap16IfLE(x);
    pe.y = Swap16IfLE(y);
    //adzm 2010-09
    WriteExactQueue_timeout(reinterpret_cast<char*>(&pe), sz_rfbPointerEventMsg, rfbPointerEvent, 5); // sf@2002 - For DSM Plugin
}

//
// ProcessKeyEvent
//
// Normally a single Windows key event will map onto a single RFB
// key message, but this is not always the case. Much of the stuff
// here is to handle AltGr (=Ctrl-Alt) on international keyboards.
// Example cases:
//
//    We want Ctrl-F to be sent as:
//      Ctrl-Down, F-Down, F-Up, Ctrl-Up.
//    because there is no keysym for ctrl-f, and because the ctrl
//    will already have been sent by the time we get the F.
//
//    On German keyboards, @ is produced using AltGr-Q, which is
//    Ctrl-Alt-Q. But @ is a valid keysym in its own right, and when
//    a German user types this combination, he doesn't mean Ctrl-@.
//    So for this we will send, in total:
//
//      Ctrl-Down, Alt-Down,
//                 (when we get the AltGr pressed)
//
//      Alt-Up, Ctrl-Up, @-Down, Ctrl-Down, Alt-Down
//                 (when we discover that this is @ being pressed)
//
//      Alt-Up, Ctrl-Up, @-Up, Ctrl-Down, Alt-Down
//                 (when we discover that this is @ being released)
//
//      Alt-Up, Ctrl-Up
//                 (when the AltGr is released)

inline void ClientConnection::ProcessKeyEvent(const int virtKey, const DWORD keyData)
{
    bool down = ((keyData & 0x80000000l) == 0);

    // if virtkey found in mapping table, send X equivalent
    // else
    //   try to convert directly to ascii
    //   if result is in range supported by X keysyms,
    //      raise any modifiers, send it, then restore mods
    //   else
    //      calculate what the ascii would be without mods
    //      send that

    if (m_opts->m_JapKeyboard == 0)
    {
        try
        {
            m_keymap->PCtoX(virtKey, keyData, this);
        }
        catch (Exception& e)
        {
            if (m_autoReconnect == 0)
            {
                e.Report();
            }
            ::PostMessage(m_hwndMain, WM_CLOSE, static_cast<WPARAM>(reconnectcounter), 1);
        }
    }
    else
    {
        try
        {
            KeyActionSpec kas = m_keymapJap->PCtoX(static_cast<UINT>(virtKey), keyData);

            if (kas.releaseModifiers & KEYMAP_LCONTROL)
            {
                SendKeyEvent(XK_Control_L, false);
                vnclog.Print(5, _T("fake L Ctrl raised\n"));
            }
            if (kas.releaseModifiers & KEYMAP_LALT)
            {
                SendKeyEvent(XK_Alt_L, false);
                vnclog.Print(5, _T("fake L Alt raised\n"));
            }
            if (kas.releaseModifiers & KEYMAP_RCONTROL)
            {
                SendKeyEvent(XK_Control_R, false);
                vnclog.Print(5, _T("fake R Ctrl raised\n"));
            }
            if (kas.releaseModifiers & KEYMAP_RALT)
            {
                SendKeyEvent(XK_Alt_R, false);
                vnclog.Print(5, _T("fake R Alt raised\n"));
            }

            for (int i{ 0 }; (kas.keycodes[i] != XK_VoidSymbol) && (i < MaxKeysPerKey); ++i)
            {
                SendKeyEvent(kas.keycodes[i], down);
                //vnclog.Print(4, _T("Sent keysym %04x (%s)\n"),
                //	kas.keycodes[i], down ? _T("press") : _T("release"));
            }

            if (kas.releaseModifiers & KEYMAP_RALT)
            {
                SendKeyEvent(XK_Alt_R, true);
                vnclog.Print(5, _T("fake R Alt pressed\n"));
            }
            if (kas.releaseModifiers & KEYMAP_RCONTROL)
            {
                SendKeyEvent(XK_Control_R, true);
                vnclog.Print(5, _T("fake R Ctrl pressed\n"));
            }
            if (kas.releaseModifiers & KEYMAP_LALT)
            {
                SendKeyEvent(XK_Alt_L, false);
                vnclog.Print(5, _T("fake L Alt pressed\n"));
            }
            if (kas.releaseModifiers & KEYMAP_LCONTROL)
            {
                SendKeyEvent(XK_Control_L, false);
                vnclog.Print(5, _T("fake L Ctrl pressed\n"));
            }
        }
        catch (Exception& e)
        {
            if (m_autoReconnect == 0)
            {
                e.Report();
            }
            ::PostMessage(m_hwndMain, WM_CLOSE, 4, 1);
        }
    }
}

//
// SendKeyEvent
//

inline void ClientConnection::SendKeyEvent(CARD32 key, bool down)
{
    if (m_pFileTransfer->m_fFileTransferRunning && (m_pFileTransfer->m_fVisible || m_pFileTransfer->UsingOldProtocol()))
    {
        return;
    }
    if (m_pTextChat->m_fTextChatRunning && m_pTextChat->m_fVisible)
    {
        return;
    }

    rfbKeyEventMsg ke;
    std::memset(&ke, 0, sizeof(ke));

    ke.type = rfbKeyEvent;
    ke.down = down ? 1 : 0;
    ke.key = Swap32IfLE(key);
    //adzm 2010-09
    WriteExactQueue_timeout(reinterpret_cast<char*>(&ke), sz_rfbKeyEventMsg, rfbKeyEvent, 5);
}

//
// TypeClipboardAsKeystrokes
//
// Pasting does not work everywhere: the Windows sign-in / lock screen runs on
// its own desktop with no clipboard, so a long password cannot be pasted
// there. This types the LOCAL clipboard instead, one key event per
// character.
//
// Every character goes as a Unicode keysym (0x01000000 | code point) rather
// than as a key: the server then injects the exact character
// (SendInput/KEYEVENTF_UNICODE, needs EnableUnicodeInput=1) whatever keyboard
// layouts the two machines use. Sending plain Latin-1 keysyms would make the
// server re-map them through ITS layout, which is where "@", "{" or "€" go
// wrong.
//
void ClientConnection::TypeClipboardAsKeystrokes()
{
    if (m_opts->m_ViewOnly)
    {
        return;
    }

    std::wstring text;
    if (::OpenClipboard(m_hwndcn))
    {
        HANDLE h = ::GetClipboardData(CF_UNICODETEXT);
        if (h != nullptr)
        {
            const wchar_t* p = static_cast<const wchar_t*>(::GlobalLock(h));
            if (p != nullptr)
            {
                text = p;
                ::GlobalUnlock(h);
            }
        }
        ::CloseClipboard();
    }
    // A copied password often carries a line break: typing it would press
    // Enter and submit before the user has checked anything.
    while (!text.empty() && ((text.back() == L'\r') || (text.back() == L'\n')))
    {
        text.pop_back();
    }
    if (text.empty())
    {
        ::MessageBeep(MB_ICONWARNING);
        return;
    }
    const std::size_t kMaxChars{ 4096U };
    if (text.size() > kMaxChars)
    {
        ::MessageBox(m_hwndcn, _T("The clipboard holds more than 4096 characters - nothing was typed."),
                     _T("Type Clipboard as Keystrokes"), MB_OK | MB_ICONWARNING);
        return;
    }

    // The shortcut itself (Ctrl+Alt+Shift+V) may have sent these down to the
    // server; typed characters would otherwise arrive as Ctrl+Alt+<char>.
    const CARD32 modifiers[] = { XK_Shift_L, XK_Shift_R, XK_Control_L, XK_Control_R, XK_Alt_L, XK_Alt_R, XK_Super_L, XK_Super_R };
    for (CARD32 m : modifiers)
    {
        SendKeyEvent(m, false);
    }
    FlushWriteQueue(true, 5);

    constexpr CARD32 kUnicodeKeysymBase = 0x01000000;

    for (std::size_t i{ 0U }; i < text.size(); ++i)
    {
        const wchar_t c = text[i];
        CARD32 keysym;
        if (c == L'\r')
        {
            if ((i + 1 < text.size()) && (text[i + 1] == L'\n'))
            {
                ++i;
            }
            keysym = XK_Return;
        }
        else if (c == L'\n')
        {
            keysym = XK_Return;
        }
        else if (c == L'\t')
        {
            keysym = XK_Tab;
        }
        else if ((c < 0x20) || (c == 0x7F))
        {
            continue; // other control characters have no key to press
        }
        else
        {
            CARD32 codePoint = static_cast<CARD32>(c);
            if ((c >= 0xD800) && (c <= 0xDBFF))
            {
                // High surrogate: decode the UTF-16 pair into the real code point.
                if (i + 1 >= text.size())
                {
                    continue;
                }
                const wchar_t low = text[i + 1];
                if ((low < 0xDC00) || (low > 0xDFFF))
                {
                    continue;
                }
                codePoint = 0x10000 + ((static_cast<CARD32>(c) - 0xD800) << 10) + (static_cast<CARD32>(low) - 0xDC00);
                ++i;
            }
            else if ((c >= 0xDC00) && (c <= 0xDFFF))
            {
                // Lone low surrogate: nothing to press.
                continue;
            }
            keysym = kUnicodeKeysymBase | codePoint;
        }
        SendKeyEvent(keysym, true);
        SendKeyEvent(keysym, false);
        FlushWriteQueue(true, 5);
        // Paced, so a slow target (the sign-in screen) never drops one.
        ::Sleep(8);
    }
}

//
// SendClientCutText
//

void ClientConnection::SendClientCutText(char* const str, const int len)
{
    // adzm - 2010-07 - Extended clipboard
    if (m_pFileTransfer->m_fFileTransferRunning && (m_pFileTransfer->m_fVisible || m_pFileTransfer->UsingOldProtocol()))
    {
        vnclog.Print(6, _T("Ignoring SendClientCutText due to in-progress File Transfer\n"));
        return;
    }
    if (m_pTextChat->m_fTextChatRunning && m_pTextChat->m_fVisible)
    {
        vnclog.Print(6, _T("Ignoring SendClientCutText due to in-progress Text Chat\n"));
        return;
    }

    omni_mutex_lock l(m_clipMutex);

    // Convert ANSI to Unicode for comparison with m_strLastCutText (now std::wstring)
    int nWideLen = ::MultiByteToWideChar(CP_ACP, 0, str, -1, nullptr, 0);
    std::wstring strStrW;
    if (nWideLen > 0)
    {
        wchar_t* wideStr = new wchar_t[static_cast<unsigned long long>(nWideLen)];
        ::MultiByteToWideChar(CP_ACP, 0, str, -1, wideStr, nWideLen);
        strStrW = wideStr;
        delete[] wideStr;
    }

    if (!m_clipboard.m_strLastCutText.empty())
    {
        if (m_clipboard.m_strLastCutText.compare(strStrW) == 0)
        {
            vnclog.Print(6, _T("Ignoring SendClientCutText due to identical data\n"));
            return;
        }

        m_clipboard.m_strLastCutText = L"";
    }

    m_clipboard.m_strLastCutText = strStrW;

    rfbClientCutTextMsg cct;
    std::memset(&cct, 0, sizeof(cct));

    cct.type = rfbClientCutText;
    cct.length = static_cast<unsigned int>(Swap32IfLE(len));
    //adzm 2010-09
    WriteExactQueue(reinterpret_cast<char*>(&cct), sz_rfbClientCutTextMsg, rfbClientCutText);
    WriteExact(str, len);
    vnclog.Print(6, _T("Sent %d bytes of clipboard\n"), len);
}

// Copy any updated areas from the bitmap onto the screen.

inline void ClientConnection::DoBlit()
{
    //	if (m_hBitmap == NULL) return;
    if (!m_running)
    {
        return;
    }

    // No other threads can use bitmap DC
    //omni_mutex_lock l(m_bitmapdcMutex);

    PAINTSTRUCT ps;
    HDC hdc = ::BeginPaint(m_hwndcn, &ps);

    if (directx_used)
    {
        directx_output->paint();
    }
    else
    {
        // Select and realize hPalette
        //	PaletteSelector p(hdc, m_hPalette);
        //	ObjectSelector b(m_hBitmapDC, m_hBitmap);

        if (m_opts->m_delay)
        {
            // Display the area to be updated for debugging purposes
            /*
            COLORREF oldbgcol = SetBkColor(hdc, RGB(0,0,0));
            ::ExtTextOut(hdc, 0, 0, ETO_OPAQUE, &ps.rcPaint, NULL, 0, NULL);
            SetBkColor(hdc,oldbgcol);
            */
            // adzm - 2010-07 - Works better this way
            ::FillRect(hdc, &ps.rcPaint, ::GetSysColorBrush(COLOR_DESKTOP));
            ::Sleep(static_cast<DWORD>(m_pApp->m_options.m_delay));
        }

        if (m_opts->m_scaling || (m_opts->m_Directx && !m_opts->m_showExtend))
        {

            if (m_opts->m_Directx && !m_opts->m_showExtend)
            {

                RECT myclrect;
                ::GetClientRect(m_opts->m_fKeepAspect ? m_hwndcn : m_hwndMain, &myclrect);
                int w = myclrect.right - myclrect.left;
                int h = myclrect.bottom - myclrect.top;

                if (m_opts->m_ShowToolbar && !m_opts->m_fKeepAspect)
                {
                    h = h - m_TBr.bottom;
                }

                float horizontalRatio = static_cast<float>(w) / static_cast<float>(m_si.framebufferWidth);
                float verticalRatio = static_cast<float>(h) / static_cast<float>(m_si.framebufferHeight);

                if (m_opts->m_fKeepAspect)
                {
                    horizontalRatio = verticalRatio = min(horizontalRatio, verticalRatio);
                }

                ::SetStretchBltMode(hdc, HALFTONE);
                ::SetBrushOrgEx(hdc, 0, 0, nullptr);
                {
                    if (m_hmemdc)
                    {
                        ObjectSelector bb(m_hmemdc, m_membitmap);
                        if (m_opts->m_fKeepAspect)
                        {
                            // Letterbox: centre the image keeping its aspect
                            // ratio and fill the remaining area black.
                            int imgW = static_cast<int>((m_si.framebufferWidth * horizontalRatio));
                            int imgH = static_cast<int>((m_si.framebufferHeight * verticalRatio));
                            int offX = (w - imgW) / 2;
                            int offY = (h - imgH) / 2;
                            RECT img{ offX, offY, offX + imgW, offY + imgH };
                            RECT draw;
                            if ((offX > 0) || (offY > 0))
                            {
                                // Fill only the letterbox margins; the update
                                // region clips this to what actually needs it.
                                HBRUSH br = ::CreateSolidBrush(RGB(0, 0, 0));
                                RECT r{ 0, 0, w, offY };
                                ::FillRect(hdc, &r, br);
                                ::SetRect(&r, 0, offY + imgH, w, h);
                                ::FillRect(hdc, &r, br);
                                ::SetRect(&r, 0, offY, offX, offY + imgH);
                                ::FillRect(hdc, &r, br);
                                ::SetRect(&r, offX + imgW, offY, w, offY + imgH);
                                ::FillRect(hdc, &r, br);
                                ::DeleteObject(br);
                            }
                            if ((imgW > 0) && (imgH > 0) && IntersectRect(&draw, &ps.rcPaint, &img))
                            {
                                ::StretchBlt(hdc, draw.left, draw.top, draw.right - draw.left, draw.bottom - draw.top, m_hmemdc,
                                             static_cast<int>(((draw.left - offX) / horizontalRatio)),
                                             static_cast<int>(((draw.top - offY) / verticalRatio)),
                                             static_cast<int>(((draw.right - draw.left) / horizontalRatio)),
                                             static_cast<int>(((draw.bottom - draw.top) / verticalRatio)), SRCCOPY);
                            }
                        }
                        else
                        {
                            ::StretchBlt(hdc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left,
                                         ps.rcPaint.bottom - ps.rcPaint.top, m_hmemdc,
                                         static_cast<int>(((ps.rcPaint.left + m_hScrollPos) / horizontalRatio)),
                                         static_cast<int>(((ps.rcPaint.top + m_vScrollPos) / verticalRatio)),
                                         static_cast<int>(((ps.rcPaint.right - ps.rcPaint.left) / horizontalRatio)),
                                         static_cast<int>(((ps.rcPaint.bottom - ps.rcPaint.top) / verticalRatio)), SRCCOPY);
                        }
                    }
                }
            }
            else
            {

                int n = m_opts->m_scale_num;
                int d = m_opts->m_scale_den;
                int m = n % d;
                if (m == 0)
                {
                    // Text at High DPI Monitor 200% or 300%
                    ::SetStretchBltMode(hdc, BLACKONWHITE);
                }
                else
                {
                    ::SetStretchBltMode(hdc, HALFTONE);
                }

                ::SetBrushOrgEx(hdc, 0, 0, nullptr);
                {
                    if (m_hmemdc)
                    {
                        ObjectSelector bb(m_hmemdc, m_membitmap);
                        ::StretchBlt(hdc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left,
                                     ps.rcPaint.bottom - ps.rcPaint.top, m_hmemdc, (ps.rcPaint.left + m_hScrollPos) * d / n,
                                     (ps.rcPaint.top + m_vScrollPos) * d / n, (ps.rcPaint.right - ps.rcPaint.left) * d / n,
                                     (ps.rcPaint.bottom - ps.rcPaint.top) * d / n, SRCCOPY);
                    }
                }
            }
        }
        else
        {
            if (m_hmemdc)
            {
                ObjectSelector bb(m_hmemdc, m_membitmap);
                ::BitBlt(hdc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left,
                         ps.rcPaint.bottom - ps.rcPaint.top, m_hmemdc, ps.rcPaint.left + m_hScrollPos,
                         ps.rcPaint.top + m_vScrollPos, SRCCOPY);
            }
        }
    }
    ::EndPaint(m_hwndcn, &ps);
}

void ClientConnection::ShowConnInfo()
{
    std::array<TCHAR, 2048U> buf;
    std::array<wchar_t, 9U> kbdname;
    ::GetKeyboardLayoutNameW(kbdname.data());
    std::array<TCHAR, 16U> num;
    ::_snwprintf_s(buf.data(), 2048, _TRUNCATE,
                   L"Connected to: %s\n\r\n\r"
                   L"Host: %s  Port: %d\n\r"
                   L"%s %s  %s\n\r\n\r"
                   L"Desktop geometry: %u x %u x %u\n\r"
                   L"Using depth: %u\n\r"
                   L"Line speed estimate: %u kbit/s\n"
                   L"Current protocol version: %d.%d\n\r\n\r"
                   L"Current keyboard name: %s\n\r\n\r"
                   L"Using Plugin : %hs - %hs\n\r\n\r",
                   m_desktopName, m_host.data(), m_port, ::_tcscmp(m_proxyhost.data(), _T("")) ? m_proxyhost.data() : _T(""),
                   ::_tcscmp(m_proxyhost.data(), _T("")) ? L"Port" : L"",
                   ::_tcscmp(m_proxyhost.data(), _T("")) ? _itow(m_proxyport, num.data(), 10) : L"", m_si.framebufferWidth,
                   m_si.framebufferHeight, m_si.format.depth, m_myFormat.depth, kbitsPerSecond, m_majorVersion, m_minorVersion,
                   kbdname.data(), m_pDSMPlugin->IsEnabled() ? m_pDSMPlugin->GetPluginName() : "",
                   m_pDSMPlugin->IsEnabled() ? m_pDSMPlugin->GetPluginVersion() : "");
    yesUVNCMessageBox(m_hInstResDLL, m_hwndMain, buf.data(), L"UltraVNC Viewer - Connection Informations", MB_ICONINFORMATION);
}

// ********************************************************************
//  Methods after this point are generally called by the worker thread.
//  They finish the initialisation, then chiefly read data from the server.
// ********************************************************************

void* ClientConnection::run_undetached(void* const arg)
{
    vnclog.Print(9, _T("Update-processing thread started\n"));


    // Modif sf@2002 - Server Scaling
    m_nServerScale = m_opts->m_nServerScale;

    m_reconnectcounter = m_opts->m_reconnectcounter;
    m_autoReconnect = m_opts->m_autoReconnect;
    if (m_Is_Listening)
    {
        m_reconnectcounter = 0;
    }
    reconnectcounter = m_reconnectcounter;

    if (m_nServerScale > 1)
    {
        SendServerScale(m_nServerScale);
    }

    //adzm 2010-09 - all socket writes must remain on a single thread
    SendFullFramebufferUpdateRequest(false);

    SizeWindow(false);
    RealiseFullScreenMode();
    if (!InFullScreenMode())
    {
        SizeWindow(false);
    }

    m_running = true;
    ::UpdateWindow(m_hwndcn);

    // Auto-trigger file transfer for headless -uploadlocal/-uploadremote mode
    if ((m_opts->m_szUploadLocal[0U] != L'\0') && (m_opts->m_szUploadRemote[0U] != L'\0') && m_fServerKnowsFileTransfer)
    {
        ::PostMessage(m_hwndMain, WM_SYSCOMMAND, static_cast<WPARAM>(ID_FILETRANSFER), 0);
    }

    // sf@2002 - Attempt to speed up the thing
    // omni_thread::set_priority(omni_thread::PRIORITY_LOW);

    rdr::U8 msgType = 0;

    // sf@2007 - AutoReconnect
    // Error, value can be set 0 by GUI in that case you get a gray screen
    if (m_autoReconnect == 0)
    {
        m_autoReconnect = 1;
    }
    initialupdate_counter = 0;
    ::ResetEvent(KillUpdateThreadEvent);
    RealiseFullScreenMode();
    while (m_autoReconnect > 0)
    {
        try
        {
            while (!m_bKillThread)
            {
                // Snapshot before reading: a disconnect during ReadExact must not
                // relabel an old acknowledgment with the next connection's generation.
                ULONG_PTR wheelGeneration = 0U;
                {
                    omni_mutex_lock lock(m_wheelMutex);
                    if (m_wheelConnectionActive)
                    {
                        wheelGeneration = m_wheelGeneration;
                    }
                }
                // sf@2002 - DSM Plugin
                if (!m_fUsePlugin)
                {
                    msgType = fis->readU8();
                    m_nTO = 1; // Read the rest of the rfb message (normal case)
                }
                else if (m_pPluginInterface || m_pDSMPlugin->IsEnabled())
                {
                    // Read the additional type char sent by the DSM Plugin (server)
                    // We need it to know the type of rfb message that follows
                    // because we can't see the type inside the transformed rfb message.
                    ReadExact(reinterpret_cast<char*>(&msgType), sizeof(msgType));
                    // adzm 2010-09
                    if (m_pPluginInterface || m_fPluginStreamingIn)
                    {
                        m_nTO = 1; // Read the rest of the rfb message (normal case)
                    }
                    else
                    {
                        m_nTO = 0; // we'll need to read the whole transformed rfb message that follows
                    }
                }

                switch (msgType)
                {
#ifdef _Gii
                case rfbGIIMessage:
                    mytouch->_handle_gii_message(m_hwndcn);
                    break;
#endif
                case rfbKeepAlive:
                    m_server_wants_keepalives = true;
                    /*#if defined(_DEBUG)
                                        {
                                            static time_t lastrecv = 0;
                                            time_t now = time(&now);
                                            time_t delta = now - lastrecv;
                                            lastrecv = now;
                                            wchar_t msg[255];
                                            _snwprintf_s(msg, 255, _TRUNCATE, L"keepalive received %I64i seconds since last one\n",
                    delta); OutputDebugStringW(msg);
                                        }
                    #endif*/
                    break;

                case rfbMonitorInfo:
                    ReadMonitorInfo();
                    break;

                case rfbRequestSession:
                    break;
                case rfbFramebufferUpdate:
                    ReadScreenUpdate();
                    break;

                case rfbSetColourMapEntries:
                    vnclog.Print(3, _T("rfbSetColourMapEntries read but not supported\n"));
                    throw WarningException(sz_L63.data());
                    break;

                case rfbBell:
                    ReadBell();
                    break;

                case rfbServerCutText:
                    ReadServerCutText();
                    break;

                // Modif sf@2002 - File Transfer
                // File Transfer Message
                case rfbFileTransfer: {
                    // vnclog.Print(0, _T("rfbFileTransfer\n") );
                    // m_pFileTransfer->ProcessFileTransferMsg();
                    // sf@2005 - File Transfer rfbMessage and screen updates must be sent/received
                    // by the same thread
                    ::SendMessage(m_hwndMain, FileTransferSendPacketMessage, 1, 0);
                }
                break;

                // Modif sf@2002 - Text Chat
                case rfbTextChat:
                    m_pTextChat->ProcessTextChatMsg();
                    break;

                // Xen VNC Proxy (xvp) - XVP_INIT / XVP_FAIL
                case rfbXvp: {
                    rfbXvpMsg xvp;
                    ReadExact((reinterpret_cast<char*>(&xvp)) + m_nTO, sz_rfbXvpMsg - m_nTO);
                    if (xvp.code == rfbXvpInit)
                    {
                        m_fServerSupportsXvp = TRUE;
                        vnclog.Print(0, _T("xvp: server supports VM power control (version %d)\n"), xvp.version);
                    }
                    else if (xvp.code == rfbXvpFail)
                    {
                        vnclog.Print(0, _T("xvp: server refused the requested VM operation\n"));
                    }
                    else
                    {
                        vnclog.Print(3, _T("xvp: unknown message code %d\n"), xvp.code);
                    }
                }
                break;

                // Modif sf@2002 - Server Scaling
                // Server Scaled screen buffer size has changed, so we resize
                // the viewer window
                case rfbResizeFrameBuffer: {
                    {
                        omni_mutex_lock l(m_bitmapdcMutex);
                        ClearCache();
                        rfbResizeFrameBufferMsg rsmsg;
                        ReadExact((reinterpret_cast<char*>(&rsmsg)) + m_nTO, sz_rfbResizeFrameBufferMsg - m_nTO);

                        m_si.framebufferWidth = Swap16IfLE(rsmsg.framebufferWidth);
                        m_si.framebufferHeight = Swap16IfLE(rsmsg.framebufferHeigth);

                        //CreateLocalFramebuffer();
                        checkParemeters();
                        Createdib();
                        m_pendingScaleChange = true;
                        m_pendingFormatChange = true;
                    }
                    SendAppropriateFramebufferUpdateRequest(false);

                    SizeWindow();
                    ::InvalidateRect(m_hwndcn, nullptr, TRUE);
                    RealiseFullScreenMode();
                    break;
                }

                case rfbServerState: {
                    ReadServerState(wheelGeneration);
                    ::PostMessage(m_hwndMain, RebuildToolbarMessage, 0, 0);
                }
                break;

                // adzm 2010-09 - Notify streaming DSM plugin support
                case rfbNotifyPluginStreaming:
                    if (sz_rfbNotifyPluginStreamingMsg > 1)
                    {
                        rfbNotifyPluginStreamingMsg nspm;
                        ReadExact((reinterpret_cast<char*>(&nspm)) + m_nTO, sz_rfbNotifyPluginStreamingMsg - m_nTO);
                    }
                    m_fPluginStreamingIn = true;
                    ::PostMessage(m_hwndcn, WM_NOTIFYPLUGINSTREAMING, 0, 0);
                    break;
                default:
                    vnclog.Print(3, _T("Unknown message type x%02x\n"), msgType);
                    throw WarningException(sz_L64.data());
                    break;

                    /*
                    default:
                        log.Print(3, _T("Unknown message type x%02x\n"), msgType );
                        throw WarningException("Unhandled message type received!\n");
                    */
                }
                // yield();
            }
        }
        catch (Exception&)
        {
            // sf@2002
            // m_pFileTransfer->m_fFileTransferRunning = false;
            // m_pTextChat->m_fTextChatRunning = false;
            if (m_pPluginInterface)
            {
                delete m_pPluginInterface;
                m_pPluginInterface = nullptr;
                //adzm 2010-05-10
                m_pIntegratedPluginInterface = nullptr;
            }
            if (m_pFileTransfer->m_fFileTransferRunning || m_pTextChat->m_fTextChatRunning)
            {
                m_pDSMPlugin->SetEnabled(false);
                m_fUsePlugin = false;
                ::SetEvent(KillEvent);
                ::SetEvent(KillUpdateThreadEvent);
                m_pFileTransfer->m_fAbort = true;
                m_pFileTransfer->m_fUserAbortedFileTransfer = true;
                m_pFileTransfer->EndFTSession();
                ::EndDialog(hFTWnd, FALSE);
                m_pTextChat->m_fTextChatRunning = false;
                m_pFileTransfer->m_fFileTransferRunning = false;
                m_bKillThread = true;
                yesUVNCMessageBox(m_hInstResDLL, m_hwndMain, str50295.data(), str50296.data(), MB_ICONEXCLAMATION);
                ::PostMessage(m_hwndMain, WM_CLOSE, 0, 1);
                return this;
            }
            m_bKillThread = true;
            ::PostMessage(m_hwndMain, WM_CLOSE, static_cast<WPARAM>(reconnectcounter), 1);
        }
        catch (rdr::Exception& e)
        {
            // EndOfStream is a normal disconnect (e.g. user closed the window or
            // the server closed the connection), not an error.
            if (std::strcmp(e.str(), "rdr::EndOfStream: read") == 0)
            {
                vnclog.Print(3, _T("rdr::Exception (1): %hs\n"), reinterpret_cast<const char*>(e.str()));
            }
            else
            {
                vnclog.Print(0, _T("rdr::Exception (1): %hs\n"), reinterpret_cast<const char*>(e.str()));
            }
            // m_pFileTransfer->m_fFileTransferRunning = false;
            // m_pTextChat->m_fTextChatRunning = false;
            // throw QuietException(e.str());
            if ((std::strcmp(e.str(), "rdr::EndOfStream: read") == 0) && !m_bClosedByUser)
            {
                WarningException w2(sz_L94.data(), 200);
                // w.Report();
            }
            else if ((std::strcmp(e.str(), "rdr::SystemException: read: Unknown error (10054)") == 0) && !m_bClosedByUser)
            {
                //ErrorException w(sz_L94,200);

                if (m_pFileTransfer->m_fFileTransferRunning || m_pTextChat->m_fTextChatRunning)
                {
                    ::SetEvent(KillEvent);
                    ::SetEvent(KillUpdateThreadEvent);
                    m_pFileTransfer->m_fAbort = true;
                    m_pFileTransfer->m_fUserAbortedFileTransfer = true;
                    m_pFileTransfer->EndFTSession();
                    ::EndDialog(hFTWnd, FALSE);
                    m_pTextChat->m_fTextChatRunning = false;
                    m_pFileTransfer->m_fFileTransferRunning = false;
                    m_bKillThread = true;
                    yesUVNCMessageBox(m_hInstResDLL, m_hwndMain, str50295.data(), str50296.data(), MB_ICONEXCLAMATION);
                    ::PostMessage(m_hwndMain, WM_CLOSE, 0, 1);
                    return this;
                }
            }
            else if (!(m_bClosedByUser))
            {
                throw WarningException(sz_L65.data());
                g_ConnectionLossAlreadyReported = true;
            }
            m_bKillThread = true;
            ::PostMessage(m_hwndMain, WM_CLOSE, static_cast<WPARAM>(reconnectcounter), 1);
        }

        if (m_autoReconnect > 0)
        {
            ::Sleep(2000);
        }
    }

    vnclog.Print(4, _T("Update-processing thread finishing\n"));
    ::SetEvent(KillEvent);
    ::SetEvent(KillUpdateThreadEvent);
    // sf@2002
    m_pFileTransfer->m_fFileTransferRunning = false;
    m_pTextChat->m_fTextChatRunning = false;
    return this;
}

//
// Requesting screen updates from the server
//

void ClientConnection::Internal_SendFramebufferUpdateRequest(int x, int y, int w, int h, bool incremental)
{
    if (m_pFileTransfer &&
        (m_pFileTransfer->m_fFileTransferRunning && (m_pFileTransfer->m_fVisible || m_pFileTransfer->UsingOldProtocol())))
    {
        return;
    }
    if (m_pTextChat->m_fTextChatRunning && m_pTextChat->m_fVisible)
    {
        return;
    }
    rfbFramebufferUpdateRequestMsg fur;
    fur.type = rfbFramebufferUpdateRequest;
    if (new_ultra_server)
    {
        fur.incremental = incremental ? 1 : 0;
    }
    else
    {
        fur.incremental = (incremental || ExtDesktop) ? 1 : 0;
    }
    ExtDesktop = false;
    fur.x = Swap16IfLE(x);
    fur.y = Swap16IfLE(y);
    fur.w = Swap16IfLE(w);
    fur.h = Swap16IfLE(h);
    fps.update();
    WriteExact_timeout(reinterpret_cast<char*>(&fur), sz_rfbFramebufferUpdateRequestMsg, rfbFramebufferUpdateRequest, 5);
}

void ClientConnection::HandleFramebufferUpdateRequest(const WPARAM wParam, const LPARAM lParam)
{
    switch (wParam)
    {
    case 0x00000001:
        // Incremental
        Internal_SendIncrementalFramebufferUpdateRequest();
        break;
    case 0xFFFFFFFF:
        // Appropriate:
        Internal_SendAppropriateFramebufferUpdateRequest();
        break;
    case 0x00000000:
    default:
        // Full
        Internal_SendFullFramebufferUpdateRequest();
        break;
    }
}

void ClientConnection::SendIncrementalFramebufferUpdateRequest(const bool bAsync)
{ SendFramebufferUpdateRequest(0x00000001, bAsync); }

void ClientConnection::SendFullFramebufferUpdateRequest(const bool bAsync) { SendFramebufferUpdateRequest(0x00000000, bAsync); }

void ClientConnection::SendAppropriateFramebufferUpdateRequest(const bool bAsync)
{ SendFramebufferUpdateRequest(0xFFFFFFFF, bAsync); }

void ClientConnection::SendFramebufferUpdateRequest(const WPARAM requestType, const bool bAsync)
{
    if (bAsync)
    {
        ::PostMessage(m_hwndcn, WM_REQUESTUPDATE, static_cast<WPARAM>(requestType), static_cast<LPARAM>(0));
    }
    else
    {
        ::SendMessage(m_hwndcn, WM_REQUESTUPDATE, static_cast<WPARAM>(requestType), static_cast<LPARAM>(0));
    }
}

void ClientConnection::Internal_SendIncrementalFramebufferUpdateRequest()
{ Internal_SendFramebufferUpdateRequest(0, 0, m_si.framebufferWidth, m_si.framebufferHeight, true); }

void ClientConnection::Internal_SendFullFramebufferUpdateRequest()
{ Internal_SendFramebufferUpdateRequest(0, 0, m_si.framebufferWidth, m_si.framebufferHeight, false); }


void ClientConnection::Internal_SendAppropriateFramebufferUpdateRequest()
{
    if (m_pendingFormatChange)
    {
        if (prevCursorSet)
        {
            if (m_SavedAreaBIB)
            {
                delete[] m_SavedAreaBIB;
            }
            m_SavedAreaBIB = nullptr;
            if (rcSource)
            {
                delete[] rcSource;
            }
            rcSource = nullptr;
            if (rcMask)
            {
                delete[] rcMask;
            }
            rcMask = nullptr;
            prevCursorSet = false;
        }
        vnclog.Print(3, _T("Requesting new pixel format\n"));
        rfbPixelFormat oldFormat = m_myFormat;
        SetupPixelFormat();
        SetFormatAndEncodings();
        Createdib();
        m_pendingFormatChange = false;

        // Cache init/reinit - A SetFormatAndEncoding() implies a cache reinit on server side
        // Cache enabled, so it's going to be reallocated/reinited on server side
        omni_mutex_lock l(m_bitmapdcMutex); //m_cursorMutex);
        if (m_opts->m_fEnableCache)
        {
            // create viewer cache buffer if necessary
            if (m_DIBbitsCache == nullptr)
            {
                int Pitch = m_si.framebufferWidth * m_myFormat.bitsPerPixel / 8;
                if (Pitch % 4)
                {
                    Pitch += 4 - Pitch % 4;
                }

                m_DIBbitsCache = new BYTE[static_cast<unsigned long long>(Pitch * m_si.framebufferHeight)];
            }
            ClearCache();              // Clear the cache
            m_pendingCacheInit = true; // Order full update to synchronize both sides caches
        }
        else
        {
            if (m_DIBbitsCache != nullptr)
            {
                delete[] m_DIBbitsCache;
            }
            m_DIBbitsCache = nullptr;
        }
        if (m_SavedAreaBIB)
        {
            delete[] m_SavedAreaBIB;
        }
        m_SavedAreaBIB = nullptr;

        // If the pixel format has changed, or cache, or scale request whole screen
        if (true) //!PF_EQ(m_myFormat, oldFormat) || m_pendingCacheInit || m_pendingScaleChange)
        {
            Internal_SendFullFramebufferUpdateRequest();
        }
        else
        {
            Internal_SendIncrementalFramebufferUpdateRequest();
        }
        m_pendingScaleChange = false;
        m_pendingCacheInit = false;
    }
    else
    {
        if (m_dormant != 1)
        {
            Internal_SendIncrementalFramebufferUpdateRequest();
        }
        if (m_dormant == 2)
        {
            m_dormant = 1;
        }
    }
}

//
// Modif sf@2002 - Server Scaling
//
bool ClientConnection::SendServerScale(const int nScale)
{
    rfbSetScaleMsg ssc;
    std::memset(&ssc, 0, sizeof(ssc));


    ssc.type = rfbSetScale;
    ssc.scale = /*(unsigned short)*/ nScale;

    WriteExact(reinterpret_cast<char*>(&ssc), sz_rfbSetScaleMsg, rfbSetScale);

    return true;
}

//
// Modif rdv@2002 - Set Server input
//
bool ClientConnection::SendServerInput(const BOOL enabled)
{
    rfbSetServerInputMsg sim;
    std::memset(&sim, 0, sizeof(sim));


    sim.type = rfbSetServerInput;
    sim.status = enabled;

    WriteExact(reinterpret_cast<char*>(&sim), sz_rfbSetServerInputMsg, rfbSetServerInput);

    return true;
}

//
// Modif rdv@2002 - Single window
//

bool ClientConnection::SendSetMonitor(int nbr)
{
    rfbMonitorMsg mm;
    std::memset(&mm, 0, sizeof(mm));
    mm.type = rfbSetMonitor;
    mm.nbr = nbr;
    if (nbrMonitors != 0)
    { //we need to receiev the number of monitor to be sure the server support the set
        WriteExact_timeout(reinterpret_cast<char*>(&mm), sz_rfbMonitorMsg, rfbSetMonitor, 5);
    }
    return true;
}

bool ClientConnection::SendSW(int x, int y)
{
    rfbSetSWMsg sw;
    std::memset(&sw, 0, sizeof(sw));

    if ((x == 9999) && (y == 9999))
    {
        sw.type = rfbSetSW;
        sw.x = Swap16IfLE(1);
        sw.y = Swap16IfLE(1);
    }
    else
    {
        int x_scaled = (x + m_hScrollPos) * m_opts->m_scale_den / m_opts->m_scale_num;
        int y_scaled = (y + m_vScrollPos) * m_opts->m_scale_den / m_opts->m_scale_num;

        sw.type = rfbSetSW;
        sw.x = Swap16IfLE(x_scaled);
        sw.y = Swap16IfLE(y_scaled);
    }

    WriteExact_timeout(reinterpret_cast<char*>(&sw), sz_rfbSetSWMsg, rfbSetSW, 5);
    m_SWselect = false;
    return true;
}

// A ScreenUpdate message has been received
inline void ClientConnection::ReadScreenUpdate()
{
    //adzm 2010-07-04
    bool bSentUpdateRequest{ false };
    if (m_opts->m_preemptiveUpdates && !m_pendingFormatChange)
    {
        bSentUpdateRequest = true;
        //PostMessage(m_hwndcn, WM_REGIONUPDATED, NULL, NULL);
        //adzm 2010-09 - We can simply call SendAppropriateFramebufferUpdateRequest now, with a true bAsync param so the request is
        //posted rather than sent.
        SendAppropriateFramebufferUpdateRequest(true);
    }

    HDC hdcX, hdcBits;

    bool fTimingAlreadyStopped{ false };
    fis->startTiming();

    rfbFramebufferUpdateMsg sut;
    ReadExact((reinterpret_cast<char*>(&sut)) + m_nTO, sz_rfbFramebufferUpdateMsg - m_nTO);
    sut.nRects = Swap16IfLE(sut.nRects);
    HRGN UpdateRegion = ::CreateRectRgn(0, 0, 0, 0);
    bool Recover_from_sync{ false };

    //if (sut.nRects == 0) return;  XXX tjr removed this - is this OK?

    bool bNeedVnc4Fix{ false };
    for (UINT iCurrentRect{ 0U }; iCurrentRect < sut.nRects; ++iCurrentRect)
    {
        rfbFramebufferUpdateRectHeader surh;
        ReadExact(reinterpret_cast<char*>(&surh), sz_rfbFramebufferUpdateRectHeader);
        surh.r.x = Swap16IfLE(surh.r.x);
        surh.r.y = Swap16IfLE(surh.r.y);
        surh.r.w = Swap16IfLE(surh.r.w);
        surh.r.h = Swap16IfLE(surh.r.h);
        surh.encoding = Swap32IfLE(surh.encoding);

#if 1
        /* vnc4server in debian jessie and wheezy offers pixel format bgr101111
            if the color depth is 32. This means it is necessary to send whole
            32-bit (4 bytes) for each pixel. However vnc4server sends only 3 bytes
             blueMax is declared as signed 32-bit int in vnc4server. The following
            code falls the connection back to 24-bit color depth (rgb888) to prevent
            the bug if pixel format bgr101111 is requested. */

        if ((surh.encoding == rfbEncodingZRLE) && (m_myFormat.redShift == 0) && (m_myFormat.greenShift == 11) &&
            (m_myFormat.blueShift == 22))
        {
            m_myFormat.depth = 24;
            m_myFormat.redMax = m_myFormat.greenMax = m_myFormat.blueMax = 255;
            m_myFormat.redShift = 16;
            m_myFormat.greenShift = 8;
            m_myFormat.blueShift = 0;
            bNeedVnc4Fix = true;
        }
        if ((surh.encoding == rfbEncodingZRLE) && bNeedVnc4Fix)
        {
            /* Discard Rect */
            int length = static_cast<int>(fis->readU32());
            zis->setUnderlying(fis, length);
            zis->reset();
            continue;
        }
#endif

        // Tight - If lastrect we must quit this loop (nRects = 0xFFFF)
        if (surh.encoding == rfbEncodingLastRect)
        {
            break;
        }

        if (surh.encoding == rfbEncodingNewFBSize)
        {
            m_pendingFormatChange = true;
            ReadNewFBSize(&surh);
            continue;
        }

        if (surh.encoding == rfbEncodingExtViewSize)
        {
            offsetXExtSDisplay = surh.r.x / m_nServerScale;
            offsetYExtSDisplay = surh.r.y / m_nServerScale;
            widthExtSDisplay = surh.r.w / m_nServerScale;
            heightExtSDisplay = surh.r.h / m_nServerScale;

            extSDisplay = true;
            SizeWindow();
            ScrollScreen(offsetXExtSDisplay, offsetYExtSDisplay, true);
            continue;
        }

        if (surh.encoding == rfbEncodingExtDesktopSize)
        {
            ExtDesktop = true;
            rfbExtDesktopSizeMsg edsHdr;
            ReadExact(reinterpret_cast<char*>(&edsHdr), sz_rfbExtDesktopSizeMsg);
            rfbExtDesktopScreen eds;
            for (int i{ 0 }; i < edsHdr.numberOfScreens; ++i)
            {
                ReadExact(reinterpret_cast<char*>(&eds), sz_rfbExtDesktopScreen);
            }
            if ((edsHdr.numberOfScreens == 1) && m_opts->m_GNOME)
            {
                int height = Swap16IfLE(eds.height);
                offsetXExtSDisplay = Swap16IfLE(eds.x) / m_nServerScale;
                offsetYExtSDisplay = Swap16IfLE(eds.y) / m_nServerScale;
                widthExtSDisplay = Swap16IfLE(eds.width) / m_nServerScale;
                heightExtSDisplay = Swap16IfLE(eds.height) / m_nServerScale;
                if ((m_si.framebufferWidth != widthExtSDisplay) && (m_si.framebufferHeight != heightExtSDisplay))
                {
                    {
                        omni_mutex_lock l(m_bitmapdcMutex);
                        ClearCache();
                        m_si.framebufferWidth = widthExtSDisplay;
                        m_si.framebufferHeight = heightExtSDisplay;
                        checkParemeters();
                        Createdib();
                    }
                    m_pendingScaleChange = true;
                    m_pendingFormatChange = true;

                    extSDisplay = true;
                    SizeWindow();
                    ::InvalidateRect(m_hwndcn, nullptr, TRUE);
                    RealiseFullScreenMode();
                    ScrollScreen(offsetXExtSDisplay, offsetYExtSDisplay, true);

                    SendAppropriateFramebufferUpdateRequest(false);
                }
            }
            if (!m_opts->m_GNOME)
            {
                SendMonitorSizes();
            }
            continue;
        }

        // Hardening: reject malformed real update rectangles before any
        // encoding-specific code uses them.  Pseudo-encodings (negative
        // or > LASTENCODING) use the rectangle header for metadata and
        // are handled separately above.
        // XZ and XZYW also use the rectangle header for metadata (compressed size
        // and rectangle count), not coordinates, so exclude them from validation.
        if ((surh.encoding >= rfbEncodingRaw) && (surh.encoding <= LASTENCODING)
#ifdef _XZ
            && (surh.encoding != rfbEncodingXZ) && (surh.encoding != rfbEncodingXZYW)
#endif
        )
        {
            if ((static_cast<int>(surh.r.x) + static_cast<int>(surh.r.w) > static_cast<int>(m_si.framebufferWidth)) ||
                (static_cast<int>(surh.r.y) + static_cast<int>(surh.r.h) > static_cast<int>(m_si.framebufferHeight)))
            {
                vnclog.Print(0, _T("Invalid update rectangle %dx%d at (%d,%d), encoding %d, framebuffer %dx%d\n"), surh.r.w,
                             surh.r.h, surh.r.x, surh.r.y, surh.encoding, m_si.framebufferWidth, m_si.framebufferHeight);
                throw WarningException(L"Invalid framebuffer update rectangle received from server.");
            }
        }

        // Tight cursor handling
        if ((surh.encoding == rfbEncodingXCursor) || (surh.encoding == rfbEncodingRichCursor))
        {
            ReadCursorShape(&surh);
            continue;
        }

        // marscha PointerPos
        if (surh.encoding == rfbEncodingPointerPos)
        {
            //vnclog.Print(0, _T("reading cursorPos (%d,%d)\n"), surh.r.x, surh.r.y);
            ReadCursorPos(&surh);
            continue;
        }

        if ((surh.encoding != rfbEncodingExtViewSize) && (surh.encoding != rfbEncodingNewFBSize) &&
            (surh.encoding != rfbEncodingCacheZip) && (surh.encoding != rfbEncodingQueueZip) &&
            (surh.encoding != rfbEncodingUltraZip))
        {
            SoftCursorLockArea(surh.r.x, surh.r.y, surh.r.w, surh.r.h);
        }

        // Modif sf@2002 - DSM Plugin
        // With DSM, all rects contents (excepted caches) are buffered into memory in one shot
        // then they will be read in this buffer by the "regular" Read*Type*Rect() functions
        // adzm 2010-09
        if (m_fUsePlugin && !m_fPluginStreamingIn && m_pDSMPlugin->IsEnabled())
        {
            if (!m_fReadFromNetRectBuf)
            {
                switch (surh.encoding)
                {
                case rfbEncodingRaw:
                case rfbEncodingRRE:
                case rfbEncodingCoRRE:
                case rfbEncodingHextile:
                case rfbEncodingUltra:
                case rfbEncodingUltra2:
                case rfbEncodingZlib:
                case rfbEncodingTight:
                case rfbEncodingZlibHex: {
                    // Get the size of the rectangle data buffer
                    ReadExact(reinterpret_cast<char*>(&(m_nReadSize)), sizeof(CARD32));
                    m_nReadSize = static_cast<int>(Swap32IfLE(m_nReadSize));
                    // Read the whole  rect buffer and put the result in m_netbuf
                    CheckNetRectBufferSize(static_cast<int>((m_nReadSize)));
                    CheckBufferSize(static_cast<int>((m_nReadSize))); // sf@2003
                    ReadExact(reinterpret_cast<char*>((m_pNetRectBuf)), static_cast<int>((m_nReadSize)));
                    // Tell the following ReadExact() function calls to Read Data from memory
                    m_nNetRectBufOffset = 0;
                    m_fReadFromNetRectBuf = true;
                }
                break;
                }
            }
        }

        // adzm 2010-09
        if (m_fUsePlugin && (m_pPluginInterface || m_pDSMPlugin->IsEnabled()))
        {
            // ZRLE special case
            if (!fis->GetReadFromMemoryBuffer())
            {
                if ((surh.encoding == rfbEncodingZYWRLE) || (surh.encoding == rfbEncodingZRLE) ||
                    (surh.encoding == rfbEncodingZSTDYWRLE) || (surh.encoding == rfbEncodingZSTDRLE))
                {
                    if ((m_minorVersion == 6) || (m_minorVersion == 4) || (m_minorVersion == 16) || (m_minorVersion == 14) ||
                        m_opts->m_oldplugin)
                    {
                        ReadExact(reinterpret_cast<char*>(&(m_nZRLEReadSize)), sizeof(CARD32));
                        m_nZRLEReadSize = static_cast<int>(Swap32IfLE(m_nZRLEReadSize));
                        if ((m_nZRLEReadSize < 0) || (m_nZRLEReadSize > 104857596))
                        {
                            throw ErrorException(L"Invalid compressed rectangle size.");
                        }

                        CheckZRLENetRectBufferSize(static_cast<int>((m_nZRLEReadSize)));
                        CheckBufferSize(static_cast<int>((m_nZRLEReadSize))); // sf@2003
                        ReadExact(reinterpret_cast<char*>((m_pZRLENetRectBuf)), static_cast<int>((m_nZRLEReadSize)));
                        fis->SetReadFromMemoryBuffer(m_nZRLEReadSize, reinterpret_cast<char*>((m_pZRLENetRectBuf)));
                    }
                    else
                    {
                        // Get the size of the rectangle data buffer
                        ReadExact(reinterpret_cast<char*>(&(m_nZRLEReadSize)), sizeof(CARD32));
                        m_nZRLEReadSize = static_cast<int>(Swap32IfLE(m_nZRLEReadSize));
                        if ((m_nZRLEReadSize < 0) || (m_nZRLEReadSize > 104857596))
                        {
                            throw ErrorException(L"Invalid compressed rectangle size.");
                        }
                        int tempsize = m_nZRLEReadSize;
                        // Read the whole  rect buffer and put the result in m_netbuf
                        CheckZRLENetRectBufferSize(static_cast<int>((m_nZRLEReadSize)) + 4);
                        CheckBufferSize(static_cast<int>((m_nZRLEReadSize)) + 4); // sf@2003
                        ReadExact(reinterpret_cast<char*>((m_pZRLENetRectBuf + 4)), static_cast<int>((m_nZRLEReadSize)));
                        // Tell the following Read() function calls to Read Data from memory
                        tempsize = static_cast<int>(Swap32IfLE(tempsize));
                        std::memcpy(m_pZRLENetRectBuf, reinterpret_cast<char*>(&tempsize), 4);
                        fis->SetReadFromMemoryBuffer(m_nZRLEReadSize + 4, reinterpret_cast<char*>((m_pZRLENetRectBuf)));
                    }
                }
            }
        }

        RECT cacherect;
        if (m_opts->m_fEnableCache)
        {
            cacherect.left = surh.r.x;
            cacherect.right = surh.r.x + surh.r.w;
            cacherect.top = surh.r.y;
            cacherect.bottom = surh.r.y + surh.r.h;
        }

        if (m_TrafficMonitor)
        {
            HDC hdcX, hdcBits;
            hdcX = ::GetDC(m_TrafficMonitor);
            hdcBits = ::CreateCompatibleDC(hdcX);
            HGDIOBJ hbrOld = ::SelectObject(hdcBits, m_bitmapBACK);
            ::BitBlt(hdcX, 4, 2, 22, 20, hdcBits, 0, 0, SRCCOPY);
            ::SelectObject(hdcBits, hbrOld);
            ::DeleteDC(hdcBits);
            ::ReleaseDC(m_TrafficMonitor, hdcX);
        }

        // sf@2004
        // adzm 2010-09
        if (m_fUsePlugin && !m_fPluginStreamingIn && m_pDSMPlugin->IsEnabled() &&
            (m_fReadFromNetRectBuf || fis->GetReadFromMemoryBuffer()))
        {
            fis->stopTiming();
            kbitsPerSecond = fis->kbitsPerSecond();
            if (avg_kbitsPerSecond == 0)
            {
                avg_kbitsPerSecond = kbitsPerSecond;
            }
            else
            {
                if ((kbitsPerSecond >= avg_kbitsPerSecond / 2) && (kbitsPerSecond <= avg_kbitsPerSecond * 3 / 2))
                {
                    avg_kbitsPerSecond = (avg_kbitsPerSecond + kbitsPerSecond) / 2;
                }
                else
                {
                    avg_kbitsPerSecond = (3 * avg_kbitsPerSecond + kbitsPerSecond) / 4;
                }
            }
            fTimingAlreadyStopped = true;
        }
        ++initialupdate_counter;
        // vnclog.Print(0, _T("known encoding %d - not supported!\n"), surh.encoding);
        switch (surh.encoding)
        {
        case rfbEncodingHextile:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate(reinterpret_cast<unsigned char*>(m_DIBbits));
            }
            SaveArea(cacherect);
            ReadHextileRect(&surh);
            EncodingStatusWindow = static_cast<int>(surh.encoding);
            break;
        case rfbEncodingUltra:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate(reinterpret_cast<unsigned char*>(m_DIBbits));
            }
            ReadUltraRect(&surh);
            EncodingStatusWindow = static_cast<int>(surh.encoding);
            break;
        case rfbEncodingUltra2:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate(reinterpret_cast<unsigned char*>(m_DIBbits));
            }
            ReadUltra2Rect(&surh);
            EncodingStatusWindow = static_cast<int>(surh.encoding);
            break;
        case rfbEncodingUltraZip:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate(reinterpret_cast<unsigned char*>(m_DIBbits));
            }
            ReadUltraZip(&surh, &UpdateRegion);
            break;
        case rfbEncodingRaw:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate(reinterpret_cast<unsigned char*>(m_DIBbits));
            }
            SaveArea(cacherect);
            ReadRawRect(&surh);
            EncodingStatusWindow = static_cast<int>(surh.encoding);
            break;
        case rfbEncodingCopyRect:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate(reinterpret_cast<unsigned char*>(m_DIBbits));
            }
            ReadCopyRect(&surh);
            break;
        case rfbEncodingCache:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate(reinterpret_cast<unsigned char*>(m_DIBbits));
            }
            ReadCacheRect(&surh);
            break;
        case rfbEncodingCacheZip:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate(reinterpret_cast<unsigned char*>(m_DIBbits));
            }
            ReadCacheZip(&surh, &UpdateRegion);
            break;
        case rfbEncodingQueueZstd:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate(reinterpret_cast<unsigned char*>(m_DIBbits));
            }
            ReadQueueZip(&surh, &UpdateRegion, true);
            break;
        case rfbEncodingQueueZip:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate((unsigned char*)m_DIBbits);
            }
            ReadQueueZip(&surh, &UpdateRegion, false);
            break;
        case rfbEncodingRRE:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate((unsigned char*)m_DIBbits);
            }
            SaveArea(cacherect);
            ReadRRERect(&surh);
            EncodingStatusWindow = surh.encoding;
            break;
        case rfbEncodingCoRRE:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate((unsigned char*)m_DIBbits);
            }
            SaveArea(cacherect);
            ReadCoRRERect(&surh);
            EncodingStatusWindow = surh.encoding;
            break;
        case rfbEncodingZstd:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate((unsigned char*)m_DIBbits);
            }
            SaveArea(cacherect);
            ReadZlibRect(&surh, true);
            EncodingStatusWindow = surh.encoding;
            break;
        case rfbEncodingZlib:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate((unsigned char*)m_DIBbits);
            }
            SaveArea(cacherect);
            ReadZlibRect(&surh, false);
            EncodingStatusWindow = surh.encoding;
            break;
        case rfbEncodingZstdHex:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate((unsigned char*)m_DIBbits);
            }
            SaveArea(cacherect);
            ReadZlibHexRect(&surh, true);
            EncodingStatusWindow = surh.encoding;
            break;
        case rfbEncodingZlibHex:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate((unsigned char*)m_DIBbits);
            }
            SaveArea(cacherect);
            ReadZlibHexRect(&surh, false);
            EncodingStatusWindow = surh.encoding;
            break;
        case rfbEncodingZRLE:
            zywrle = 0;
        case rfbEncodingZYWRLE:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate((unsigned char*)m_DIBbits);
            }
            SaveArea(cacherect);
            zrleDecode(surh.r.x, surh.r.y, surh.r.w, surh.r.h, false);
            EncodingStatusWindow = surh.encoding;
            break;
        case rfbEncodingZSTDRLE:
            zywrle = 0;
        case rfbEncodingZSTDYWRLE:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate((unsigned char*)m_DIBbits);
            }
            SaveArea(cacherect);
            zrleDecode(surh.r.x, surh.r.y, surh.r.w, surh.r.h, true);
            EncodingStatusWindow = surh.encoding;
            break;
#ifdef _XZ
        case rfbEncodingXZ:
            xzyw = 0;
        case rfbEncodingXZYW:
            EncodingStatusWindow = surh.encoding;
            {
                CheckBufferSize(0x20000);
                const int nAllRects = (surh.r.x << 16) | surh.r.y;
                int nDataLength = (surh.r.w << 16) | surh.r.h;

                if (!fis->GetReadFromMemoryBuffer())
                {
                    if ((nDataLength <= 0) || (nDataLength > 104857596))
                    {
                        throw ErrorException(L"Invalid XZ rectangle size.");
                    }
                    m_nXZReadSize = nDataLength;
                    assert(m_nXZReadSize > 0);
                    CheckXZNetRectBufferSize(static_cast<int>(m_nXZReadSize));
                    CheckBufferSize(static_cast<int>(m_nXZReadSize) + 4);
                    ReadExact((char*)(m_pXZNetRectBuf), static_cast<int>((m_nXZReadSize)));
                    fis->SetReadFromMemoryBuffer(m_nXZReadSize, (char*)(m_pXZNetRectBuf));
                }

                xzis->setUnderlying(fis, nDataLength);

                std::vector<rfbRectangle> rects;

                for (int iRect{ 0 }; iRect < nAllRects; ++iRect)
                {
                    rfbRectangle rectangle;
                    xzis->readBytes(&rectangle, sz_rfbRectangle);

                    rectangle.x = Swap16IfLE(rectangle.x);
                    rectangle.y = Swap16IfLE(rectangle.y);
                    rectangle.w = Swap16IfLE(rectangle.w);
                    rectangle.h = Swap16IfLE(rectangle.h);

                    rects.push_back(rectangle);
                }

                for (std::vector<rfbRectangle>::const_iterator it = rects.begin(); it != rects.end(); ++it)
                {
                    const rfbRectangle& rect(*it);

                    RECT invalid_rect;
                    invalid_rect.left = rect.x;
                    invalid_rect.top = rect.y;
                    invalid_rect.right = rect.x + rect.w;
                    invalid_rect.bottom = rect.y + rect.h;

                    SoftCursorLockArea(rect.x, rect.y, rect.w, rect.h);

                    SaveArea(invalid_rect);

                    xzDecode(rect.x, rect.y, rect.w, rect.h);

                    InvalidateScreenRect(&invalid_rect);

                    SoftCursorUnlockScreen();
                }

                iCurrentRect += rects.size() - 1;
            }
            break;
#endif
        case rfbEncodingTightZstd:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate((unsigned char*)m_DIBbits);
            }
            SaveArea(cacherect);
            ReadTightRect(&surh, true);
            EncodingStatusWindow = surh.encoding;
            break;
        case rfbEncodingTight:
            if (directx_used)
            {
                m_DIBbits = directx_output->Preupdate((unsigned char*)m_DIBbits);
            }
            SaveArea(cacherect);
            ReadTightRect(&surh, false);
            EncodingStatusWindow = surh.encoding;
            break;
        default:
            // vnclog.Print(0, _T("Unknown encoding %d - not supported!\n"), surh.encoding);
            // Try to empty buffer...
            // so next update should be back in sync
            BYTE* buffer;
            int ii{ 0 };
            while (TRUE)
            {
                int aantal = fis->Check_if_buffer_has_data();
                if (aantal > 0)
                {
                    buffer = new BYTE[aantal];
                }
                if (aantal > 0)
                {
                    ii = 0;
                    ReadExact(((char*)buffer), aantal);
                    delete[] buffer;
                    ::Sleep(5);
                }
                else if (aantal == 0)
                {
                    if (ii == 5)
                    {
                        break;
                    }
                    ::Sleep(200);
                    ++ii;
                }
                else
                {
                    break;
                }
            }
            vnclog.Print(0, _T("Buffer cleared, sync should be back OK..Continue \n"));
            Recover_from_sync = true;
            break;
        }
        if (Recover_from_sync)
        {
            Recover_from_sync = false;
            break;
        }

        //Todo: surh.encoding != rfbEncodingXZ && surh.encoding != rfbEncodingXZYW &&
        if ((surh.encoding != rfbEncodingExtViewSize) && (surh.encoding != rfbEncodingNewFBSize) &&
            (surh.encoding != rfbEncodingCacheZip) && (surh.encoding != rfbEncodingQueueZip) &&
            (surh.encoding != rfbEncodingUltraZip))
        {
            RECT rect;
            rect.left = surh.r.x;
            rect.top = surh.r.y;
            rect.right = surh.r.x + surh.r.w;
            rect.bottom = surh.r.y + surh.r.h;

            if (!m_opts->m_Directx)
            {
                InvalidateRegion(&rect, &UpdateRegion);
            }
        }

        if (m_TrafficMonitor)
        {
            hdcX = ::GetDC(m_TrafficMonitor);
            hdcBits = ::CreateCompatibleDC(hdcX);
            HGDIOBJ hbrOld = ::SelectObject(hdcBits, m_bitmapNONE);
            ::BitBlt(hdcX, 4, 2, 22, 20, hdcBits, 0, 0, SRCCOPY);
            ::SelectObject(hdcBits, hbrOld);
            ::DeleteDC(hdcBits);
            ::ReleaseDC(m_TrafficMonitor, hdcX);
        }

        SoftCursorUnlockScreen();
    }

    if (m_opts->m_Directx)
    {
        ::InvalidateRect(m_hwndcn, nullptr, TRUE);
    }
    else
    {
        ::InvalidateRgn(m_hwndcn, UpdateRegion, FALSE);
        HRGN tempregion = ::CreateRectRgn(0, 0, 0, 0);
        ::CombineRgn(UpdateRegion, UpdateRegion, tempregion, RGN_AND);
        ::DeleteObject(tempregion);
    }

    if (!fTimingAlreadyStopped)
    {
        fis->stopTiming();
        kbitsPerSecond = fis->kbitsPerSecond();
        if (avg_kbitsPerSecond == 0)
        {
            avg_kbitsPerSecond = kbitsPerSecond;
        }
        else
        {
            if ((kbitsPerSecond >= avg_kbitsPerSecond / 2) && (kbitsPerSecond <= avg_kbitsPerSecond * 3 / 2))
            {
                avg_kbitsPerSecond = (avg_kbitsPerSecond + kbitsPerSecond) / 2;
            }
            else
            {
                avg_kbitsPerSecond = (3 * avg_kbitsPerSecond + kbitsPerSecond) / 4;
            }
        }
    }

    // sf@2002
    // We only change the preferred encoding if File Transfer is not running and if
    // the last encoding change occured more than 30s ago
    if ((avg_kbitsPerSecond != 0) && m_opts->autoDetect && !m_pFileTransfer->m_fFileTransferRunning &&
        (static_cast<int>((timeGetTime() - m_lLastChangeTime)) > m_lLastChangeTimeTimeout))
    {
        //Beep(1000,1000);
        m_lLastChangeTimeTimeout = 60000; // set to 1 minutes


        if ((avg_kbitsPerSecond > 10000) && (m_nConfig != 1))
        {
            m_nConfig = 1;
            int encoding{ 0 };
            for (std::vector<int>::iterator it = m_opts->m_PreferredEncodings.begin(); it != m_opts->m_PreferredEncodings.end();
                 ++it)
            {
                encoding = *it;
                break;
            }
            m_opts->m_PreferredEncodings.clear();
            //if (new_ultra_server) m_opts->m_PreferredEncodings.push_back(rfbEncodingUltra2);
            //else
            m_opts->m_PreferredEncodings.push_back(rfbEncodingHextile);
            //m_opts->m_Use8Bit = rfbPFFullColors;
            //if (new_ultra_server && encoding == rfbEncodingUltra2 && m_opts->m_fEnableCache == false){}
            //else
            if ((encoding == rfbEncodingHextile) && (m_opts->m_fEnableCache == false)) {}
            else
            {
                m_pendingFormatChange = true;
            }

            m_opts->m_fEnableCache = false;
            m_lLastChangeTime = timeGetTime();
        }
        else if ((avg_kbitsPerSecond < 10000) && (avg_kbitsPerSecond > 256) && (m_nConfig != 2))
        {
            m_nConfig = 1;
            m_opts->m_PreferredEncodings.clear();
            //if (new_ultra_server) m_opts->m_PreferredEncodings.push_back(rfbEncodingUltra2);
            //else
            m_opts->m_PreferredEncodings.push_back(rfbEncodingZRLE); //rfbEncodingZlibHex;
            //m_opts->m_Use8Bit = rfbPFFullColors; // Max colors
            m_opts->m_fEnableCache = false;
            m_pendingFormatChange = true;
            m_lLastChangeTime = timeGetTime();
        }
        // Medium connection speed
        else if ((avg_kbitsPerSecond < 256) && (avg_kbitsPerSecond > 128) && (m_nConfig != 2))
        {
            m_nConfig = 2;
            m_opts->m_PreferredEncodings.clear();
            m_opts->m_PreferredEncodings.push_back(rfbEncodingZRLE); //rfbEncodingZlibHex;
            //m_opts->m_Use8Bit = rfbPF256Colors;
            m_opts->m_fEnableCache = false;
            m_pendingFormatChange = true;
            m_lLastChangeTime = timeGetTime();
        }
        // Modem (including cable modem) connection speed
        else if ((avg_kbitsPerSecond < 128) && (avg_kbitsPerSecond > 19) && (m_nConfig != 3))
        {
            m_nConfig = 3;
            m_opts->m_PreferredEncodings.clear();
            m_opts->m_PreferredEncodings.push_back(rfbEncodingTight); // rfbEncodingZRLE;
            //m_opts->m_Use8Bit = rfbPF64Colors;
            m_opts->m_fEnableCache = false;
            m_pendingFormatChange = true;
            m_lLastChangeTime = timeGetTime();
        }

        // Slow Modem connection speed
        // Not sure it's a good thing in Auto mode...because in some cases
        // (CTRL-ALT-DEL, initial screen loading, connection short hangups...)
        // the speed can be momentary VERY slow. The fast fuzzy/normal modes switching
        // can be quite disturbing and useless in these situations.
        else if ((avg_kbitsPerSecond < 19) && (avg_kbitsPerSecond > 5) && (m_nConfig != 4))
        {
            m_nConfig = 4;
            m_opts->m_PreferredEncodings.clear();
            m_opts->m_PreferredEncodings.push_back(rfbEncodingTight); //rfbEncodingZRLE;
            //m_opts->m_Use8Bit = rfbPF8Colors;
            m_opts->m_fEnableCache = false;
            m_pendingFormatChange = true;
        }
    }

    // Inform the other thread that an update is needed.

    //adzm 2010-07-04
    if (!bSentUpdateRequest)
    {
        //adzm 2010-09 - We can simply call SendAppropriateFramebufferUpdateRequest now, with a true bAsync param so the request is
        //posted rather than sent.
        SendAppropriateFramebufferUpdateRequest(true);
    }
    ::DeleteObject(UpdateRegion);
    if (bNeedVnc4Fix)
    {
        SetFormatAndEncodings();
        Createdib();
        Internal_SendFullFramebufferUpdateRequest();
    }
}

void ClientConnection::SetDormant(const int newstate)
{
    vnclog.Print(5, _T("%s dormant mode\n"), newstate ? _T("Entering") : _T("Leaving"));
    bool leavingDormant = ((newstate == 0) && IsDormant());
    m_dormant = newstate;
    if ((m_dormant != 1) && m_running)
    {
        //adzm 2010-09
        // After leaving dormant (minimize/idle), request a full refresh so
        // the screen recovers from any stale state instead of relying on a
        // possibly stale incremental update.
        if (leavingDormant)
        {
            SendFullFramebufferUpdateRequest(false);
        }
        else
        {
            SendIncrementalFramebufferUpdateRequest(false);
        }
    }
}

// The server has copied some text to the clipboard - put it
// in the local clipboard too.

void ClientConnection::ReadServerCutText()
{
    // Save encoder buffer state to prevent corruption during clipboard file transfers
    bool saved_fReadFromNetRectBuf = m_fReadFromNetRectBuf;
    const int saved_nNetRectBufOffset = m_nNetRectBufOffset;
    const int saved_nReadSize = m_nReadSize;

    // Ensure clipboard reads directly from socket, not from encoder buffers
    m_fReadFromNetRectBuf = false;
    m_nNetRectBufOffset = 0;

    rfbServerCutTextMsg sctm;
    vnclog.Print(6, _T("Read remote clipboard change\n"));
    ReadExact(((char*)&sctm) + m_nTO, sz_rfbServerCutTextMsg - m_nTO);
    int len = Swap32IfLE(sctm.length);
    if (len > 104857600)
    {
        // Restore encoder buffer state before early return
        m_fReadFromNetRectBuf = saved_fReadFromNetRectBuf;
        m_nNetRectBufOffset = saved_nNetRectBufOffset;
        m_nReadSize = saved_nReadSize;
        return;
    }
    // adzm - 2010-07 - Extended clipboard
    if (!m_clipboard.settings.m_bSupportsEx && (len < 0))
    {
        m_clipboard.settings.m_bSupportsEx = true;
    }

    if ((len < 0) && m_clipboard.settings.m_bSupportsEx)
    {
        vnclog.Print(6, _T("Read remote extended clipboard change\n"));
        if ((len < -ExtendedClipboardDataMessage::maxPayload) || (len > -sz_rfbExtendedClipboardData))
        {
            throw WarningException(L"Invalid Extended Clipboard length");
        }
        len = -len;
        if ((len > 104857600) || (len < 0))
        {
            // Restore encoder buffer state before early return
            m_fReadFromNetRectBuf = saved_fReadFromNetRectBuf;
            m_nNetRectBufOffset = saved_nNetRectBufOffset;
            m_nReadSize = saved_nReadSize;
            return;
        }
        ExtendedClipboardDataMessage extendedClipboardDataMessage;

        extendedClipboardDataMessage.EnsureBufferLength(len, false);

        ReadExact((char*)extendedClipboardDataMessage.GetBuffer(), len);
        if (!extendedClipboardDataMessage.SetReceivedLength(len))
        {
            throw WarningException(L"Invalid Extended Clipboard message");
        }

        DWORD action = extendedClipboardDataMessage.GetFlags() & clipActionMask;

        // clipCaps may be combined with other actions
        if (action & clipCaps)
        {
            action = clipCaps;
        }

        switch (action)
        {
        case clipCaps: {
            omni_mutex_lock l(m_clipMutex);
            m_clipboard.settings.HandleCapsPacket(extendedClipboardDataMessage);
            m_clipboard.m_hasExtendedCRC = false;
            m_clipboard.ResetTransferState();

            //adzm 2010-09
            //UpdateRemoteClipboardCaps();
            ::PostMessage(m_hwndcn, WM_UPDATEREMOTECLIPBOARDCAPS, 0, 0);
        }
        break;
        case clipProvide: {
            {
                if (!m_opts->m_DisableClipboard && !m_opts->m_ViewOnly)
                {
                    omni_mutex_lock l(m_clipMutex);

                    ClipboardData newClipboard;

                    if (newClipboard.Restore(m_hwndcn, extendedClipboardDataMessage))
                    {
                        vnclog.Print(6, _T("Successfuly restored new clipboard data\n"));
                        m_clipboard.AcceptRemoteData(newClipboard);
                    }
                    else
                    {
                        vnclog.Print(6, _T("Failed to set new clipboard data\n"));
                    }
                }
            }
        }
        break;
        case clipNotify: {
            CARD32 formats = extendedClipboardDataMessage.GetFlags() & clipFormatMask;
            {
                omni_mutex_lock l(m_clipMutex);
                m_clipboard.m_notifiedRemoteFormats = formats;
                m_clipboard.m_requestedRemoteFormats = 0;
            }
            RequestRemoteClipboard(formats, true);
        }
        break;
        case clipRequest:
            if (!m_opts->m_DisableClipboard && !m_opts->m_ViewOnly)
            {
                ClipboardData clipboardData;

                // only need an owner window when setting clipboard data -- by using NULL we can rely on fewer locks
                if (clipboardData.Load(nullptr, true))
                {
                    ::PostMessage(m_hwndcn, WM_UPDATEREMOTECLIPBOARD, extendedClipboardDataMessage.GetFlags(), 0);
                }
            }
            break;
        case clipPeek: // respond with the currently available formats
            ::PostMessage(m_hwndcn, WM_UPDATEREMOTECLIPBOARD, clipPeek, 0);
            break;
        default:
            // unsupported or not implemented
            break;
        }
    }
    else
    {
        vnclog.Print(0, _T("Command line MS-Logon.\n"));
        strncpy_s(m_clearPasswd, _countof(m_clearPasswd), m_pApp->m_options.m_clearPassword, _TRUNCATE);
        strncpy_s(passwd, 64, m_clearPasswd, _TRUNCATE);
        strncpy_s(user, 254, m_cmdlnUser, _TRUNCATE);
        vncEncryptPasswdMs(m_encPasswdMs, passwd);
        strcpy_s(m_ms_user, user);
    }
    else if (strlen((const char*)m_encPasswdMs) > 0)
    {
        char* pw = vncDecryptPasswdMs(m_encPasswdMs);
        strcpy_s(passwd, pw);
        free(pw);
        strcpy_s(user, m_ms_user);
    }
    else
    {
        // Try Windows Credential Manager first
        char savedDomain[256] = { 0 };
        m_usedSavedVncPassword =
            CredentialManager::ReadMsLogonPassword(m_host, m_port, savedDomain, 256, user, sizeof(user), passwd, sizeof(passwd));
        if (m_usedSavedVncPassword)
        {
            vnclog.Print(0, _T("Using saved MS-Logon credentials from Credential Manager for %s:%d\n"), m_host, m_port);
            vncEncryptPasswdMs(m_encPasswdMs, passwd);
            strcpy_s(m_ms_user, user);
        }
        else
        {
            AuthDialog ad;
            ad.SetStatusWindow(m_hwndStatus, m_opts->m_ClassName);
            // adzm 2010-10 - RFB3.8 - the 'MS-Logon' param woudl always be true here
            if (ad.DoDialog(dtUserPass, m_host, m_port))
            {
                strncpy_s(passwd, _countof(passwd), ad.m_passwd, 63);
                passwd[63] = '\0';
                strncpy_s(user, _countof(user), ad.m_user, 254);
                vncEncryptPasswdMs(m_encPasswdMs, passwd);
                strcpy_s(m_ms_user, user);

                if (ad.m_savePassword)
                {
                    CredentialManager::WriteMsLogonPassword(m_host, m_port, "", user, passwd);
                    vnclog.Print(0, _T("MS-Logon credentials saved to Credential Manager for %s:%d\n"), m_host, m_port);
                }
            }
            else
            {
                throw CancelException(sz_L54);
            }
        }
        //user = domain + "\\" + user;
    }
    vncEncryptBytes2((unsigned char*)user, sizeof(user), key);
    vncEncryptBytes2((unsigned char*)passwd, sizeof(passwd), key);

    // Restore encoder buffer state after clipboard processing
    m_fReadFromNetRectBuf = saved_fReadFromNetRectBuf;
    m_nNetRectBufOffset = saved_nNetRectBufOffset;
    m_nReadSize = saved_nReadSize;
}

void ClientConnection::ReadBell()
{
    if (!m_ms_logon_I_legacy)
    {
        vnclog.Print(0, _T("AuthMsLogonI should not be called!\n"));
        throw WarningException(L"AuthMsLogonI should not be called!\n");
    }

    CARD8 challenge[CHALLENGESIZE];
    CARD8 challengems[CHALLENGESIZEMS];

    // rdv@2002 - v1.1.x
    char passwd[256];
    char domain[256];
    char user[256];

    memset(passwd, 0, sizeof(char) * 256);
    memset(domain, 0, sizeof(char) * 256);
    memset(user, 0, sizeof(char) * 256);

    // We NOT ignore the clear password in case of ms_logon !
    // finally done !! : Add ms_user & ms_password command line params
    // act: add user option on command line
    if (m_ms_logon_I_legacy)
    { // mslogon required
        // if user cmd line option is not specified, cmd line passwd must be cleared
        // the same if user is provided and not password
        if (strlen(m_cmdlnUser) > 0)
        {
            if (strlen(m_clearPasswd) > 0)
            { //user and password are not empty
                strcpy_s(user, 256, m_cmdlnUser);
                strcpy_s(passwd, 256, m_clearPasswd);
            }
            else
                memset(m_cmdlnUser, 0, sizeof(m_cmdlnUser)); // user without password
        }
        else
            memset(m_clearPasswd, 0, sizeof(m_clearPasswd));
    }

    // Was the password already specified in a config file or entered for DSMPlugin?
    // Modif sf@2002 - A clear password can be transmitted via the UltraVNC Viewer command line
    if (strlen(m_clearPasswd) > 0)
    {
        strcpy_s(passwd, 256, m_clearPasswd);
        if (m_ms_logon_I_legacy)
            strcpy_s(user, 256, m_cmdlnUser);
    }
    else if (strlen((const char*)m_encPasswd) > 0)
    {
        char* pw = vncDecryptPasswd(m_encPasswd);
        strcpy_s(passwd, pw);
        free(pw);
    }
    else if (strlen((const char*)m_encPasswdMs) > 0)
    {
        char* pw = vncDecryptPasswdMs(m_encPasswdMs);
        strcpy_s(passwd, pw);
        free(pw);
        strcpy_s(user, m_ms_user);
    }
    else
    {
        // Try Windows Credential Manager first
        m_usedSavedVncPassword = CredentialManager::ReadMsLogonPassword(m_host, m_port, domain, sizeof(domain), user, sizeof(user),
                                                                        passwd, sizeof(passwd));
        if (m_usedSavedVncPassword)
        {
            vnclog.Print(0, _T("Using saved MS-Logon I credentials from Credential Manager for %s:%d\n"), m_host, m_port);
            if (m_ms_logon_I_legacy)
            {
                vncEncryptPasswdMs(m_encPasswdMs, passwd);
                strcpy_s(m_ms_user, user);
            }
        }
        else
        {
            AuthDialog ad;
            ad.SetStatusWindow(m_hwndStatus, m_opts->m_ClassName);
            ///////////////ppppppppppppppppppppppppppppppppppppppppp // adzm 2010-10 - what?
            if (ad.DoDialog(dtUserPassNotEncryption, m_host, m_port))
            {
                //					flash = new BmpFlasher;
                strncpy_s(passwd, 256, ad.m_passwd, 254);
                strncpy_s(user, 256, ad.m_user, 254);
                strncpy_s(domain, 256, ad.m_domain, 254);
                if (strlen(user) == 0 || !m_ms_logon_I_legacy) //need longer passwd for ms
                {
                    if (strlen(passwd) == 0)
                    {
                        //								if (flash) {flash->Killflash();}
                        vnclog.Print(0, _T("Password had zero length\n"));
                        throw WarningException(sz_L53);
                    }
                    if (strlen(passwd) > 8)
                    {
                        passwd[8] = '\0';
                    }
                }
                if (m_ms_logon_I_legacy)
                {
                    vncEncryptPasswdMs(m_encPasswdMs, passwd);
                    strcpy_s(m_ms_user, user);
                }

                if (ad.m_savePassword)
                {
                    CredentialManager::WriteMsLogonPassword(m_host, m_port, domain, user, passwd);
                    vnclog.Print(0, _T("MS-Logon I credentials saved to Credential Manager for %s:%d\n"), m_host, m_port);
                }
            }
            else
            {
                //					if (flash) {flash->Killflash();}
                throw CancelException(sz_L54);
            }
        }
    }

    // sf@2002
    // m_ms_logon = false;
    if (m_ms_logon_I_legacy)
        ReadExact((char*)challengems, CHALLENGESIZEMS);
    ReadExact((char*)challenge, CHALLENGESIZE);

    // MS-Logon
    if (m_ms_logon_I_legacy)
    {
        int i = 0;
        for (i = 0; i < 32; i++)
        {
            challengems[i] = m_encPasswdMs[i] ^ challengems[i];
        }
        WriteExact((char*)user, sizeof(char) * 256);
        WriteExact((char*)domain, sizeof(char) * 256);
        WriteExact((char*)challengems, CHALLENGESIZEMS);
        vncEncryptBytes(challenge, passwd);

        /* Lose the plain-text password from memory */
        int nLen = (int)strlen(passwd);
        for (i = 0; i < nLen; i++)
        {
            passwd[i] = '\0';
        }

        WriteExact((char*)challenge, CHALLENGESIZE);
    }
}

void ClientConnection::ReadMonitorInfo()
{
    // X25519 key exchange
    unsigned char client_pk[crypto_scalarmult_BYTES];
    unsigned char client_sk[crypto_scalarmult_BYTES];
    unsigned char server_pk[crypto_scalarmult_BYTES];
    unsigned char shared_secret[crypto_scalarmult_BYTES];

    // Credentials buffers
    char user[256] = { 0 }, passwd[64] = { 0 };

    // Generate X25519 keypair
    if (crypto_box_keypair(client_pk, client_sk) != 0)
    {
        throw ErrorException(L"Failed to generate X25519 keypair");
    }

    // Read server public key
    ReadExact((char*)server_pk, sizeof(server_pk));

    // Compute shared secret
    if (crypto_scalarmult(shared_secret, client_sk, server_pk) != 0)
    {
        throw ErrorException(L"X25519 key exchange failed");
    }

    // Send client public key
    WriteExact((char*)client_pk, sizeof(client_pk));

    // Derive credential key material from the shared secret using SHA-256
    unsigned char aes_key[32];
    crypto_hash_sha256(aes_key, shared_secret, sizeof(shared_secret));

    // Zero out shared secret
    sodium_memzero(shared_secret, sizeof(shared_secret));
    sodium_memzero(client_sk, sizeof(client_sk));

    // Get credentials (same flow as MS-Logon II)
    if ((strlen(m_cmdlnUser) > 0) && (strlen(m_pApp->m_options.m_clearPassword) > 0) &&
        !m_pApp->m_options.m_NoMoreCommandLineUserPassword)
    {
        vnclog.Print(0, _T("Command line MS-Logon III.\n"));
        strncpy_s(m_clearPasswd, _countof(m_clearPasswd), m_pApp->m_options.m_clearPassword, _TRUNCATE);
        strncpy_s(passwd, _countof(passwd), m_clearPasswd, _TRUNCATE);
        strncpy_s(user, _countof(user), m_cmdlnUser, _TRUNCATE);
        vncEncryptPasswdMs(m_encPasswdMs, passwd);
        strcpy_s(m_ms_user, user);
    }
    else if (strlen((const char*)m_encPasswdMs) > 0)
    {
        char* pw = vncDecryptPasswdMs(m_encPasswdMs);
        strcpy_s(passwd, pw);
        free(pw);
        strcpy_s(user, m_ms_user);
    }
    else
    {
        // Try Windows Credential Manager first
        char savedDomain[256] = { 0 };
        m_usedSavedVncPassword =
            CredentialManager::ReadMsLogonPassword(m_host, m_port, savedDomain, 256, user, sizeof(user), passwd, sizeof(passwd));
        if (m_usedSavedVncPassword)
        {
            vnclog.Print(0, _T("Using saved MS-Logon III credentials from Credential Manager for %s:%d\n"), m_host, m_port);
            vncEncryptPasswdMs(m_encPasswdMs, passwd);
            strcpy_s(m_ms_user, user);
        }
        else
        {
            AuthDialog ad;
            ad.SetStatusWindow(m_hwndStatus, m_opts->m_ClassName);
            if (ad.DoDialog(dtUserPass, m_host, m_port))
            {
                strncpy_s(passwd, _countof(passwd), ad.m_passwd, 63);
                passwd[63] = '\0';
                strncpy_s(user, _countof(user), ad.m_user, 254);
                vncEncryptPasswdMs(m_encPasswdMs, passwd);
                strcpy_s(m_ms_user, user);

                if (ad.m_savePassword)
                {
                    CredentialManager::WriteMsLogonPassword(m_host, m_port, "", user, passwd);
                    vnclog.Print(0, _T("MS-Logon III credentials saved to Credential Manager for %s:%d\n"), m_host, m_port);
                }
            }
            else
            {
                throw CancelException(sz_L54);
            }
        }
    }

    // Encrypt credentials with DES-CBC (legacy wire format; key truncated to 8 bytes).
    // MS-Logon IV replaces this with XChaCha20-Poly1305 AEAD.
    unsigned char key[8];
    memcpy(key, aes_key, 8); // Use first 8 bytes for compatibility with existing encryption
    vncEncryptBytes2((unsigned char*)user, sizeof(user), key);
    vncEncryptBytes2((unsigned char*)passwd, sizeof(passwd), key);

    WriteExactQueue(user, sizeof(user));
    WriteExact(passwd, sizeof(passwd));

    // Clean up
    sodium_memzero(aes_key, sizeof(aes_key));
    sodium_memzero(key, sizeof(key));
}

void ClientConnection::ReadServerState(const ULONG_PTR wheelGeneration)
{
    rfbServerStateMsg ss;
    std::memset(&ss, 0, sizeof ss);

    vnclog.Print(1, _T("ServerState- reading %u bytes\n"), sz_rfbServerStateMsg - m_nTO);

    ReadExact(((char*)&ss) + m_nTO, sz_rfbServerStateMsg - m_nTO);
    CARD32 state = Swap32IfLE(ss.state);
    CARD32 value = Swap32IfLE(ss.value);

    vnclog.Print(1, _T("ServerState (%u, %u)\n"), state, value);
    switch (state)
    {
    case rfbServerRemoteInputsState:
        m_remote_mouse_disable = (value == rfbServerState_Disabled) ? true : false;
        vnclog.Print(1, _T("New input state %u"), m_remote_mouse_disable);
        break;

    case rfbKeepAliveInterval:
        m_opts->m_keepAliveInterval = value;
        if (m_opts->m_keepAliveInterval >= (m_opts->m_FTTimeout - KEEPALIVE_HEADROOM))
        {
            m_opts->m_keepAliveInterval = (m_opts->m_FTTimeout - KEEPALIVE_HEADROOM);
        }
        vnclog.Print(1, _T("New keepalive interval %u"), m_opts->m_keepAliveInterval);
        m_keepalive_timer = 1011;
        ::KillTimer(m_hwndcn, m_keepalive_timer);
        if (m_opts->m_keepAliveInterval > 0)
        {
            ::SetTimer(m_hwndcn, m_keepalive_timer, m_opts->m_keepAliveInterval * 1000, nullptr);
        }
        else
        {
            m_keepalive_timer = 0;
        }
        break;

        // Send client public key
        WriteExact((char*)client_pk, sizeof(client_pk));

        // Derive AEAD key and per-message nonces from the shared secret
        unsigned char enc_key[crypto_aead_xchacha20poly1305_ietf_KEYBYTES];
        unsigned char nonce_user[crypto_aead_xchacha20poly1305_ietf_NPUBBYTES];
        unsigned char nonce_pass[crypto_aead_xchacha20poly1305_ietf_NPUBBYTES];
        crypto_generichash(enc_key, sizeof(enc_key), (const unsigned char*)"uvnc-mslogon4-key", 17, shared_secret,
                           sizeof(shared_secret));
        crypto_generichash(nonce_user, sizeof(nonce_user), (const unsigned char*)"uvnc-mslogon4-user", 18, shared_secret,
                           sizeof(shared_secret));
        crypto_generichash(nonce_pass, sizeof(nonce_pass), (const unsigned char*)"uvnc-mslogon4-passwd", 20, shared_secret,
                           sizeof(shared_secret));

        // Zero out shared secret
        sodium_memzero(shared_secret, sizeof(shared_secret));
        sodium_memzero(client_sk, sizeof(client_sk));

        // Get credentials (same flow as MS-Logon II/III)
        if ((strlen(m_cmdlnUser) > 0) && (strlen(m_pApp->m_options.m_clearPassword) > 0) &&
            !m_pApp->m_options.m_NoMoreCommandLineUserPassword)
        {
            vnclog.Print(0, _T("Command line MS-Logon IV.\n"));
            strncpy_s(m_clearPasswd, _countof(m_clearPasswd), m_pApp->m_options.m_clearPassword, _TRUNCATE);
            strncpy_s(passwd, _countof(passwd), m_clearPasswd, _TRUNCATE);
            strncpy_s(user, _countof(user), m_cmdlnUser, _TRUNCATE);
            vncEncryptPasswdMs(m_encPasswdMs, passwd);
            strcpy_s(m_ms_user, user);
        }
        else if (strlen((const char*)m_encPasswdMs) > 0)
        {
            char* pw = vncDecryptPasswdMs(m_encPasswdMs);
            strcpy_s(passwd, pw);
            free(pw);
            strcpy_s(user, m_ms_user);
        }
        else
        {
            // Try Windows Credential Manager first
            char savedDomain[256] = { 0 };
            m_usedSavedVncPassword = CredentialManager::ReadMsLogonPassword(m_host, m_port, savedDomain, 256, user, sizeof(user),
                                                                            passwd, sizeof(passwd));
            if (m_usedSavedVncPassword)
            {
                vnclog.Print(0, _T("Using saved MS-Logon IV credentials from Credential Manager for %s:%d\n"), m_host, m_port);
                vncEncryptPasswdMs(m_encPasswdMs, passwd);
                strcpy_s(m_ms_user, user);
            }
            else
            {
                AuthDialog ad;
                ad.SetStatusWindow(m_hwndStatus, m_opts->m_ClassName);
                if (ad.DoDialog(dtUserPass, m_host, m_port))
                {
                    strncpy_s(passwd, _countof(passwd), ad.m_passwd, 63);
                    passwd[63] = '\0';
                    strncpy_s(user, _countof(user), ad.m_user, 254);
                    vncEncryptPasswdMs(m_encPasswdMs, passwd);
                    strcpy_s(m_ms_user, user);

                    if (ad.m_savePassword)
                    {
                        CredentialManager::WriteMsLogonPassword(m_host, m_port, "", user, passwd);
                        vnclog.Print(0, _T("MS-Logon IV credentials saved to Credential Manager for %s:%d\n"), m_host, m_port);
                    }
                }
                else
                {
                    throw CancelException(sz_L54);
                }
            }
        }

    case rfbHighResolutionWheelState: {
        omni_mutex_lock lock(m_wheelMutex);
        ::PostMessage(m_hwndcn, WM_HIGHRESOLUTIONWHEEL, wheelGeneration, value == rfbServerState_Enabled);
        break;
    }

    case rfbUnicodeTextChatState:
        m_supportsUnicodeTextChat = (value == rfbServerState_Enabled);
        vnclog.Print(1, _T("Server Unicode text chat support: %u"), m_supportsUnicodeTextChat);
        break;

    default:
        vnclog.Print(1, _T("Ignoring unsupported state %u"), state);
        break;
    }
}

// General utilities -------------------------------------------------

// Reads the number of bytes specified into the buffer given
void ClientConnection::ReadExact(char* const inbuf, const int wanted)
{
    if (wanted < 0)
    {
        throw ErrorException(L"Invalid network read length.");
    }

    if ((m_majorVersion == 3) && (m_minorVersion < 3))
    {
        /* if server is 3.2 we can't use the new authentication */
        vnclog.Print(0, _T("Can't use IDEA authentication\n"));
        yesUVNCMessageBox(m_hInstResDLL, m_hwndMain, sz_L51, sz_L52, MB_ICONSTOP);
        throw WarningException(L"Can't use IDEA authentication any more!");
    }
    // rdv@2002 - v1.1.x
    char passwd[256];
    memset(passwd, 0, sizeof(char) * 256);
    // Was the password already specified in a config file or entered for DSMPlugin?
    // Modif sf@2002 - A clear password can be transmitted via the UltraVNC Viewer command line
    if (strlen(m_clearPasswd) > 0)
    {
        strcpy_s(passwd, 256, m_clearPasswd);
    }
    else if (strlen((const char*)m_encPasswd) > 0)
    {
        char* pw = vncDecryptPasswd(m_encPasswd);
        strcpy_s(passwd, pw);
        free(pw);
    }
    else
    {
        // Try Windows Credential Manager first
        m_usedSavedVncPassword = CredentialManager::ReadVncPassword(m_host, m_port, passwd, 256);
        if (m_usedSavedVncPassword)
        {
            vnclog.Print(0, _T("Using saved password from Credential Manager for %s:%d\n"), m_host, m_port);
            if (strlen(passwd) > 8)
                passwd[8] = '\0';
            vncEncryptPasswd(m_encPasswd, passwd);
        }
        else
        {
            AuthDialog ad;
            ad.SetStatusWindow(m_hwndStatus, m_opts->m_ClassName);
            if (ad.DoDialog(dtPass, m_host, m_port))
            {
                strcpy_s(passwd, 256, ad.m_passwd);
                if (strlen(passwd) == 0)
                {
                    vnclog.Print(0, _T("Password had zero length\n"));
                    throw WarningException(sz_L53);
                }
                if (strlen(passwd) > 8)
                {
                    passwd[8] = '\0';
                }
                vncEncryptPasswd(m_encPasswd, passwd);

                if (ad.m_savePassword)
                {
                    CredentialManager::WriteVncPassword(m_host, m_port, passwd);
                    vnclog.Print(0, _T("Password saved to Credential Manager for %s:%d\n"), m_host, m_port);
                }
            }
            else
            {
                throw CancelException(sz_L54);
            }
        }
    }
    ReadExact((char*)challenge, CHALLENGESIZE);
    vncEncryptBytes(challenge, passwd);
    /* Lose the plain-text password from memory */
    int nLen = (int)strlen(passwd);
    for (int i = 0; i < nLen; i++)
    {
        passwd[i] = '\0';
    }
    WriteExact((char*)challenge, CHALLENGESIZE);
}

void ClientConnection::AuthXvp()
{
    // xvp (Xen VNC Proxy, security type 22): the client sends the username
    // and target VM name, then standard VNC authentication follows.
    // Username convention: "user" or "user@target" (target may be empty
    // for proxies that listen on a per-VM port).
    char user[256] = "";
    char target[256] = "";

    AuthDialog ad;
    ad.SetStatusWindow(m_hwndStatus, m_opts->m_ClassName);
    if (ad.DoDialog(dtUserPass, m_host, m_port))
    {
        strncpy_s(user, sizeof(user), ad.m_user, _TRUNCATE);
        char* sep = strchr(user, '@');
        if (sep)
        {
            *sep = '\0';
            strncpy_s(target, sizeof(target), sep + 1, _TRUNCATE);
        }
        strncpy_s(m_clearPasswd, _countof(m_clearPasswd), ad.m_passwd, _TRUNCATE);
        if (strlen(ad.m_passwd) == 0)
        {
            vnclog.Print(0, _T("Password had zero length\n"));
            throw WarningException(sz_L53);
        }
    }
    else
    {
        throw CancelException(sz_L54);
    }

    //adzm 2010-05-11
    // if we have an encrypted start, and we are currently using an integrated inteface, reset
    // and load the classic interface instead.
    if (m_pIntegratedPluginInterface)
    {
        // release the integrated interface
        delete m_pIntegratedPluginInterface;
        m_pIntegratedPluginInterface = nullptr;
        m_pPluginInterface = nullptr;

        // and load the classic interface
        m_pPluginInterface = m_pDSMPlugin->CreatePluginInterface();
    }

    while (TRUE)
    {
        // Get the DSMPlugin destination buffer where to put transformed incoming data
        // The number of bytes to read calculated from bufflen is given back in nTransDataLen
        int nTransDataLen{ 0 };
        BYTE* pTransBuffer = RestoreBufferStep1(nullptr, wanted, &nTransDataLen);
        if (pTransBuffer == nullptr)
        {
            // m_pDSMPlugin->RestoreBufferUnlock();
            throw WarningException(sz_L65.data());
        }

        // Read bytes directly into Plugin Dest rest. buffer
        //adzm 2009-06-21 - we already got 4 bytes
        std::memcpy(pTransBuffer, testBuffer.data(), 4);
        fis->readBytes(pTransBuffer + 4, nTransDataLen - 4);

        // Ask plugin to restore data from its local rest. buffer into inbuf
        int nRestDataLen{ 0 };
        RestoreBufferStep2((BYTE*)inbuf, nTransDataLen, &nRestDataLen);

        if (nRestDataLen >= 0)
        {
            // Check if we actually get the real original data length
            if (nRestDataLen != wanted)
            {
                throw WarningException(sz_L66.data());
            }
            break;
        }
    }
}
}
else { fis->readBytes(inbuf, wanted); }
}
else { fis->readBytes(inbuf, wanted); }
}
//adzm 2009-07-05
catch (rdr::EndOfStream& e) { throw e; }
catch (rdr::Exception& e)
{
    vnclog.Print(0, _T("rdr::Exception (2): %hs\n"), e.str());
    if (m_hwndStatus)
    {
        ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L67.data());
    }
    throw ErrorException(sz_L69.data());
}

// Too slow !
/*
    if (m_TrafficMonitor)
    {
        hdcX = GetDC(m_TrafficMonitor);
        hdcBits = CreateCompatibleDC(hdcX);
        SelectObject(hdcBits,m_bitmapNONE);
        BitBlt(hdcX,1,1,22,20,hdcBits,0,0,SRCCOPY);
        DeleteDC(hdcBits);
        ReleaseDC(m_TrafficMonitor,hdcX);
    }
*/
}

void ClientConnection::ReadExactProxy(char* const inbuf, const int wanted)
{
    if (wanted == 0)
    {
        return;
    }
    //omni_mutex_lock l(m_readMutex);
    // Status window and connection activity updates
    // We comment this because it just takes too much time to the viewer thread

    try
    {
        {
            fis->readBytes(inbuf, wanted);
        }
    }
    catch (rdr::Exception& e)
    {
        vnclog.Print(0, _T("rdr::Exception (2): %hs\n"), e.str());
        if (m_hwndStatus)
        {
            ::SetDlgItemTextW(m_hwndStatus, IDC_STATUS, sz_L67.data());
        }
        std::array<wchar_t, 256U> e_str_wide;
        ::MultiByteToWideChar(CP_UTF8, 0, e.str(), -1, e_str_wide.data(), 256);
        QuietException_helper(e_str_wide.data());
    }
}

// Read the number of bytes and return them zero terminated in the buffer
/* Security requirement (FINDING-011): buf must be allocated with at least
 * (length + 1) bytes. The null terminator is written at buf[length].
 * Callers using fixed-size buffers must ensure length < buffer_size.
 * Examples of safe usage:
 *   char buf[256]; ReadString(buf, 255);  // leaves 1 byte for null
 *   char buf[2025]; ReadString(buf, m_si.nameLength);  // where nameLength <= 2024
 */
/*inline*/ void ClientConnection::ReadString(char* const buf, const unsigned int length)
{
    /* Defensive: ensure length is reasonable to prevent massive allocations
     * and potential integer overflow in caller's buffer size calculations */
    if (length > 1048576)
    { /* 1MB max for any string read */
        throw ErrorException(sz_L70.data());
    }
    if (length > 0)
    {
        ReadExact(buf, length);
    }
    /* WARNING: This writes at buf[length]. Caller must ensure buffer
     * is at least length+1 bytes. FINDING-011: Buffer overflow if misused. */
    buf[length] = '\0';
    vnclog.Print(10, _T("Read a %d-byte string\n"), length);
}
//NON BLOCKING
int ClientConnection::Send(const char* const buff, const unsigned int bufflen, const int timeout)
{
    struct fd_set write_fds;
    struct timeval tm;
    int count;
    int aa{ 0 };

    FD_ZERO(&write_fds);
    FD_SET(static_cast<unsigned int>(m_sock), &write_fds);
    tm.tv_sec = timeout;
    tm.tv_usec = 0;
    count = select(m_sock + 1, nullptr, &write_fds, nullptr, &tm);

    if (count == 0)
    {
        return 0;
    } //timeout
    if ((count < 0) || (count > 1))
    {
        return -1;
    }

    //adzm 2010-08-01
    m_LastSentTick = ::GetTickCount();

    if (FD_ISSET(static_cast<unsigned int>(m_sock), &write_fds))
    {
        aa = send(m_sock, buff, bufflen, 0);
    }
    return aa;
}

//
// sf@2002 - DSM Plugin
//
void ClientConnection::WriteTransformed(char* const buf, const int bytes, CARD8 msgType, const bool bQueue)
{
    // adzm 2010-09
    if (!m_fUsePlugin || m_fPluginStreamingOut || m_pPluginInterface)
    {
        //adzm 2010-09
        WriteTransformed(buf, bytes, bQueue);
    }
    else if (m_pDSMPlugin->IsEnabled())
    {
        // Send the transformed message type first
        //adzm 2010-09
        WriteTransformed((char*)&msgType, sizeof(msgType), bQueue);
        // Then send the transformed rfb message content
        //adzm 2010-09
        WriteTransformed(buf, bytes, bQueue);
    }
}

//adzm 2010-09
void ClientConnection::WriteExact(char* const buf, const int bytes, const CARD8 msgType)
{
    __try
    {
        ::EnterCriticalSection(&crit);
        WriteTransformed(buf, bytes, msgType, false);
    }
    __finally
    {
        ::LeaveCriticalSection(&crit);
    }
}

//adzm 2010-09
void ClientConnection::WriteTransformed_timeout(char* const buf, const int bytes, CARD8 msgType, const int timeout,
                                                const bool bQueue)
{
    // adzm 2010-09
    if (!m_fUsePlugin || m_fPluginStreamingOut || m_pPluginInterface)
    {
        WriteTransformed_timeout(buf, bytes, timeout, bQueue);
    }
    else if (m_pDSMPlugin->IsEnabled())
    {
        // Send the transformed message type first
        WriteTransformed_timeout((char*)&msgType, sizeof(msgType), timeout, bQueue);
        // Then send the transformed rfb message content
        WriteTransformed_timeout(buf, bytes, timeout, bQueue);
    }
}

//adzm 2010-09
void ClientConnection::WriteExact_timeout(char* const buf, const int bytes, const CARD8 msgType, const int timeout)
{ WriteTransformed_timeout(buf, bytes, msgType, timeout, false); }

//adzm 2010-09
bool ClientConnection::Write(char* buf, int bytes, const bool bQueue, const bool bTimeout, const int timeout)
{
    omni_mutex_lock l(m_writeMutex);

    if ((bytes == 0) && (bQueue || (!bQueue && (m_nQueueBufferLength == 0))))
    {
        return true;
    }

    // this will adjust buf and bytes to be < G_SENDBUFFER
    if (!FlushOutstandingWriteQueue(buf, bytes, bTimeout, timeout))
    {
        return false;
    }

    // append buf to any remaining data in the queue, since we know that m_nQueueBufferLength + bytes < G_SENDBUFFER
    if (bytes > 0)
    {
        std::memcpy(m_QueueBuffer.data() + m_nQueueBufferLength, buf, bytes);
        m_nQueueBufferLength += bytes;
    }

    if (!bQueue)
    {
        UINT i{ 0U };
        int j{ 0 };
        while (i < m_nQueueBufferLength)
        {
            //adzm 2010-08-01
            m_LastSentTick = ::GetTickCount();
            if (bTimeout)
            {
                j = Send(m_QueueBuffer.data() + i, m_nQueueBufferLength - i, timeout);
            }
            else
            {
                j = send(m_sock, m_QueueBuffer.data() + i, m_nQueueBufferLength - i, 0);
            }
            if ((j == SOCKET_ERROR) || (j == 0))
            {
                LPVOID lpMsgBuf;
                int err = ::GetLastError();
                ::FormatMessage(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                nullptr, err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), // Default language
                                (LPTSTR)&lpMsgBuf, 0, nullptr);                          // Process any inserts in lpMsgBuf.
                vnclog.Print(1, _T("Socket error %d: %s\n"), err, lpMsgBuf);
                ::LocalFree(lpMsgBuf);
                m_running = false;
                return false;
                //throw WarningException(sz_L69);
            }
            i += j;
            m_BytesSend += j;
        }

        m_nQueueBufferLength = 0;
    }
    return true;
}

// Sends the number of bytes specified from the buffer
bool ClientConnection::FlushOutstandingWriteQueue(char*& buf2, int& bytes2, const bool bTimeout, const int timeout)
{
    omni_mutex_lock l(m_writeMutex);

    DWORD nNewSize = m_nQueueBufferLength + bytes2;

    while (nNewSize >= G_SENDBUFFER)
    {
        //adzm 2010-08-01
        m_LastSentTick = ::GetTickCount();

        int bufferFill = G_SENDBUFFER - m_nQueueBufferLength;

        // add anything from buf2 to the queued packet
        std::memcpy(m_QueueBuffer.data() + m_nQueueBufferLength, buf2, bufferFill);

        // adjust buf2
        buf2 += bufferFill;
        bytes2 -= bufferFill;

        m_nQueueBufferLength = G_SENDBUFFER;

        int sent{ 0 };
        if (bTimeout)
        {
            sent = Send(m_QueueBuffer.data(), G_SENDBUFFER, timeout);
        }
        else
        {
            sent = send(m_sock, m_QueueBuffer.data(), G_SENDBUFFER, 0);
        }
        if ((sent == SOCKET_ERROR) || (sent == 0))
        {
            LPVOID lpMsgBuf;
            int err = ::GetLastError();
            ::FormatMessage(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                            err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), // Default language
                            (LPTSTR)&lpMsgBuf, 0, nullptr);                 // Process any inserts in lpMsgBuf.
            vnclog.Print(1, _T("Socket error %d: %s\n"), err, lpMsgBuf);
            ::LocalFree(lpMsgBuf);
            m_running = false;
            return false;
            //throw WarningException(sz_L69);
        }

        // adjust our stats
        m_BytesSend += sent;

        // adjust the current queue
        nNewSize -= sent;
        m_nQueueBufferLength -= sent;
        // if not everything, move to the beginning of the queue
        if ((G_SENDBUFFER - sent) != 0)
        {
            std::memcpy(m_QueueBuffer.data(), m_QueueBuffer.data() + sent, G_SENDBUFFER - sent);
        }
    }
    return true;
}

bool ClientConnection::FlushWriteQueue(const bool bTimeout, const int timeout)
{ return Write(nullptr, 0, false, bTimeout, timeout); }

// Sends the number of bytes specified from the buffer
bool ClientConnection::WriteTransformed(char* const buf, int bytes, const bool bQueue)
{
    if (bytes == 0)
    {
        return true;
    }

    omni_mutex_lock l(m_writeMutex);
    //vnclog.Print(10, _T("  writing %d bytes\n"), bytes);

    // sf@2002 - DSM Plugin
    char* pBuffer = buf;
    if (m_fUsePlugin)
    {
        if (m_pPluginInterface || m_pDSMPlugin->IsEnabled())
        {
            int nTransDataLen{ 0 };
            pBuffer = (char*)TransformBuffer((BYTE*)buf, bytes, &nTransDataLen);
            if ((pBuffer == nullptr) || ((bytes > 0) && (nTransDataLen == 0)))
            {
                throw WarningException(sz_L68.data());
                return false;
            }
            bytes = nTransDataLen;
        }
    }

    //adzm 2010-09
    return Write(pBuffer, bytes, bQueue);
}

//adzm 2010-09
void ClientConnection::WriteExact(char* const buf, const int bytes) { WriteTransformed(buf, bytes, false); }

//adzm 2010-09
bool ClientConnection::WriteQueue(char* const buf, const int bytes) { return Write(buf, bytes, true); }

void ClientConnection::WriteExactQueue(char* const buf, const int bytes) { WriteTransformed(buf, bytes, true); }

void ClientConnection::WriteExactQueue(char* const buf, const int bytes, const CARD8 msgType)
{ WriteTransformed(buf, bytes, msgType, true); }

void ClientConnection::WriteExactQueue_timeout(char* const buf, const int bytes, const int timeout)
{ WriteTransformed_timeout(buf, bytes, timeout, true); }

void ClientConnection::WriteExactQueue_timeout(char* const buf, const int bytes, const CARD8 msgType, const int timeout)
{ WriteTransformed_timeout(buf, bytes, msgType, timeout, true); }

// Sends the number of bytes specified from the buffer
//adzm 2010-09
void ClientConnection::WriteTransformed_timeout(char* const buf, int bytes, const int timeout, const bool bQueue)
{
    if (bytes == 0)
    {
        return;
    }

    omni_mutex_lock l(m_writeMutex);
    //vnclog.Print(10, _T("  writing %d bytes\n"), bytes);

    // sf@2002 - DSM Plugin
    char* pBuffer = buf;
    if (m_fUsePlugin)
    {
        if (m_pPluginInterface || m_pDSMPlugin->IsEnabled())
        {
            int nTransDataLen{ 0 };
            pBuffer = (char*)TransformBuffer((BYTE*)buf, bytes, &nTransDataLen);
            if ((pBuffer == nullptr) || ((bytes > 0) && (nTransDataLen == 0)))
            {
                throw WarningException(sz_L68.data());
            }
            bytes = nTransDataLen;
        }
    }

    Write_timeout(pBuffer, bytes, timeout, bQueue);
}

//adzm 2010-09
void ClientConnection::WriteExact_timeout(char* const buf, const int bytes, const int timeout)
{ WriteTransformed_timeout(buf, bytes, timeout, false); }

// Modif sf@2002
//Tell the server that we support the special Zlibencoding
//removed old Xor, rfbEncodingQueueEnable just combine small updates
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingQueueEnable);

// Tight - LastRect - SINGLE WINDOW
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingLastRect);
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingNewFBSize);
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingExtDesktopSize);
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingExtendedMouseButtons);

// Modif sf@2002
if (m_opts->m_fEnableCache)
{
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingCacheEnable);
    // vnclog.Print(0, _T("Cache: Enable Cache sent to Server\n"));
}

// len = sz_rfbSetEncodingsMsg + se->nEncodings * 4;
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingServerState);
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingEnableKeepAlive);
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingEnableIdleTime);
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingFTProtocolVersion);
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingpseudoSession);
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingMonitorInfo);
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingUnicodeTextChat);
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingHighResolutionWheel);
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingChatFileTransfer);
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingXvp);
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingRemotePrint);

// adzm - 2010-07 - Extended clipboard
encs[se->nEncodings++] = Swap32IfLE(rfbEncodingExtendedClipboard);

// all multithreaded versions of the plugins support streaming
if (m_fUsePlugin && m_pDSMPlugin && m_pDSMPlugin->IsEnabled() && m_pDSMPlugin->SupportsMultithreaded())
{
    encs[se->nEncodings++] = Swap32IfLE(rfbEncodingPluginStreaming);
}

// Security fix for UltraVNC 1.0.5 and 1.0.2 (Should be ok for all versions...)
// Replace the corresponding functions with the following fixed ones in vncviewer\ClientConnection.cpp file

// Makes sure netbuf is at least as big as the specified size.
// Note that netbuf itself may change as a result of this call.
// Throws an exception on failure.
void ClientConnection::CheckBufferSize(UINT bufsize)
{
    // sf@2009 - Sanity check
    if ((bufsize < 0) || (bufsize > 104857600)) // 100 MBytes max
    {
        throw ErrorException(sz_L70.data());
    }

    omni_mutex_lock l(m_bufferMutex);

    char* newbuf = new char[bufsize + 256];
    if (newbuf == nullptr)
    {
        throw ErrorException(sz_L70.data());
    }

    // Only if we're successful...

    if (m_netbuf != nullptr)
    {
        delete[] m_netbuf;
    }
    m_netbuf = newbuf;
    m_netbufsize = bufsize + 256;
    vnclog.Print(4, _T("bufsize expanded to %d\n"), m_netbufsize);
}

// Makes sure zipbuf is at least as big as the specified size.
// Note that zlibbuf itself may change as a result of this call.
// Throws an exception on failure.
// sf@2002
void ClientConnection::CheckZipBufferSize(int bufsize)
{
    CancelClipboardRetry();
    if (m_pFileTransfer)
        m_pFileTransfer->m_remoteFTCapabilities = 0;
    ResetWheelInput();
    m_bKillThread = true;
    m_running = false;

    unsigned char* newbuf;

    // sf@2007 - AutoReconnect
    // When we want to autoreconnect we don't really kill the working thread
    // and we keep intact most of the current clientconnection data
    // We close the socket and suspend the thread for a while (socket polling)
    // We also need to cleanup some parts, especially those dealing with data streams
    void ClientConnection::SuspendThread()
    {
        CancelClipboardRetry();
        if (m_pFileTransfer)
            m_pFileTransfer->ResetPasteSession();
        ResetWheelInput();
        m_bKillThread = true;
        m_running = false;

        omni_mutex_lock l(m_ZipBufferMutex);

        newbuf = (unsigned char*)new char[bufsize + 256];
        if (newbuf == nullptr)
        {
            throw ErrorException(sz_L71.data());
        }

        // Only if we're successful...

        if (m_zipbuf != nullptr)
        {
            delete[] m_zipbuf;
        }
        m_zipbuf = newbuf;
        m_zipbufsize = bufsize + 256;
        vnclog.Print(4, _T("zipbufsize expanded to %d\n"), m_zipbufsize);
    }

    void ClientConnection::CheckFileZipBufferSize(int bufsize)
    {
        if (m_pSessionRecorder && m_pSessionRecorder->IsRecording())
        {
            KillTimer(m_hwndcn, IDT_RECORD_TIMER);
            m_pSessionRecorder->Stop();
            UpdateRecordMenuState(false);
        }

        omni_mutex_lock l(m_bitmapdcMutex);
        StopSocketTimeout();
        if (m_hwndStatus)
            EndDialog(m_hwndStatus, 0);
        WaitForSingleObject(KillUpdateThreadEvent, 6000);
        if (m_pNetRectBuf != nullptr)
            delete[] m_pNetRectBuf;
        LowLevelHook::Release();

        // Modif sf@2002 - File Transfer
        if (m_pFileTransfer)
            delete (m_pFileTransfer);

        // Modif sf@2002 - Text Chat
        if (m_pTextChat)
            delete (m_pTextChat);

        if (m_pSessionRecorder)
            delete (m_pSessionRecorder);
        if (m_recBuffer)
            delete[] m_recBuffer;

        //adzm - 2009-06-21
        if (m_pPluginInterface)
        {
            delete m_pPluginInterface;
            m_pPluginInterface = nullptr;
            //adzm 2010-05-10
            m_pIntegratedPluginInterface = nullptr;
        }

        unsigned char* newbuf;

        if (m_filezipbufsize > bufsize)
        {
            return;
        }

        omni_mutex_lock l(m_FileZipBufferMutex);

        newbuf = (unsigned char*)new char[bufsize + 256];
        if (newbuf == nullptr)
        {
            throw ErrorException(sz_L71.data());
        }

        // Only if we're successful...

        if (m_filezipbuf != nullptr)
        {
            delete[] m_filezipbuf;
        }
        m_filezipbuf = newbuf;
        m_filezipbufsize = bufsize + 256;
        vnclog.Print(4, _T("zipbufsize expanded to %d\n"), m_filezipbufsize);
    }

    void ClientConnection::CheckFileChunkBufferSize(UINT bufsize)
    {
        // sf@2009 - Sanity check
        if ((bufsize < 0) || (bufsize > 104857600)) // 100 MBytes max
        {
            throw ErrorException(sz_L71.data());
        }

        unsigned char* newbuf;

        if (m_filechunkbufsize > bufsize)
        {
            return;
        }

        omni_mutex_lock l(m_FileChunkBufferMutex);

        newbuf = (unsigned char*)new char[bufsize + 256];
        if (newbuf == nullptr)
        {
            throw ErrorException(sz_L71.data());
        }

        if (m_filechunkbuf != nullptr)
        {
            delete[] m_filechunkbuf;
        }
        m_filechunkbuf = newbuf;
        m_filechunkbufsize = bufsize + 256;
        vnclog.Print(4, _T("m_filechunkbufsize expanded to %d\n"), m_filechunkbufsize);
    }

    // Processing NewFBSize pseudo-rectangle. Create new framebuffer of
    // the size specified in pfburh->r.w and pfburh->r.h, and change the
    // window size correspondingly.
    //
    void ClientConnection::ReadNewFBSize(rfbFramebufferUpdateRectHeader* const pfburh)
    {
        {
            omni_mutex_lock l(m_bitmapdcMutex);
            ClearCache();
            m_fScalingDone = false;

            if ((m_nServerScale <= 0) ||
                !ViewerBounds::framebuffer(pfburh->r.w / m_nServerScale, pfburh->r.h / m_nServerScale, m_myFormat.bitsPerPixel / 8))
            { // a screensize > 20 000 is not possible with current OS
                throw ErrorException(L"Invalid framebuffer resize dimensions.");
            }

            m_si.framebufferWidth = pfburh->r.w / m_nServerScale;
            m_si.framebufferHeight = pfburh->r.h / m_nServerScale;

            Createdib();
            m_pendingScaleChange = true;
            m_pendingFormatChange = true;
        }

        SizeWindow(true, (m_opts->m_SaveSize && m_opts->m_Directx));
        ::InvalidateRect(m_hwndcn, nullptr, TRUE);
        RealiseFullScreenMode();
        SendFullFramebufferUpdateRequest(false);
    }

    void ClientConnection::SendMonitorSizes()
    {
        if (!m_opts->m_ChangeServerRes)
        {
            SendFullFramebufferUpdateRequest(false);
            return;
        }

        int flag{ 0 };
        if (m_opts->m_use_virt)
        {
            flag = 1;
        }
        if (m_opts->m_extendDisplay)
        {
            flag = 2;
        }
        if (m_opts->m_extendDisplay && m_opts->m_showExtend && !m_opts->m_useAllMonitors)
        {
            flag = 3;
        }

        rfbSetDesktopSizeMsg sdmz;
        std::memset(&sdmz, 0, sizeof(rfbSetDesktopSizeMsg));
        tempdisplayclass tdc;
        if (desktopsize_requested)
        {
            desktopsize_requested = false;
            tdc.Init();
            if (m_opts->m_useAllMonitors)
            {
                sdmz.numberOfScreens = tdc.nr_monitors;
                sdmz.height = tdc.monarray[0U].height;
                sdmz.width = tdc.monarray[0U].width;
                sdmz.type = rfbSetDesktopSize;
                WriteExact((char*)&sdmz, sz_rfbSetDesktopSizeMsg);
                for (int i{ 1 }; i < tdc.nr_monitors + 1; ++i)
                {
                    rfbExtDesktopScreen eds;
                    eds.id = Swap32IfLE(1);
                    eds.x = Swap16IfLE(tdc.monarray[i].offsetx);
                    eds.y = Swap16IfLE(tdc.monarray[i].offsety);
                    eds.width = Swap16IfLE(tdc.monarray[i].width);
                    eds.height = Swap16IfLE(tdc.monarray[i].height);
                    eds.flags = Swap32IfLE(flag);
                    WriteExact((char*)&eds, sz_rfbExtDesktopScreen);
                }
            }
            else
            {
                sdmz.numberOfScreens = 1;
                sdmz.height = tdc.monarray[0U].height;
                sdmz.width = tdc.monarray[0U].width;
                sdmz.type = rfbSetDesktopSize;
                WriteExact((char*)&sdmz, sz_rfbSetDesktopSizeMsg);
                rfbExtDesktopScreen eds;
                eds.id = Swap32IfLE(1);
                eds.x = Swap16IfLE(0);
                eds.y = Swap16IfLE(0);
                eds.width = Swap16IfLE(m_opts->m_requestedWidth == 0 ? tdc.monarray[1U].width : m_opts->m_requestedWidth);
                eds.height = Swap16IfLE(m_opts->m_requestedHeight == 0 ? tdc.monarray[1U].height : m_opts->m_requestedHeight);
                eds.flags = Swap32IfLE(flag);
                WriteExact((char*)&eds, sz_rfbExtDesktopScreen);
            }
        }
    }

    //
    // sf@2002 - DSMPlugin
    //

    //
    // Tell the plugin to do its transformation on the source data buffer
    // Return: pointer on the new transformed buffer (allocated by the plugin)
    // nTransformedDataLen is the number of bytes contained in the transformed buffer
    //adzm - 2009-06-21
    BYTE* ClientConnection::TransformBuffer(BYTE* const pDataBuffer, const int nDataLen, int* const pnTransformedDataLen)
    {
        int mask;

        if (m_opts->m_SwapMouse)
        {
            mask = (((keyflags & MK_LBUTTON) ? rfbButton1Mask : 0) | ((keyflags & MK_MBUTTON) ? rfbButton3Mask : 0) |
                    ((keyflags & MK_RBUTTON) ? rfbButton2Mask : 0));
        }
        else
        {
            mask = (((keyflags & MK_LBUTTON) ? rfbButton1Mask : 0) | ((keyflags & MK_MBUTTON) ? rfbButton2Mask : 0) |
                    ((keyflags & MK_RBUTTON) ? rfbButton3Mask : 0));
        }

        if ((short)HIWORD(keyflags) > 0)
        {
            mask |= rfbButton4Mask;
        }
        else if ((short)HIWORD(keyflags) < 0)
        {
            mask |= rfbButton5Mask;
        }

        m_extButtonMask.store((BYTE)(((keyflags & MK_XBUTTON1) ? 1 : 0) | ((keyflags & MK_XBUTTON2) ? 2 : 0)),
                              std::memory_order_relaxed);

        try
        {
            int x_scaled = (x + m_hScrollPos) * m_opts->m_scale_den / m_opts->m_scale_num;
            int y_scaled = (y + m_vScrollPos) * m_opts->m_scale_den / m_opts->m_scale_num;

            if (m_opts->m_Directx)
            {
                int areaW = m_cliwidth;
                int areaH = m_opts->m_ShowToolbar ? m_cliheight - m_TBr.bottom : m_cliheight;
                if (m_opts->m_fKeepAspect)
                {
                    RECT cnrect;
                    GetClientRect(m_hwndcn, &cnrect);
                    areaW = cnrect.right - cnrect.left;
                    areaH = cnrect.bottom - cnrect.top;
                }
                if (m_opts->m_fKeepAspect && areaW > 0 && areaH > 0)
                {
                    // Image is centred and letterboxed - undo offset and scale
                    float ratio = min((float)areaW / (float)m_si.framebufferWidth, (float)areaH / (float)m_si.framebufferHeight);
                    int imgW = (int)(m_si.framebufferWidth * ratio);
                    int imgH = (int)(m_si.framebufferHeight * ratio);
                    if (imgW > 0 && imgH > 0)
                    {
                        x_scaled = (x - (areaW - imgW) / 2) * m_si.framebufferWidth / imgW;
                        y_scaled = (y - (areaH - imgH) / 2) * m_si.framebufferHeight / imgH;
                        if (x_scaled < 0)
                            x_scaled = 0;
                        if (y_scaled < 0)
                            y_scaled = 0;
                        if (x_scaled > (int)m_si.framebufferWidth - 1)
                            x_scaled = m_si.framebufferWidth - 1;
                        if (y_scaled > (int)m_si.framebufferHeight - 1)
                            y_scaled = m_si.framebufferHeight - 1;
                    }
                    else
                    {
                        x_scaled = 0;
                        y_scaled = 0;
                    }
                }
                else
                {
                    x_scaled = (x)*m_si.framebufferWidth / m_cliwidth;
                    if (m_opts->m_ShowToolbar)
                        y_scaled = (y)*m_si.framebufferHeight / (m_cliheight - m_TBr.bottom);
                    else
                        y_scaled = (y)*m_si.framebufferHeight / m_cliheight;
                }
            }

            SendPointerEvent(x_scaled, y_scaled, mask);

            if ((short)HIWORD(keyflags) != 0)
            {
                // Immediately send a "button-up" after mouse wheel event.
                mask &= !(rfbButton4Mask | rfbButton5Mask);
                SendPointerEvent(x_scaled, y_scaled, mask);
            }
        }
        catch (Exception& e)
        {
            if (m_autoReconnect == 0)
                e.Report();
            PostMessage(m_hwndMain, WM_CLOSE, reconnectcounter, 1);
        }
    }

    // - If pRestoredDataBuffer = NULL, the plugin check its local buffer and return the pointer
    // - Otherwise, restore data contained in its rest. buffer and put the result in pRestoredDataBuffer
    //   pnRestoredDataLen is the number bytes put in pRestoredDataBuffers
    //adzm - 2009-06-21
    BYTE* ClientConnection::RestoreBufferStep1(BYTE* const pRestoredDataBuffer, const int nDataLen, int* const pnRestoredDataLen)
    {
        if (m_pPluginInterface)
        {
            return m_pPluginInterface->RestoreBuffer(pRestoredDataBuffer, nDataLen, pnRestoredDataLen);
        }
        else
        {
            return m_pDSMPlugin->RestoreBufferStep1(pRestoredDataBuffer, nDataLen, pnRestoredDataLen);
        }
    }

    //adzm - 2009-06-21
    BYTE* ClientConnection::RestoreBufferStep2(BYTE* const pRestoredDataBuffer, const int nDataLen, int* const pnRestoredDataLen)
    {
        if (m_pPluginInterface)
        {
            return m_pPluginInterface->RestoreBuffer(pRestoredDataBuffer, nDataLen, pnRestoredDataLen);
        }
        else
        {
            return m_pDSMPlugin->RestoreBufferStep2(pRestoredDataBuffer, nDataLen, pnRestoredDataLen);
        }
    }

    //
    // Ensures that the temporary "alignement" buffer in large enough
    //
    inline void ClientConnection::CheckNetRectBufferSize(const int nBufSize)
    {
        if ((nBufSize < 0) || !ViewerBounds::payload(nBufSize))
        {
            throw ErrorException(L"Invalid rectangle buffer size.");
        }
        if (m_nNetRectBufSize > nBufSize)
        {
            return;
        }

        void ClientConnection::ProcessMouseWheel(unsigned axis, int delta)
        {
            omni_mutex_lock lock(m_wheelMutex);
            if (!delta || !WheelInputAllowed())
                return;
            // Put a previously throttled move before the wheel, using its scaled position.
            FlushThrottledMouseMove();
            m_wheelInput.Process(axis, delta,
                                 [this](bool precise, unsigned axis, int delta) { SendWheelEvent(precise, axis, delta); });
        }

        void ClientConnection::SendWheelEvent(bool precise, unsigned axis, int delta)
        {
            if (m_keymap)
                m_keymap->FlushAltGrCtrl(this);
            if (precise)
            {
                // A cached position can lie beyond an edge after a framebuffer resize.
                int x = maximum(0, minimum(oldPointerX, (int)m_si.framebufferWidth - 1));
                int y = maximum(0, minimum(oldPointerY, (int)m_si.framebufferHeight - 1));
                rfbHighResolutionWheelMsg msg = MakeHighResolutionWheel(axis, delta, x, y);
                WriteExactQueue_timeout((char*)&msg, sz_rfbHighResolutionWheelMsg, rfbHighResolutionWheel, 5);
            }
            else
            {
                int mask = axis == rfbWheelVertical ? (delta > 0 ? rfbWheelUpMask : rfbWheelDownMask)
                                                    : (delta > 0 ? rfbWheelRightMask : rfbWheelLeftMask);
                SendPointerEvent(oldPointerX, oldPointerY, oldButtonMask | mask);
                SendPointerEvent(oldPointerX, oldPointerY, oldButtonMask & ~mask);
            }
        }

        //
        // Ensures that the temporary "alignement" buffer in large enough
        //
        inline void ClientConnection::CheckZRLENetRectBufferSize(const int nBufSize)
        {
            if (m_keymap)
                m_keymap->FlushAltGrCtrl(this);
            if (m_pFileTransfer->m_fFileTransferRunning && (m_pFileTransfer->m_fVisible || m_pFileTransfer->UsingOldProtocol()))
                return;
            if (m_pTextChat->m_fTextChatRunning && m_pTextChat->m_fVisible)
                return;

            omni_mutex_lock l(m_ZRLENetRectBufferMutex);

            BYTE* newbuf = new BYTE[nBufSize + 256];
            if (newbuf == nullptr)
            {
                // Error
            }
            if (m_pZRLENetRectBuf != nullptr)
            {
                delete[] m_pZRLENetRectBuf;
            }

            m_pZRLENetRectBuf = newbuf;
            m_nZRLENetRectBufSize = nBufSize + 256;
        }

        oldPointerX = x;
        oldPointerY = y;
        oldButtonMask = buttonMask;
        pe.type = rfbPointerEvent;
        pe.buttonMask = buttonMask;
        if (x < 0)
            x = 0;
        if (y < 0)
            y = 0;
        // tight cursor handling
        SoftCursorMove(x, y);
        pe.x = Swap16IfLE(x);
        pe.y = Swap16IfLE(y);
        //adzm 2010-09
        const BYTE extButtons = m_extButtonMask.load(std::memory_order_relaxed);
        if (m_extendedMouseButtons.load(std::memory_order_acquire) && extButtons != 0)
        {
            // Bit 7 marks an extended PointerEvent: one extra byte with the
            // side-button state (bit 0 = back/X1, bit 1 = forward/X2).
            pe.buttonMask |= rfbButton8Mask;
            char buf[sz_rfbPointerEventMsg + 1];
            memcpy(buf, &pe, sz_rfbPointerEventMsg);
            buf[sz_rfbPointerEventMsg] = (char)extButtons;
            WriteExactQueue_timeout(buf, sizeof(buf), rfbPointerEvent, 5);
        }
        else
        {
            pe.buttonMask &= ~rfbButton8Mask;
            WriteExactQueue_timeout((char*)&pe, sz_rfbPointerEventMsg, rfbPointerEvent, 5); // sf@2002 - For DSM Plugin
        }
    }

    // Ctrl+V is an explicit paste, not permission to upload every screenshot.
    // Use the peer's normal Notify -> Request -> Provide exchange even when
    // its unsolicited DIB limit is zero. Eager peers receive data before V;
    // lazy peers receive V after the bounded wait and request data on demand.
    void ClientConnection::SendPastePacket(ExtendedClipboardDataMessage & packet)
    {
        rfbClientCutTextMsg header = {};
        header.type = rfbClientCutText;
        header.length = Swap32IfLE(-packet.GetDataLength());
        WriteExactQueue((char*)&header, sz_rfbClientCutTextMsg, rfbClientCutText);
        WriteExact((char*)packet.GetData(), packet.GetDataLength());
    }

    void ClientConnection::CancelContentPaste()
    {
        omni_mutex_lock lock(m_clipMutex);
        if (m_hwndcn)
            KillTimer(m_hwndcn, ContentPasteTimer);
        m_pasteFormats = 0;
    }

    bool ClientConnection::StartContentPaste()
    {
        omni_mutex_lock lock(m_clipMutex);
        const DWORD seq = GetClipboardSequenceNumber();
        const auto& settings = m_clipboard.settings;
        const CARD32 caps = settings.m_remoteCaps;
        if (!m_running || m_opts->m_ViewOnly || m_opts->m_DisableClipboard || !settings.m_bSupportsEx || !(caps & clipNotify) ||
            !(caps & clipProvide) || !seq || seq == m_initialClipboardSequence || seq == m_remoteSequence ||
            seq == m_sentSequence || GetClipboardOwner() == m_hwndcn || IsClipboardFormatAvailable(CF_HDROP) ||
            (m_pFileTransfer && seq == m_pFileTransfer->ignoreSequence))
            return false;
        CARD32 formats = 0;
        if (IsClipboardFormatAvailable(CF_UNICODETEXT) && settings.m_nLimitText > 0)
            formats |= clipText;
        if (IsClipboardFormatAvailable(ClipboardSettings::formatDIB))
            formats |= clipDIB;
        formats &= caps & settings.m_myCaps;
        if (!formats)
            return false;
        if ((m_pFileTransfer && (m_pFileTransfer->m_fFileTransferRunning || m_pFileTransfer->m_fFileUploadRunning ||
                                 m_pFileTransfer->m_fFileDownloadRunning)) ||
            !SetTimer(m_hwndcn, ContentPasteTimer, ContentPasteTimeoutMs, nullptr))
            return false;
        m_pasteSequence = seq;
        m_pasteStarted = GetTickCount();
        m_pasteFormats = formats;
        try
        {
            ExtendedClipboardDataMessage offer;
            offer.AddFlag(clipNotify | formats);
            SendPastePacket(offer);
        }
        catch (...)
        {
            m_pasteFormats = 0;
            KillTimer(m_hwndcn, ContentPasteTimer);
            PostMessage(m_hwndMain, WM_CLOSE, reconnectcounter, 1);
        }
        return true;
    }

    bool ClientConnection::IsContentPasteCurrent() const
    {
        const HWND focus = GetFocus();
        return m_running && !m_opts->m_ViewOnly && !m_opts->m_DisableClipboard && (focus == m_hwndMain || focus == m_hwndcn) &&
               GetClipboardSequenceNumber() == m_pasteSequence && !(GetKeyState(VK_MENU) & 0x8000) &&
               !(GetKeyState(VK_SHIFT) & 0x8000) && !(GetKeyState(VK_LWIN) & 0x8000) && !(GetKeyState(VK_RWIN) & 0x8000) &&
               (!m_pFileTransfer || (!m_pFileTransfer->m_fFileTransferRunning && !m_pFileTransfer->m_fFileUploadRunning &&
                                     !m_pFileTransfer->m_fFileDownloadRunning));
    }

    void ClientConnection::SendPasteKeystroke()
    {
        // Ctrl may already have been released during the network round trip.
        const bool addCtrl = !(GetKeyState(VK_CONTROL) & 0x8000);
        if (addCtrl)
            SendKeyEvent(XK_Control_L, true);
        SendKeyEvent('v', true);
        SendKeyEvent('v', false);
        if (addCtrl)
            SendKeyEvent(XK_Control_L, false);
        FlushWriteQueue(true, 5);
    }

    void ClientConnection::OnContentPasteTimeout()
    {
        omni_mutex_lock lock(m_clipMutex);
        // A queued WM_TIMER from an earlier offer must not expire a new paste.
        if (m_pasteFormats && GetTickCount() - m_pasteStarted < ContentPasteTimeoutMs)
            return;
        KillTimer(m_hwndcn, ContentPasteTimer);
        if (!m_pasteFormats)
            return;
        m_pasteFormats = 0;
        // Do not permanently classify a slow peer as lazy: every new paste
        // can still use ordered delivery when its request arrives first.
        if (IsContentPasteCurrent())
        {
            try
            {
                SendPasteKeystroke();
            }
            catch (...)
            {
                PostMessage(m_hwndMain, WM_CLOSE, reconnectcounter, 1);
            }
        }
    }

    bool ClientConnection::HandlePasteRequest(CARD32 flags)
    {
        if (!(flags & clipRequest))
            return false;
        omni_mutex_lock lock(m_clipMutex);
        const CARD32 formats = flags & m_pasteFormats;
        if (!formats)
            return false;
        m_pasteFormats = 0;
        KillTimer(m_hwndcn, ContentPasteTimer);
        if (!IsContentPasteCurrent())
            return true;
        try
        {
            ClipboardData data;
            Clipboard outgoing(m_clipboard.settings.m_myCaps);
            outgoing.settings = m_clipboard.settings;
            if (!data.Load(nullptr, true) || !IsContentPasteCurrent() || !outgoing.UpdateExtended(data, clipRequest | formats) ||
                !outgoing.m_bNeedToProvide || (outgoing.extendedClipboardDataMessage.GetFlags() & formats) != formats)
            {
                MessageBeep(MB_ICONWARNING);
                return true;
            }
            if (!IsContentPasteCurrent())
                return true;
            SendPastePacket(outgoing.extendedClipboardDataMessage);
            if (!IsContentPasteCurrent())
                return true;
            m_sentSequence = m_pasteSequence;
            SendPasteKeystroke();
        }
        catch (const std::bad_alloc&)
        {
            MessageBeep(MB_ICONWARNING);
        }
        catch (...)
        {
            PostMessage(m_hwndMain, WM_CLOSE, reconnectcounter, 1);
        }
        return true;
    }
#endif

    //
    // Format file size so it is user friendly to read
    //
    void ClientConnection::GetFriendlySizeString(__int64 Size, char* const szText)
    {
        szText[0U] = '\0';
        if (Size > (1024 * 1024 * 1024))
        {
            __int64 lRest = (Size % (1024 * 1024 * 1024));
            Size /= (1024 * 1024 * 1024);
            ::_snprintf_s(szText, 256, 256, "%u.%4.4lu Gb", static_cast<unsigned long>(Size),
                          static_cast<unsigned long>(((__int64)(lRest) * 10000 / 1024 / 1024 / 1024)));
        }
        else if (Size > (1024 * 1024))
        {
            unsigned long lRest = (Size % (1024 * 1024));
            Size /= (1024 * 1024);
            ::_snprintf_s(szText, 256, 256, "%u.%3.3lu Mb", static_cast<unsigned long>(Size),
                          static_cast<unsigned long>(((__int64)(lRest) * 1000 / 1024 / 1024)));
        }
        else if (Size > 1024)
        {
            unsigned long lRest = Size % (1024);
            Size /= 1024;
            ::_snprintf_s(szText, 256, 256, "%u.%2.2lu Kb", static_cast<unsigned long>(Size), lRest * 100 / 1024);
        }
        else
        {
            ::_snprintf_s(szText, 256, 256, "%u bytes", static_cast<unsigned long>(Size));
        }
    }

    //
    // sf@2002
    //
    void ClientConnection::UpdateStatusFields()
    {
        std::array<char, 256U> szText;

        // A remote copy must supersede a previous local file selection, even
        // when the remote clipboard format is unsupported by this Viewer.
        if (down && m_pFileTransfer && (virtKey == 'C' || virtKey == 'X') && (GetKeyState(VK_CONTROL) & 0x8000))
            m_pFileTransfer->ignoreSequence = GetClipboardSequenceNumber();
        if (virtKey == 'V' && m_pFileTransfer)
        {
            if (m_pFileTransfer->pasteKeySequence)
            {
                if (!down)
                {
                    if (m_pFileTransfer->pasteKeySequence == GetClipboardSequenceNumber())
                    {
                        if (PostMessage(m_hwndMain, WM_SYSCOMMAND, ID_CLIPBOARD_PASTE_FILES, 0))
                            m_pFileTransfer->shortcutSequence = m_pFileTransfer->pasteKeySequence;
                    }
                    m_pFileTransfer->pasteKeySequence = 0;
                }
                return;
            }
            if (down && !(keyData & (1UL << 30)) && m_pFileTransfer->pasteShortcut &&
                GetClipboardSequenceNumber() != m_pFileTransfer->ignoreSequence && m_fServerKnowsFileTransfer &&
                !m_opts->m_ViewOnly && !m_opts->m_DisableClipboard && (GetKeyState(VK_CONTROL) & 0x8000) &&
                !(GetKeyState(VK_MENU) & 0x8000) && !(GetKeyState(VK_SHIFT) & 0x8000) && IsClipboardFormatAvailable(CF_HDROP))
            {
                m_pFileTransfer->pasteKeySequence = GetClipboardSequenceNumber();
                return;
            }
        }

        if (virtKey == 'V' && m_eatPasteKey)
        {
            if (!down)
                m_eatPasteKey = false;
            return;
        }
        if (down && !(keyData & (1UL << 30)))
        {
            CancelContentPaste();
            if (virtKey == 'V' && (GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000) &&
                !(GetKeyState(VK_SHIFT) & 0x8000) && !(GetKeyState(VK_LWIN) & 0x8000) && !(GetKeyState(VK_RWIN) & 0x8000) &&
                StartContentPaste())
            {
                m_eatPasteKey = true;
                return;
            }
        }

        // if virtkey found in mapping table, send X equivalent
        // else
        //   try to convert directly to ascii
        //   if result is in range supported by X keysyms,
        //      raise any modifiers, send it, then restore mods
        //   else
        //      calculate what the ascii would be without mods
        //      send that

        // Bytes Sent
        GetFriendlySizeString(m_BytesSend, szText.data());
        if (m_hwndStatus)
        {
            ::SetDlgItemTextA(m_hwndStatus, IDC_SEND, szText.data());
            ::SetDlgItemInt(m_hwndStatus, IDC_SPEED, avg_kbitsPerSecond, false);
            ::SetDlgItemInt(m_hwndStatus, IDC_FPS, fps.get(), false);
        }

        // Encoder
        if (m_fStatusOpen) // It's called by the status window timer... fixme
        {
            if (EncodingStatusWindow != OldEncodingStatusWindow)
            {
                OldEncodingStatusWindow = EncodingStatusWindow;
                switch (EncodingStatusWindow)
                {
                case rfbEncodingRaw:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "Raw, Cache" : "Raw");
                    }
                    break;
                case rfbEncodingRRE:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "RRE, Cache" : "RRE");
                    }
                    break;
                case rfbEncodingCoRRE:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "CoRRE, Cache" : "CoRRE");
                    }
                    break;
                case rfbEncodingHextile:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "Hextile, Cache" : "Hextile");
                    }
                    break;
                case rfbEncodingUltra:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "Ultra, Cache" : "Ultra");
                    }
                    break;
                case rfbEncodingUltra2:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "Ultra2, Cache" : "Ultra2");
                    }
                    break;
                case rfbEncodingZlib:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "Zlib, Cache" : "Zlib");
                    }
                    break;
                case rfbEncodingZstd:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "ZSTD, Cache" : "ZSTD");
                    }
                    break;
                case rfbEncodingZRLE:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "ZRLE, Cache" : "ZRLE");
                    }
                    break;
                case rfbEncodingZYWRLE:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "ZYWRLE, Cache" : "ZYWRLE");
                    }
                    break;
                case rfbEncodingZSTDRLE:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "ZSTDRLE, Cache" : "ZSTDRLE");
                    }
                    break;
                case rfbEncodingZSTDYWRLE:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "ZSTDYWRLE, Cache" : "ZSTDYWRLE");
                    }
                    break;
#ifdef _XZ
                case rfbEncodingXZ:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "XZ, Cache" : "XZ");
                    }
                    break;
                case rfbEncodingXZYW:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "XZYW, Cache" : "XZYW");
                    }
                    break;
#endif
                case rfbEncodingTight:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "Tight, Cache" : "Tight");
                    }
                    break;
                case rfbEncodingZlibHex:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "ZlibHex, Cache" : "ZlibHex");
                    }
                    break;
                case rfbEncodingTightZstd:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "TightZstd, Cache" : "TightZstd");
                    }
                    break;
                case rfbEncodingZstdHex:
                    if (m_hwndStatus)
                    {
                        ::SetDlgItemTextA(m_hwndStatus, IDC_ENCODER, m_opts->m_fEnableCache ? "ZstdHex, Cache" : "ZstdHex");
                    }
                    break;
                }
            }
        }
        else
        {
            OldEncodingStatusWindow = -1;
        }
    }

    ////////////////////////////////////////////////
    ////////////////////////////////////////////////
    ////////////////////////////////////////////////

    void ClientConnection::GTGBS_CreateDisplay()
    {
        std::array<TCHAR, 256U> ClassName{};
        if (std::wcslen(m_opts->m_ClassName.data()) > 0)
        {
            ::_tcscpy_s(ClassName.data(), 256, m_opts->m_ClassName.data());
        }
        else
        {
            ::_tcscpy_s(ClassName.data(), 256, _T("VNCMDI_Window"));
        }

        // Das eigendliche HauptFenster erstellen,
        // welches das VNC-Fenster und die Toolbar enth�lt
        WNDCLASS wndclass;

        // Load icon and cursors from main executable, not language DLL
        extern HINSTANCE hInstance;
        wndclass.style = 0;
        wndclass.lpfnWndProc = ClientConnection::WndProc;
        wndclass.cbClsExtra = 0;
        wndclass.cbWndExtra = 0;
        wndclass.hInstance = m_hInstResDLL;
        wndclass.hIcon = ::LoadIcon(hInstance, MAKEINTRESOURCE(IDR_TRAY));
        switch (m_opts->m_localCursor)
        {
        case NOCURSOR:
            wndclass.hCursor = ::LoadCursor(hInstance, MAKEINTRESOURCE(IDC_NOCURSOR));
            break;
        case NORMALCURSOR:
            wndclass.hCursor = ::LoadCursor(nullptr, IDC_ARROW);
            break;
        case DOTCURSOR:
        default:
            wndclass.hCursor = ::LoadCursor(hInstance, MAKEINTRESOURCE(IDC_DOTCURSOR));
        }
        wndclass.hbrBackground = (HBRUSH)::GetStockObject(BLACK_BRUSH);
        wndclass.lpszMenuName = (const TCHAR*)nullptr;
        wndclass.lpszClassName = ClassName.data();
        ::RegisterClassW(&wndclass);
        const DWORD winstyle =
            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_THICKFRAME | WS_VSCROLL | WS_HSCROLL;
        m_hwndMain =
            ::CreateWindowW(ClassName.data(), L"VNCviewer", winstyle, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                            //320,200,
                            nullptr, // Parent handle
                            nullptr, // Menu handle
                            m_hInstResDLL, (LPVOID)this);
        helper::SafeSetWindowUserData(m_hwndMain, (LONG_PTR)this);
        ::ImmAssociateContext(m_hwndMain, nullptr);
    }

    //
    //
    //
    void ClientConnection::TypeClipboardAsKeystrokes()
    {
        if (m_opts->m_ViewOnly)
            return;

        std::wstring text;
        if (OpenClipboard(m_hwndcn))
        {
            HANDLE h = GetClipboardData(CF_UNICODETEXT);
            if (h != nullptr)
            {
                const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(h));
                if (p != nullptr)
                {
                    text = p;
                    GlobalUnlock(h);
                }
            }
            CloseClipboard();
        }
        // A copied password often carries a line break: typing it would press
        // Enter and submit before the user has checked anything.
        while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n'))
            text.pop_back();
        if (text.empty())
        {
            MessageBeep(MB_ICONWARNING);
            return;
        }
        const size_t kMaxChars = 4096;
        if (text.size() > kMaxChars)
        {
            MessageBoxW(m_hwndcn, ViewerText(IDS_VIEWER_CLIP_LIMIT).c_str(), ViewerText(IDS_VIEWER_CLIP_TITLE).c_str(),
                        MB_OK | MB_ICONWARNING);
            return;
        }

        _this->m_fStatusOpen = true;
        ::DialogBoxParam(m_hInstResDLL, MAKEINTRESOURCE(IDD_STATUS), nullptr, (DLGPROC)ClientConnection::GTGBS_StatusProc,
                         (LONG_PTR)_this);
        // _this->m_fStatusOpen = false;
        return 0;
    }

    //
    //
    //
    LRESULT CALLBACK ClientConnection::GTGBS_StatusProc(const HWND hwnd, const UINT iMsg, const WPARAM wParam, const LPARAM lParam)
    {
        ClientConnection* _this = helper::SafeGetWindowUserData<ClientConnection>(hwnd);

        switch (iMsg)
        {
        case WM_INITDIALOG: {
            // sf@2002 - Make the window always on top
            RECT Rect;
            ::GetWindowRect(hwnd, &Rect);
            ::SetWindowPos(hwnd, HWND_TOPMOST, Rect.left, Rect.top, Rect.right - Rect.left, Rect.bottom - Rect.top, SWP_SHOWWINDOW);

            std::array<char, MAX_PATH> wt{};
            ClientConnection* _this = (ClientConnection*)lParam;
            helper::SafeSetWindowUserData(hwnd, lParam);

            std::array<char, 50U> version{};
            std::array<char, 256U> title{};
            ::strcpy_s(title.data(), title.size(), "UltraVNC Viewer - ");
            ::strcat_s(title.data(), title.size(), GetVersionFromResource(version.data()));
            ::SetDlgItemTextA(hwnd, IDC_UVVERSION, title.data());

            ::SetDlgItemInt(hwnd, IDC_RECEIVED, static_cast<UINT>(_this->m_BytesRead), false);
            ::SetDlgItemInt(hwnd, IDC_SEND, static_cast<UINT>(_this->m_BytesSend), false);

            if (_this->m_host.data() != nullptr)
            {
                ::SetDlgItemTextW(hwnd, IDC_VNCSERVER, _this->m_host.data());
                ::_snwprintf_s((wchar_t*)wt.data(), wt.size(), _TRUNCATE, L"%s %s", sz_L72.data(), _this->m_host.data());
                ::SetWindowTextW(hwnd, (LPCWSTR)wt.data());
            }
            else
            {
                ::SetDlgItemTextW(hwnd, IDC_VNCSERVER, L"");
                ::SetWindowTextW(hwnd, sz_L73.data());
            }

            if (_this->m_port != 0)
            {
                ::SetDlgItemInt(hwnd, IDC_PORT, _this->m_port, FALSE);
            }
            else
            {
                ::SetDlgItemTextW(hwnd, IDC_PORT, L"");
            }

            if (_this->m_sock != 0)
            {
                if (_this->m_pDSMPlugin->IsEnabled())
                {
                    std::array<char, 255U> szMess;
                    std::memset(szMess.data(), 0, 255);
                    {
                        std::array<wchar_t, 255U> _wm;
                        ::_snwprintf_s(_wm.data(), 255, _TRUNCATE, L"%s (%hs-v%hs)", sz_L49.data(),
                                       _this->m_pDSMPlugin->GetPluginName(), _this->m_pDSMPlugin->GetPluginVersion());
                        ::SetDlgItemTextW(hwnd, IDC_STATUS, _wm.data());
                    }

                    void* ClientConnection::run_undetached(void* arg)
                    {
                        vnclog.Print(9, _T("Update-processing thread started\n"));


                        // Modif sf@2002 - Server Scaling
                        m_nServerScale = m_opts->m_nServerScale;

                        m_reconnectcounter = m_opts->m_reconnectcounter;
                        m_autoReconnect = m_opts->m_autoReconnect;
                        if (m_Is_Listening)
                            m_reconnectcounter = 0;
                        reconnectcounter = m_reconnectcounter;

                        if (m_nServerScale > 1)
                            SendServerScale(m_nServerScale);

                        //adzm 2010-09 - all socket writes must remain on a single thread
                        SendFullFramebufferUpdateRequest(false);

                        SizeWindow(false);
                        RealiseFullScreenMode();
                        if (!InFullScreenMode())
                            SizeWindow(false);

                        {
                            omni_mutex_lock lock(m_clipMutex);
                            // Preserve the initial-clipboard guard (e.g. a copied login password)
                            // separately from sequences actually restored from the remote peer.
                            m_initialClipboardSequence = GetClipboardSequenceNumber();
                            m_remoteSequence = 0;
                            m_sentSequence = 0;
                            m_pasteFormats = 0;
                        }
                        m_running = true;
                        UpdateWindow(m_hwndcn);

                        // Auto-trigger file transfer for headless -uploadlocal/-uploadremote mode
                        if (m_opts->m_szUploadLocal[0] != L'\0' && m_opts->m_szUploadRemote[0] != L'\0' &&
                            m_fServerKnowsFileTransfer)
                            PostMessage(m_hwndMain, WM_SYSCOMMAND, (WPARAM)ID_FILETRANSFER, 0);

                        // sf@2002 - Attempt to speed up the thing
                        // omni_thread::set_priority(omni_thread::PRIORITY_LOW);

                        rdr::U8 msgType = 0;

                        // sf@2007 - AutoReconnect
                        // Error, value can be set 0 by GUI in that case you get a gray screen
                        if (m_autoReconnect == 0)
                            m_autoReconnect = 1;
                        initialupdate_counter = 0;
                        ResetEvent(KillUpdateThreadEvent);
                        RealiseFullScreenMode();
                        while (m_autoReconnect > 0)
                        {
                            try
                            {
                                while (!m_bKillThread)
                                {
                                    // Snapshot before reading: a disconnect during ReadExact must not
                                    // relabel an old acknowledgment with the next connection's generation.
                                    ULONG_PTR wheelGeneration = 0;
                                    {
                                        omni_mutex_lock lock(m_wheelMutex);
                                        if (m_wheelConnectionActive)
                                            wheelGeneration = m_wheelGeneration;
                                    }
                                    // sf@2002 - DSM Plugin
                                    if (!m_fUsePlugin)
                                    {
                                        msgType = fis->readU8();
                                        m_nTO = 1; // Read the rest of the rfb message (normal case)
                                    }
                                    else if (m_pPluginInterface || m_pDSMPlugin->IsEnabled())
                                    {
                                        // Read the additional type char sent by the DSM Plugin (server)
                                        // We need it to know the type of rfb message that follows
                                        // because we can't see the type inside the transformed rfb message.
                                        ReadExact((char*)&msgType, sizeof(msgType));
                                        // adzm 2010-09
                                        if (m_pPluginInterface || m_fPluginStreamingIn)
                                        {
                                            m_nTO = 1; // Read the rest of the rfb message (normal case)
                                        }
                                        else
                                        {
                                            m_nTO = 0; // we'll need to read the whole transformed rfb message that follows
                                        }
                                    }

                                    switch (msgType)
                                    {
#ifdef _Gii
                                    case rfbGIIMessage:
                                        mytouch->_handle_gii_message(m_hwndcn);
                                        break;
#endif
                                    case rfbKeepAlive:
                                        m_server_wants_keepalives = true;
                                        /*#if defined(_DEBUG)
                                                            {
                                                                std::array<wchar_t, 256U> _wdcs;
                                                                ::MultiByteToWideChar(CP_UTF8, 0,
                                           _this->m_pIntegratedPluginInterface->DescribeCurrentSettings(), -1, _wdcs.data(), 256);
                                                                ::SetDlgItemTextW(hwnd, IDC_PLUGIN_STATUS, _wdcs.data());
                                                            }
                                                        }
                                                        else if (_this->m_pPluginInterface)
                                                        {
                                                            if (_this->m_veNCryptDesc[0U])
                                                            {
                                                                std::array<wchar_t, 300U> _wdcs;
                                                                ::MultiByteToWideChar(CP_UTF8, 0, _this->m_veNCryptDesc.data(), -1,
                                           _wdcs.data(), _wdcs.size());
                                                                ::SetDlgItemTextW(hwnd, IDC_PLUGIN_STATUS, _wdcs.data());
                                                            }
                                                            else
                                                            {
                                                                ::SetDlgItemTextW(hwnd, IDC_PLUGIN_STATUS, L"(plugin default
                                           encryption)");
                                                            }
                                                        }
                                                        else
                                                        {
                                                            if (_this->m_opts->m_oldplugin)
                                                            {
                                                                if (::_stricmp(_this->m_pDSMPlugin->GetPluginParams(), "NoPassword")
                                           == 0)
                                                                {
                                                                    ::SetDlgItemTextW(hwnd, IDC_PLUGIN_STATUS, L"(old plugin,
                                           rc4.key, encryption)");
                                                                }
                                                                else
                                                                {
                                                                    ::SetDlgItemTextW(hwnd, IDC_PLUGIN_STATUS, L"(old plugin,
                                           encryption)");
                                                                }
                                                            }
                                                            m_fPluginStreamingIn = true;
                                                            PostMessage(m_hwndcn, WM_NOTIFYPLUGINSTREAMING, NULL, NULL);
                                                            break;
                                                        default:
                                                                  vnclog.Print(3, _T("Unknown message type x%02x\n"), msgType );
                                                                  throw WarningException(sz_L64);
                                                                  break;

                                                        /*
                                                        default:
                                                            log.Print(3, _T("Unknown message type x%02x\n"), msgType );
                                                            throw WarningException("Unhandled message type received!\n");
                                                        */
                                    }
                                    // yield();
                                }
                            }
                            catch (Exception& e)
                            {
                                vnclog.Print(0, _T("Worker connection exception (session %p, retry budget %d): %s\n"), this,
                                             reconnectcounter, e.GetInfo());
                                // sf@2002
                                // m_pFileTransfer->m_fFileTransferRunning = false;
                                // m_pTextChat->m_fTextChatRunning = false;
                                if (m_pPluginInterface)
                                {
                                    delete m_pPluginInterface;
                                    m_pPluginInterface = nullptr;
                                    //adzm 2010-05-10
                                    m_pIntegratedPluginInterface = nullptr;
                                }
                                if (m_pFileTransfer->m_fFileTransferRunning || m_pTextChat->m_fTextChatRunning)
                                {
                                    m_pDSMPlugin->SetEnabled(false);
                                    m_fUsePlugin = false;
                                    SetEvent(KillEvent);
                                    SetEvent(KillUpdateThreadEvent);
                                    m_pFileTransfer->m_fAbort = true;
                                    m_pFileTransfer->m_fUserAbortedFileTransfer = true;
                                    m_pFileTransfer->EndFTSession();
                                    EndDialog(hFTWnd, FALSE);
                                    m_pTextChat->m_fTextChatRunning = false;
                                    m_pFileTransfer->m_fFileTransferRunning = false;
                                    m_bKillThread = true;
                                    yesUVNCMessageBox(m_hInstResDLL, m_hwndMain, str50295, str50296, MB_ICONEXCLAMATION);
                                    PostMessage(m_hwndMain, WM_CLOSE, 0, 1);
                                    return this;
                                }
                                m_bKillThread = true;
                                PostMessage(m_hwndMain, WM_CLOSE, reconnectcounter, 1);
                            }
                            catch (rdr::Exception& e)
                            {
                                // EndOfStream is a normal disconnect (e.g. user closed the window or
                                // the server closed the connection), not an error.
                                if (strcmp(e.str(), "rdr::EndOfStream: read") == 0)
                                    vnclog.Print(3, _T("rdr::Exception (1): %hs\n"), (const char*)e.str());
                                else
                                    vnclog.Print(0, _T("rdr::Exception (1): %hs\n"), (const char*)e.str());
                                // m_pFileTransfer->m_fFileTransferRunning = false;
                                // m_pTextChat->m_fTextChatRunning = false;
                                // throw QuietException(e.str());
                                if ((strcmp(e.str(), "rdr::EndOfStream: read") == 0) && !m_bClosedByUser)
                                {
                                    WarningException w2(sz_L94, 200);
                                    // w.Report();
                                }
                                else if ((strcmp(e.str(), "rdr::SystemException: read: Unknown error (10054)") == 0) &&
                                         !m_bClosedByUser)
                                {
                                    //ErrorException w(sz_L94,200);

                                    if (m_pFileTransfer->m_fFileTransferRunning || m_pTextChat->m_fTextChatRunning)
                                    {
                                        SetEvent(KillEvent);
                                        SetEvent(KillUpdateThreadEvent);
                                        m_pFileTransfer->m_fAbort = true;
                                        m_pFileTransfer->m_fUserAbortedFileTransfer = true;
                                        m_pFileTransfer->EndFTSession();
                                        EndDialog(hFTWnd, FALSE);
                                        m_pTextChat->m_fTextChatRunning = false;
                                        m_pFileTransfer->m_fFileTransferRunning = false;
                                        m_bKillThread = true;
                                        yesUVNCMessageBox(m_hInstResDLL, m_hwndMain, str50295, str50296, MB_ICONEXCLAMATION);
                                        PostMessage(m_hwndMain, WM_CLOSE, 0, 1);
                                        return this;
                                    }
                                }
                                else if (!(/*m_pFileTransfer->m_fFileTransferRunning || m_pTextChat->m_fTextChatRunning ||*/
                                           m_bClosedByUser))
                                {
                                    // Throwing here escapes run_undetached and terminates the
                                    // process (no outer catch in omni_thread_wrapper), so the
                                    // viewer vanishes silently on any stream error that is not
                                    // an exact EndOfStream/10054 match - e.g. the 10053 abort or
                                    // decoder failures seen when a server drops again seconds
                                    // after a reconnect. Report once instead and fall through to
                                    // the shared close/reconnect tail below.
                                    if (m_autoReconnect == 0 && !g_ConnectionLossAlreadyReported)
                                    {
                                        WarningException(sz_L65).Report();
                                        g_ConnectionLossAlreadyReported = true;
                                    }
                                }
                                m_bKillThread = true;
                                PostMessage(m_hwndMain, WM_CLOSE, reconnectcounter, 1);
                            }

                            //Problem, old plugins don't have xxPluginInterface
                            // they always say no encryption
                        }
                        else if (_this->m_pPluginInterface && _this->m_veNCryptDesc[0U])
                        {
                            // TLS transport installed via VeNCrypt (no DSM plugin):
                            // show negotiated subtype, cipher suite and SASL mech.
                            ::SetDlgItemTextW(hwnd, IDC_STATUS, sz_L49.data());
                            std::array<wchar_t, 300U> _wtls;
                            ::MultiByteToWideChar(CP_UTF8, 0, _this->m_veNCryptDesc.data(), -1, _wtls.data(), _wtls.size());
                            ::SetDlgItemTextW(hwnd, IDC_PLUGIN_STATUS, _wtls.data());
                        }
                        else { ::SetDlgItemTextW(hwnd, IDC_STATUS, sz_L49.data()); }
                    }
                    else { ::SetDlgItemTextW(hwnd, IDC_STATUS, sz_L74.data()); }

                    //CentreWindow(hwnd);
                    ::ShowWindow(hwnd, SW_SHOW);
                    _this->m_hwndStatus = hwnd;
                    if (_this->m_running)
                    {
                        //Normaler status
                        ::ShowWindow(::GetDlgItem(hwnd, IDQUIT), SW_HIDE);
                        ::ShowWindow(::GetDlgItem(hwnd, IDCLOSE), SW_SHOW);
                        // sf@2002
                        if (!_this->m_nStatusTimer)
                        {
                            _this->m_nStatusTimer = ::SetTimer(hwnd, 3333, 1000, nullptr);
                        }
                    }
                    else
                    {
                        //Verbindungsaufbau status
                        ::ShowWindow(::GetDlgItem(hwnd, IDQUIT), SW_SHOW);
                        ::ShowWindow(::GetDlgItem(hwnd, IDCLOSE), SW_HIDE);
                        ::SetDlgItemTextW(hwnd, IDC_STATUS, sz_L43.data());
                        HMENU hMenu = ::GetSystemMenu(hwnd, 0);
                        ::EnableMenuItem(hMenu, SC_CLOSE, MF_BYCOMMAND | MF_GRAYED);
                    }
                    HICON hIcon = ::LoadIcon(::GetModuleHandle(nullptr), MAKEINTRESOURCE(IDR_TRAY));
                    ::SendMessage(hwnd, WM_SETICON, ICON_BIG, (LPARAM)hIcon);
                    ::SendMessage(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIcon);
                    return TRUE;
                }
            case WM_CLOSE: {
                ::EndDialog(hwnd, TRUE);
                return TRUE;
            }
            case WM_COMMAND: {
                if (LOWORD(wParam) == IDCLOSE)
                {
                    ::EndDialog(hwnd, TRUE);
                }
                if (LOWORD(wParam) == IDQUIT)
                {
                    forcedexit = true;
                    _this->Pressed_Cancel = true;
                    ::EndDialog(hwnd, TRUE);
                }

                /*if (LOWORD(wParam) == IDQUIT) {
                    PostQuitMessage(0);
                    ClientConnection *_this = (ClientConnection *) GetWindowLong(hwnd, GWL_USERDATA);
                    _this->KillThread();

                    //EndDialog(hwnd, TRUE);
                }*/
                return TRUE;
            }

                // sf@2002 - Every timer tic, we update the status values (speed, Sent, received, Encoder)
            case WM_TIMER: {
                _this->UpdateStatusFields();
                return TRUE;
            }

            case WM_DESTROY: {
                // sf@2002 - Destroy the status timer... TODO: improve this
                if (_this->m_nStatusTimer != 0)
                {
                    ::KillTimer(hwnd, _this->m_nStatusTimer);
                    _this->m_nStatusTimer = 0;
                }
                _this->OldEncodingStatusWindow = -1;
                _this->m_fStatusOpen = false;
                return TRUE;
            }
            }
            return FALSE;
        }

            //
            //
            //
            LRESULT CALLBACK ClientConnection::GTGBS_SendCustomKey_proc(const HWND Dlg, const UINT iMsg, const WPARAM wParam,
                                                                        const LPARAM lParam)
            {
                switch (iMsg)
                {
                case WM_INITDIALOG: {
                    ::SetFocus(::GetDlgItem(Dlg, IDC_CUSTOM_KEY));
                    ::ShowWindow(Dlg, SW_SHOW);
                    // Window always on top
                    RECT Rect;
                    ::GetWindowRect(Dlg, &Rect);
                    ::SetWindowPos(Dlg, HWND_TOPMOST, Rect.left, Rect.top, Rect.right - Rect.left, Rect.bottom - Rect.top,
                                   SWP_SHOWWINDOW);
                    HICON hIcon = ::LoadIcon(::GetModuleHandle(nullptr), MAKEINTRESOURCE(IDR_TRAY));
                    ::SendMessage(Dlg, WM_SETICON, ICON_BIG, (LPARAM)hIcon);
                    ::SendMessage(Dlg, WM_SETICON, ICON_SMALL, (LPARAM)hIcon);
                    return TRUE;
                }
                case WM_CLOSE: {
                    ::EndDialog(Dlg, 0);
                    return TRUE;
                }
                case WM_COMMAND: {
                    BOOL Okay;
                    UINT Key;
                    UINT STRG{ 0U };
                    UINT ALT{ 0U };
                    UINT ALTGR{ 0U };
                    if (LOWORD(wParam) == IDCANCEL)
                    {
                        ::EndDialog(Dlg, 0);
                    }
                    if (LOWORD(wParam) == IDOK)
                    {
                        if (::SendMessage(::GetDlgItem(Dlg, IDC_STRG), BM_GETCHECK, 0, 0) == BST_CHECKED)
                        {
                            STRG = 1;
                        }

                        if (::SendMessage(::GetDlgItem(Dlg, IDC_ALT), BM_GETCHECK, 0, 0) == BST_CHECKED)
                        {
                            ALT = 1;
                        }

                        if (::SendMessage(::GetDlgItem(Dlg, IDC_ALTGR), BM_GETCHECK, 0, 0) == BST_CHECKED)
                        {
                            ALTGR = 1;
                        }

                        Key = ::GetDlgItemInt(Dlg, IDC_CUSTOM_KEY, &Okay, FALSE);

                        if (ALT != 0)
                        {
                            Key |= KEYMAP_LALT_FLAG;
                        }
                        if (ALTGR != 0)
                        {
                            Key |= KEYMAP_RALT_FLAG;
                        }
                        if (STRG != 0)
                        {
                            Key |= KEYMAP_RCONTROL_FLAG;
                        }

                        if (Okay)
                        {
                            helper::SafeSetMsgResult(Dlg, Key);
                            ::EndDialog(Dlg, Key);
                        }
                        else
                        {
                            ::EndDialog(Dlg, 0);
                        }
                    }
                }
                }
                return 0;
            }

            //
            // Process windows messages
            //
            LRESULT CALLBACK ClientConnection::WndProc(const HWND hwnd, const UINT iMsg, const WPARAM wParam, LPARAM lParam)
            {
                ClientConnection* _this = (ClientConnection*)helper::SafeGetWindowUserData<ClientConnection>(hwnd);
                if (iMsg == WM_CREATE)
                {
                    _this = (ClientConnection*)((CREATESTRUCT*)lParam)->lpCreateParams;
                    helper::SafeSetWindowUserData(hwnd, (LONG_PTR)_this);
                }

                if (_this == nullptr)
                {
                    return ::DefWindowProc(hwnd, iMsg, wParam, lParam);
                }

                switch (iMsg)
                {
                case WM_COPYDATA:
                    PCOPYDATASTRUCT pMyCDS;
                    pMyCDS = (PCOPYDATASTRUCT)lParam;
                    switch (pMyCDS->dwData)
                    {
                    case 0: //aspect ratio
                    {
                        COPYDATASTRUCT cdsResponse{};
                        int aspect = _this->m_si.framebufferWidth * 100 / _this->m_si.framebufferHeight;
                        cdsResponse.cbData = 5;
                        cdsResponse.dwData = 0;
                        cdsResponse.lpData = (PVOID)&aspect;
                        ::SendMessage((HWND)wParam, WM_COPYDATA, (WPARAM)hwnd, (LPARAM)&cdsResponse);
                        break;
                    }
                    case 1: //get nt monitors
                    {
                        COPYDATASTRUCT cdsResponse{};
                        int nbrMonitors = _this->nbrMonitors;
                        cdsResponse.cbData = 5;
                        cdsResponse.dwData = 1;
                        cdsResponse.lpData = (PVOID)&nbrMonitors;
                        ::SendMessage((HWND)wParam, WM_COPYDATA, (WPARAM)hwnd, (LPARAM)&cdsResponse);
                        break;
                    }
                    case 2: //set monitor x
                    {
                        int monitor = *(int*)pMyCDS->lpData;
                        _this->SendSetMonitor(monitor);
                        break;
                    }
                    }
                    break;
                case WM_SYSCHAR:
                    return true;
                case WM_SYSCOMMAND: {
                    switch (LOWORD(wParam))
                    {
                    case ID_SW: {
                        Snapshot snapshot;
                        snapshot.SaveJpeg(_this->m_membitmap, _this->m_opts->m_document_folder.data(), _this->m_opts->m_prefix,
                                          _this->m_opts->m_imageFormat.data(),
                                          _this->m_serverName[0U] ? _this->m_serverName.data() : _this->m_host.data());
                        ::_tcscpy_s(_this->m_opts->m_document_folder.data(), _this->m_opts->m_document_folder.size(),
                                    snapshot.getFolder());
                        ::_tcscpy_s(_this->m_opts->m_prefix, snapshot.getPrefix());
                    }
                    //if (!_this->m_SWselect)
                    //{
                    //	_this->m_SWselect=true;
                    //}
                    break;

                    case ID_DESKTOP:
                        if (!_this->m_SWselect)
                        {
                            //multimon switch
                            //_this->m_SWselect=true;
                            _this->SendSW(9999, 9999);
                        }
                        break;

                    // Toggle toolbar & toolbar menu option
                    case ID_DBUTTON:
                        _this->m_opts->m_ShowToolbar = !_this->m_opts->m_ShowToolbar;
                        _this->SizeWindow();
                        _this->SetFullScreenMode(_this->InFullScreenMode());
                        // adzm - 2010-07 - Extended clipboard
                        //_this->UpdateMenuItems(); // Handled in WM_INITMENUPOPUP
                        break;

                    case ID_AUTOSCALING:
                        _this->m_opts->m_fAutoScaling = !_this->m_opts->m_fAutoScaling;
                        _this->SizeWindow();
                        ::InvalidateRect(hwnd, nullptr, TRUE);
                        _this->RealiseFullScreenMode();
                        // adzm - 2010-07 - Extended clipboard
                        //_this->UpdateMenuItems(); // Handled in WM_INITMENUPOPUP
                        break;

                    case ID_DINPUT:
                        _this->m_remote_mouse_disable = true;
                        if (_this->m_opts->m_ShowToolbar)
                        {
                            // 24 March 2008 jdp
                            _this->RebuildToolbar(hwnd);
                            ::SendMessage(hwnd, WM_SIZE, (WPARAM)ID_DINPUT, (LPARAM)0);
                        }
                        if (_this->m_opts->m_ViewOnly)
                        {
                            return 0;
                        }
                        _this->SendServerInput(true);
                        break;

                    case ID_INPUT:
                        _this->m_remote_mouse_disable = false;
                        if (_this->m_opts->m_ShowToolbar)
                        {
                            // 24 March 2008 jdp
                            _this->RebuildToolbar(hwnd);
                            ::SendMessage(hwnd, WM_SIZE, (WPARAM)ID_DINPUT, (LPARAM)0);
                        }
                        if (_this->m_opts->m_ViewOnly)
                        {
                            return 0;
                        }
                        _this->SendServerInput(false);
                        break;

                    case SC_MINIMIZE:
                        if (_this->InFullScreenMode())
                        {
                            return TRUE;
                        }
                        _this->SetDormant(true);
                        if (_this->m_hwndStatus)
                        {
                            ::ShowWindow(_this->m_hwndStatus, SW_MINIMIZE);
                        }
                        break;

                    case SC_MAXIMIZE:
                        _this->SetFullScreenMode(!_this->InFullScreenMode());
                        break;

                    case SC_RESTORE:
                        _this->SetDormant(false);
                        if (_this->m_hwndStatus)
                        {
                            ::ShowWindow(_this->m_hwndStatus, SW_NORMAL);
                        }
                        ::ShowWindow(_this->m_hwndMain, SW_NORMAL);
                        if (_this->tbWM_Set == true)
                        {
                            _this->tbWM_Set = false;
                            ::SetWindowPos(_this->m_hwndMain, nullptr, _this->tbWM_rect.left, _this->tbWM_rect.top,
                                           _this->tbWM_rect.right - _this->tbWM_rect.left,
                                           _this->tbWM_rect.bottom - _this->tbWM_rect.top, SWP_NOZORDER | SWP_NOSENDCHANGING);
                        }
                        break;

                    case ID_NEWCONN:
                        _this->m_pApp->NewConnection(false);
                        return 0;

                    case ID_CONN_SAVE_AS:
                        _this->SaveConnection();
                        return 0;

                    case ID_CLEAR_SAVED_PASSWORD: {
                        bool removedVnc = CredentialManager::DeleteVncPassword(_this->m_host.data(), _this->m_port);
                        bool removedMs = CredentialManager::DeleteMsLogonPassword(_this->m_host.data(), _this->m_port);
                        if (removedVnc || removedMs)
                        {
                            vnclog.Print(0, _T("Cleared saved password(s) from Credential Manager for %s:%d\n"),
                                         _this->m_host.data(), _this->m_port);
                            ::MessageBoxW(hwnd, L"Saved password(s) removed from Credential Manager.", L"UltraVNC Viewer",
                                          MB_OK | MB_ICONINFORMATION);
                        }
                        else
                        {
                            ::MessageBoxW(hwnd, L"No saved password was found for this connection.", L"UltraVNC Viewer",
                                          MB_OK | MB_ICONINFORMATION);
                        }
                        return 0;
                    }

                    case IDC_OPTIONBUTTON: {
                        if (_this->m_fOptionsOpen)
                        {
                            return 0;
                        }
                        _this->m_fOptionsOpen = true;

                        // Modif sf@2002 - Server Scaling
                        int nOldServerScale = _this->m_nServerScale;
                        int prev_scale_num = _this->m_opts->m_scale_num;
                        int prev_scale_den = _this->m_opts->m_scale_den;
                        bool fOldToolbarState = _this->m_opts->m_ShowToolbar;
                        bool nOldAutoMode = _this->m_opts->autoDetect;
                        // adzm - 2010-07 - Extended clipboard
                        bool bOldViewOnly = _this->m_opts->m_ViewOnly;
                        bool bOldDisableClipboard = _this->m_opts->m_DisableClipboard;
                        bool bOldAutoScaling = _this->m_opts->m_fAutoScaling;
                        bool bOldAutoScalingEven = _this->m_opts->m_fAutoScalingEven;
                        bool bOldAutoScalingLimit = _this->m_opts->m_fAutoScalingLimit;

                        if (_this->m_opts->DoDialog(true, hwnd))
                        {
                            if ((_this->m_opts->m_fAutoScaling ^ bOldAutoScaling) ||
                                (_this->m_opts->m_fAutoScalingEven ^ bOldAutoScalingEven) ||
                                (_this->m_opts->m_fAutoScalingLimit ^ bOldAutoScalingLimit))
                            {
                                _this->m_fScalingDone = false;
                            }

                            // Modif sf@2002 - Server Scaling
                            _this->m_nServerScale = _this->m_opts->m_nServerScale;
                            if (_this->m_nServerScale != nOldServerScale)
                            {
                                _this->SendServerScale(_this->m_nServerScale);
                            }
                            else if (_this->m_opts->m_fAutoScaling && !_this->m_fScalingDone)
                            {
                                _this->SizeWindow();
                                if (_this->m_running)
                                {
                                    _this->SendFullFramebufferUpdateRequest(false);
                                }
                            }
                            else
                            {
                                if ((prev_scale_num != _this->m_opts->m_scale_num) ||
                                    (prev_scale_den != _this->m_opts->m_scale_den))
                                {
                                    // Resize the window if scaling factors were changed
                                    _this->SizeWindow();
                                    ::InvalidateRect(hwnd, nullptr, TRUE);
                                    // Make the window corresponds to the requested state
                                    _this->RealiseFullScreenMode();
                                }
                                if (fOldToolbarState != _this->m_opts->m_ShowToolbar)
                                {
                                    _this->SizeWindow();
                                }
                                _this->m_pendingFormatChange = true;
                            }

                            // adzm 2010-10
                            _this->m_PendingMouseMove.dwMinimumMouseMoveInterval = _this->m_opts->m_throttleMouse;
                        }

                        // adzm - 2010-07 - Extended clipboard
                        if ((bOldViewOnly != _this->m_opts->m_ViewOnly) ||
                            (bOldDisableClipboard != _this->m_opts->m_DisableClipboard))
                        {
                            _this->UpdateRemoteClipboardCaps();

                            if (!_this->m_opts->m_ViewOnly && !_this->m_opts->m_DisableClipboard)
                            {
                                _this->UpdateRemoteClipboard(); // update the clipboard if we are no longer view only and the
                                                                // clipboard is enabled
                            }
                        }

                        if (nOldAutoMode != _this->m_opts->autoDetect)
                        {
                            _this->m_nConfig = 0;
                        }
                        _this->OldEncodingStatusWindow = -2; // force update in status window
                        _this->m_fOptionsOpen = false;

                        return 0;
                    }

                    case IDD_APP_ABOUT:
                        ShowAboutBox();
                        return 0;

                    case ID_CONN_ABOUT:
                        _this->ShowConnInfo();
                        return 0;

                    case ID_FULLSCREEN: // CTRL+ALT+F12
                        _this->SetFullScreenMode(!_this->InFullScreenMode());
                        if (!_this->InFullScreenMode())
                        {
                            _this->restoreScreenPosition();
                        }
                        return 0;

                    case ID_VIEWONLYTOGGLE:
                        // Toggle view only mode
                        _this->m_opts->m_ViewOnly = !_this->m_opts->m_ViewOnly;

                        // Tight - If lastrect we must quit this loop (nRects = 0xFFFF)
                        if (surh.encoding == rfbEncodingLastRect)
                            break;

                        if (surh.encoding == rfbEncodingNewFBSize)
                        {
                            m_pendingFormatChange = true;
                            ResizeFramebuffer(surh.r);
                            SendFullFramebufferUpdateRequest(false);
                            continue;
                        }

                        // The server acknowledges ExtendedMouseButtons with an empty
                        // pseudo-rectangle; afterwards PointerEvent may carry the extra byte.
                        if (surh.encoding == rfbEncodingExtendedMouseButtons)
                        {
                            if (surh.r.w == 0 && surh.r.h == 0)
                                m_extendedMouseButtons.store(true, std::memory_order_release);
                            continue;
                        }

                        if (surh.encoding == rfbEncodingExtViewSize)
                        {
                            offsetXExtSDisplay = surh.r.x / m_nServerScale;
                            offsetYExtSDisplay = surh.r.y / m_nServerScale;
                            widthExtSDisplay = surh.r.w / m_nServerScale;
                            heightExtSDisplay = surh.r.h / m_nServerScale;

                            extSDisplay = true;
                            SizeWindow();
                            ScrollScreen(offsetXExtSDisplay, offsetYExtSDisplay, true);
                            continue;
                        }

                        if (surh.encoding == rfbEncodingExtDesktopSize)
                        {
                            ExtDesktop = true;
                            rfbExtDesktopSizeMsg edsHdr{};
                            ReadExact((char*)&edsHdr, sz_rfbExtDesktopSizeMsg);
                            rfbExtDesktopScreen eds{};
                            for (int i = 0; i < edsHdr.numberOfScreens; i++)
                            {
                                ReadExact((char*)&eds, sz_rfbExtDesktopScreen);
                            }
                            const bool resizeRejected =
                                surh.r.x == rfbExtDesktopSize_ClientRequestedChange && surh.r.y != rfbExtDesktopSize_Success;
                            const bool useGnomeViewport = m_opts->m_GNOME && edsHdr.numberOfScreens == 1;
                            // UltraVNC announces resize support with the capture size, not necessarily the streamed size.
                            const bool reportsFramebufferSize = !new_ultra_server || useGnomeViewport;
                            bool resized = false;
                            if (!resizeRejected && reportsFramebufferSize)
                            {
                                if (m_nServerScale <= 0)
                                    throw ErrorException(L"Invalid framebuffer resize dimensions.");

                                resized = m_si.framebufferWidth != surh.r.w / m_nServerScale ||
                                          m_si.framebufferHeight != surh.r.h / m_nServerScale;
                                if (resized)
                                {
                                    if (useGnomeViewport)
                                    {
                                        offsetXExtSDisplay = Swap16IfLE(eds.x) / m_nServerScale;
                                        offsetYExtSDisplay = Swap16IfLE(eds.y) / m_nServerScale;
                                        widthExtSDisplay = Swap16IfLE(eds.width) / m_nServerScale;
                                        heightExtSDisplay = Swap16IfLE(eds.height) / m_nServerScale;
                                        extSDisplay = true;
                                    }
                                    ResizeFramebuffer(surh.r);
                                    if (useGnomeViewport)
                                        ScrollScreen(offsetXExtSDisplay, offsetYExtSDisplay, true);
                                }
                            }
                            if (!m_opts->m_GNOME && (!resized || m_opts->m_ChangeServerRes))
                                SendMonitorSizes();
                            if (resized)
                            {
                                SendAppropriateFramebufferUpdateRequest(false);
                                bSentUpdateRequest = true;
                            }
                            continue;
                        }

                        // Hardening: reject malformed real update rectangles before any
                        // encoding-specific code uses them.  Pseudo-encodings (negative
                        // or > LASTENCODING) use the rectangle header for metadata and
                        // are handled separately above.
                        // XZ and XZYW also use the rectangle header for metadata (compressed size
                        // and rectangle count), not coordinates, so exclude them from validation.
                        if (surh.encoding >= rfbEncodingRaw && surh.encoding <= LASTENCODING
#ifdef _XZ
                            && surh.encoding != rfbEncodingXZ && surh.encoding != rfbEncodingXZYW
#endif
                        )
                        {
                            if ((int)surh.r.x + (int)surh.r.w > (int)m_si.framebufferWidth ||
                                (int)surh.r.y + (int)surh.r.h > (int)m_si.framebufferHeight)
                            {
                                vnclog.Print(0, _T("Invalid update rectangle %dx%d at (%d,%d), encoding %d, framebuffer %dx%d\n"),
                                             surh.r.w, surh.r.h, surh.r.x, surh.r.y, surh.encoding, m_si.framebufferWidth,
                                             m_si.framebufferHeight);
                                throw WarningException(L"Invalid framebuffer update rectangle received from server.");
                            }
                        }

                        // Tight cursor handling
                        if (surh.encoding == rfbEncodingXCursor || surh.encoding == rfbEncodingRichCursor)
                        {
                            ReadCursorShape(&surh);
                            continue;
                        }

                        _this->UpdateRemoteClipboardCaps();

                        if (!_this->m_opts->m_ViewOnly && !_this->m_opts->m_DisableClipboard)
                        {
                            _this->UpdateRemoteClipboard(); // update the clipboard if we are no longer view only and the clipboard
                                                            // is enabled
                        }
                        return 0;

                    case ID_REQUEST_REFRESH:
                        // Request a full-screen update
                        //adzm 2010-09
                        _this->SendFullFramebufferUpdateRequest(false);
                        return 0;

                    case ID_VK_LWINDOWN:
                        if (_this->m_opts->m_ViewOnly)
                        {
                            return 0;
                        }
                        _this->SendKeyEvent(XK_Super_L, true);
                        //adzm 2010-09
                        _this->FlushWriteQueue(true, 5);
                        return 0;
                    case ID_VK_LWINUP:
                        if (_this->m_opts->m_ViewOnly)
                        {
                            return 0;
                        }
                        _this->SendKeyEvent(XK_Super_L, false);
                        //adzm 2010-09
                        _this->FlushWriteQueue(true, 5);
                        return 0;
                    case ID_VK_RWINDOWN:
                        if (_this->m_opts->m_ViewOnly)
                        {
                            return 0;
                        }
                        _this->SendKeyEvent(XK_Super_R, true);
                        //adzm 2010-09
                        _this->FlushWriteQueue(true, 5);
                        return 0;
                    case ID_VK_RWINUP:
                        if (_this->m_opts->m_ViewOnly)
                        {
                            return 0;
                        }
                        _this->SendKeyEvent(XK_Super_R, false);
                        //adzm 2010-09
                        _this->FlushWriteQueue(true, 5);
                        return 0;
                    case ID_VK_APPSDOWN:
                        if (_this->m_opts->m_ViewOnly)
                        {
                            return 0;
                        }
                        _this->SendKeyEvent(XK_Menu, true);
                        //adzm 2010-09
                        _this->FlushWriteQueue(true, 5);
                        return 0;
                    case ID_VK_APPSUP:
                        if (_this->m_opts->m_ViewOnly)
                        {
                            return 0;
                        }
                        _this->SendKeyEvent(XK_Menu, false);
                        //adzm 2010-09
                        _this->FlushWriteQueue(true, 5);
                        return 0;

                    // Send START Button
                    case ID_CONN_CTLESC:
                        if (_this->m_opts->m_ViewOnly)
                        {
                            return 0;
                        }
                        _this->SendKeyEvent(XK_Control_L, true);
                        _this->SendKeyEvent(XK_Escape, true);
                        _this->SendKeyEvent(XK_Control_L, false);
                        _this->SendKeyEvent(XK_Escape, false);
                        //adzm 2010-09
                        _this->FlushWriteQueue(true, 5);
                        return 0;

                    // Type the local clipboard as keystrokes (sign-in screen etc.)
                    case ID_CONN_TYPECLIPBOARD:
                        if (_this->m_opts->m_ViewOnly)
                        {
                            return 0;
                        }
                        _this->TypeClipboardAsKeystrokes();
                        return 0;

                    // Send Ctrl-Alt-Del
                    case ID_CONN_CTLALTDEL:
                        if (_this->m_opts->m_ViewOnly)
                        {
                            return 0;
                        }
                        _this->SendKeyEvent(XK_Control_L, true);
                        _this->SendKeyEvent(XK_Alt_L, true);
                        _this->SendKeyEvent(XK_Delete, true);
                        _this->SendKeyEvent(XK_Delete, false);
                        _this->SendKeyEvent(XK_Alt_L, false);
                        _this->SendKeyEvent(XK_Control_L, false);
                        //adzm 2010-09
                        _this->FlushWriteQueue(true, 5);
                        return 0;

                    case ID_CONN_CTLDOWN:
                        if (_this->m_opts->m_ViewOnly)
                        {
                            return 0;
                        }
                        _this->SendKeyEvent(XK_Control_L, true);
                        //adzm 2010-09
                        _this->FlushWriteQueue(true, 5);
                        return 0;

                    case ID_CONN_CTLUP:
                        if (_this->m_opts->m_ViewOnly)
                        {
                            return 0;
                        }
                        _this->SendKeyEvent(XK_Control_L, false);
                        //adzm 2010-09
                        _this->FlushWriteQueue(true, 5);
                        return 0;

                    case ID_CONN_ALTDOWN:
                        if (_this->m_opts->m_ViewOnly)
                        {
                            return 0;
                        }
                        _this->SendKeyEvent(XK_Alt_L, true);
                        //adzm 2010-09
                        _this->FlushWriteQueue(true, 5);
                        return 0;

                    case ID_CONN_ALTUP:
                        if (_this->m_opts->m_ViewOnly)
                        {
                            return 0;
                        }
                        _this->SendKeyEvent(XK_Alt_L, false);
                        //adzm 2010-09
                        _this->FlushWriteQueue(true, 5);
                        return 0;

                    // Xen VNC Proxy (xvp) VM power commands
                    case ID_XVP_SHUTDOWN:
                    case ID_XVP_REBOOT:
                    case ID_XVP_RESET: {
                        if (!_this->m_fServerSupportsXvp)
                        {
                            ::MessageBox(hwnd, _T("The server does not support the xvp VM power extension."), _T("UltraVNC Viewer"),
                                         MB_ICONINFORMATION);
                            return 0;
                        }
                        const wchar_t* action = (LOWORD(wParam) == ID_XVP_SHUTDOWN) ? L"shut down"
                                                : (LOWORD(wParam) == ID_XVP_REBOOT) ? L"reboot"
                                                                                    : L"reset";
                        std::array<wchar_t, 256U> msg;
                        ::_snwprintf_s(msg.data(), msg.size(), _TRUNCATE, L"Do you want to %s the remote virtual machine?", action);
                        if (::MessageBoxW(hwnd, msg.data(), _T("UltraVNC Viewer - VM Power"),
                                          MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES)
                        {
                            _this->SendXvpMsg((CARD8)((LOWORD(wParam) == ID_XVP_SHUTDOWN) ? rfbXvpShutdown
                                                      : (LOWORD(wParam) == ID_XVP_REBOOT) ? rfbXvpReboot
                                                                                          : rfbXvpReset));
                        }
                        return 0;
                    }

                    case ID_CLOSEDAEMON:
                        if (::MessageBox(hwnd, sz_L75.data(), sz_L76.data(), MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES)
                        {
                            ::PostQuitMessage(0);
                        }
                        return 0;

                        if (len < 0 && m_clipboard.settings.m_bSupportsEx)
                        {
                            vnclog.Print(6, _T("Read remote extended clipboard change\n"));
                            if (len < -ExtendedClipboardDataMessage::maxPayload || len > -sz_rfbExtendedClipboardData)
                                throw WarningException(L"Invalid Extended Clipboard length");
                            len = -len;
                            if (len > 104857600 || len < 0)
                            {
                                // Restore encoder buffer state before early return
                                m_fReadFromNetRectBuf = saved_fReadFromNetRectBuf;
                                m_nNetRectBufOffset = saved_nNetRectBufOffset;
                                m_nReadSize = saved_nReadSize;
                                return;
                            }
                            ExtendedClipboardDataMessage extendedClipboardDataMessage;

                            extendedClipboardDataMessage.EnsureBufferLength(len, false);

                            ReadExact((char*)extendedClipboardDataMessage.GetBuffer(), len);
                            if (!extendedClipboardDataMessage.SetReceivedLength(len))
                                throw WarningException(L"Invalid Extended Clipboard message");

                            DWORD action = extendedClipboardDataMessage.GetFlags() & clipActionMask;

                            // clipCaps may be combined with other actions
                            if (action & clipCaps)
                            {
                                action = clipCaps;
                            }

                            switch (action)
                            {
                            case clipCaps: {
                                omni_mutex_lock l(m_clipMutex);
                                m_clipboard.settings.HandleCapsPacket(extendedClipboardDataMessage);
                                m_clipboard.m_hasExtendedCRC = false;
                                m_pasteFormats = 0;
                                m_sentSequence = 0;
                                m_clipboard.ResetTransferState();

                                //adzm 2010-09
                                //UpdateRemoteClipboardCaps();
                                PostMessage(m_hwndcn, WM_UPDATEREMOTECLIPBOARDCAPS, nullptr, nullptr);
                            }
                            break;
                            case clipProvide: {
                                {
                                    if (!m_opts->m_DisableClipboard && !m_opts->m_ViewOnly)
                                    {
                                        omni_mutex_lock l(m_clipMutex);

                                        ClipboardData newClipboard;
                                        m_clipboardRetryData.clear();
                                        m_clipboardLocalRetry = false;
                                        DWORD sequence = GetClipboardSequenceNumber();
                                        if (newClipboard.Restore(m_hwndcn, extendedClipboardDataMessage, nullptr,
                                                                 &m_remoteSequence))
                                        {
                                            m_pasteFormats = 0;
                                            vnclog.Print(6, _T("Successfuly restored new clipboard data\n"));
                                            m_clipboard.AcceptRemoteData(newClipboard);
                                        }
                                        else
                                        {
                                            vnclog.Print(6, _T("Failed to set new clipboard data\n"));
                                            m_clipboard.m_requestedRemoteFormats = 0;
                                            if (sequence == GetClipboardSequenceNumber() && newClipboard.Formats())
                                            {
                                                const BYTE* begin = extendedClipboardDataMessage.GetData();
                                                m_clipboardRetryData.assign(begin,
                                                                            begin + extendedClipboardDataMessage.GetDataLength());
                                                m_clipboardRetrySequence = sequence;
                                                m_clipboardRetryAttempts = 0;
                                                if (!PostMessage(m_hwndcn, WM_RETRYCLIPBOARD, 0, 0))
                                                    m_clipboardRetryData.clear();
                                            }
                                        }
                                    }
                                }
                            }
                            break;
                            case clipNotify: {
                                CARD32 formats = extendedClipboardDataMessage.GetFlags() & clipFormatMask;
                                {
                                    omni_mutex_lock l(m_clipMutex);
                                    m_clipboardRetryData.clear();
                                    m_clipboardLocalRetry = false;
                                    m_clipboard.m_notifiedRemoteFormats = formats;
                                    m_clipboard.m_requestedRemoteFormats = 0;
                                }
                                PostMessage(m_hwndcn, WM_REQUESTREMOTECLIPBOARD, formats, nullptr);
                            }
                            break;
                            case clipRequest:
                                if (!m_opts->m_DisableClipboard && !m_opts->m_ViewOnly)
                                {
                                    // only need an owner window when setting clipboard data -- by using NULL we can rely on fewer
                                    // locks
                                    PostMessage(m_hwndcn, WM_UPDATEREMOTECLIPBOARD, extendedClipboardDataMessage.GetFlags(),
                                                nullptr);
                                }
                                break;
                            case clipPeek: // respond with the currently available formats
                                PostMessage(m_hwndcn, WM_UPDATEREMOTECLIPBOARD, clipPeek, nullptr);
                                break;
                            default:
                                // unsupported or not implemented
                                break;
                            }
                        }
                        else
                        {
                            if (len < 0)
                            {
                                vnclog.Print(6, _T("Invalid clipboard data!\n"));
                                // Restore encoder buffer state before early return
                                m_fReadFromNetRectBuf = saved_fReadFromNetRectBuf;
                                m_nNetRectBufOffset = saved_nNetRectBufOffset;
                                m_nReadSize = saved_nReadSize;
                                return;
                            }
                            CheckBufferSize(len + 1);
                            if (len == 0)
                            {
                                m_netbuf[0] = '\0';
                            }
                            else
                            {
                                ReadString(m_netbuf, len);
                            }
                            UpdateLocalClipboard(m_netbuf, len);
                        }

                        // Restore encoder buffer state after clipboard processing
                        m_fReadFromNetRectBuf = saved_fReadFromNetRectBuf;
                        m_nNetRectBufOffset = saved_nNetRectBufOffset;
                        m_nReadSize = saved_nReadSize;
                    }

                    // Headless upload mode: -uploadlocal <local> -uploadremote <remote>
                    // Call File Transfer Dialog
                    _this->m_pFileTransfer->m_fFileTransferRunning = true;
                    _this->m_pFileTransfer->m_fFileCommandPending = false;
                    _this->m_pFileTransfer->DoDialog();
                    _this->m_pFileTransfer->m_fFileTransferRunning = false;
                    // Refresh Screen
                    // _this->SendFullFramebufferUpdateRequest();
                    //adzm 2010-09
                    if (_this->m_pFileTransfer->m_fVisible || _this->m_pFileTransfer->UsingOldProtocol())
                    {
                        _this->SendAppropriateFramebufferUpdateRequest(false);
                    }
                    return 0;

                    // sf@2002 - Text Chat
                case ID_TEXTCHAT:
                    // We use same flag as File Transfer for now
                    // Check if the Server knows File Transfer
                    if (!_this->m_fServerKnowsFileTransfer)
                    {
                        yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L81.data(), sz_L82.data(), MB_ICONINFORMATION);
                        return 0;
                    }
                    if (_this->m_pTextChat->m_fTextChatRunning)
                    {
                        _this->m_pTextChat->ShowChatWindow(true);
                        return 0;
                    }
                    if (_this->m_pFileTransfer->m_fFileTransferRunning)
                    {
                        _this->m_pFileTransfer->ShowFileTransferWindow(true);
                        yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L85.data(), sz_L88.data(), MB_ICONSTOP);
                        return 0;
                    }
                    _this->m_pTextChat->m_fTextChatRunning = true;
                    _this->m_pTextChat->DoDialog();
                    return 0;

                    // sf@2002
                case ID_MAXCOLORS:
                    if (_this->m_opts->m_Use8Bit)
                    {
                        _this->m_opts->m_Use8Bit = rfbPFFullColors; //false;
                        _this->m_pendingFormatChange = true;
                        ::InvalidateRect(hwnd, nullptr, TRUE);
                    }
                    return 0;

                    // sf@2002
                case ID_256COLORS:
                    // if (!_this->m_opts->m_Use8Bit)
                    {
                        _this->m_opts->m_Use8Bit = rfbPF256Colors; //true;
                        _this->m_pendingFormatChange = true;
                        ::InvalidateRect(hwnd, nullptr, TRUE);
                    }
                    return 0;

                    // Modif sf@2002
                case ID_HALFSCREEN: {
                    if (_this->InFullScreenMode()) //PGM

                    {                                                                          //PGM
                        ::SendMessage(hwnd, WM_SYSCOMMAND, (WPARAM)ID_AUTOSCALING, (LPARAM)0); //PGM

                        return 0; //PGM
                    } //PGM

                    // Toggle halfSize screen mode (server side)
                    int nOldServerScale = _this->m_nServerScale;

                    // Modif sf@2002 - Server Scaling
                    _this->m_opts->m_fAutoScaling = false;
                    _this->m_nServerScale = 2;
                    _this->m_opts->m_nServerScale = 2;
                    _this->m_opts->m_scaling = true;
                    _this->m_opts->m_scale_num = 100;
                    _this->m_opts->m_scale_den = 100;

                    if (_this->m_nServerScale != nOldServerScale)
                    {
                        _this->SendServerScale(_this->m_nServerScale);
                        // _this->m_pendingFormatChange = true;
                    }
                    else
                    {
                        _this->SizeWindow();
                        ::InvalidateRect(hwnd, nullptr, TRUE);
                        _this->RealiseFullScreenMode();
                        _this->m_pendingFormatChange = true;
                    }
                    return 0;
                }

                    // Modif sf@2002
                case ID_FUZZYSCREEN: {
                    // Toggle fuzzy screen mode (server side)
                    int nOldServerScale = _this->m_nServerScale;

                    // We don't forbid AutoScaling if selected
                    // so the viewer zoom factor is more accurate
                    _this->m_nServerScale = 2;
                    _this->m_opts->m_nServerScale = 2;
                    _this->m_opts->m_scaling = true;
                    _this->m_opts->m_scale_num = 200;
                    _this->m_opts->m_scale_den = 100;

                    if (_this->m_nServerScale != nOldServerScale)
                    {
                        _this->SendServerScale(_this->m_nServerScale);
                        // _this->m_pendingFormatChange = true;
                    }
                    else
                    {
                        _this->SizeWindow();
                        ::InvalidateRect(hwnd, nullptr, TRUE);
                        _this->RealiseFullScreenMode();
                        _this->m_pendingFormatChange = true;
                    }

                    return 0;
                }

                case ID_NORMALSCREEN2: {
                    // Toggle normal screen
                    int nOldServerScale = _this->m_nServerScale;

                    _this->m_opts->m_fAutoScaling = false;
                    _this->m_nServerScale = 1;
                    _this->m_opts->m_nServerScale = 1;
                    _this->m_opts->m_scaling = false;
                    _this->m_opts->m_scale_num = 100;
                    _this->m_opts->m_scale_den = 100;

                    if (_this->m_nServerScale != nOldServerScale)
                    {
                        _this->SendServerScale(_this->m_nServerScale);
                        // _this->m_pendingFormatChange = true;
                    }
                    else
                    {
                        _this->SizeWindow();
                        ::InvalidateRect(hwnd, nullptr, TRUE);
                        _this->SetFullScreenMode(false);
                        _this->m_pendingFormatChange = true;
                    }
                    return 0;
                }

                // adzm - 2010-07 - Extended clipboard
                case ID_ENABLE_CLIPBOARD:
                    _this->m_opts->m_DisableClipboard = !_this->m_opts->m_DisableClipboard;
                    _this->UpdateRemoteClipboardCaps();

                    if (!_this->m_opts->m_ViewOnly && !_this->m_opts->m_DisableClipboard)
                    {
                        _this->UpdateRemoteClipboard(); // update the clipboard if we are no longer view only and the clipboard is
                                                        // enabled
                    }
                    //_this->UpdateMenuItems(); // Handled in WM_INITMENUPOPUP
                    break;
                case ID_CLIPBOARD_TEXT:
                    // currently just toggle between default limit and auto; an interface
                    // for limits will be useful once more complex (larger) formats are
                    // implemented.
                    _this->m_clipboard.settings.m_nLimitText =
                        _this->m_clipboard.settings.m_nLimitText == 0 ? ClipboardSettings::defaultLimitText : 0;
                    _this->UpdateRemoteClipboardCaps(true);
                    //_this->UpdateMenuItems(); // Handled in WM_INITMENUPOPUP
                    break;
                case ID_CLIPBOARD_RTF:
                    _this->m_clipboard.settings.m_nLimitRTF =
                        _this->m_clipboard.settings.m_nLimitRTF == 0 ? ClipboardSettings::defaultLimitRTF : 0;
                    _this->UpdateRemoteClipboardCaps(true);
                    //_this->UpdateMenuItems(); // Handled in WM_INITMENUPOPUP
                    break;
                case ID_CLIPBOARD_HTML:
                    _this->m_clipboard.settings.m_nLimitHTML =
                        _this->m_clipboard.settings.m_nLimitHTML == 0 ? ClipboardSettings::defaultLimitHTML : 0;
                    _this->UpdateRemoteClipboardCaps(true);
                    //_this->UpdateMenuItems(); // Handled in WM_INITMENUPOPUP
                    break;
                case ID_CLIPBOARD_SEND:
                    _this->UpdateRemoteClipboard(clipProvide | clipText | clipRTF | clipHTML | clipDIB);
                    break;
                case ID_CLIPBOARD_RECV:
                    _this->RequestRemoteClipboard();
                    break;
                } // end switch lowparam syscommand

                break;
                } //end case wm_syscommand

            case WM_MOVE:
                if (_this->m_DpiMove)
                    if (_this->IsOnlyOneMonitor())
                    {
                        _this->m_DpiMove = false;
                        if (_this->m_opts->m_fAutoScaling)
                        {
                            _this->m_fScalingDone = false;
                            if (_this->m_running)
                            {
                                _this->SendFullFramebufferUpdateRequest(false);
                            }
                        }
                        vnclog.Print(2, _T("DPI changed, SizeWindow\n"));
                        _this->SizeWindow();
                    }
                return 0;

            case WM_DPICHANGED:
                _this->m_Dpi = HIWORD(wParam);
                vnclog.Print(2, _T("DPI changed, new=%d old=%d\n"), _this->m_Dpi, _this->m_DpiOld);
                _this->m_DpiMove = true;
                _this->m_DpiOld = _this->m_Dpi;
                return 0;
            case WM_SIZING:
                if (_this->m_opts->m_Directx)
                {
                    return 0;
                }
                _this->Scollbar_wm_sizing(wParam, lParam);
                return 0;

            case WM_QUERYOPEN:
                _this->SetDormant(false);
                return true;

            case WM_SETFOCUS:
                if (_this->InFullScreenMode() && !_this->m_pFileTransfer->m_fFileTransferRunning &&
                    !_this->m_pTextChat->m_fTextChatRunning && !_this->m_fOptionsOpen)
                {
                    ::SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 100, 100, SWP_NOMOVE | SWP_NOSIZE);
                }

                TheAccelKeys.SetWindowHandle(_this->m_opts->m_NoHotKeys ? 0 : hwnd);
                _this->m_keymap->Reset();
                return 0;

            case WM_KILLFOCUS:
                if (!_this->m_running)
                {
                    return 0;
                }
                if (_this->InFullScreenMode() && !_this->m_pFileTransfer->m_fFileTransferRunning &&
                    !_this->m_pTextChat->m_fTextChatRunning && !_this->m_fOptionsOpen)
                {
                    ::SetWindowPos(hwnd, HWND_TOP, 0, 0, 100, 100, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                }
                if (_this->m_opts->m_ViewOnly)
                {
                    return 0;
                }
                _this->m_keymap->ReleaseAllKeys(_this);
                //adzm 2010-09
                _this->FlushWriteQueue(true, 5);
                /*
                _this->SendKeyEvent(XK_Alt_L,     false);
                _this->SendKeyEvent(XK_Control_L, false);
                _this->SendKeyEvent(XK_Shift_L,   false);
                _this->SendKeyEvent(XK_Alt_R,     false);
                _this->SendKeyEvent(XK_Control_R, false);
                _this->SendKeyEvent(XK_Shift_R,   false);
                */
                return ::DefWindowProc(hwnd, iMsg, wParam, lParam);


            case WM_CLOSE: {
                if ((wParam == 0) && (lParam == 0))
                {
                    MRU* m_pMRUxy;
                    m_pMRUxy = new MRU(SESSION_MRU_KEY_NAME, 98);
                    RECT rect;
                    if ((::GetWindowRect(hwnd, &rect) != 0) && !::IsIconic(hwnd))
                    {
                        if (_this->m_opts->m_SavePos && !_this->m_opts->m_SaveSize)
                        {
                            m_pMRUxy->SetPos(_this->m_host.data(), rect.left, rect.top, 0, 0);
                        }
                        if (_this->m_opts->m_SavePos && _this->m_opts->m_SaveSize)
                        {
                            m_pMRUxy->SetPos(_this->m_host.data(), rect.left, rect.top, rect.right - rect.left,
                                             rect.bottom - rect.top);
                        }
                    }
                    if (m_pMRUxy)
                    {
                        delete m_pMRUxy;
                    }
                }
                _this->m_keepalive_timer = 0;
                // April 8 2008 jdp
                static bool boxopen{ false };
                if (boxopen)
                {
                    return 0;
                }
                if ((lParam == 0) && !_this->m_bKillThread)
                {
                    if (_this->m_opts->m_fExitCheck) //PGM @ Advantig
                    {                                //PGM @ Advantig
                        boxopen = true;
                        if (::MessageBox(hwnd, sz_L75.data(), sz_L76.data(),
                                         MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND | MB_TOPMOST | MB_SYSTEMMODAL) == IDNO)
                        {
                            boxopen = false;
                            return 0;
                        }
                    } // PGM @ Advantig.com
                    boxopen = false;
                    _this->m_bClosedByUser = true;
                }
                if (_this->m_pFileTransfer->m_fFileTransferRunning)
                {
                    if (_this->m_bKillThread)
                    {
                        ::SendMessage(_this->m_pFileTransfer->hWnd, WM_COMMAND, IDCANCEL, 0);
                        return 0;
                    }
                    _this->m_pFileTransfer->ShowFileTransferWindow(true);
                    yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L85.data(), sz_L88.data(), MB_ICONSTOP);
                    return 0;
                }

                // sf@2002 - Do not close UltraVNC Viewer if the Text Chat GUI is open !
                if (_this->m_pTextChat->m_fTextChatRunning)
                {
                    if (_this->m_bKillThread)
                    {
                        _this->m_pTextChat->KillDialog();
                        return 0;
                    }

                    _this->m_pTextChat->ShowChatWindow(true);
                    yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L86.data(), sz_L88.data(), MB_ICONSTOP);
                    return 0;
                }

                if (_this->m_fOptionsOpen)
                {
                    yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L87.data(), sz_L88.data(), MB_ICONSTOP);
                    return 0;
                }

                // sf@2007 - Autoreconnect
                // If wParam == 0 then the close is "normal" and presumably wanted by the user
                if ((_this->m_autoReconnect == 0) || (wParam == 0))
                {
                    _this->m_autoReconnect = 0; // Forbid autoreconnect when the CLOSE order comes from the user

                    // 8 April 2008 jdp hide window while shutting down
                    ::ShowWindow(hwnd, SW_HIDE);
                    //make sure reconnecthread is closed before closing mother
                    forcedexit = true;
                    if (_this->rcth)
                    {
                        ::WaitForSingleObject(_this->rcth, 10000);
                        ::CloseHandle(_this->rcth);
                    }
                    _this->rcth = nullptr;
                    // Close the worker thread
                    _this->KillThread();

                    ::DestroyWindow(_this->m_hwndTB);
                    ::DestroyWindow(_this->m_TrafficMonitor);
                    ::DestroyWindow(_this->m_logo_wnd);
                    ::DestroyWindow(_this->m_button_wnd);
                    //						DestroyWindow(_this->m_hwndTBwin);
                    ::DestroyWindow(_this->m_hwndcn);
                    ::DestroyWindow(hwnd);
                }
                else // Autoreconnect allowed - We only suspend the working thread then reconnect a few seconds later
                {
                    std::array<char, 10U> temp;
                    std::array<wchar_t, 150U> wtext;
                    _itoa(wParam, temp.data(), 10);
                    ::_snwprintf_s(wtext.data(), 150, _TRUNCATE, L"UltraVNC Viewer - Connection dropped, trying to reconnect (%hs)",
                                   temp.data());
                    ::SetWindowTextW(_this->m_hwndMain, wtext.data());
                    _this->m_opts->m_NoStatus = true;
                    _this->SuspendThread();
                    //_this->Reconnect()
                    DWORD dw;
                    //Give time to close reconnect thread
                    ::Sleep(1000);
                    //should never happen, but jjust in case, make sure no 2 are runnning
                    if (_this->rcth)
                    {
                        DWORD dwWaitResult = ::WaitForSingleObject(_this->rcth, 1000);
                        switch (dwWaitResult)
                        {
                        case WAIT_OBJECT_0:
                            ::CloseHandle(_this->rcth);
                            _this->rcth = nullptr;
                            _this->rcth = ::CreateThread(nullptr, 0, ReconnectThreadProc, _this, 0, &dw);
                            break;
                        case WAIT_TIMEOUT:
                            //reconnect still running, doubble call ignore
                            break;
                        }
                    }
                    else
                    {
                        _this->rcth = ::CreateThread(nullptr, 0, ReconnectThreadProc, _this, 0, &dw);
                    }
                }
                return 0;
            }

            // adzm - 2010-07 - Extended clipboard
            case WM_INITMENUPOPUP: {
                _this->UpdateMenuItems();
                break;
            }

            case WM_DESTROY: {
                // Remove us from the clipboard viewer chain
                if ((hwnd == _this->m_hwndcn) && (_this->m_hwndNextViewer != (HWND)INVALID_HANDLE_VALUE))
                {
                    BOOL res = ::ChangeClipboardChain(_this->m_hwndcn, _this->m_hwndNextViewer);
                    _this->m_hwndNextViewer = nullptr;
                    vnclog.Print(6, _T("WndProc ChangeClipboardChain m_hwndcn 0x%08x / hwnd 0x%08x, 0x%08x (%li)\n"),
                                 _this->m_hwndcn, hwnd, _this->m_hwndNextViewer, res);
                }
                if (_this->m_waitingOnEmulateTimer)
                {
                    ::KillTimer(_this->m_hwndcn, _this->m_emulate3ButtonsTimer);
                    _this->m_waitingOnEmulateTimer = false;
                }
                // adzm - 2010-07 - Extended clipboard

                if (_this->m_hPopupMenuClipboard)
                {
                    ::DestroyMenu(_this->m_hPopupMenuClipboard);
                    _this->m_hPopupMenuClipboard = nullptr;
                }

                if (_this->m_hPopupMenuDisplay)
                {
                    ::DestroyMenu(_this->m_hPopupMenuDisplay);
                    _this->m_hPopupMenuDisplay = nullptr;
                }

                if (_this->m_hPopupMenuKeyboard)
                {
                    ::DestroyMenu(_this->m_hPopupMenuKeyboard);
                    _this->m_hPopupMenuKeyboard = nullptr;
                }

                if (_this->m_hPopupMenuClipboardFormats)
                {
                    ::DestroyMenu(_this->m_hPopupMenuClipboardFormats);
                    _this->m_hPopupMenuClipboardFormats = nullptr;
                }

                //						if (_this->m_FTtimer != 0)
                //						{
                //							KillTimer(hwnd, _this->m_FTtimer);
                //							_this->m_FTtimer = 0;
                //						}

                //_this->m_hwnd = 0;
                // We are currently in the main thread.
                // The worker thread should be about to finish if
                // it hasn't already. Wait for it.
                try
                {
                    void* p;
                    _this->join(&p); // After joining, _this is no longer valid
                }
                catch (omni_thread_invalid&)
                {
                }

                //PostQuitMessage(0);
                return 0;
            }
                // Verify
                // Possible not needed as clientwindow receive inout

            case WM_KEYDOWN:
            case WM_KEYUP:
            case WM_SYSKEYDOWN:
            case WM_SYSKEYUP: {
                if (!_this->m_running)
                {
                    return 0;
                }
                if (_this->m_opts->m_ViewOnly)
                {
                    return 0;
                }
                _this->ProcessKeyEvent(static_cast<int>(wParam), static_cast<DWORD>(lParam));
                //adzm 2010-09
                _this->FlushWriteQueue(true, 5);
                return 0;
            }

            case WM_DEADCHAR:
            case WM_SYSDEADCHAR:
                return 0;

            case WM_WINDOWPOSCHANGED:
            case WM_SIZE: {
                // Calculate window dimensions
                RECT rect;
                RECT Rtb;
                ::GetWindowRect(hwnd, &rect);
                _this->m_winwidth = rect.right - rect.left;
                _this->m_winheight = rect.bottom - rect.top;

                _this->ResizeToolbar(Rtb);

                _this->AddRemoveScrollbars(hwnd, Rtb);

                if (_this->m_opts->m_Directx)
                { // full-screen mode
                    ::GetClientRect(hwnd, &rect);
                    _this->m_cliwidth = rect.right - rect.left;
                    _this->m_cliheight = static_cast<int>((rect.bottom - rect.top));

                    if (_this->m_opts->m_ShowToolbar)
                    {
                        ::SetWindowPos(_this->m_hwndcn, _this->m_hwndTBwin, 0, _this->m_TBr.bottom, _this->m_cliwidth,
                                       _this->m_cliheight - _this->m_TBr.bottom, SWP_SHOWWINDOW);
                    }
                    else
                    {
                        ::SetWindowPos(_this->m_hwndcn, _this->m_hwndTBwin, 0, 0, _this->m_cliwidth, _this->m_cliheight,
                                       SWP_SHOWWINDOW);
                    }
                    ::InvalidateRect(_this->m_hwndcn, &rect, false);
                }
                else
                {
                    ::GetClientRect(hwnd, &rect);
                    int uni_screenWidth = _this->m_si.framebufferWidth;
                    int uni_screenHeight = _this->m_si.framebufferHeight;

                    _this->m_cliwidth =
                        min(static_cast<int>((rect.right - rect.left)),
                            static_cast<int>((uni_screenWidth * _this->m_opts->m_scale_num / _this->m_opts->m_scale_den)));
                    if (_this->m_opts->m_ShowToolbar)
                    {
                        _this->m_cliheight =
                            min(static_cast<int>(rect.bottom) - rect.top,
                                static_cast<int>(uni_screenHeight) * _this->m_opts->m_scale_num / _this->m_opts->m_scale_den +
                                    _this->m_TBr.bottom);
                    }
                    else
                    {
                        _this->m_cliheight =
                            min(static_cast<int>((rect.bottom - rect.top)),
                                static_cast<int>((uni_screenHeight * _this->m_opts->m_scale_num / _this->m_opts->m_scale_den)));
                    }

                    _this->m_hScrollMax =
                        static_cast<int>(_this->m_si.framebufferWidth) * _this->m_opts->m_scale_num / _this->m_opts->m_scale_den;
                    if (_this->m_opts->m_ShowToolbar)
                    {
                        _this->m_vScrollMax = static_cast<int>((_this->m_si.framebufferHeight * _this->m_opts->m_scale_num /
                                                                _this->m_opts->m_scale_den)) +
                                              _this->m_TBr.bottom;
                    }
                    else
                    {
                        _this->m_vScrollMax = static_cast<int>(
                            (_this->m_si.framebufferHeight * _this->m_opts->m_scale_num / _this->m_opts->m_scale_den));
                    }


                    int newhpos, newvpos;
                    newhpos = maximum(0, min(_this->m_hScrollPos, _this->m_hScrollMax - maximum(_this->m_cliwidth, 0)));
                    newvpos = maximum(0, min(_this->m_vScrollPos, _this->m_vScrollMax - maximum(_this->m_cliheight, 0)));

                    ::ScrollWindowEx(_this->m_hwndcn, _this->m_hScrollPos - newhpos, _this->m_vScrollPos - newvpos, nullptr, &rect,
                                     nullptr, nullptr, SW_INVALIDATE);

                    _this->m_hScrollPos = newhpos;
                    _this->m_vScrollPos = newvpos;
                    _this->UpdateScrollbars();
                    _this->Scrollbar_RecalculateSize(hwnd);
                }
                if ((wParam == SIZE_MAXIMIZED) && (_this->InFullScreenMode() == FALSE))
                {
                    ::SendMessage(hwnd, WM_SYSCOMMAND, SC_MAXIMIZE, 0);
                }
                break;
            }

            case WM_HSCROLL: {
                int dx{ 0 };
                int pos = HIWORD(wParam);
                switch (LOWORD(wParam))
                {
                case SB_LINEUP:
                    dx = -2;
                    break;
                case SB_LINEDOWN:
                    dx = 2;
                    break;
                case SB_PAGEUP:
                    dx = _this->m_cliwidth * -1 / 4;
                    break;
                case SB_PAGEDOWN:
                    dx = _this->m_cliwidth * 1 / 4;
                    break;
                case SB_THUMBPOSITION:
                    dx = pos - _this->m_hScrollPos;
                case SB_THUMBTRACK:
                    dx = pos - _this->m_hScrollPos;
                }
                _this->ScrollScreen(dx, 0);

                return 0;
            }

            case WM_VSCROLL: {
                int dy{ 0 };
                int pos = HIWORD(wParam);
                switch (LOWORD(wParam))
                {
                case SB_LINEUP:
                    dy = -2;
                    break;
                case SB_LINEDOWN:
                    dy = 2;
                    break;
                case SB_PAGEUP:
                    dy = _this->m_cliheight * -1 / 4;
                    break;
                case SB_PAGEDOWN:
                    dy = _this->m_cliheight * 1 / 4;
                    break;
                case SB_THUMBPOSITION:
                    dy = pos - _this->m_vScrollPos;
                case SB_THUMBTRACK:
                    dy = pos - _this->m_vScrollPos;
                }
                _this->ScrollScreen(0, dy);

                return 0;
            }

                // RealVNC 335 method
            case WM_MOUSEWHEEL:
                if (!_this->m_opts->m_ViewOnly)
                {
                    _this->ProcessMouseWheel(rfbWheelVertical, GET_WHEEL_DELTA_WPARAM(wParam));
                    //adzm 2010-09
                    _this->FlushWriteQueue(true, 5);
                }
                return 0;

                // UltraVNC horizontal wheel
            case WM_MOUSEHWHEEL:
                if (!_this->m_opts->m_ViewOnly)
                {
                    _this->ProcessMouseWheel(rfbWheelHorizontal, GET_WHEEL_DELTA_WPARAM(wParam));
                    //adzm 2010-09
                    _this->FlushWriteQueue(true, 5);
                }
                return 0;

            //Added by: Lars Werner (http://lars.werner.no) - These is the custom messages from the TitleBar
            case tbWM_CLOSE:
                ::SendMessage(_this->m_hwndMain, WM_CLOSE, 0, 0);
                return 0;

            case tbWM_MINIMIZE:
                _this->SetDormant(true);
                _this->tbWM_Set = true;
                ;
                ::GetWindowRect(_this->m_hwndMain, &_this->tbWM_rect);
                ::ShowWindow(_this->m_hwndMain, SW_MINIMIZE);
                return 0;

            case tbWM_MAXIMIZE:
                _this->SetFullScreenMode(FALSE);
                _this->restoreScreenPosition();
                return 0;

            case tbWM_FITSCREEN:
                _this->m_opts->m_Directx = !_this->m_opts->m_showExtend;
                _this->m_pendingFormatChange = true;
                ::InvalidateRect(hwnd, nullptr, TRUE);
                _this->RealiseFullScreenMode();
                return 0;

            case tbWM_NOSCALE:
                _this->m_opts->m_Directx = false;
                _this->m_pendingFormatChange = true;
                ::InvalidateRect(hwnd, nullptr, TRUE);
                _this->RealiseFullScreenMode();
                return 0;

            case tbWM_SWITCHMONITOR:
                ::SendMessage(hwnd, WM_SYSCOMMAND, (WPARAM)ID_DESKTOP, (LPARAM)0);
                return 0;

            case tbWM_CHAT:
                if (_this->m_pTextChat->m_fTextChatRunning)
                {
                    _this->m_pTextChat->ShowChatWindow(true);
                }
                else
                {
                    ::SendMessage(hwnd, WM_SYSCOMMAND, (WPARAM)ID_TEXTCHAT, (LPARAM)0);
                }
                return 0;

            case tbWM_FT:
                if (_this->m_pFileTransfer->m_fFileTransferRunning)
                {
                    _this->m_pFileTransfer->ShowFileTransferWindow(true);
                }
                else
                {
                    ::SendMessage(hwnd, WM_SYSCOMMAND, (WPARAM)ID_FILETRANSFER, (LPARAM)0);
                }
                return 0;

            case tbWM_PHOTO: {
                Snapshot snapshot;
                snapshot.SaveJpeg(_this->m_membitmap, _this->m_opts->m_document_folder.data(), _this->m_opts->m_prefix,
                                  _this->m_opts->m_imageFormat.data(),
                                  _this->m_serverName[0U] ? _this->m_serverName.data() : _this->m_host.data());
                ::_tcscpy_s(_this->m_opts->m_document_folder.data(), _this->m_opts->m_document_folder.size(), snapshot.getFolder());
                ::_tcscpy_s(_this->m_opts->m_prefix, snapshot.getPrefix());
            }
                return 0;

            } // end of iMsg switch

            //return DefWindowProc(hwnd, iMsg, wParam, lParam);

            // Process asynchronous File Transfer in this thread
            if ((iMsg == FileTransferSendPacketMessage) && (_this->m_pFileTransfer != nullptr))
            {
                if (LOWORD(wParam) == 0)
                {
                    _this->m_pFileTransfer->SendFileChunk();
                }
                else
                {
                    _this->m_pFileTransfer->ProcessFileTransferMsg();
                }
                return 0;
            }
            // 24 March 2008 jdp
            if (iMsg == RebuildToolbarMessage)
            {
                if (_this->m_opts->m_ShowToolbar)
                {
                    _this->RebuildToolbar(hwnd);
                    ::SendMessage(hwnd, WM_SIZE, (WPARAM)ID_DINPUT, (LPARAM)0);
                }
            }
            return ::DefWindowProc(hwnd, iMsg, wParam, lParam);
            // We know about an unused variable here.
#pragma warning(disable : 4101)
        }

        //
        //
        //
        LRESULT CALLBACK ClientConnection::WndProcTBwin(const HWND hwnd, const UINT iMsg, const WPARAM wParam, const LPARAM lParam)
        {
            ClientConnection* _this = helper::SafeGetWindowUserData<ClientConnection>(hwnd);

            if (_this == nullptr)
            {
                return ::DefWindowProc(hwnd, iMsg, wParam, lParam);
            }

            HWND parent;
            if (_this->m_opts->m_ShowToolbar == true)
            {
                parent = _this->m_hwndMain;
                switch (iMsg)
                {
                case WM_PAINT: {
                    if (_this->m_logo_wnd)
                    {
                        /*HDC hdcX,hdcBits;
                        hdcX = GetDC(_this->m_logo_wnd);
                        hdcBits = CreateCompatibleDC(hdcX);
                        SelectObject(hdcBits,_this->m_logo_min);
                        BitBlt(hdcX,0,0,70,28,hdcBits,0,0,SRCCOPY);
                        DeleteDC(hdcBits);
                        ReleaseDC(_this->m_logo_wnd,hdcX);*/
                        ::UpdateWindow(_this->m_logo_wnd);
                    }
                    break;
                }

                case WM_COMMAND:
                    if (LOWORD(wParam) == ID_BUTTON_INFO)
                    {
                        if (::IsWindow(_this->m_hwndStatus))
                        {
                            if (_this->m_hwndStatus)
                            {
                                ::SetForegroundWindow(_this->m_hwndStatus);
                            }
                            if (_this->m_hwndStatus)
                            {
                                ::ShowWindow(_this->m_hwndStatus, SW_NORMAL);
                            }
                        }
                        else
                        {
                            SECURITY_ATTRIBUTES lpSec;
                            DWORD threadID;
                            if (_this->m_statusThread)
                            {
                                ::CloseHandle(_this->m_statusThread);
                            }
                            _this->m_statusThread = nullptr;
                            _this->m_statusThread =
                                ::CreateThread(nullptr, 0, (LPTHREAD_START_ROUTINE)ClientConnection::GTGBS_ShowStatusWindow,
                                               (LPVOID)_this, 0, &threadID);
                        }
                        return 0;
                    }
                    if (LOWORD(wParam) == 9998)
                    {
                        vnclog.Print(0, _T("CLICKK %d\n"), HIWORD(wParam));
                        switch (HIWORD(wParam))
                        {
                        case 0: {
                            int port;
                            std::array<TCHAR, 256U> fulldisplay;
                            std::array<TCHAR, 256U> display;
                            ::GetDlgItemText(hwnd, 9999, display.data(), 256);
                            ::_tcscpy_s(fulldisplay.data(), fulldisplay.size(), display.data());
                            vnclog.Print(0, _T("CLICKK %s\n"), fulldisplay.data());
                            ParseDisplay(fulldisplay.data(), display.data(), 256, &port);
                            if (::_tcscmp(display.data(), _T("ID")) == 0)
                            {
                                return TRUE;
                            }
                            _this->m_pApp->NewConnection(false, display.data(), port);
                        }
                        }
                        break;
                    }

                    if (LOWORD(wParam) == ID_BUTTON_SEP)
                    {
                        UINT Key;
                        //_this->SendKeyEvent(XK_Execute,     true);
                        //_this->SendKeyEvent(XK_Execute,     false);
                        Key = ::DialogBox(m_hInstResDLL, MAKEINTRESOURCE(IDD_CUSTUM_KEY), nullptr,
                                          (DLGPROC)ClientConnection::GTGBS_SendCustomKey_proc);
                        if (Key > 0)
                        {
                            vnclog.Print(0, _T("START Send Custom Key %d\n"), Key);
                            if ((Key & KEYMAP_LALT_FLAG) == KEYMAP_LALT_FLAG)
                            {
                                _this->SendKeyEvent(XK_Alt_L, true);
                                _this->SendKeyEvent(Key ^ KEYMAP_LALT_FLAG, true);
                                _this->SendKeyEvent(Key ^ KEYMAP_LALT_FLAG, false);
                                _this->SendKeyEvent(XK_Alt_L, false);
                            }
                            else if ((Key & KEYMAP_RALT_FLAG) == KEYMAP_RALT_FLAG)
                            {
                                _this->SendKeyEvent(XK_Alt_R, true);
                                _this->SendKeyEvent(XK_Control_R, true);
                                _this->SendKeyEvent(Key ^ KEYMAP_RALT_FLAG, true);
                                _this->SendKeyEvent(Key ^ KEYMAP_RALT_FLAG, false);
                                _this->SendKeyEvent(XK_Alt_R, false);
                                _this->SendKeyEvent(XK_Control_R, false);
                            }
                            else if ((Key & KEYMAP_RCONTROL_FLAG) == KEYMAP_RCONTROL_FLAG)
                            {
                                _this->SendKeyEvent(XK_Control_R, true);
                                _this->SendKeyEvent(Key ^ KEYMAP_RCONTROL_FLAG, true);
                                _this->SendKeyEvent(Key ^ KEYMAP_RCONTROL_FLAG, false);
                                _this->SendKeyEvent(XK_Control_R, false);
                            }
                            else
                            {
                                _this->SendKeyEvent(Key, true);
                                _this->SendKeyEvent(Key, false);
                            }

                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);

                            vnclog.Print(0, _T("END   Send Custom Key %d\n"), Key);
                        }
                        ::SetForegroundWindow(_this->m_hwndcn);

                        return 0;
                    }

                    if (LOWORD(wParam) == ID_BUTTON_END)
                    {
                        ::SendMessage(parent, WM_CLOSE, (WPARAM)0, (LPARAM)0);
                        return 0;
                    }

                    if (LOWORD(wParam) == ID_BUTTON_TYPECLIP)
                    {
                        ::SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_CONN_TYPECLIPBOARD, (LPARAM)0);
                        return 0;
                    }

                    if (LOWORD(wParam) == ID_BUTTON_CAD)
                    {
                        ::SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_CONN_CTLALTDEL, (LPARAM)0);
                        return 0;
                    }

                    if (LOWORD(wParam) == ID_BUTTON_FULLSCREEN)
                    {
                        ::SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_FULLSCREEN, (LPARAM)0);
                        return 0;
                    }

                    if (LOWORD(wParam) == ID_BUTTON_FTRANS)
                    {
                        if (_this->m_pFileTransfer->m_fFileTransferRunning)
                        {
                            _this->m_pFileTransfer->ShowFileTransferWindow(true);
                        }
                        else
                        {
                            ::SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_FILETRANSFER, (LPARAM)0);
                        }
                        return 0;
                    }

                    if (LOWORD(wParam) == ID_BUTTON_DBUTTON)
                    {
                        ::SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_DBUTTON, (LPARAM)0);
                        return 0;
                    }

                    if (LOWORD(wParam) == ID_BUTTON_SW)
                    {
                        ::SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_SW, (LPARAM)0);
                        return 0;
                    }

                    if (LOWORD(wParam) == ID_BUTTON_DESKTOP)
                    {
                        ::SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_DESKTOP, (LPARAM)0);
                        return 0;
                    }

                    void ClientConnection::ResizeFramebuffer(const rfbRectangle& rect)
                    {
                        {
                            omni_mutex_lock l(m_bitmapdcMutex);
                            ClearCache();
                            m_fScalingDone = false;

                            if (m_nServerScale <= 0 || !ViewerBounds::framebuffer(rect.w / m_nServerScale, rect.h / m_nServerScale,
                                                                                  m_myFormat.bitsPerPixel / 8))
                            { // a screensize > 20 000 is not possible with current OS
                                throw ErrorException(L"Invalid framebuffer resize dimensions.");
                            }

                            m_si.framebufferWidth = rect.w / m_nServerScale;
                            m_si.framebufferHeight = rect.h / m_nServerScale;

                            if (LOWORD(wParam) == ID_BUTTON_REFRESH)
                            {
                                ::SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_REQUEST_REFRESH, (LPARAM)0);
                                return 0;
                            }

                            SizeWindow(true, m_opts->m_SaveSize && m_opts->m_Directx);
                            InvalidateRect(m_hwndcn, nullptr, TRUE);
                            RealiseFullScreenMode();
                        }



                        static bool mouse_enable{ true };
                        //
                        //
                        //
                        LRESULT CALLBACK ClientConnection::WndProchwnd(const HWND hwnd, UINT iMsg, WPARAM wParam,
                                                                       const LPARAM lParam)
                        {
                            //	HWND parent;
                            ClientConnection* _this = helper::SafeGetWindowUserData<ClientConnection>(hwnd);

                            if ((_this == nullptr) && (iMsg != WM_CREATE))
                            {
                                return ::DefWindowProc(hwnd, iMsg, wParam, lParam);
                            }
                            switch (iMsg)
                            {
                            case WM_CREATE:
                                _this = (ClientConnection*)((CREATESTRUCT*)lParam)->lpCreateParams;
                                if (_this == nullptr)
                                {
                                    return 0;
                                }
                                return 0;

                            case WM_REQUESTUPDATE:
                                //_this->DoBlit();
                                //_this->SendAppropriateFramebufferUpdateRequest();
                                _this->HandleFramebufferUpdateRequest(wParam, lParam);
                                return 0;

                            case WM_UPDATEREMOTECLIPBOARDCAPS:
                                //adzm 2010-09
                                _this->UpdateRemoteClipboardCaps();
                                return 0;
                            case WM_UPDATEREMOTECLIPBOARD:
                                _this->UpdateRemoteClipboard(wParam);
                                return 0;

                            case WM_HIGHRESOLUTIONWHEEL:
                                _this->SetWheelSupport(wParam, lParam != 0);
                                return 0;

                            case WM_NOTIFYPLUGINSTREAMING:
                                // adzm 2010-09 - Notify streaming DSM plugin support
                                _this->NotifyPluginStreamingSupport();
                                return 0;

                            case WM_PAINT:
                                paintbuzy = true;
                                _this->DoBlit();
                                paintbuzy = false;
                                return 0;

                            case WM_SENDKEEPALIVE:
                                // adzm 2010-09
                                _this->Internal_SendKeepAlive(wParam == 1);
                                return 0;

                            case WM_TIMER:
                                if ((wParam != 0) && _this->m_running && !_this->m_pFileTransfer->m_fFileTransferRunning)
                                {
                                    if (wParam == _this->m_emulate3ButtonsTimer)
                                    {
                                        _this->SubProcessPointerEvent(_this->m_emulateButtonPressedX,
                                                                      _this->m_emulateButtonPressedY, _this->m_emulateKeyFlags);
                                        //adzm 2010-09
                                        _this->FlushWriteQueue(true, 5);
                                        ::KillTimer(_this->m_hwndcn, _this->m_emulate3ButtonsTimer);
                                        _this->m_waitingOnEmulateTimer = false;
                                    }
                                    else if (wParam == _this->m_keepalive_timer)
                                    {
                                        // adzm 2009-08-02
                                        _this->SendKeepAlive(false, true);
                                    }
                                    else if (wParam == _this->m_flushMouseMoveTimer)
                                    {
                                        // adzm 2010-09
                                        if (_this->FlushThrottledMouseMove())
                                        {
                                            _this->FlushWriteQueue();
                                        }
                                    }
                                    else if (wParam == _this->m_idle_timer)
                                    {
                                        if (_this->m_idle_time < 60000)
                                        {
                                            ::SetTimer(_this->m_hwndcn, 1013, 5000, nullptr);
                                        }
                                        else
                                        {
                                            ::PostMessage(_this->m_hwndMain, WM_CLOSE, 0, 0);
                                        }
                                    }
                                    else if (wParam == 1013)
                                    {
                                        _this->SetDormant(2);
                                    }
                                    else if (wParam == _this->m_fullupdate_timer)
                                    {
                                        _this->HandleFramebufferUpdateRequest(0x00000000, 0x00000000);
                                    }
#ifdef _Gii
                                    else if (wParam == TOUCH_REGISTER_TIMER)
                                    {
                                        bool ret = ::RegisterTouchWindow(hwnd, 0);
                                        DWORD err = ::GetLastError();
#ifdef _DEBUG
                                        std::array<wchar_t, 256U> szText;
                                        if (ret != 0)
                                        {
                                            ::_snwprintf_s(szText.data(), 256, _TRUNCATE, L"RegisterTouchWindow Success \n");
                                        }
                                        else
                                        {
                                            ::_snwprintf_s(szText.data(), 256, _TRUNCATE,
                                                           L"RegisterTouchWindow Failed with error code = %lu \n", err);
                                        }
                                        ::OutputDebugStringW(szText.data());
#endif
                                        ::Sleep(10);
                                        ::KillTimer(hwnd, TOUCH_REGISTER_TIMER);
                                    }
                                    else if (wParam == TOUCH_SLEEP_TIMER)
                                    {
                                        ::KillTimer(hwnd, TOUCH_SLEEP_TIMER);
                                        mouse_enable = true;
                                    }
#endif
                                }
                                return 0;

                            case WM_LBUTTONDOWN:
                            case WM_LBUTTONUP:
                                if (_this->m_SWselect)
                                {
                                    _this->m_SWpoint.x = LOWORD(lParam);
                                    _this->m_SWpoint.y = HIWORD(lParam);
                                    _this->SendSW(_this->m_SWpoint.x, _this->m_SWpoint.y);
                                    _this->processIdleTimer(hwnd);
                                    return 0;
                                }
                            case WM_MBUTTONDOWN:
                            case WM_MBUTTONUP:
                            case WM_RBUTTONDOWN:
                            case WM_RBUTTONUP:
                            case WM_MOUSEMOVE: {
                                _this->processIdleTimer(hwnd);
                                if (_this->m_SWselect)
                                {
                                    return 0;
                                }
                                if (!_this->m_running)
                                {
                                    return 0;
                                }
                                //					if (GetFocus() != hwnd) return 0;
                                //					if (GetFocus() != _this->m_hwnd) return 0;
                                if (::GetFocus() != _this->m_hwndMain)
                                {
                                    return 0;
                                }
                                int x = LOWORD(lParam);
                                int y = HIWORD(lParam);
                                wParam = MAKEWPARAM(LOWORD(wParam), 0);
                                if (_this->InFullScreenMode())
                                {
                                    if (_this->BumpScroll(x, y))
                                    {
                                        return 0;
                                    }
                                }
                                if (_this->m_opts->m_ViewOnly)
                                {
                                    return 0;
                                }
#ifdef _Gii
                                //Filter touch/pen events
                                if (_this->mytouch->TouchActivated() == true)
                                {
                                    if (IsPenEvent(::GetMessageExtraInfo()) || IsTouchEvent(::GetMessageExtraInfo()))
                                    {
                                        //ignore mouse events.
                                        return 0;
                                    }
                                }
                                if (mouse_enable != true)
                                {
                                    return 0;
                                }
#endif
                                //adzm 2010-09
                                if (_this->ProcessPointerEvent(x, y, wParam, iMsg))
                                {
                                    _this->FlushWriteQueue(true, 5);
                                }
                                return 0;
                            }
#ifdef _Gii
                            case WM_TOUCH:
                                //view_only is also for the touch
                                ::SetTimer(hwnd, TOUCH_SLEEP_TIMER, 1000, nullptr);
                                mouse_enable = false;
                                if (_this->m_opts->m_ViewOnly)
                                {
                                    return 0;
                                }
                                _this->mytouch->OnTouch(hwnd, wParam, lParam);
                                return 0;
#endif
                            case WM_KEYDOWN:
                            case WM_KEYUP:
                            case WM_SYSKEYDOWN:
                            case WM_SYSKEYUP: {
                                _this->processIdleTimer(hwnd);
                                if (!_this->m_running)
                                {
                                    return 0;
                                }
                                if (_this->m_opts->m_ViewOnly)
                                {
                                    return 0;
                                }
                                _this->ProcessKeyEvent(static_cast<int>(wParam), static_cast<DWORD>(lParam));
                                //adzm 2010-09
                                _this->FlushWriteQueue(true, 5);
                                return 0;
                            }

                            case WM_CHAR:
                            case WM_SYSCHAR:
                            case WM_DEADCHAR:
                            case WM_SYSDEADCHAR:
                                return 0;

                            case WM_SETFOCUS:
                                if (_this->InFullScreenMode())
                                {
                                    //HWND handleW1 = FindWindow("Shell_traywnd", "");
                                    //SetWindowPos(handleW1, 0, 0, 0, 0, 0, 128);
                                    ::SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 100, 100, SWP_NOMOVE | SWP_NOSIZE);
                                }
                                _this->m_keymap->Reset();
                                return 0;

                                // Cacnel modifiers when we lose focus
                            case WM_KILLFOCUS: {
                                if (!_this->m_running)
                                {
                                    return 0;
                                }
                                if (_this->InFullScreenMode())
                                {
                                    ::SetWindowPos(hwnd, HWND_TOP, 0, 0, 100, 100, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                                }
                                if (_this->m_opts->m_ViewOnly)
                                {
                                    return 0;
                                }
                                _this->m_keymap->ReleaseAllKeys(_this);
                                //adzm 2010-09
                                _this->FlushWriteQueue(true, 5);
                                /*
                                vnclog.Print(6, _T("Losing focus - cancelling modifiers\n"));
                                _this->SendKeyEvent(XK_Alt_L,     false);
                                _this->SendKeyEvent(XK_Control_L, false);
                                _this->SendKeyEvent(XK_Shift_L,   false);
                                _this->SendKeyEvent(XK_Alt_R,     false);
                                _this->SendKeyEvent(XK_Control_R, false);
                                _this->SendKeyEvent(XK_Shift_R,   false);
                                */
                                return 0;
                            }

                            case WM_CLOSE: {
                                // April 8 2008 jdp
                                static bool boxopen{ false };
                                if (boxopen)
                                {
                                    return 0;
                                }
                                if (lParam == 0)
                                {
                                    if (_this->m_opts->m_fExitCheck) //PGM @ Advantig
                                    {                                //PGM @ Advantig
                                        boxopen = true;
                                        if (::MessageBox(hwnd, sz_L75.data(), sz_L76.data(),
                                                         MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND | MB_TOPMOST |
                                                             MB_SYSTEMMODAL) == IDNO)
                                        {
                                            boxopen = false;
                                            return 0;
                                        }
                                    } // PGM @ Advantig.com
                                    boxopen = false;
                                    _this->m_bClosedByUser = true;
                                }
                                // sf@2002 - Do not close UltraVNC Viewer if the File Transfer GUI is open!
                                if (_this->m_pFileTransfer->m_fFileTransferRunning)
                                {
                                    _this->m_pFileTransfer->ShowFileTransferWindow(true);
                                    yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L85.data(), sz_L88.data(), MB_ICONSTOP);
                                    return 0;
                                }

                                // sf@2002 - Do not close UltraVNC Viewer if the Text Chat GUI is open!
                                if (_this->m_pTextChat->m_fTextChatRunning)
                                {
                                    _this->m_pTextChat->ShowChatWindow(true);
                                    yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L86.data(), sz_L88.data(), MB_ICONSTOP);
                                    return 0;
                                }

                                if (_this->m_fOptionsOpen)
                                {
                                    yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L87.data(), sz_L88.data(), MB_ICONSTOP);
                                    return 0;
                                }

                                // 8 April 2008 jdp
                                ::ShowWindow(hwnd, SW_HIDE);
                                // Close the worker thread as well
                                _this->KillThread();

                                ::DestroyWindow(hwnd);
                                return 0;
                            }

                            case WM_DESTROY: {
                                // Remove us from the clipboard viewer chain
                                if (hwnd == _this->m_hwndcn)
                                {
                                    BOOL res = ::ChangeClipboardChain(hwnd, _this->m_hwndNextViewer);
                                    _this->m_hwndNextViewer = nullptr;
                                    vnclog.Print(
                                        6, _T("WndProchwnd ChangeClipboardChain hwnd 0x%08x / m_hwndcn 0x%08x, 0x%08x (%li)\n"),
                                        hwnd, _this->m_hwndcn, _this->m_hwndNextViewer, res);
                                }
#ifdef _Gii
                                ::UnregisterTouchWindow(hwnd);
#endif
                                ::KillTimer(_this->m_hwndcn, _this->m_idle_timer);
                                ::KillTimer(_this->m_hwndcn, 1013);
                                if (_this->m_waitingOnEmulateTimer)
                                {
                                    ::KillTimer(_this->m_hwndcn, _this->m_emulate3ButtonsTimer);
                                    _this->m_waitingOnEmulateTimer = false;
                                }
                                /*
                                  _this->m_hwnd = 0;
                                  // We are currently in the main thread.
                                  // The worker thread should be about to finish if
                                  // it hasn't already. Wait for it.
                                  try {
                                  void *p;
                                  _this->join(&p);  // After joining, _this is no longer valid
                                  } catch (omni_thread_invalid& e) {
                                  // The thread probably hasn't been started yet,
                                  }*/

                                return 0;
                            }

                            case WM_QUERYNEWPALETTE: {
                                TempDC hDC(hwnd);

                                // Select and realize hPalette
                                PaletteSelector p(hDC, _this->m_hPalette);
                                ::InvalidateRect(hwnd, nullptr, FALSE);
                                ::UpdateWindow(hwnd);
                                return TRUE;
                            }

                            case WM_PALETTECHANGED:
                                // If this application did not change the palette, select
                                // and realize this application's palette
                                if ((HWND)wParam != hwnd)
                                {
                                    // Need the window's DC for SelectPalette/RealizePalette
                                    TempDC hDC(hwnd);
                                    PaletteSelector p(hDC, _this->m_hPalette);
                                    // When updating the colors for an inactive window,
                                    // UpdateColors can be called because it is faster than
                                    // redrawing the client area (even though the results are
                                    // not as good)
                                    ::UpdateColors(hDC);
                                }
                                break;

                            case WM_SIZING:
                                return 0;


                                // Das eigendliche HauptFenster erstellen,
                                // welches das VNC-Fenster und die Toolbar enth�lt
                                WNDCLASS wndclass;

                                // Load icon and cursors from main executable, not language DLL
                                extern HINSTANCE hInstance;
                                wndclass.style = 0;
                                wndclass.lpfnWndProc = ClientConnection::WndProc;
                                wndclass.cbClsExtra = 0;
                                wndclass.cbWndExtra = 0;
                                wndclass.hInstance = m_hInstResDLL;
                                wndclass.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(IDR_TRAY));
                                switch (m_opts->m_localCursor)
                                {
                                case NOCURSOR:
                                    wndclass.hCursor = LoadCursor(hInstance, MAKEINTRESOURCE(IDC_NOCURSOR));
                                    break;
                                case NORMALCURSOR:
                                    wndclass.hCursor = LoadCursor(nullptr, IDC_ARROW);
                                    break;
                                case DOTCURSOR:
                                default:
                                    wndclass.hCursor = LoadCursor(hInstance, MAKEINTRESOURCE(IDC_DOTCURSOR));
                                }
                                wndclass.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
                                wndclass.lpszMenuName = (const TCHAR*)nullptr;
                                wndclass.lpszClassName = ClassName;
                                RegisterClassW(&wndclass);
                                const DWORD winstyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX |
                                                       WS_THICKFRAME | WS_VSCROLL | WS_HSCROLL;
                                m_hwndMain = CreateWindowW(ClassName, L"VNCviewer", winstyle, CW_USEDEFAULT, CW_USEDEFAULT,
                                                           CW_USEDEFAULT, CW_USEDEFAULT,
                                                           //320,200,
                                                           nullptr, // Parent handle
                                                           nullptr, // Menu handle
                                                           m_hInstResDLL, (LPVOID)this);
                                helper::SafeSetWindowUserData(m_hwndMain, (LONG_PTR)this);
                                ImmAssociateContext(m_hwndMain, nullptr);
                                if (!m_opts->m_restricted)
                                    DragAcceptFiles(m_hwndMain, TRUE);
                            }

                            return 0;
                        }
                        break;
                    }

                case WM_DRAWCLIPBOARD:
                    _this->ProcessLocalClipboardChange();
                    return 0;

                case WM_CHANGECBCHAIN: {
                    // The clipboard chain is changing
                    HWND hWndRemove = (HWND)wParam; // handle of window being removed
                    HWND hWndNext = (HWND)lParam;   // handle of next window in chain
                    vnclog.Print(
                        6, _T("WM_CHANGECBCHAIN remove 0x%08x, next 0x%08x (current m_hwndcn 0x%08x / hwnd 0x%08x, next 0x%08x)\n"),
                        hWndRemove, hWndNext, _this->m_hwndcn, hwnd, _this->m_hwndNextViewer);
                    // If next window is closing, update our pointer.
                    if (hWndRemove == _this->m_hwndNextViewer)
                    {
                        _this->m_hwndNextViewer = hWndNext;
                    }
                    // Otherwise, pass the message to the next link.
                    else if ((_this->m_hwndNextViewer != nullptr) && (_this->m_hwndNextViewer != INVALID_HANDLE_VALUE))
                    {
                        // adzm - 2010-07 - Fix clipboard hangs
                        // use SendNotifyMessage instead of SendMessage so misbehaving or hung applications
                        // (like ourself before this) won't cause our thread to hang.
                        ::SendNotifyMessage(_this->m_hwndNextViewer, WM_CHANGECBCHAIN, (WPARAM)hWndRemove, (LPARAM)hWndNext);
                    }

                    return 0;
                }

                    switch (iMsg)
                    {
                    case WM_INITDIALOG: {
                        // sf@2002 - Make the window always on top
                        RECT Rect;
                        GetWindowRect(hwnd, &Rect);
                        SetWindowPos(hwnd, HWND_TOPMOST, Rect.left, Rect.top, Rect.right - Rect.left, Rect.bottom - Rect.top,
                                     SWP_SHOWWINDOW);

                        wchar_t wt[MAX_PATH]{};
                        ClientConnection* _this = (ClientConnection*)lParam;
                        helper::SafeSetWindowUserData(hwnd, lParam);

                        char version[50]{};
                        wchar_t product[64] = L"UltraVNC Viewer";
                        if (!LoadStringW(m_hInstResDLL, IDS_VIEWER_PRODUCT_NAME, product, _countof(product)))
                            wcscpy_s(product, L"UltraVNC Viewer");
                        wchar_t title[256]{};
                        swprintf_s(title, L"%ls -%hs", product, GetVersionFromResource(version));
                        SetDlgItemTextW(hwnd, IDC_UVVERSION, title);

                        SetDlgItemInt(hwnd, IDC_RECEIVED, (UINT)_this->m_BytesRead, false);
                        SetDlgItemInt(hwnd, IDC_SEND, (UINT)_this->m_BytesSend, false);

                        if (_this->m_host != nullptr)
                        {
                            SetDlgItemTextW(hwnd, IDC_VNCSERVER, _this->m_host);
                            _snwprintf_s(wt, _countof(wt), _TRUNCATE, L"%s %s", sz_L72, _this->m_host);
                            SetWindowTextW(hwnd, wt);
                        }
                        else
                        {
                            SetDlgItemTextW(hwnd, IDC_VNCSERVER, L"");
                            SetWindowTextW(hwnd, sz_L73);
                        }

                        if (_this->m_port != 0)
                            SetDlgItemInt(hwnd, IDC_PORT, _this->m_port, FALSE);
                        else
                            SetDlgItemTextW(hwnd, IDC_PORT, L"");

                        if (_this->m_sock != 0)
                        {
                            if (_this->m_pDSMPlugin->IsEnabled())
                            {
                                char szMess[255];
                                memset(szMess, 0, 255);
                                {
                                    wchar_t _wm[255];
                                    _snwprintf_s(_wm, 255, _TRUNCATE, L"%s (%hs-v%hs)", sz_L49,
                                                 _this->m_pDSMPlugin->GetPluginName(), _this->m_pDSMPlugin->GetPluginVersion());
                                    SetDlgItemTextW(hwnd, IDC_STATUS, _wm);
                                }

                                //adzm 2010-05-10
                                if (_this->m_pIntegratedPluginInterface)
                                {
                                    {
                                        wchar_t _wdcs[256];
                                        MultiByteToWideChar(CP_UTF8, 0,
                                                            _this->m_pIntegratedPluginInterface->DescribeCurrentSettings(), -1,
                                                            _wdcs, 256);
                                        SetDlgItemTextW(hwnd, IDC_PLUGIN_STATUS, _wdcs);
                                    }
                                }
                                else if (_this->m_pPluginInterface)
                                {
                                    if (_this->m_veNCryptDesc[0])
                                    {
                                        wchar_t _wdcs[300];
                                        MultiByteToWideChar(CP_UTF8, 0, _this->m_veNCryptDesc, -1, _wdcs, _countof(_wdcs));
                                        SetDlgItemTextW(hwnd, IDC_PLUGIN_STATUS, _wdcs);
                                    }
                                    else
                                        SetDlgItemTextW(hwnd, IDC_PLUGIN_STATUS, L"(plugin default encryption)");
                                }
                                else
                                {
                                    if (_this->m_opts->m_oldplugin)
                                    {
                                        if (_stricmp(_this->m_pDSMPlugin->GetPluginParams(), "NoPassword") == 0)
                                            SetDlgItemTextW(hwnd, IDC_PLUGIN_STATUS, L"(old plugin, rc4.key, encryption)");
                                        else
                                            SetDlgItemTextW(hwnd, IDC_PLUGIN_STATUS, L"(old plugin, encryption)");
                                    }
                                    else
                                        SetDlgItemTextW(hwnd, IDC_PLUGIN_STATUS, L"(no encryption)");
                                }

                                //Problem, old plugins don't have xxPluginInterface
                                // they always say no encryption
                            }
                            else if (_this->m_pPluginInterface && _this->m_veNCryptDesc[0])
                            {
                                // TLS transport installed via VeNCrypt (no DSM plugin):
                                // show negotiated subtype, cipher suite and SASL mech.
                                SetDlgItemTextW(hwnd, IDC_STATUS, sz_L49);
                                wchar_t _wtls[300];
                                MultiByteToWideChar(CP_UTF8, 0, _this->m_veNCryptDesc, -1, _wtls, _countof(_wtls));
                                SetDlgItemTextW(hwnd, IDC_PLUGIN_STATUS, _wtls);
                            }
                            else
                                SetDlgItemTextW(hwnd, IDC_STATUS, sz_L49);
                        }
                        else
                        {
                            SetDlgItemTextW(hwnd, IDC_STATUS, sz_L74);
                        }

                        //CentreWindow(hwnd);
                        ShowWindow(hwnd, SW_SHOW);
                        _this->m_hwndStatus = hwnd;
                        if (_this->m_running)
                        {
                            //Normaler status
                            ShowWindow(GetDlgItem(hwnd, IDQUIT), SW_HIDE);
                            ShowWindow(GetDlgItem(hwnd, IDCLOSE), SW_SHOW);
                            // sf@2002
                            if (!_this->m_nStatusTimer)
                                _this->m_nStatusTimer = SetTimer(hwnd, 3333, 1000, nullptr);
                        }
                        else
                        {
                            //Verbindungsaufbau status
                            ShowWindow(GetDlgItem(hwnd, IDQUIT), SW_SHOW);
                            ShowWindow(GetDlgItem(hwnd, IDCLOSE), SW_HIDE);
                            SetDlgItemTextW(hwnd, IDC_STATUS, sz_L43);
                            HMENU hMenu = GetSystemMenu(hwnd, 0);
                            EnableMenuItem(hMenu, SC_CLOSE, MF_BYCOMMAND | MF_GRAYED);
                        }
                        HICON hIcon = LoadIcon(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDR_TRAY));
                        SendMessage(hwnd, WM_SETICON, ICON_BIG, (LPARAM)hIcon);
                        SendMessage(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIcon);
                        return TRUE;
                    }
                    case WM_CLOSE: {
                        EndDialog(hwnd, TRUE);
                        return TRUE;
                    }
                    case WM_COMMAND: {
                        if (LOWORD(wParam) == IDCLOSE)
                        {
                            EndDialog(hwnd, TRUE);
                        }
                        if (LOWORD(wParam) == IDQUIT)
                        {
                            _this->forcedexit = true;
                            _this->Pressed_Cancel = true;
                            EndDialog(hwnd, TRUE);
                        }

                        /*if (LOWORD(wParam) == IDQUIT) {
                            PostQuitMessage(0);
                            ClientConnection *_this = (ClientConnection *) GetWindowLong(hwnd, GWL_USERDATA);
                            _this->KillThread();

                            //EndDialog(hwnd, TRUE);
                        }*/
                        return TRUE;
                    }

                        // sf@2002 - Every timer tic, we update the status values (speed, Sent, received, Encoder)
                    case WM_TIMER: {
                        _this->UpdateStatusFields();
                        return TRUE;
                    }

                    case WM_DESTROY: {
                        // sf@2002 - Destroy the status timer... TODO: improve this
                        if (_this->m_nStatusTimer != 0)
                        {
                            KillTimer(hwnd, _this->m_nStatusTimer);
                            _this->m_nStatusTimer = 0;
                        }
                        _this->OldEncodingStatusWindow = -1;
                        _this->m_fStatusOpen = false;
                        return TRUE;
                    }
                    }
                    return FALSE;
                }

            case WM_SETSCALING: {
                _this->m_opts->m_scaling = true;
                _this->m_opts->m_scale_num = wParam;
                _this->m_opts->m_scale_den = lParam;
                if ((_this->m_opts->m_scale_num == 1) && (_this->m_opts->m_scale_den == 1))
                {
                    _this->m_opts->m_scaling = false;
                }
                _this->SizeWindow();
                ::InvalidateRect(hwnd, nullptr, TRUE);
                return TRUE;
            }

                //
                // Process windows messages
                //
                LRESULT CALLBACK ClientConnection::WndProc(HWND hwnd, UINT iMsg, WPARAM wParam, LPARAM lParam)
                {
                    ClientConnection* _this = (ClientConnection*)helper::SafeGetWindowUserData<ClientConnection>(hwnd);
                    if (iMsg == WM_CREATE)
                    {
                        _this = (ClientConnection*)((CREATESTRUCT*)lParam)->lpCreateParams;
                        helper::SafeSetWindowUserData(hwnd, (LONG_PTR)_this);
                    }

                    if (_this == nullptr)
                        return DefWindowProc(hwnd, iMsg, wParam, lParam);

                    switch (iMsg)
                    {
                    case WM_COPYDATA:
                        PCOPYDATASTRUCT pMyCDS;
                        pMyCDS = (PCOPYDATASTRUCT)lParam;
                        switch (pMyCDS->dwData)
                        {
                        case 0: //aspect ratio
                        {
                            COPYDATASTRUCT cdsResponse{};
                            int aspect = _this->m_si.framebufferWidth * 100 / _this->m_si.framebufferHeight;
                            cdsResponse.cbData = 5;
                            cdsResponse.dwData = 0;
                            cdsResponse.lpData = (PVOID)&aspect;
                            SendMessage((HWND)wParam, WM_COPYDATA, (WPARAM)hwnd, (LPARAM)&cdsResponse);
                            break;
                        }
                        case 1: //get nt monitors
                        {
                            COPYDATASTRUCT cdsResponse{};
                            int nbrMonitors = _this->nbrMonitors;
                            cdsResponse.cbData = 5;
                            cdsResponse.dwData = 1;
                            cdsResponse.lpData = (PVOID)&nbrMonitors;
                            SendMessage((HWND)wParam, WM_COPYDATA, (WPARAM)hwnd, (LPARAM)&cdsResponse);
                            break;
                        }
                        case 2: //set monitor x
                        {
                            int monitor = *(int*)pMyCDS->lpData;
                            _this->SendSetMonitor(monitor);
                            break;
                        }
                        }
                        break;
                    case WM_SYSCHAR:
                        return true;
                    case WM_DROPFILES:
                    case WM_SYSCOMMAND: {
                        switch (iMsg == WM_DROPFILES ? ID_CLIPBOARD_PASTE_FILES : LOWORD(wParam))
                        {
                        case ID_SW: {
                            Snapshot snapshot;
                            if (snapshot.SaveJpeg(_this->m_membitmap, _this->m_opts->m_document_folder, _this->m_opts->m_prefix,
                                                  _this->m_opts->m_imageFormat,
                                                  _this->m_serverName[0] ? _this->m_serverName : _this->m_host))
                            {
                                _tcscpy_s(_this->m_opts->m_document_folder, snapshot.getFolder());
                                _tcscpy_s(_this->m_opts->m_prefix, snapshot.getPrefix());
                                vnclog.Print(2, _T("Snapshot saved: %s\n"), snapshot.getSavedPath());
                            }
                            else if (*snapshot.getError())
                            {
                                vnclog.Print(0, _T("Snapshot failed: %s\n"), snapshot.getError());
                                MessageBoxW(hwnd, snapshot.getError(), ViewerText(IDS_N5).c_str(), MB_OK | MB_ICONERROR);
                            }
                        }
                        //if (!_this->m_SWselect)
                        //{
                        //	_this->m_SWselect=true;
                        //}
                        break;

                        case ID_RECORD:
                            _this->ToggleRecording(hwnd);
                            break;

                        case ID_DESKTOP:
                            if (!_this->m_SWselect)
                            {
                                //multimon switch
                                //_this->m_SWselect=true;
                                _this->SendSW(9999, 9999);
                            }
                            break;

                        // Toggle toolbar & toolbar menu option
                        case ID_DBUTTON:
                            _this->m_opts->m_ShowToolbar = !_this->m_opts->m_ShowToolbar;
                            _this->SizeWindow();
                            _this->SetFullScreenMode(_this->InFullScreenMode());
                            // adzm - 2010-07 - Extended clipboard
                            //_this->UpdateMenuItems(); // Handled in WM_INITMENUPOPUP
                            break;

                        case ID_AUTOSCALING:
                            _this->m_opts->m_fAutoScaling = !_this->m_opts->m_fAutoScaling;
                            _this->SizeWindow();
                            InvalidateRect(hwnd, nullptr, TRUE);
                            _this->RealiseFullScreenMode();
                            // adzm - 2010-07 - Extended clipboard
                            //_this->UpdateMenuItems(); // Handled in WM_INITMENUPOPUP
                            break;

                        case ID_DINPUT:
                            _this->m_remote_mouse_disable = true;
                            if (_this->m_opts->m_ShowToolbar)
                            {
                                // 24 March 2008 jdp
                                _this->RebuildToolbar(hwnd);
                                SendMessage(hwnd, WM_SIZE, (WPARAM)ID_DINPUT, (LPARAM)0);
                            }
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->SendServerInput(true);
                            break;

                        case ID_INPUT:
                            _this->m_remote_mouse_disable = false;
                            if (_this->m_opts->m_ShowToolbar)
                            {
                                // 24 March 2008 jdp
                                _this->RebuildToolbar(hwnd);
                                SendMessage(hwnd, WM_SIZE, (WPARAM)ID_DINPUT, (LPARAM)0);
                            }
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->SendServerInput(false);
                            break;

                        case SC_MINIMIZE:
                            if (_this->InFullScreenMode())
                                return TRUE;
                            _this->SetDormant(true);
                            if (_this->m_hwndStatus)
                                ShowWindow(_this->m_hwndStatus, SW_MINIMIZE);
                            break;

                        case SC_MAXIMIZE:
                            _this->SetFullScreenMode(!_this->InFullScreenMode());
                            break;

                        case SC_RESTORE:
                            _this->SetDormant(false);
                            if (_this->m_hwndStatus)
                                ShowWindow(_this->m_hwndStatus, SW_NORMAL);
                            ShowWindow(_this->m_hwndMain, SW_NORMAL);
                            if (_this->tbWM_Set == true)
                            {
                                _this->tbWM_Set = false;
                                SetWindowPos(_this->m_hwndMain, nullptr, _this->tbWM_rect.left, _this->tbWM_rect.top,
                                             _this->tbWM_rect.right - _this->tbWM_rect.left,
                                             _this->tbWM_rect.bottom - _this->tbWM_rect.top, SWP_NOZORDER | SWP_NOSENDCHANGING);
                            }
                            break;

                        case ID_NEWCONN:
                            _this->m_pApp->NewConnection(false);
                            return 0;

                        case ID_CONN_SAVE_AS:
                            _this->SaveConnection();
                            return 0;

                        case ID_CLEAR_SAVED_PASSWORD: {
                            bool removedVnc = CredentialManager::DeleteVncPassword(_this->m_host, _this->m_port);
                            bool removedMs = CredentialManager::DeleteMsLogonPassword(_this->m_host, _this->m_port);
                            if (removedVnc || removedMs)
                            {
                                vnclog.Print(0, _T("Cleared saved password(s) from Credential Manager for %s:%d\n"), _this->m_host,
                                             _this->m_port);
                                MessageBoxW(hwnd, ViewerText(IDS_VIEWER_REMOVED).c_str(),
                                            ViewerText(IDS_VIEWER_PRODUCT_NAME).c_str(), MB_OK | MB_ICONINFORMATION);
                            }
                            else
                            {
                                MessageBoxW(hwnd, ViewerText(IDS_VIEWER_NO_PASSWORD).c_str(),
                                            ViewerText(IDS_VIEWER_PRODUCT_NAME).c_str(), MB_OK | MB_ICONINFORMATION);
                            }
                            return 0;
                        }

                        case IDC_OPTIONBUTTON: {
                            if (_this->m_fOptionsOpen)
                                return 0;
                            _this->m_fOptionsOpen = true;

                            // Modif sf@2002 - Server Scaling
                            int nOldServerScale = _this->m_nServerScale;
                            int prev_scale_num = _this->m_opts->m_scale_num;
                            int prev_scale_den = _this->m_opts->m_scale_den;
                            bool fOldToolbarState = _this->m_opts->m_ShowToolbar;
                            bool nOldAutoMode = _this->m_opts->autoDetect;
                            // adzm - 2010-07 - Extended clipboard
                            bool bOldViewOnly = _this->m_opts->m_ViewOnly;
                            bool bOldDisableClipboard = _this->m_opts->m_DisableClipboard;
                            bool bOldAutoScaling = _this->m_opts->m_fAutoScaling;
                            bool bOldAutoScalingEven = _this->m_opts->m_fAutoScalingEven;
                            bool bOldAutoScalingLimit = _this->m_opts->m_fAutoScalingLimit;

                            if (_this->m_opts->DoDialog(true, hwnd))
                            {
                                if ((_this->m_opts->m_fAutoScaling ^ bOldAutoScaling) ||
                                    (_this->m_opts->m_fAutoScalingEven ^ bOldAutoScalingEven) ||
                                    (_this->m_opts->m_fAutoScalingLimit ^ bOldAutoScalingLimit))
                                {
                                    _this->m_fScalingDone = false;
                                }

                                // Modif sf@2002 - Server Scaling
                                _this->m_nServerScale = _this->m_opts->m_nServerScale;
                                if (_this->m_nServerScale != nOldServerScale)
                                {
                                    _this->SendServerScale(_this->m_nServerScale);
                                }
                                else if (_this->m_opts->m_fAutoScaling && !_this->m_fScalingDone)
                                {
                                    _this->SizeWindow();
                                    if (_this->m_running)
                                        _this->SendFullFramebufferUpdateRequest(false);
                                }
                                else
                                {
                                    if (prev_scale_num != _this->m_opts->m_scale_num ||
                                        prev_scale_den != _this->m_opts->m_scale_den)
                                    {
                                        // Resize the window if scaling factors were changed
                                        _this->SizeWindow();
                                        InvalidateRect(hwnd, nullptr, TRUE);
                                        // Make the window corresponds to the requested state
                                        _this->RealiseFullScreenMode();
                                    }
                                    if (fOldToolbarState != _this->m_opts->m_ShowToolbar)
                                        _this->SizeWindow();
                                    _this->m_pendingFormatChange = true;
                                }

                                // adzm 2010-10
                                _this->m_PendingMouseMove.dwMinimumMouseMoveInterval = _this->m_opts->m_throttleMouse;
                            }

                            // adzm - 2010-07 - Extended clipboard
                            if ((bOldViewOnly != _this->m_opts->m_ViewOnly) ||
                                (bOldDisableClipboard != _this->m_opts->m_DisableClipboard))
                            {
                                _this->UpdateRemoteClipboardCaps();

                                if (!_this->m_opts->m_ViewOnly && !_this->m_opts->m_DisableClipboard)
                                {
                                    _this->UpdateRemoteClipboard(); // update the clipboard if we are no longer view only and the
                                                                    // clipboard is enabled
                                }
                            }

                            if (nOldAutoMode != _this->m_opts->autoDetect)
                                _this->m_nConfig = 0;
                            _this->OldEncodingStatusWindow = -2; // force update in status window
                            _this->m_fOptionsOpen = false;

                            return 0;
                        }

                        case IDD_APP_ABOUT:
                            ShowAboutBox();
                            return 0;

                        case ID_CONN_ABOUT:
                            _this->ShowConnInfo();
                            return 0;

                        case ID_FULLSCREEN: // CTRL+ALT+F12
                            _this->SetFullScreenMode(!_this->InFullScreenMode());
                            if (!_this->InFullScreenMode())
                                _this->restoreScreenPosition();
                            return 0;

                        case ID_VIEWONLYTOGGLE:
                            // Toggle view only mode
                            _this->m_opts->m_ViewOnly = !_this->m_opts->m_ViewOnly;

                            // adzm - 2010-07 - Extended clipboard
                            if (_this->m_opts->m_ViewOnly)
                                SetWindowText(_this->m_hwndMain, _this->m_desktopName_viewonly);
                            else
                                SetWindowText(_this->m_hwndMain, _this->m_desktopName);
                            //_this->UpdateMenuItems(); // Handled in WM_INITMENUPOPUP

                            _this->UpdateRemoteClipboardCaps();

                            if (!_this->m_opts->m_ViewOnly && !_this->m_opts->m_DisableClipboard)
                            {
                                _this->UpdateRemoteClipboard(); // update the clipboard if we are no longer view only and the
                                                                // clipboard is enabled
                            }
                            return 0;

                        case ID_REQUEST_REFRESH:
                            // Request a full-screen update
                            //adzm 2010-09
                            _this->SendFullFramebufferUpdateRequest(false);
                            return 0;

                        case ID_VK_LWINDOWN:
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->SendKeyEvent(XK_Super_L, true);
                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);
                            return 0;
                        case ID_VK_LWINUP:
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->SendKeyEvent(XK_Super_L, false);
                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);
                            return 0;
                        case ID_VK_RWINDOWN:
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->SendKeyEvent(XK_Super_R, true);
                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);
                            return 0;
                        case ID_VK_RWINUP:
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->SendKeyEvent(XK_Super_R, false);
                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);
                            return 0;
                        case ID_VK_APPSDOWN:
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->SendKeyEvent(XK_Menu, true);
                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);
                            return 0;
                        case ID_VK_APPSUP:
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->SendKeyEvent(XK_Menu, false);
                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);
                            return 0;

                        // Send START Button
                        case ID_CONN_CTLESC:
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->SendKeyEvent(XK_Control_L, true);
                            _this->SendKeyEvent(XK_Escape, true);
                            _this->SendKeyEvent(XK_Control_L, false);
                            _this->SendKeyEvent(XK_Escape, false);
                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);
                            return 0;

                        // Type the local clipboard as keystrokes (sign-in screen etc.)
                        case ID_CONN_TYPECLIPBOARD:
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->TypeClipboardAsKeystrokes();
                            return 0;

                        // Send Ctrl-Alt-Del
                        case ID_CONN_CTLALTDEL:
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->SendKeyEvent(XK_Control_L, true);
                            _this->SendKeyEvent(XK_Alt_L, true);
                            _this->SendKeyEvent(XK_Delete, true);
                            _this->SendKeyEvent(XK_Delete, false);
                            _this->SendKeyEvent(XK_Alt_L, false);
                            _this->SendKeyEvent(XK_Control_L, false);
                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);
                            return 0;

                        case ID_CONN_CTLDOWN:
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->SendKeyEvent(XK_Control_L, true);
                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);
                            return 0;

                        case ID_CONN_CTLUP:
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->SendKeyEvent(XK_Control_L, false);
                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);
                            return 0;

                        case ID_CONN_ALTDOWN:
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->SendKeyEvent(XK_Alt_L, true);
                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);
                            return 0;

                        case ID_CONN_ALTUP:
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->SendKeyEvent(XK_Alt_L, false);
                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);
                            return 0;

                        // Xen VNC Proxy (xvp) VM power commands
                        case ID_XVP_SHUTDOWN:
                        case ID_XVP_REBOOT:
                        case ID_XVP_RESET: {
                            if (!_this->m_fServerSupportsXvp)
                            {
                                MessageBoxW(hwnd, ViewerText(IDS_VIEWER_VM_UNSUPPORTED).c_str(),
                                            ViewerText(IDS_VIEWER_PRODUCT_NAME).c_str(), MB_ICONINFORMATION);
                                return 0;
                            }
                            const UINT question = (LOWORD(wParam) == ID_XVP_SHUTDOWN) ? IDS_VIEWER_VM_OFF
                                                  : (LOWORD(wParam) == ID_XVP_REBOOT) ? IDS_VIEWER_VM_REBOOT
                                                                                      : IDS_VIEWER_VM_RESET;
                            if (MessageBoxW(hwnd, ViewerText(question).c_str(), ViewerText(IDS_VIEWER_VM_TITLE).c_str(),
                                            MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES)
                            {
                                _this->SendXvpMsg((CARD8)((LOWORD(wParam) == ID_XVP_SHUTDOWN) ? rfbXvpShutdown
                                                          : (LOWORD(wParam) == ID_XVP_REBOOT) ? rfbXvpReboot
                                                                                              : rfbXvpReset));
                            }
                            return 0;
                        }

                        case ID_CLOSEDAEMON:
                            if (MessageBox(hwnd, sz_L75, sz_L76, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES)
                                PostQuitMessage(0);
                            return 0;

                            // Modif sf@2002 - File Transfer
                        case ID_CLIPBOARD_ENABLE_FILES:
                            if (_this->m_pFileTransfer && !_this->m_opts->m_ViewOnly && !_this->m_opts->m_DisableClipboard)
                                _this->m_pFileTransfer->pasteShortcut = !_this->m_pFileTransfer->pasteShortcut;
                            return 0;
                        case ID_CLIPBOARD_PASTE_FILES: {
                            auto ft = _this->m_pFileTransfer;
                            struct DropHandle
                            {
                                HDROP value;
                                ~DropHandle()
                                {
                                    if (value)
                                        DragFinish(value);
                                }
                            } drop{ iMsg == WM_DROPFILES ? reinterpret_cast<HDROP>(wParam) : nullptr };
                            POINT point{};
                            if (iMsg == WM_DROPFILES && (!drop.value || !DragQueryPoint(drop.value, &point)))
                                return 0;
                            DWORD sequence = ft && !drop.value ? ft->shortcutSequence : 0;
                            if (ft && !drop.value)
                                ft->shortcutSequence = 0;
                            if (!ft || !_this->m_running || _this->m_opts->m_restricted || _this->m_opts->m_DisableClipboard ||
                                _this->m_opts->m_ViewOnly || !_this->m_fServerKnowsFileTransfer ||
                                _this->m_opts->m_szUploadLocal[0])
                            {
                                if (drop.value)
                                    MessageBoxW(hwnd,
                                                FilePaste::Label(m_hInstResDLL, IDS_DROP_DENIED,
                                                                 L"File transfer is unavailable for this connection.")
                                                    .c_str(),
                                                L"UltraVNC", MB_ICONWARNING);
                                return 0;
                            }
                            if (ft->m_fFileTransferRunning || _this->m_pTextChat->m_fTextChatRunning)
                            {
                                MessageBoxW(
                                    hwnd,
                                    FilePaste::Label(m_hInstResDLL, IDS_PASTE_BUSY, L"Finish the current transfer or chat first.")
                                        .c_str(),
                                    L"UltraVNC", MB_OK);
                                return 0;
                            }
                            FilePaste::Selection copied;
                            if (!(drop.value ? FilePaste::ParseDrop(drop.value, copied) : FilePaste::Read(hwnd, copied)))
                            {
                                MessageBoxW(
                                    hwnd,
                                    FilePaste::Label(m_hInstResDLL, IDS_PASTE_INVALID, L"Copy files from one local folder first.")
                                        .c_str(),
                                    L"UltraVNC", MB_ICONWARNING);
                                return 0;
                            }
                            if (sequence && copied.sequence != sequence)
                                return 0;
                            if (drop.value)
                            {
                                copied.dropped = true;
                                DragFinish(drop.value);
                                drop.value = nullptr;
                            }
                            if (copied.dropped || (sequence && ft->pasteShortcut))
                                ft->directPaste = copied;
                            ft->pasteSelection = std::move(copied);
                            SendMessage(hwnd, WM_SYSCOMMAND, ID_FILETRANSFER, 0);
                            ft->pasteSelection = {};
                            ft->directPaste = {};
                            ft->pasteTargetPending = false;
                            return 0;
                        }
                        case ID_FILETRANSFER:
                            // Check if the Server knows File Transfer
                            if (!_this->m_fServerKnowsFileTransfer)
                            {
                                yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L77, sz_L78, MB_ICONINFORMATION);
                                return 0;
                            }
                            // Don't call File Transfer GUI is already open!
                            if (_this->m_pFileTransfer->m_fFileTransferRunning)
                            {
                                _this->m_pFileTransfer->ShowFileTransferWindow(true);
                                return 0;
                            }
                            if (_this->m_pTextChat->m_fTextChatRunning)
                            {
                                _this->m_pTextChat->ShowChatWindow(true);
                                yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L86, sz_L88, MB_ICONSTOP);
                                return 0;
                            }

                            // Headless upload mode: -uploadlocal <local> -uploadremote <remote>
                            // Call File Transfer Dialog
                            _this->m_pFileTransfer->m_fFileTransferRunning = true;
                            _this->m_pFileTransfer->m_fFileCommandPending = false;
                            _this->m_pFileTransfer->DoDialog();
                            _this->m_pFileTransfer->m_fFileTransferRunning = false;
                            // Refresh Screen
                            // _this->SendFullFramebufferUpdateRequest();
                            //adzm 2010-09
                            if (_this->m_pFileTransfer->m_fVisible || _this->m_pFileTransfer->UsingOldProtocol())
                                _this->SendAppropriateFramebufferUpdateRequest(false);
                            return 0;

                            // sf@2002 - Text Chat
                        case ID_TEXTCHAT:
                            // We use same flag as File Transfer for now
                            // Check if the Server knows File Transfer
                            if (!_this->m_fServerKnowsFileTransfer)
                            {
                                yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L81, sz_L82, MB_ICONINFORMATION);
                                return 0;
                            }
                            if (_this->m_pTextChat->m_fTextChatRunning)
                            {
                                _this->m_pTextChat->ShowChatWindow(true);
                                return 0;
                            }
                            if (_this->m_pFileTransfer->m_fFileTransferRunning)
                            {
                                _this->m_pFileTransfer->ShowFileTransferWindow(true);
                                yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L85, sz_L88, MB_ICONSTOP);
                                return 0;
                            }
                            _this->m_pTextChat->m_fTextChatRunning = true;
                            _this->m_pTextChat->DoDialog();
                            return 0;

                            // sf@2002
                        case ID_MAXCOLORS:
                            if (_this->m_opts->m_Use8Bit)
                            {
                                _this->m_opts->m_Use8Bit = rfbPFFullColors; //false;
                                _this->m_pendingFormatChange = true;
                                InvalidateRect(hwnd, nullptr, TRUE);
                            }
                            return 0;

                            // sf@2002
                        case ID_256COLORS:
                            // if (!_this->m_opts->m_Use8Bit)
                            {
                                _this->m_opts->m_Use8Bit = rfbPF256Colors; //true;
                                _this->m_pendingFormatChange = true;
                                InvalidateRect(hwnd, nullptr, TRUE);
                            }
                            return 0;

                            // Modif sf@2002
                        case ID_HALFSCREEN: {
                            if (_this->InFullScreenMode()) //PGM

                            {                                                                        //PGM
                                SendMessage(hwnd, WM_SYSCOMMAND, (WPARAM)ID_AUTOSCALING, (LPARAM)0); //PGM

                                return 0; //PGM
                            } //PGM

                            // Toggle halfSize screen mode (server side)
                            int nOldServerScale = _this->m_nServerScale;

                            // Modif sf@2002 - Server Scaling
                            _this->m_opts->m_fAutoScaling = false;
                            _this->m_nServerScale = 2;
                            _this->m_opts->m_nServerScale = 2;
                            _this->m_opts->m_scaling = true;
                            _this->m_opts->m_scale_num = 100;
                            _this->m_opts->m_scale_den = 100;

                            if (_this->m_nServerScale != nOldServerScale)
                            {
                                _this->SendServerScale(_this->m_nServerScale);
                                // _this->m_pendingFormatChange = true;
                            }
                            else
                            {
                                _this->SizeWindow();
                                InvalidateRect(hwnd, nullptr, TRUE);
                                _this->RealiseFullScreenMode();
                                _this->m_pendingFormatChange = true;
                            }
                            return 0;
                        }

                            // Modif sf@2002
                        case ID_FUZZYSCREEN: {
                            // Toggle fuzzy screen mode (server side)
                            int nOldServerScale = _this->m_nServerScale;

                            // We don't forbid AutoScaling if selected
                            // so the viewer zoom factor is more accurate
                            _this->m_nServerScale = 2;
                            _this->m_opts->m_nServerScale = 2;
                            _this->m_opts->m_scaling = true;
                            _this->m_opts->m_scale_num = 200;
                            _this->m_opts->m_scale_den = 100;

                            if (_this->m_nServerScale != nOldServerScale)
                            {
                                _this->SendServerScale(_this->m_nServerScale);
                                // _this->m_pendingFormatChange = true;
                            }
                            else
                            {
                                _this->SizeWindow();
                                InvalidateRect(hwnd, nullptr, TRUE);
                                _this->RealiseFullScreenMode();
                                _this->m_pendingFormatChange = true;
                            }

                            return 0;
                        }

                        case ID_NORMALSCREEN2: {
                            // Toggle normal screen
                            int nOldServerScale = _this->m_nServerScale;

                            _this->m_opts->m_fAutoScaling = false;
                            _this->m_nServerScale = 1;
                            _this->m_opts->m_nServerScale = 1;
                            _this->m_opts->m_scaling = false;
                            _this->m_opts->m_scale_num = 100;
                            _this->m_opts->m_scale_den = 100;

                            if (_this->m_nServerScale != nOldServerScale)
                            {
                                _this->SendServerScale(_this->m_nServerScale);
                                // _this->m_pendingFormatChange = true;
                            }
                            else
                            {
                                _this->SizeWindow();
                                InvalidateRect(hwnd, nullptr, TRUE);
                                _this->SetFullScreenMode(false);
                                _this->m_pendingFormatChange = true;
                            }
                            return 0;
                        }

                        // adzm - 2010-07 - Extended clipboard
                        case ID_ENABLE_CLIPBOARD:
                            _this->CancelContentPaste();
                            _this->m_opts->m_DisableClipboard = !_this->m_opts->m_DisableClipboard;
                            _this->UpdateRemoteClipboardCaps();

                            if (!_this->m_opts->m_ViewOnly && !_this->m_opts->m_DisableClipboard)
                            {
                                _this->UpdateRemoteClipboard(); // update the clipboard if we are no longer view only and the
                                                                // clipboard is enabled
                            }
                            //_this->UpdateMenuItems(); // Handled in WM_INITMENUPOPUP
                            break;
                        case ID_CLIPBOARD_TEXT:
                            // currently just toggle between default limit and auto; an interface
                            // for limits will be useful once more complex (larger) formats are
                            // implemented.
                            _this->m_clipboard.settings.m_nLimitText =
                                _this->m_clipboard.settings.m_nLimitText == 0 ? ClipboardSettings::defaultLimitText : 0;
                            _this->UpdateRemoteClipboardCaps(true);
                            //_this->UpdateMenuItems(); // Handled in WM_INITMENUPOPUP
                            break;
                        case ID_CLIPBOARD_RTF:
                            _this->m_clipboard.settings.m_nLimitRTF =
                                _this->m_clipboard.settings.m_nLimitRTF == 0 ? ClipboardSettings::defaultLimitRTF : 0;
                            _this->UpdateRemoteClipboardCaps(true);
                            //_this->UpdateMenuItems(); // Handled in WM_INITMENUPOPUP
                            break;
                        case ID_CLIPBOARD_HTML:
                            _this->m_clipboard.settings.m_nLimitHTML =
                                _this->m_clipboard.settings.m_nLimitHTML == 0 ? ClipboardSettings::defaultLimitHTML : 0;
                            _this->UpdateRemoteClipboardCaps(true);
                            //_this->UpdateMenuItems(); // Handled in WM_INITMENUPOPUP
                            break;
                        case ID_CLIPBOARD_SEND:
                            _this->UpdateRemoteClipboard(clipProvide | clipText | clipRTF | clipHTML | clipDIB);
                            break;
                        case ID_CLIPBOARD_RECV:
                            _this->RequestRemoteClipboard();
                            break;
                        } // end switch lowparam syscommand

                        break;
                    } //end case wm_syscommand

                    case WM_MOVE:
                        if (_this->m_DpiMove)
                            if (_this->IsOnlyOneMonitor())
                            {
                                _this->m_DpiMove = false;
                                if (_this->m_opts->m_fAutoScaling)
                                {
                                    _this->m_fScalingDone = false;
                                    if (_this->m_running)
                                        _this->SendFullFramebufferUpdateRequest(false);
                                }
                                vnclog.Print(2, _T("DPI changed, SizeWindow\n"));
                                _this->SizeWindow();
                            }
                        return 0;

                    case WM_DPICHANGED:
                        _this->m_Dpi = HIWORD(wParam);
                        vnclog.Print(2, _T("DPI changed, new=%d old=%d\n"), _this->m_Dpi, _this->m_DpiOld);
                        _this->m_DpiMove = true;
                        _this->m_DpiOld = _this->m_Dpi;
                        return 0;
                    case WM_SIZING:
                        if (_this->m_opts->m_Directx)
                            return 0;
                        _this->Scollbar_wm_sizing(wParam, lParam);
                        return 0;

                    case WM_QUERYOPEN:
                        _this->SetDormant(false);
                        return true;

                    case WM_SETFOCUS:
                        if (_this->InFullScreenMode() && !_this->m_pFileTransfer->m_fFileTransferRunning &&
                            !_this->m_pTextChat->m_fTextChatRunning && !_this->m_fOptionsOpen)
                        {
                            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 100, 100, SWP_NOMOVE | SWP_NOSIZE);
                        }

                        TheAccelKeys.SetWindowHandle(_this->m_opts->m_NoHotKeys ? 0 : hwnd);
                        _this->m_keymap->Reset();
                        return 0;

                    case WM_KILLFOCUS:
                        _this->CancelContentPaste();
                        _this->m_eatPasteKey = false;
                        if (_this->m_pFileTransfer)
                            _this->m_pFileTransfer->pasteKeySequence = 0;
                        if (!_this->m_running)
                            return 0;
                        if (_this->InFullScreenMode() && !_this->m_pFileTransfer->m_fFileTransferRunning &&
                            !_this->m_pTextChat->m_fTextChatRunning && !_this->m_fOptionsOpen)
                        {
                            SetWindowPos(hwnd, HWND_TOP, 0, 0, 100, 100, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                        }
                        if (_this->m_opts->m_ViewOnly)
                            return 0;
                        _this->m_keymap->ReleaseAllKeys(_this);
                        //adzm 2010-09
                        _this->FlushWriteQueue(true, 5);
                        /*
                        _this->SendKeyEvent(XK_Alt_L,     false);
                        _this->SendKeyEvent(XK_Control_L, false);
                        _this->SendKeyEvent(XK_Shift_L,   false);
                        _this->SendKeyEvent(XK_Alt_R,     false);
                        _this->SendKeyEvent(XK_Control_R, false);
                        _this->SendKeyEvent(XK_Shift_R,   false);
                        */
                        return DefWindowProc(hwnd, iMsg, wParam, lParam);


                    case WM_CLOSE: {
                        vnclog.Print(2, _T("Viewer close (session %p, automatic %d, retries %llu, running %d, reconnect %d)\n"),
                                     _this, lParam != 0, (unsigned long long)wParam, _this->m_running, _this->m_autoReconnect);
                        if (wParam == 0 && lParam == 0)
                        {
                            MRU* m_pMRUxy;
                            m_pMRUxy = new MRU(SESSION_MRU_KEY_NAME, 98);
                            RECT rect;
                            if (GetWindowRect(hwnd, &rect) != 0 && !IsIconic(hwnd))
                            {
                                if (_this->m_opts->m_SavePos && !_this->m_opts->m_SaveSize)
                                    m_pMRUxy->SetPos(_this->m_host, rect.left, rect.top, 0, 0);
                                if (_this->m_opts->m_SavePos && _this->m_opts->m_SaveSize)
                                    m_pMRUxy->SetPos(_this->m_host, rect.left, rect.top, rect.right - rect.left,
                                                     rect.bottom - rect.top);
                            }
                            if (m_pMRUxy)
                                delete m_pMRUxy;
                        }
                        _this->m_keepalive_timer = 0;
                        // April 8 2008 jdp
                        static bool boxopen = false;
                        if (boxopen)
                            return 0;
                        if (lParam == 0 && !_this->m_bKillThread)
                        {
                            if (_this->m_opts->m_fExitCheck) //PGM @ Advantig
                            {                                //PGM @ Advantig
                                boxopen = true;
                                if (MessageBox(hwnd, sz_L75, sz_L76,
                                               MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND | MB_TOPMOST | MB_SYSTEMMODAL) == IDNO)
                                {
                                    boxopen = false;
                                    return 0;
                                }
                            } // PGM @ Advantig.com
                            boxopen = false;
                            _this->m_bClosedByUser = true;
                        }
                        if (_this->m_pFileTransfer->m_fFileTransferRunning)
                        {
                            if (_this->m_bKillThread)
                            {
                                ::SendMessage(_this->m_pFileTransfer->hWnd, WM_COMMAND, IDCANCEL, 0);
                                return 0;
                            }
                            _this->m_pFileTransfer->ShowFileTransferWindow(true);
                            yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L85, sz_L88, MB_ICONSTOP);
                            return 0;
                        }

                        // sf@2002 - Do not close UltraVNC Viewer if the Text Chat GUI is open !
                        if (_this->m_pTextChat->m_fTextChatRunning)
                        {
                            if (_this->m_bKillThread)
                            {
                                _this->m_pTextChat->KillDialog();
                                return 0;
                            }

                            _this->m_pTextChat->ShowChatWindow(true);
                            yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L86, sz_L88, MB_ICONSTOP);
                            return 0;
                        }

                        if (_this->m_fOptionsOpen)
                        {
                            yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L87, sz_L88, MB_ICONSTOP);
                            return 0;
                        }

                        // sf@2007 - Autoreconnect
                        // If wParam == 0 then the close is "normal" and presumably wanted by the user
                        if ((_this->m_autoReconnect == 0) || (wParam == 0))
                        {
                            _this->m_autoReconnect = 0; // Forbid autoreconnect when the CLOSE order comes from the user

                            // 8 April 2008 jdp hide window while shutting down
                            ::ShowWindow(hwnd, SW_HIDE);
                            //make sure reconnecthread is closed before closing mother
                            _this->forcedexit = true;
                            if (_this->rcth)
                            {
                                WaitForSingleObject(_this->rcth, 10000);
                                CloseHandle(_this->rcth);
                            }
                            _this->rcth = nullptr;
                            // Close the worker thread
                            _this->KillThread();

                            DestroyWindow(_this->m_hwndTB);
                            DestroyWindow(_this->m_TrafficMonitor);
                            DestroyWindow(_this->m_logo_wnd);
                            DestroyWindow(_this->m_button_wnd);
                            //						DestroyWindow(_this->m_hwndTBwin);
                            DestroyWindow(_this->m_hwndcn);
                            DestroyWindow(hwnd);
                        }
                        else // Autoreconnect allowed - We only suspend the working thread then reconnect a few seconds later
                        {
                            char temp[10];
                            wchar_t wtext[150];
                            _itoa(wParam, temp, 10);
                            _snwprintf_s(wtext, 150, _TRUNCATE, L"UltraVNC Viewer - Connection dropped, trying to reconnect (%hs)",
                                         temp);
                            SetWindowTextW(_this->m_hwndMain, wtext);
                            _this->m_opts->m_NoStatus = true;
                            _this->SuspendThread();
                            //_this->Reconnect()
                            DWORD dw;
                            //Give time to close reconnect thread
                            Sleep(1000);
                            //should never happen, but jjust in case, make sure no 2 are runnning
                            if (_this->rcth)
                            {
                                DWORD dwWaitResult = WaitForSingleObject(_this->rcth, 1000);
                                switch (dwWaitResult)
                                {
                                case WAIT_OBJECT_0:
                                    CloseHandle(_this->rcth);
                                    _this->rcth = nullptr;
                                    _this->rcth = CreateThread(nullptr, 0, ReconnectThreadProc, _this, 0, &dw);
                                    break;
                                case WAIT_TIMEOUT:
                                    //reconnect still running, doubble call ignore
                                    break;
                                }
                            }
                            else
                                _this->rcth = CreateThread(nullptr, 0, ReconnectThreadProc, _this, 0, &dw);
                        }
                        return 0;
                    }

                    // adzm - 2010-07 - Extended clipboard
                    case WM_INITMENUPOPUP: {
                        _this->UpdateMenuItems();
                        break;
                    }

                    case WM_DESTROY: {
                        if (_this->m_waitingOnEmulateTimer)
                        {
                            KillTimer(_this->m_hwndcn, _this->m_emulate3ButtonsTimer);
                            _this->m_waitingOnEmulateTimer = false;
                        }
                        // adzm - 2010-07 - Extended clipboard

                        if (_this->m_hPopupMenuClipboard)
                        {
                            DestroyMenu(_this->m_hPopupMenuClipboard);
                            _this->m_hPopupMenuClipboard = nullptr;
                        }

                        if (_this->m_hPopupMenuDisplay)
                        {
                            DestroyMenu(_this->m_hPopupMenuDisplay);
                            _this->m_hPopupMenuDisplay = nullptr;
                        }

                        if (_this->m_hPopupMenuKeyboard)
                        {
                            DestroyMenu(_this->m_hPopupMenuKeyboard);
                            _this->m_hPopupMenuKeyboard = nullptr;
                        }

                        if (_this->m_hPopupMenuClipboardFormats)
                        {
                            DestroyMenu(_this->m_hPopupMenuClipboardFormats);
                            _this->m_hPopupMenuClipboardFormats = nullptr;
                        }

                        //						if (_this->m_FTtimer != 0)
                        //						{
                        //							KillTimer(hwnd, _this->m_FTtimer);
                        //							_this->m_FTtimer = 0;
                        //						}

                        //_this->m_hwnd = 0;
                        // We are currently in the main thread.
                        // The worker thread should be about to finish if
                        // it hasn't already. Wait for it.
                        try
                        {
                            void* p;
                            _this->join(&p); // After joining, _this is no longer valid
                        }
                        catch (omni_thread_invalid&)
                        {
                        }

                        //PostQuitMessage(0);
                        return 0;
                    }
                        // Verify
                        // Possible not needed as clientwindow receive inout

                    case WM_KEYDOWN:
                    case WM_KEYUP:
                    case WM_SYSKEYDOWN:
                    case WM_SYSKEYUP: {
                        if (!_this->m_running)
                            return 0;
                        if (_this->m_opts->m_ViewOnly)
                            return 0;
                        _this->ProcessKeyEvent((int)wParam, (DWORD)lParam);
                        //adzm 2010-09
                        _this->FlushWriteQueue(true, 5);
                        return 0;
                    }

                    case WM_DEADCHAR:
                    case WM_SYSDEADCHAR:
                        return 0;

                    case WM_WINDOWPOSCHANGED:
                    case WM_SIZE: {
                        // Calculate window dimensions
                        RECT rect;
                        RECT Rtb;
                        GetWindowRect(hwnd, &rect);
                        _this->m_winwidth = rect.right - rect.left;
                        _this->m_winheight = rect.bottom - rect.top;

                        _this->ResizeToolbar(Rtb);

                        _this->AddRemoveScrollbars(hwnd, Rtb);

                        if (_this->m_opts->m_Directx)
                        { // full-screen mode
                            GetClientRect(hwnd, &rect);
                            _this->m_cliwidth = rect.right - rect.left;
                            _this->m_cliheight = (int)(rect.bottom - rect.top);

                            if (_this->m_opts->m_ShowToolbar)
                                SetWindowPos(_this->m_hwndcn, _this->m_hwndTBwin, 0, _this->m_TBr.bottom, _this->m_cliwidth,
                                             _this->m_cliheight - _this->m_TBr.bottom, SWP_SHOWWINDOW);
                            else
                                SetWindowPos(_this->m_hwndcn, _this->m_hwndTBwin, 0, 0, _this->m_cliwidth, _this->m_cliheight,
                                             SWP_SHOWWINDOW);
                            InvalidateRect(_this->m_hwndcn, &rect, false);
                        }
                        else
                        {
                            GetClientRect(hwnd, &rect);
                            int uni_screenWidth = _this->m_si.framebufferWidth;
                            int uni_screenHeight = _this->m_si.framebufferHeight;

                            _this->m_cliwidth =
                                min((int)(rect.right - rect.left),
                                    (int)(uni_screenWidth * _this->m_opts->m_scale_num / _this->m_opts->m_scale_den));
                            if (_this->m_opts->m_ShowToolbar)
                                _this->m_cliheight =
                                    min((int)rect.bottom - rect.top,
                                        (int)uni_screenHeight * _this->m_opts->m_scale_num / _this->m_opts->m_scale_den +
                                            _this->m_TBr.bottom);
                            else
                                _this->m_cliheight =
                                    min((int)(rect.bottom - rect.top),
                                        (int)(uni_screenHeight * _this->m_opts->m_scale_num / _this->m_opts->m_scale_den));

                            _this->m_hScrollMax =
                                (int)_this->m_si.framebufferWidth * _this->m_opts->m_scale_num / _this->m_opts->m_scale_den;
                            if (_this->m_opts->m_ShowToolbar)
                                _this->m_vScrollMax =
                                    (int)(_this->m_si.framebufferHeight * _this->m_opts->m_scale_num / _this->m_opts->m_scale_den) +
                                    _this->m_TBr.bottom;
                            else
                                _this->m_vScrollMax =
                                    (int)(_this->m_si.framebufferHeight * _this->m_opts->m_scale_num / _this->m_opts->m_scale_den);


                            int newhpos, newvpos;
                            newhpos = maximum(0, min(_this->m_hScrollPos, _this->m_hScrollMax - maximum(_this->m_cliwidth, 0)));
                            newvpos = maximum(0, min(_this->m_vScrollPos, _this->m_vScrollMax - maximum(_this->m_cliheight, 0)));

                            ScrollWindowEx(_this->m_hwndcn, _this->m_hScrollPos - newhpos, _this->m_vScrollPos - newvpos, nullptr,
                                           &rect, nullptr, nullptr, SW_INVALIDATE);

                            _this->m_hScrollPos = newhpos;
                            _this->m_vScrollPos = newvpos;
                            _this->UpdateScrollbars();
                            _this->Scrollbar_RecalculateSize(hwnd);
                        }
                        if (wParam == SIZE_MAXIMIZED && _this->InFullScreenMode() == FALSE)
                            SendMessage(hwnd, WM_SYSCOMMAND, SC_MAXIMIZE, 0);
                        break;
                    }

                    case WM_HSCROLL: {
                        int dx = 0;
                        int pos = HIWORD(wParam);
                        switch (LOWORD(wParam))
                        {
                        case SB_LINEUP:
                            dx = -2;
                            break;
                        case SB_LINEDOWN:
                            dx = 2;
                            break;
                        case SB_PAGEUP:
                            dx = _this->m_cliwidth * -1 / 4;
                            break;
                        case SB_PAGEDOWN:
                            dx = _this->m_cliwidth * 1 / 4;
                            break;
                        case SB_THUMBPOSITION:
                            dx = pos - _this->m_hScrollPos;
                        case SB_THUMBTRACK:
                            dx = pos - _this->m_hScrollPos;
                        }
                        _this->ScrollScreen(dx, 0);

                        return 0;
                    }

                    case WM_VSCROLL: {
                        int dy = 0;
                        int pos = HIWORD(wParam);
                        switch (LOWORD(wParam))
                        {
                        case SB_LINEUP:
                            dy = -2;
                            break;
                        case SB_LINEDOWN:
                            dy = 2;
                            break;
                        case SB_PAGEUP:
                            dy = _this->m_cliheight * -1 / 4;
                            break;
                        case SB_PAGEDOWN:
                            dy = _this->m_cliheight * 1 / 4;
                            break;
                        case SB_THUMBPOSITION:
                            dy = pos - _this->m_vScrollPos;
                        case SB_THUMBTRACK:
                            dy = pos - _this->m_vScrollPos;
                        }
                        _this->ScrollScreen(0, dy);

                        return 0;
                    }

                        // RealVNC 335 method
                    case WM_MOUSEWHEEL:
                        if (!_this->m_opts->m_ViewOnly)
                        {
                            _this->ProcessMouseWheel(rfbWheelVertical, GET_WHEEL_DELTA_WPARAM(wParam));
                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);
                        }
                        return 0;

                        // UltraVNC horizontal wheel
                    case WM_MOUSEHWHEEL:
                        if (!_this->m_opts->m_ViewOnly)
                        {
                            _this->ProcessMouseWheel(rfbWheelHorizontal, GET_WHEEL_DELTA_WPARAM(wParam));
                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);
                        }
                        return 0;

                    //Added by: Lars Werner (http://lars.werner.no) - These is the custom messages from the TitleBar
                    case tbWM_CLOSE:
                        SendMessage(_this->m_hwndMain, WM_CLOSE, nullptr, 0);
                        return 0;

                    case tbWM_MINIMIZE:
                        _this->SetDormant(true);
                        _this->tbWM_Set = true;
                        ;
                        GetWindowRect(_this->m_hwndMain, &_this->tbWM_rect);
                        ShowWindow(_this->m_hwndMain, SW_MINIMIZE);
                        return 0;

                    case tbWM_MAXIMIZE:
                        _this->SetFullScreenMode(FALSE);
                        _this->restoreScreenPosition();
                        return 0;

                    case tbWM_FITSCREEN:
                        _this->m_opts->m_Directx = !_this->m_opts->m_showExtend;
                        _this->m_pendingFormatChange = true;
                        InvalidateRect(hwnd, nullptr, TRUE);
                        _this->RealiseFullScreenMode();
                        return 0;

                    case tbWM_NOSCALE:
                        _this->m_opts->m_Directx = false;
                        _this->m_pendingFormatChange = true;
                        InvalidateRect(hwnd, nullptr, TRUE);
                        _this->RealiseFullScreenMode();
                        return 0;

                    case tbWM_SWITCHMONITOR:
                        SendMessage(hwnd, WM_SYSCOMMAND, (WPARAM)ID_DESKTOP, (LPARAM)0);
                        return 0;

                    case tbWM_CHAT:
                        if (_this->m_pTextChat->m_fTextChatRunning)
                        {
                            _this->m_pTextChat->ShowChatWindow(true);
                        }
                        else
                            SendMessage(hwnd, WM_SYSCOMMAND, (WPARAM)ID_TEXTCHAT, (LPARAM)0);
                        return 0;

                    case tbWM_FT:
                        if (_this->m_pFileTransfer->m_fFileTransferRunning)
                        {
                            _this->m_pFileTransfer->ShowFileTransferWindow(true);
                        }
                        else
                            SendMessage(hwnd, WM_SYSCOMMAND, (WPARAM)ID_FILETRANSFER, (LPARAM)0);
                        return 0;

                    case tbWM_PHOTO: {
                        Snapshot snapshot;
                        if (snapshot.SaveJpeg(_this->m_membitmap, _this->m_opts->m_document_folder, _this->m_opts->m_prefix,
                                              _this->m_opts->m_imageFormat,
                                              _this->m_serverName[0] ? _this->m_serverName : _this->m_host))
                        {
                            _tcscpy_s(_this->m_opts->m_document_folder, snapshot.getFolder());
                            _tcscpy_s(_this->m_opts->m_prefix, snapshot.getPrefix());
                            vnclog.Print(2, _T("Snapshot saved: %s\n"), snapshot.getSavedPath());
                        }
                        else if (*snapshot.getError())
                        {
                            vnclog.Print(0, _T("Snapshot failed: %s\n"), snapshot.getError());
                            MessageBoxW(hwnd, snapshot.getError(), ViewerText(IDS_N5).c_str(), MB_OK | MB_ICONERROR);
                        }
                    }
                        return 0;

                    } // end of iMsg switch

                    //return DefWindowProc(hwnd, iMsg, wParam, lParam);

                    // Process asynchronous File Transfer in this thread
                    if ((iMsg == FileTransferSendPacketMessage) && (_this->m_pFileTransfer != nullptr))
                    {
                        if (LOWORD(wParam) == 0)
                        {
                            _this->m_pFileTransfer->SendFileChunk();
                        }
                        else
                            _this->m_pFileTransfer->ProcessFileTransferMsg();
                        return 0;
                    }
                    if ((iMsg == PrintJobReceivedMessage) && (_this->m_pFileTransfer != nullptr))
                    {
                        _this->m_pFileTransfer->PrintPendingJob();
                        return 0;
                    }
                    // 24 March 2008 jdp
                    if (iMsg == RebuildToolbarMessage)
                    {
                        if (_this->m_opts->m_ShowToolbar)
                        {
                            _this->RebuildToolbar(hwnd);
                            SendMessage(hwnd, WM_SIZE, (WPARAM)ID_DINPUT, (LPARAM)0);
                        }
                    }
                    return DefWindowProc(hwnd, iMsg, wParam, lParam);
                    // We know about an unused variable here.
#pragma warning(disable : 4101)
                }

                //
                //
                //
                LRESULT CALLBACK ClientConnection::WndProcTBwin(HWND hwnd, UINT iMsg, WPARAM wParam, LPARAM lParam)
                {
                    ClientConnection* _this = helper::SafeGetWindowUserData<ClientConnection>(hwnd);

                    if (_this == nullptr)
                        return DefWindowProc(hwnd, iMsg, wParam, lParam);

                    HWND parent;
                    if (_this->m_opts->m_ShowToolbar == true)
                    {
                        parent = _this->m_hwndMain;
                        switch (iMsg)
                        {
                        case WM_PAINT: {
                            if (_this->m_logo_wnd)
                            {
                                /*HDC hdcX,hdcBits;
                                hdcX = GetDC(_this->m_logo_wnd);
                                hdcBits = CreateCompatibleDC(hdcX);
                                SelectObject(hdcBits,_this->m_logo_min);
                                BitBlt(hdcX,0,0,70,28,hdcBits,0,0,SRCCOPY);
                                DeleteDC(hdcBits);
                                ReleaseDC(_this->m_logo_wnd,hdcX);*/
                                UpdateWindow(_this->m_logo_wnd);
                            }
                            break;
                        }

                        case WM_COMMAND:
                            if (LOWORD(wParam) == ID_BUTTON_INFO)
                            {
                                if (IsWindow(_this->m_hwndStatus))
                                {
                                    if (_this->m_hwndStatus)
                                        SetForegroundWindow(_this->m_hwndStatus);
                                    if (_this->m_hwndStatus)
                                        ShowWindow(_this->m_hwndStatus, SW_NORMAL);
                                }
                                else
                                {
                                    SECURITY_ATTRIBUTES lpSec;
                                    DWORD threadID;
                                    if (_this->m_statusThread)
                                        CloseHandle(_this->m_statusThread);
                                    _this->m_statusThread = nullptr;
                                    _this->m_statusThread =
                                        CreateThread(nullptr, 0, (LPTHREAD_START_ROUTINE)ClientConnection::GTGBS_ShowStatusWindow,
                                                     (LPVOID)_this, 0, &threadID);
                                }
                                return 0;
                            }
                            if (LOWORD(wParam) == 9998)
                            {
                                vnclog.Print(0, _T("CLICKK %d\n"), HIWORD(wParam));
                                switch (HIWORD(wParam))
                                {
                                case 0: {
                                    int port;
                                    TCHAR fulldisplay[256];
                                    TCHAR display[256];
                                    GetDlgItemText(hwnd, 9999, display, 256);
                                    _tcscpy_s(fulldisplay, display);
                                    vnclog.Print(0, _T("CLICKK %s\n"), fulldisplay);
                                    ParseDisplay(fulldisplay, display, 256, &port);
                                    if (_tcscmp(display, _T("ID")) == 0)
                                    {
                                        return TRUE;
                                    }
                                    _this->m_pApp->NewConnection(false, display, port);
                                }
                                }
                                break;
                            }

                            if (LOWORD(wParam) == ID_BUTTON_SEP)
                            {
                                UINT Key;
                                //_this->SendKeyEvent(XK_Execute,     true);
                                //_this->SendKeyEvent(XK_Execute,     false);
                                Key = DialogBox(m_hInstResDLL, MAKEINTRESOURCE(IDD_CUSTUM_KEY), nullptr,
                                                (DLGPROC)ClientConnection::GTGBS_SendCustomKey_proc);
                                if (Key > 0)
                                {
                                    vnclog.Print(0, _T("START Send Custom Key %d\n"), Key);
                                    if ((Key & KEYMAP_LALT_FLAG) == KEYMAP_LALT_FLAG)
                                    {
                                        _this->SendKeyEvent(XK_Alt_L, true);
                                        _this->SendKeyEvent(Key ^ KEYMAP_LALT_FLAG, true);
                                        _this->SendKeyEvent(Key ^ KEYMAP_LALT_FLAG, false);
                                        _this->SendKeyEvent(XK_Alt_L, false);
                                    }
                                    else if ((Key & KEYMAP_RALT_FLAG) == KEYMAP_RALT_FLAG)
                                    {
                                        _this->SendKeyEvent(XK_Alt_R, true);
                                        _this->SendKeyEvent(XK_Control_R, true);
                                        _this->SendKeyEvent(Key ^ KEYMAP_RALT_FLAG, true);
                                        _this->SendKeyEvent(Key ^ KEYMAP_RALT_FLAG, false);
                                        _this->SendKeyEvent(XK_Alt_R, false);
                                        _this->SendKeyEvent(XK_Control_R, false);
                                    }
                                    else if ((Key & KEYMAP_RCONTROL_FLAG) == KEYMAP_RCONTROL_FLAG)
                                    {
                                        _this->SendKeyEvent(XK_Control_R, true);
                                        _this->SendKeyEvent(Key ^ KEYMAP_RCONTROL_FLAG, true);
                                        _this->SendKeyEvent(Key ^ KEYMAP_RCONTROL_FLAG, false);
                                        _this->SendKeyEvent(XK_Control_R, false);
                                    }
                                    else
                                    {
                                        _this->SendKeyEvent(Key, true);
                                        _this->SendKeyEvent(Key, false);
                                    }

                                    //adzm 2010-09
                                    _this->FlushWriteQueue(true, 5);

                                    vnclog.Print(0, _T("END   Send Custom Key %d\n"), Key);
                                }
                                SetForegroundWindow(_this->m_hwndcn);

                                return 0;
                            }

                            if (LOWORD(wParam) == ID_BUTTON_END)
                            {
                                SendMessage(parent, WM_CLOSE, (WPARAM)0, (LPARAM)0);
                                return 0;
                            }

                            if (LOWORD(wParam) == ID_BUTTON_TYPECLIP)
                            {
                                SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_CONN_TYPECLIPBOARD, (LPARAM)0);
                                return 0;
                            }

                            if (LOWORD(wParam) == ID_BUTTON_CAD)
                            {
                                SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_CONN_CTLALTDEL, (LPARAM)0);
                                return 0;
                            }

                            if (LOWORD(wParam) == ID_BUTTON_FULLSCREEN)
                            {
                                SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_FULLSCREEN, (LPARAM)0);
                                return 0;
                            }

                            if (LOWORD(wParam) == ID_BUTTON_FTRANS)
                            {
                                if (_this->m_pFileTransfer->m_fFileTransferRunning)
                                {
                                    _this->m_pFileTransfer->ShowFileTransferWindow(true);
                                }
                                else
                                    SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_FILETRANSFER, (LPARAM)0);
                                return 0;
                            }

                            if (LOWORD(wParam) == ID_BUTTON_DBUTTON)
                            {
                                SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_DBUTTON, (LPARAM)0);
                                return 0;
                            }

                            if (LOWORD(wParam) == ID_BUTTON_SW)
                            {
                                SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_SW, (LPARAM)0);
                                return 0;
                            }

                            if (LOWORD(wParam) == ID_BUTTON_DESKTOP)
                            {
                                SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_DESKTOP, (LPARAM)0);
                                return 0;
                            }

                            if (LOWORD(wParam) == ID_BUTTON_TEXTCHAT)
                            {
                                if (_this->m_pTextChat->m_fTextChatRunning)
                                {
                                    _this->m_pTextChat->ShowChatWindow(true);
                                }
                                else
                                    SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_TEXTCHAT, (LPARAM)0);
                                return 0;
                            }

                            if (LOWORD(wParam) == ID_BUTTON_DINPUT)
                            {
                                if (_this->m_remote_mouse_disable)
                                {
                                    _this->m_remote_mouse_disable = false;
                                    SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_INPUT, (LPARAM)0);
                                    SendMessage(parent, WM_SIZE, (WPARAM)ID_DINPUT, (LPARAM)0);
                                }
                                else
                                {
                                    _this->m_remote_mouse_disable = true;
                                    SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_DINPUT, (LPARAM)0);
                                    SendMessage(parent, WM_SIZE, (WPARAM)ID_DINPUT, (LPARAM)0);
                                }
                                return 0;
                            }

                            if (LOWORD(wParam) == ID_BUTTON_PROPERTIES)
                            {
                                SendMessage(parent, WM_SYSCOMMAND, (WPARAM)IDC_OPTIONBUTTON, (LPARAM)0);
                                return 0;
                            }

                            if (LOWORD(wParam) == ID_BUTTON_REFRESH)
                            {
                                SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_REQUEST_REFRESH, (LPARAM)0);
                                return 0;
                            }

                            if (LOWORD(wParam) == ID_BUTTON_STRG_ESC)
                            {
                                SendMessage(parent, WM_SYSCOMMAND, (WPARAM)ID_CONN_CTLESC, (LPARAM)0);
                                return 0;
                            }
                        }
                    }
                    return DefWindowProc(hwnd, iMsg, wParam, lParam);
                }



                static bool mouse_enable = true;
                //
                //
                //
                LRESULT CALLBACK ClientConnection::WndProchwnd(HWND hwnd, UINT iMsg, WPARAM wParam, LPARAM lParam)
                {
                    //	HWND parent;
                    ClientConnection* _this = helper::SafeGetWindowUserData<ClientConnection>(hwnd);

                    if (_this == nullptr && iMsg != WM_CREATE)
                        return DefWindowProc(hwnd, iMsg, wParam, lParam);
                    switch (iMsg)
                    {
                    case WM_CREATE:
                        _this = (ClientConnection*)((CREATESTRUCT*)lParam)->lpCreateParams;
                        if (_this == nullptr)
                            return 0;
                        return 0;

                    case WM_REQUESTUPDATE:
                        //_this->DoBlit();
                        //_this->SendAppropriateFramebufferUpdateRequest();
                        _this->HandleFramebufferUpdateRequest(wParam, lParam);
                        return 0;

                    case WM_UPDATEREMOTECLIPBOARDCAPS:
                        //adzm 2010-09
                        _this->UpdateRemoteClipboardCaps();
                        return 0;
                    case WM_UPDATEREMOTECLIPBOARD:
                        if (!_this->HandlePasteRequest((CARD32)wParam))
                            _this->UpdateRemoteClipboard(wParam);
                        return 0;
                    case WM_REQUESTREMOTECLIPBOARD:
                        _this->RequestRemoteClipboard((CARD32)wParam, true);
                        return 0;
                    case WM_RETRYCLIPBOARD:
                        _this->RetryClipboard();
                        return 0;

                    case WM_HIGHRESOLUTIONWHEEL:
                        _this->SetWheelSupport(wParam, lParam != 0);
                        return 0;

                    case WM_NOTIFYPLUGINSTREAMING:
                        // adzm 2010-09 - Notify streaming DSM plugin support
                        _this->NotifyPluginStreamingSupport();
                        return 0;

                    case WM_PAINT:
                        paintbuzy = true;
                        _this->DoBlit();
                        paintbuzy = false;
                        return 0;

                    case WM_SENDKEEPALIVE:
                        // adzm 2010-09
                        _this->Internal_SendKeepAlive(wParam == 1);
                        return 0;

                    case WM_TIMER:
                        if (wParam == ContentPasteTimer)
                        {
                            _this->OnContentPasteTimeout();
                            return 0;
                        }
                        if (wParam == ClipboardRetryTimer)
                        {
                            _this->RetryClipboard();
                            return 0;
                        }
                        if (wParam == IDT_RECORD_TIMER)
                        {
                            _this->CaptureRecordFrame();
                            return 0;
                        }
                        if (wParam != 0 && _this->m_running && !_this->m_pFileTransfer->m_fFileTransferRunning)
                        {
                            if (wParam == _this->m_emulate3ButtonsTimer)
                            {
                                _this->SubProcessPointerEvent(_this->m_emulateButtonPressedX, _this->m_emulateButtonPressedY,
                                                              _this->m_emulateKeyFlags);
                                //adzm 2010-09
                                _this->FlushWriteQueue(true, 5);
                                KillTimer(_this->m_hwndcn, _this->m_emulate3ButtonsTimer);
                                _this->m_waitingOnEmulateTimer = false;
                            }
                            else if (wParam == _this->m_keepalive_timer)
                            {
                                // adzm 2009-08-02
                                _this->SendKeepAlive(false, true);
                            }
                            else if (wParam == _this->m_flushMouseMoveTimer)
                            {
                                // adzm 2010-09
                                if (_this->FlushThrottledMouseMove())
                                {
                                    _this->FlushWriteQueue();
                                }
                            }
                            else if (wParam == _this->m_idle_timer)
                            {
                                if (_this->m_idle_time < 60000)
                                    SetTimer(_this->m_hwndcn, 1013, 5000, nullptr);
                                else
                                    PostMessage(_this->m_hwndMain, WM_CLOSE, 0, 0);
                            }
                            else if (wParam == 1013)
                            {
                                _this->SetDormant(2);
                            }
                            else if (wParam == _this->m_fullupdate_timer)
                            {
                                _this->HandleFramebufferUpdateRequest(0x00000000, 0x00000000);
                            }
#ifdef _Gii
                            else if (wParam == TOUCH_REGISTER_TIMER)
                            {
                                bool ret = RegisterTouchWindow(hwnd, 0);
                                DWORD err = GetLastError();
#ifdef _DEBUG
                                wchar_t szText[256];
                                if (ret != 0)
                                {
                                    _snwprintf_s(szText, 256, _TRUNCATE, L"RegisterTouchWindow Success \n");
                                }
                                else
                                {
                                    _snwprintf_s(szText, 256, _TRUNCATE, L"RegisterTouchWindow Failed with error code = %lu \n",
                                                 err);
                                }
                                OutputDebugStringW(szText);
#endif
                                Sleep(10);
                                KillTimer(hwnd, TOUCH_REGISTER_TIMER);
                            }
                            else if (wParam == TOUCH_SLEEP_TIMER)
                            {
                                KillTimer(hwnd, TOUCH_SLEEP_TIMER);
                                mouse_enable = true;
                            }
#endif
                        }
                        return 0;

                    case WM_LBUTTONDOWN:
                    case WM_LBUTTONUP:
                        if (_this->m_SWselect)
                        {
                            _this->m_SWpoint.x = LOWORD(lParam);
                            _this->m_SWpoint.y = HIWORD(lParam);
                            _this->SendSW(_this->m_SWpoint.x, _this->m_SWpoint.y);
                            _this->processIdleTimer(hwnd);
                            return 0;
                        }
                    case WM_MBUTTONDOWN:
                    case WM_MBUTTONUP:
                    case WM_RBUTTONDOWN:
                    case WM_RBUTTONUP:
                    case WM_MOUSEMOVE: {
                        _this->processIdleTimer(hwnd);
                        if (iMsg != WM_MOUSEMOVE)
                            _this->CancelContentPaste();
                        if (_this->m_SWselect)
                        {
                            return 0;
                        }
                        if (!_this->m_running)
                            return 0;
                        //					if (GetFocus() != hwnd) return 0;
                        //					if (GetFocus() != _this->m_hwnd) return 0;
                        if (GetFocus() != _this->m_hwndMain)
                            return 0;
                        int x = LOWORD(lParam);
                        int y = HIWORD(lParam);
                        wParam = MAKEWPARAM(LOWORD(wParam), 0);
                        if (_this->InFullScreenMode())
                        {
                            if (_this->BumpScroll(x, y))
                                return 0;
                        }
                        if (_this->m_opts->m_ViewOnly)
                            return 0;
#ifdef _Gii
                        //Filter touch/pen events
                        if (_this->mytouch->TouchActivated() == true)
                        {
                            if (IsPenEvent(GetMessageExtraInfo()) || IsTouchEvent(GetMessageExtraInfo()))
                            {
                                //ignore mouse events.
                                return 0;
                            }
                        }
                        if (mouse_enable != true)
                            return 0;
#endif
                        //adzm 2010-09
                        if (_this->ProcessPointerEvent(x, y, wParam, iMsg))
                        {
                            _this->FlushWriteQueue(true, 5);
                        }
                        return 0;
                    }
                    case WM_XBUTTONDOWN:
                    case WM_XBUTTONDBLCLK:
                    case WM_XBUTTONUP: {
                        _this->processIdleTimer(hwnd);
                        if (_this->m_SWselect)
                        {
                            return TRUE;
                        }
                        if (!_this->m_running)
                            return TRUE;
                        if (GetFocus() != _this->m_hwndMain)
                            return TRUE;
                        int x = LOWORD(lParam);
                        int y = HIWORD(lParam);
                        wParam = MAKEWPARAM(LOWORD(wParam), 0);
                        if (_this->InFullScreenMode())
                        {
                            if (_this->BumpScroll(x, y))
                                return TRUE;
                        }
                        if (_this->m_opts->m_ViewOnly)
                            return TRUE;
                        if (_this->ProcessPointerEvent(x, y, wParam, iMsg))
                        {
                            _this->FlushWriteQueue(true, 5);
                        }
                        return TRUE;
                    }
#ifdef _Gii
                    case WM_TOUCH:
                        //view_only is also for the touch
                        SetTimer(hwnd, TOUCH_SLEEP_TIMER, 1000, nullptr);
                        mouse_enable = false;
                        if (_this->m_opts->m_ViewOnly)
                            return 0;
                        _this->mytouch->OnTouch(hwnd, wParam, lParam);
                        return 0;
#endif
                    case WM_KEYDOWN:
                    case WM_KEYUP:
                    case WM_SYSKEYDOWN:
                    case WM_SYSKEYUP: {
                        _this->processIdleTimer(hwnd);
                        if (!_this->m_running)
                            return 0;
                        if (_this->m_opts->m_ViewOnly)
                            return 0;
                        _this->ProcessKeyEvent((int)wParam, (DWORD)lParam);
                        //adzm 2010-09
                        _this->FlushWriteQueue(true, 5);
                        return 0;
                    }

                    case WM_CHAR:
                    case WM_SYSCHAR:
                    case WM_DEADCHAR:
                    case WM_SYSDEADCHAR:
                        return 0;

                    case WM_SETFOCUS:
                        if (_this->InFullScreenMode())
                        {
                            //HWND handleW1 = FindWindow("Shell_traywnd", "");
                            //SetWindowPos(handleW1, 0, 0, 0, 0, 0, 128);
                            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 100, 100, SWP_NOMOVE | SWP_NOSIZE);
                        }
                        _this->m_keymap->Reset();
                        return 0;

                        // Cacnel modifiers when we lose focus
                    case WM_KILLFOCUS:
                        _this->CancelContentPaste();
                        _this->m_eatPasteKey = false;
                        if (_this->m_pFileTransfer)
                            _this->m_pFileTransfer->pasteKeySequence = 0;
                        {
                            if (!_this->m_running)
                                return 0;
                            if (_this->InFullScreenMode())
                                SetWindowPos(hwnd, HWND_TOP, 0, 0, 100, 100, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                            if (_this->m_opts->m_ViewOnly)
                                return 0;
                            _this->m_keymap->ReleaseAllKeys(_this);
                            //adzm 2010-09
                            _this->FlushWriteQueue(true, 5);
                            /*
                            vnclog.Print(6, _T("Losing focus - cancelling modifiers\n"));
                            _this->SendKeyEvent(XK_Alt_L,     false);
                            _this->SendKeyEvent(XK_Control_L, false);
                            _this->SendKeyEvent(XK_Shift_L,   false);
                            _this->SendKeyEvent(XK_Alt_R,     false);
                            _this->SendKeyEvent(XK_Control_R, false);
                            _this->SendKeyEvent(XK_Shift_R,   false);
                            */
                            return 0;
                        }

                    case WM_CLOSE: {
                        // April 8 2008 jdp
                        static bool boxopen = false;
                        if (boxopen)
                            return 0;
                        if (lParam == 0)
                        {
                            if (_this->m_opts->m_fExitCheck) //PGM @ Advantig
                            {                                //PGM @ Advantig
                                boxopen = true;
                                if (MessageBox(hwnd, sz_L75, sz_L76,
                                               MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND | MB_TOPMOST | MB_SYSTEMMODAL) == IDNO)
                                {
                                    boxopen = false;
                                    return 0;
                                }
                            } // PGM @ Advantig.com
                            boxopen = false;
                            _this->m_bClosedByUser = true;
                        }
                        // sf@2002 - Do not close UltraVNC Viewer if the File Transfer GUI is open!
                        if (_this->m_pFileTransfer->m_fFileTransferRunning)
                        {
                            _this->m_pFileTransfer->ShowFileTransferWindow(true);
                            yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L85, sz_L88, MB_ICONSTOP);
                            return 0;
                        }

                        // sf@2002 - Do not close UltraVNC Viewer if the Text Chat GUI is open!
                        if (_this->m_pTextChat->m_fTextChatRunning)
                        {
                            _this->m_pTextChat->ShowChatWindow(true);
                            yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L86, sz_L88, MB_ICONSTOP);
                            return 0;
                        }

                        if (_this->m_fOptionsOpen)
                        {
                            yesUVNCMessageBox(m_hInstResDLL, hwnd, sz_L87, sz_L88, MB_ICONSTOP);
                            return 0;
                        }

                        // 8 April 2008 jdp
                        ::ShowWindow(hwnd, SW_HIDE);
                        // Close the worker thread as well
                        _this->KillThread();

                        DestroyWindow(hwnd);
                        return 0;
                    }

                    case WM_DESTROY: {
                        // Stop watching the clipboard (we are a format listener,
                        // not part of the legacy viewer chain)
                        if (hwnd == _this->m_hwndcn)
                        {
                            if (_this->m_pSessionRecorder && _this->m_pSessionRecorder->IsRecording())
                            {
                                KillTimer(_this->m_hwndcn, IDT_RECORD_TIMER);
                                _this->m_pSessionRecorder->Stop();
                                _this->UpdateRecordMenuState(false);
                            }
                            _this->CancelClipboardRetry();
                            BOOL res = RemoveClipboardFormatListener(hwnd);
                            vnclog.Print(6, _T("WndProchwnd RemoveClipboardFormatListener hwnd 0x%08x (%li)\n"), hwnd, res);
                        }
#ifdef _Gii
                        UnregisterTouchWindow(hwnd);
#endif
                        KillTimer(_this->m_hwndcn, _this->m_idle_timer);
                        KillTimer(_this->m_hwndcn, 1013);
                        if (_this->m_waitingOnEmulateTimer)
                        {
                            KillTimer(_this->m_hwndcn, _this->m_emulate3ButtonsTimer);
                            _this->m_waitingOnEmulateTimer = false;
                        }
                        /*
                          _this->m_hwnd = 0;
                          // We are currently in the main thread.
                          // The worker thread should be about to finish if
                          // it hasn't already. Wait for it.
                          try {
                          void *p;
                          _this->join(&p);  // After joining, _this is no longer valid
                          } catch (omni_thread_invalid& e) {
                          // The thread probably hasn't been started yet,
                          }*/

                        return 0;
                    }

                    case WM_QUERYNEWPALETTE: {
                        TempDC hDC(hwnd);

                        // Select and realize hPalette
                        PaletteSelector p(hDC, _this->m_hPalette);
                        InvalidateRect(hwnd, nullptr, FALSE);
                        UpdateWindow(hwnd);
                        return TRUE;
                    }

                    case WM_PALETTECHANGED:
                        // If this application did not change the palette, select
                        // and realize this application's palette
                        if ((HWND)wParam != hwnd)
                        {
                            // Need the window's DC for SelectPalette/RealizePalette
                            TempDC hDC(hwnd);
                            PaletteSelector p(hDC, _this->m_hPalette);
                            // When updating the colors for an inactive window,
                            // UpdateColors can be called because it is faster than
                            // redrawing the client area (even though the results are
                            // not as good)
                            UpdateColors(hDC);
                        }
                        break;

                    case WM_SIZING:
                        return 0;


                    case WM_SETCURSOR: {
                        // if we have the focus, let the cursor change as normal
                        if ((lParam & 0xffff) == HTCLIENT)
                        {
                            HCURSOR h;
                            // Load cursors from main executable, not language DLL
                            extern HINSTANCE hInstance;
                            switch (_this->m_opts->m_localCursor)
                            {
                            case NOCURSOR:
                                h = LoadCursor(hInstance, MAKEINTRESOURCE(IDC_NOCURSOR));
                                break;
                            case NORMALCURSOR:
                                h = LoadCursor(nullptr, IDC_ARROW);
                                break;
                            case DOTCURSOR:
                            default:
                                h = LoadCursor(hInstance, MAKEINTRESOURCE(IDC_DOTCURSOR));
                            }
                            if (_this->m_SWselect)
                                h = LoadCursor(hInstance, MAKEINTRESOURCE(IDC_CURSOR1));
                            SetCursor(h);

                            return 0;
                        }
                        break;
                    }

                    case WM_CLIPBOARDUPDATE:
                        _this->ProcessLocalClipboardChange();
                        return 0;

                    // Modif VNCon MultiView support
                    // Messages used by VNCon - Copyright (C) 2001-2003 - Alastair Burr
                    case WM_GETSCALING: {
                        WPARAM wPar;
                        wPar = MAKEWPARAM(_this->m_hScrollMax, _this->m_vScrollMax);
                        SendMessage((HWND)wParam, WM_GETSCALING, wPar, lParam);
                        return TRUE;
                    }

                    case WM_SETSCALING: {
                        _this->m_opts->m_scaling = true;
                        _this->m_opts->m_scale_num = wParam;
                        _this->m_opts->m_scale_den = lParam;
                        if (_this->m_opts->m_scale_num == 1 && _this->m_opts->m_scale_den == 1)
                            _this->m_opts->m_scaling = false;
                        _this->SizeWindow();
                        InvalidateRect(hwnd, nullptr, TRUE);
                        return TRUE;
                    }

                    case WM_SETVIEWONLY: {
                        {
                            // adzm - 2010-07 - Extended clipboard
                            bool bNewViewOnly = (wParam == 1);
                            bool bUpdateCaps = false;
                            if (_this->m_opts->m_ViewOnly != bNewViewOnly)
                            {
                                bUpdateCaps = true;
                            }
                            _this->m_opts->m_ViewOnly = bNewViewOnly;

                            if (bUpdateCaps)
                            {
                                _this->UpdateRemoteClipboardCaps();
                            }
                        }
                        return TRUE;
                    }
                        // End Modif for VNCon MultiView support
                    } //end switch (iMsg)

                    return DefWindowProc(hwnd, iMsg, wParam, lParam);
                }

                void ClientConnection::processIdleTimer(HWND hwnd)
                {
                    if (m_opts->m_IdleInterval > 0)
                    {
                        KillTimer(m_hwndcn, 1013);
                        SetTimer(hwnd, m_idle_timer, m_idle_time, nullptr);
                        SetDormant(false);
                    }
                }

                void ClientConnection::ConvertAll(const CARD16 width, const CARD16 height, const CARD16 xx, const CARD16 yy,
                                                  const int bytes_per_pixel, BYTE* const source, BYTE* const dest,
                                                  const int framebufferWidth, const int framebufferHeight)
                {
                    int bytesPerInputRow = width * bytes_per_pixel;
                    int bytesPerOutputRow = framebufferWidth * bytes_per_pixel;
                    //8-bit pitch need to be taken in account
                    if (bytesPerOutputRow % 4)
                    {
                        bytesPerOutputRow += 4 - bytesPerOutputRow % 4;
                    }

                    if (incorrectParameters(width, height, xx, yy, framebufferWidth, framebufferHeight))
                    {
                        goto error;
                    }

                    BYTE *sourcepos, *destpos;
                    destpos = (BYTE*)dest + (bytesPerOutputRow * yy) + (xx * bytes_per_pixel);
                    sourcepos = (BYTE*)source;

                    int y;
                    for (y = 0; y < height; ++y)
                    {
                        std::memcpy(destpos, sourcepos, bytesPerInputRow);
                        sourcepos = (BYTE*)sourcepos + bytesPerInputRow;
                        destpos = (BYTE*)destpos + bytesPerOutputRow;
                    }
                    return;
                error:
                    assert(true);
                }

                void ClientConnection::ConvertAll_secure(const CARD16 width, const CARD16 height, const CARD16 xx, const CARD16 yy,
                                                         const int bytes_per_pixel, BYTE* const source, BYTE* const dest,
                                                         const int framebufferWidth, const int sourceSize,
                                                         const int framebufferHeight)
                {
                    int bytesPerInputRow = width * bytes_per_pixel;
                    int bytesPerOutputRow = framebufferWidth * bytes_per_pixel;
                    //security check input buffer
                    if ((sourceSize < 0) || !ViewerBounds::pixels(width, height, bytes_per_pixel, sourceSize))
                    {
                        throw ErrorException(L"Rectangle pixel data is truncated.");
                    }
                    //8-bit pitch need to be taken in account
                    if (bytesPerOutputRow % 4)
                    {
                        bytesPerOutputRow += 4 - bytesPerOutputRow % 4;
                    }
                    //security check dibits
                    if (incorrectParameters(width, height, xx, yy, framebufferWidth, framebufferHeight))
                    {
                        goto error;
                    }


                    BYTE *sourcepos, *destpos;
                    destpos = (BYTE*)dest + (bytesPerOutputRow * yy) + (xx * bytes_per_pixel);
                    sourcepos = (BYTE*)source;

                    int y;
                    for (y = 0; y < height; ++y)
                    {
                        std::memcpy(destpos, sourcepos, bytesPerInputRow);
                        sourcepos = (BYTE*)sourcepos + bytesPerInputRow;
                        destpos = (BYTE*)destpos + bytesPerOutputRow;
                    }
                    return;
                error:
                    assert(true);
                }

                void ClientConnection::Copybuffer(int width, const int height, const int xx, const int yy,
                                                  const int bytes_per_pixel, BYTE* const source, BYTE* const dest,
                                                  const int framebufferWidth, const int framebufferHeight)
                {
                    int bytesPerOutputRow = framebufferWidth * bytes_per_pixel;

                    if (incorrectParameters(width, height, xx, yy, framebufferWidth, framebufferHeight))
                    {
                        goto error;
                    }

                    //8-bit pitch need to be taken in account
                    if (bytesPerOutputRow % 4)
                    {
                        bytesPerOutputRow += 4 - bytesPerOutputRow % 4;
                    }
                    BYTE *sourcepos, *destpos;
                    destpos = (BYTE*)dest + (bytesPerOutputRow * yy) + (xx * bytes_per_pixel);
                    sourcepos = (BYTE*)source + (bytesPerOutputRow * yy) + (xx * bytes_per_pixel);

                    int y;
                    width *= bytes_per_pixel;
                    for (y = 0; y < height; ++y)
                    {
                        std::memcpy(destpos, sourcepos, width);
                        sourcepos = (BYTE*)sourcepos + bytesPerOutputRow;
                        destpos = (BYTE*)destpos + bytesPerOutputRow;
                    }
                    return;
                error:
                    assert(true);
                }

                void ClientConnection::Copyto0buffer(int width, const int height, const int xx, const int yy,
                                                     const int bytes_per_pixel, BYTE* const source, BYTE* const dest,
                                                     const int framebufferWidth, const int framebufferHeight)
                {
                    int bytesPerOutputRow = framebufferWidth * bytes_per_pixel;

                    if (!ViewerBounds::rectangle(xx, yy, width, height, framebufferWidth, framebufferHeight))
                    {
                        goto error;
                    }

                    //8-bit pitch need to be taken in account
                    if (bytesPerOutputRow % 4)
                    {
                        bytesPerOutputRow += 4 - bytesPerOutputRow % 4;
                    }
                    BYTE *sourcepos, *destpos;
                    destpos = (BYTE*)dest;
                    sourcepos = (BYTE*)source + (bytesPerOutputRow * yy) + (xx * bytes_per_pixel);
                    int y;
                    width *= bytes_per_pixel;
                    for (y = 0; y < height; ++y)
                    {
                        std::memcpy(destpos, sourcepos, width);
                        sourcepos = (BYTE*)sourcepos + bytesPerOutputRow;
                        destpos = (BYTE*)destpos + width;
                    }
                    return;
                error:
                    assert(true);
                }

                void ClientConnection::Copyfrom0buffer(int width, const int height, const int xx, const int yy,
                                                       const int bytes_per_pixel, BYTE* const source, BYTE* const dest,
                                                       const int framebufferWidth, const int framebufferHeight)
                {
                    int bytesPerOutputRow = framebufferWidth * bytes_per_pixel;

                    if (incorrectParameters(width, height, xx, yy, framebufferWidth, framebufferHeight))
                    {
                        goto error;
                    }

                    //8-bit pitch need to be taken in account
                    if (bytesPerOutputRow % 4)
                    {
                        bytesPerOutputRow += 4 - bytesPerOutputRow % 4;
                    }
                    BYTE *sourcepos, *destpos;
                    destpos = (BYTE*)dest + (bytesPerOutputRow * yy) + (xx * bytes_per_pixel);
                    sourcepos = (BYTE*)source;

                    int y;
                    width *= bytes_per_pixel;
                    for (y = 0; y < height; ++y)
                    {
                        std::memcpy(destpos, sourcepos, width);
                        sourcepos = (BYTE*)sourcepos + width;
                        destpos = (BYTE*)destpos + bytesPerOutputRow;
                    }
                    return;
                error:
                    assert(true);
                }

                void ClientConnection::Switchbuffer(int width, const int height, const int xx, const int yy,
                                                    const int bytes_per_pixel, BYTE* const source, BYTE* const dest,
                                                    const int framebufferWidth)
                {
                    int bytesPerOutputRow = framebufferWidth * bytes_per_pixel;
                    //8-bit pitch need to be taken in account
                    if (bytesPerOutputRow % 4)
                    {
                        bytesPerOutputRow += 4 - bytesPerOutputRow % 4;
                    }
                    BYTE *sourcepos, *destpos, *tempbuffer;
                    destpos = (BYTE*)dest + (bytesPerOutputRow * yy) + (xx * bytes_per_pixel);
                    sourcepos = (BYTE*)source + (bytesPerOutputRow * yy) + (xx * bytes_per_pixel);
                    int y;
                    width *= bytes_per_pixel;
                    tempbuffer = new BYTE[width];
                    for (y = 0; y < height; ++y)
                    {
                        std::memcpy(tempbuffer, destpos, width);
                        std::memcpy(destpos, sourcepos, width);
                        std::memcpy(sourcepos, tempbuffer, width);
                        sourcepos = (BYTE*)sourcepos + bytesPerOutputRow;
                        destpos = (BYTE*)destpos + bytesPerOutputRow;
                    }
                    delete[] tempbuffer;
                }

                void ClientConnection::ConvertPixel(const int xx, const int yy, const int bytes_per_pixel, BYTE* const source,
                                                    BYTE* const dest, const int framebufferWidth)
                {

                    int bytesPerOutputRow = framebufferWidth * bytes_per_pixel;
                    //8-bit pitch need to be taken in account
                    if (bytesPerOutputRow % 4)
                    {
                        bytesPerOutputRow += 4 - bytesPerOutputRow % 4;
                    }
                    BYTE *sourcepos, *destpos;
                    destpos = (BYTE*)dest + (bytesPerOutputRow * yy) + (xx * bytes_per_pixel);
                    sourcepos = (BYTE*)source;
                    std::memcpy(destpos, sourcepos, bytes_per_pixel);
                }

                void ClientConnection::ConvertPixel_to_bpp_from_32(const int xx, const int yy, const int bytes_per_pixel,
                                                                   BYTE* const source, BYTE* const dest, const int framebufferWidth)
                {

                    int bytesPerOutputRow = framebufferWidth * bytes_per_pixel;
                    //8-bit pitch need to be taken in account
                    if (bytesPerOutputRow % 4)
                    {
                        bytesPerOutputRow += 4 - bytesPerOutputRow % 4;
                    }
                    BYTE* destpos;
                    destpos = (BYTE*)dest + (bytesPerOutputRow * yy) + (xx * bytes_per_pixel);
                    BYTE r = source[0U];
                    BYTE g = source[1U];
                    BYTE b = source[2U];
                    SETUP_COLOR_SHORTCUTS;
                    switch (bytes_per_pixel)
                    {
                    case 1: {
                        *destpos = (((b * (bm + 1)) >> 8) << bs) | (((g * (gm + 1)) >> 8) << gs) | (((r * (rm + 1)) >> 8) << rs);
                    }
                    break;
                    case 2: {
                        CARD16* p = (CARD16*)destpos;
                        *p = ((((CARD16)b * (bm + 1)) >> 8) << bs) | ((((CARD16)g * (gm + 1)) >> 8) << gs) |
                             ((((CARD16)r * (rm + 1)) >> 8) << rs);
                    }
                    break;
                    case 4: {
                        CARD32* p = (CARD32*)destpos;
                        *p = ((((CARD32)b * (bm + 1)) >> 8) << bs) | ((((CARD32)g * (gm + 1)) >> 8) << gs) |
                             ((((CARD32)r * (rm + 1)) >> 8) << rs);
                    }
                    break;
                    }
                }

                // Optimized batch version - processes all pixels with a single bytesPerOutputRow calculation
                void ClientConnection::ConvertPixels_to_bpp_from_32_batch(
                    const int x, const int y, int w, const int h, const int bytes_per_pixel, BYTE* const source, BYTE* const dest,
                    const int framebufferWidth, const int framebufferHeight)
                {
                    if (!dest || (w <= 0) || (h <= 0) || (x < 0) || (y < 0))
                    {
                        return;
                    }

                    // Bounds check
                    if (((x + w) > framebufferWidth) || ((y + h) > framebufferHeight))
                    {
                        return;
                    }

                    int bytesPerOutputRow = framebufferWidth * bytes_per_pixel;
                    // 8-bit pitch alignment
                    if (bytesPerOutputRow % 4)
                    {
                        bytesPerOutputRow += 4 - bytesPerOutputRow % 4;
                    }

                    SETUP_COLOR_SHORTCUTS;
                    CARD32* p = (CARD32*)source;

                    switch (bytes_per_pixel)
                    {
                    case 1:
                        for (int row = y; row < y + h; ++row)
                        {
                            BYTE* destRow = dest + (bytesPerOutputRow * row) + (x * bytes_per_pixel);
                            for (int col{ 0 }; col < w; ++col)
                            {
                                BYTE r = ((BYTE*)p)[0U];
                                BYTE g = ((BYTE*)p)[1U];
                                BYTE b = ((BYTE*)p)[2U];
                                *destRow =
                                    (((b * (bm + 1)) >> 8) << bs) | (((g * (gm + 1)) >> 8) << gs) | (((r * (rm + 1)) >> 8) << rs);
                                ++destRow;
                                ++p;
                            }
                        }
                        break;
                    case 2:
                        for (int row = y; row < y + h; ++row)
                        {
                            CARD16* destRow = (CARD16*)(dest + (bytesPerOutputRow * row) + (x * bytes_per_pixel));
                            for (int col{ 0 }; col < w; ++col)
                            {
                                BYTE r = ((BYTE*)p)[0U];
                                BYTE g = ((BYTE*)p)[1U];
                                BYTE b = ((BYTE*)p)[2U];
                                *destRow = ((((CARD16)b * (bm + 1)) >> 8) << bs) | ((((CARD16)g * (gm + 1)) >> 8) << gs) |
                                           ((((CARD16)r * (rm + 1)) >> 8) << rs);
                                ++destRow;
                                ++p;
                            }
                        }
                        break;
                    case 4:
                        for (int row = y; row < y + h; ++row)
                        {
                            CARD32* destRow = (CARD32*)(dest + (bytesPerOutputRow * row) + (x * bytes_per_pixel));
                            for (int col{ 0 }; col < w; ++col)
                            {
                                BYTE r = ((BYTE*)p)[0U];
                                BYTE g = ((BYTE*)p)[1U];
                                BYTE b = ((BYTE*)p)[2U];
                                *destRow = ((((CARD32)b * (bm + 1)) >> 8) << bs) | ((((CARD32)g * (gm + 1)) >> 8) << gs) |
                                           ((((CARD32)r * (rm + 1)) >> 8) << rs);
                                ++destRow;
                                ++p;
                            }
                        }
                        break;
                    }
                }

                void ClientConnection::SolidColor(const int width, const int height, const int xx, const int yy,
                                                  const int bytes_per_pixel, BYTE* const source, BYTE* const dest,
                                                  const int framebufferWidth)
                {
                    if (!Check_Rectangle_borders(xx, yy, width, height))
                    {
                        return;
                    }
                    int bytesPerOutputRow = framebufferWidth * bytes_per_pixel;
                    //8-bit pitch need to be taken in account
                    if (bytesPerOutputRow % 4)
                    {
                        bytesPerOutputRow += 4 - bytesPerOutputRow % 4;
                    }
                    BYTE* destpos;
                    destpos = (BYTE*)dest + (bytesPerOutputRow * yy) + (xx * bytes_per_pixel);

                    // Optimized: fill first row, then copy entire rows
                    int rowBytes = width * bytes_per_pixel;

                    // Fill the first row with the solid color pattern
                    BYTE* rowPtr = destpos;
                    for (int x{ 0 }; x < width; ++x)
                    {
                        std::memcpy(rowPtr, source, bytes_per_pixel);
                        rowPtr += bytes_per_pixel;
                    }

                    // Copy the first row to all subsequent rows
                    BYTE* firstRow = destpos;
                    destpos += bytesPerOutputRow;
                    for (int y{ 1 }; y < height; ++y)
                    {
                        std::memcpy(destpos, firstRow, rowBytes);
                        destpos += bytesPerOutputRow;
                    }
                }

                bool ClientConnection::Check_Rectangle_borders(const int x, const int y, const int w, const int h)
                { return ViewerBounds::rectangle(x, y, w, h, m_si.framebufferWidth, m_si.framebufferHeight); }

                // adzm 2010-09
                void ClientConnection::SendKeepAlive(const bool bForce, const bool bAsync)
                {
                    if (m_opts->m_keepAliveInterval > 0)
                    {
                        if (bAsync)
                        {
                            ::PostMessage(m_hwndcn, WM_SENDKEEPALIVE, (WPARAM)(bForce ? 1 : 0), (LPARAM)0);
                        }
                        else
                        {
                            ::SendMessage(m_hwndcn, WM_SENDKEEPALIVE, (WPARAM)(bForce ? 1 : 0), (LPARAM)0);
                        }
                    }
                }

                // adzm 2010-09
                void ClientConnection::Internal_SendKeepAlive(const bool bForce)
                {
                    if (m_server_wants_keepalives)
                    {
                        //adzm 2010-08-01
                        if (m_keepalive_timer != 0)
                        {
                            ::KillTimer(m_hwndcn, m_keepalive_timer);
                        }

                        //adzm 2010-08-01
                        DWORD nInterval = static_cast<DWORD>(m_opts->m_keepAliveInterval) * 1000;
                        DWORD nTicksSinceLastSent = ::GetTickCount() - m_LastSentTick;

                        if (!bForce && (nTicksSinceLastSent < nInterval))
                        {
                            //adzm 2010-08-01
                            DWORD nDelay = nInterval - nTicksSinceLastSent;
                            if (nDelay >= 100)
                            {
                                if (m_keepalive_timer != 0)
                                {
                                    ::SetTimer(m_hwndcn, m_keepalive_timer, nDelay, nullptr);
                                }
                                return;
                            }
                        }

                        /*#if defined(_DEBUG)
                                wchar_t msg[255];
                                _snwprintf_s(msg, 255, _TRUNCATE, L"keepalive requested %u ms since last one\n",
                        nTicksSinceLastSent); OutputDebugStringW(msg);

                        #endif*/
                        rfbKeepAliveMsg kp;
                        std::memset(&kp, 0, sizeof kp);
                        kp.type = rfbKeepAlive;
                        WriteExact_timeout((char*)&kp, sz_rfbKeepAliveMsg, rfbKeepAlive, 5);

                        if ((m_keepalive_timer != 0) && (m_opts->m_keepAliveInterval > 0))
                        {
                            ::SetTimer(m_hwndcn, m_keepalive_timer, m_opts->m_keepAliveInterval * 1000, nullptr);
                        }
                    }
                }

                //adzm 2010-09 -
                ClientConnection::PendingMouseMove::PendingMouseMove()
                    : dwLastSentMouseMove{ 0 }, x{ 0 }, y{ 0 }, keyflags{ 0 }, bValid{ false },
                      dwMinimumMouseMoveInterval{ 0 } // changed to 0 from 150; need to have an interface for this
                {
                }

                // adzm 2010-09 - Notify streaming DSM plugin support
                void ClientConnection::NotifyPluginStreamingSupport()
                {
                    rfbNotifyPluginStreamingMsg msg;
                    std::memset(&msg, 0, sizeof(rfbNotifyPluginStreamingMsg));
                    msg.type = rfbNotifyPluginStreaming;

                    //adzm 2010-09 - minimize packets. SendExact flushes the queue.
                    WriteExact((char*)&msg, sz_rfbNotifyPluginStreamingMsg, rfbNotifyPluginStreaming);
                    m_fPluginStreamingOut = true;
                }

                static HWND hList = nullptr; // List View identifier
                LVCOLUMNW LvCol;             // Make Coluom struct for ListView
                LVITEMW LvItem;              // ListView Item struct
                int iSelect{ 0 };
                int flag{ 0 };
                HWND hEdit = nullptr;

                BOOL CALLBACK DialogProc(const HWND hWnd, const UINT Message, const WPARAM wParam, const LPARAM lParam)
                {
                    //	if ((Message!=WM_TIMER || Message!=WM_CLOSE) && scanner) return false;
                    switch (Message)
                    {
                    case WM_CLOSE: {
                        ::EndDialog(hWnd, 0); // kill dialog
                    }
                    break;

                    case WM_NOTIFY: {
                        switch (LOWORD(wParam))
                        {
                        case IDC_LIST1:
                            if (((LPNMHDR)lParam)->code == NM_DBLCLK)
                            {
                                int iSlected{ 0 };

                                iSlected = ::SendMessage(hList, LVM_GETNEXTITEM, -1, LVNI_FOCUSED);

                                if (iSlected == -1)
                                {
                                    yesUVNCMessageBox(m_hInstResDLL, hWnd, "No Items in ListView", "Error", MB_ICONINFORMATION);
                                    break;
                                }

                                std::array<WCHAR, 256U> Text;
                                LVITEMW LvItemW;
                                std::memset(&LvItemW, 0, sizeof(LvItemW));
                                LvItemW.mask = LVIF_TEXT;
                                LvItemW.iSubItem = 0;
                                LvItemW.pszText = Text.data();
                                LvItemW.cchTextMax = 256;
                                LvItemW.iItem = iSlected;
                                ::SendMessageW(hList, LVM_GETITEMTEXTW, iSlected, (LPARAM)&LvItemW);
                                ::EndDialog(hWnd, iSlected + 1);
                            }
                            if (((LPNMHDR)lParam)->code == NM_CLICK)
                            {
                                iSelect = ::SendMessage(hList, LVM_GETNEXTITEM, -1, LVNI_FOCUSED);

                                if (iSelect == -1)
                                {
                                    yesUVNCMessageBox(m_hInstResDLL, hWnd, L"No VNC Server selected", L"Error", MB_ICONINFORMATION);
                                    break;
                                }
                                flag = 1;
                            }

                            if (((LPNMHDR)lParam)->code == LVN_BEGINLABELEDIT)
                            {
                                hEdit = ListView_GetEditControl(hList);
                            }

                            if (((LPNMHDR)lParam)->code == LVN_ENDLABELEDIT)
                            {
                                int iIndex;
                                std::array<wchar_t, 255U> text{};
                                iIndex = ::SendMessage(hList, LVM_GETNEXTITEM, -1, LVNI_FOCUSED);
                                LVITEMW LvItemW2;
                                std::memset(&LvItemW2, 0, sizeof(LvItemW2));
                                LvItemW2.iSubItem = 0;
                                LvItemW2.pszText = text.data();
                                ::GetWindowTextW(hEdit, text.data(), 255);
                                ::SendMessageW(hList, LVM_SETITEMTEXTW, (WPARAM)iIndex, (LPARAM)&LvItemW2);
                            }
                            break;
                        }
                        return 0;
                    }

                    case WM_PAINT: {
                        ::InvalidateRect(hWnd, nullptr, true);
                        return 0;
                    }
                    break;

                    // This Window Message is the heart of the dialog  //
                    //================================================//
                    case WM_INITDIALOG: {
                        HICON hIcon = ::LoadIcon(::GetModuleHandle(nullptr), MAKEINTRESOURCE(IDR_TRAY));
                        ::SendMessage(hWnd, WM_SETICON, ICON_BIG, (LPARAM)hIcon);
                        ::SendMessage(hWnd, WM_SETICON, ICON_SMALL, (LPARAM)hIcon);
                        //CentreWindow(hWnd);
                        ClientConnection* cc = (ClientConnection*)lParam;

                        ::SetFocus(hWnd);
                        hList = ::GetDlgItem(hWnd, IDC_LIST1);                                       // get the ID of the ListView
                        ::SendMessage(hList, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT); // Set style

                        // Here we put the info on the Coulom headers
                        // this is not data, only name of each header we like
                        std::memset(&LvCol, 0, sizeof(LvCol));                    // Reset Coluom
                        LvCol.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;       // Type of mask
                        LvCol.cx = 0x100;                                         // width between each coloum
                        LvCol.pszText = L"Select Helpdesk to connect to ......."; // First Header
                                                                                  // 				LvCol.cx=0x60;

                        // Inserting Couloms as much as we want
                        ::SendMessageW(hList, LVM_INSERTCOLUMNW, 0, (LPARAM)&LvCol); // Insert/Show the coloum
                        std::memset(&LvItem, 0, sizeof(LvItem));                     // Reset Item Struct

                        //  Setting properties Of Items:

                        LvItem.mask = LVIF_TEXT; // Text Style
                        LvItem.cchTextMax = 256; // Max size of test

                        LvItem.iItem = 0;           // choose item
                        LvItem.iSubItem = 0;        // Put in first coluom
                        LvItem.pszText = L"Item 0"; // Text to display (can be from a char variable) (Items)

                        int iItem{ 0 };
                        CARD8 nr_lines;
                        cc->ReadExact((char*)&nr_lines, sizeof(nr_lines));
                        std::array<char, 128U> line;
                        for (int a{ 0 }; a < nr_lines; ++a)
                        {
                            std::memset(line.data(), 0, 128);
                            cc->ReadExact((char*)line.data(), 128);
                            iItem = ::SendMessageW(hList, LVM_GETITEMCOUNT, 0, 0);
                            LvItem.iItem = iItem; // choose item
                            LvItem.iSubItem = 0;  // Put in first coluom
                            std::array<wchar_t, 128U> _lw;
                            ::MultiByteToWideChar(CP_UTF8, 0, line.data(), -1, _lw.data(), 128);
                            LvItem.pszText = _lw.data();
                            ::SendMessageW(hList, LVM_INSERTITEMW, 0, (LPARAM)&LvItem);
                            ++iItem;
                        }
                        return TRUE; // Always True
                    }
                    break;

                        // This Window Message will control the dialog  //
                        //==============================================//
                    case WM_COMMAND: {
                        switch (LOWORD(wParam))
                        {
                        case IDOK: {
                            int iSlected{ 0 };
                            iSlected = ::SendMessage(hList, LVM_GETNEXTITEM, -1, LVNI_FOCUSED);
                            if (iSlected == -1)
                            {
                                yesUVNCMessageBox(m_hInstResDLL, hWnd, "No Items in ListView", "Error", MB_ICONINFORMATION);
                                break;
                            }
                            ::EndDialog(hWnd, iSlected + 1); // kill dialog
                        }
                        break;
                        case IDCANCEL:
                            ::EndDialog(hWnd, 0);
                            break;
                        }
                        break;
                    }

                    default:
                        return FALSE;
                    }

                    return TRUE;
                }

                ///////////////////////////////////////////////////////////////////////////////
                ///////////////// SCROLLBAR
                ///////////////////////////////////////////////////////////////////////////////

                inline void ClientConnection::AddRemoveScrollbars(const HWND hwnd, const RECT Rtb)
                {
                    if (!InFullScreenMode() && !m_opts->m_Directx)
                    {
                        if ((m_winwidth == m_fullwinwidth) && (m_winheight == (m_fullwinheight + (Rtb.bottom - Rtb.top))))
                        {
                            SB_HORZ_BOOL = false;
                            SB_VERT_BOOL = false;
                        }
                        else if (m_winwidth < (m_fullwinwidth + (SB_VERT_BOOL ? GetSystemMetrics(SM_CXHSCROLL) : 0)))
                        {
                            SB_HORZ_BOOL = true;
                        }
                        else
                        {
                            SB_HORZ_BOOL = false;
                        }
                        if (m_winheight <
                            (m_fullwinheight + (Rtb.bottom - Rtb.top) + (SB_HORZ_BOOL ? GetSystemMetrics(SM_CXVSCROLL) : 0)))
                        {
                            SB_VERT_BOOL = true;
                        }
                        else
                        {
                            SB_VERT_BOOL = false;
                        }
                    }
                    else
                    {
                        SB_HORZ_BOOL = false;
                        SB_VERT_BOOL = false;
                    }
                    ::ShowScrollBar(hwnd, SB_HORZ, SB_HORZ_BOOL);
                    ::ShowScrollBar(hwnd, SB_VERT, SB_VERT_BOOL);
                }

                inline void ClientConnection::UpdateScrollbars()
                {
                    // We don't update the actual scrollbar info in full-screen mode
                    // because it causes them to flicker.
                    bool setInfo = !InFullScreenMode();

                    SCROLLINFO scri;
                    scri.cbSize = sizeof(scri);
                    scri.fMask = SIF_ALL;
                    scri.nMin = 0;
                    scri.nMax = m_hScrollMax;
                    scri.nPage = m_cliwidth;
                    scri.nPos = m_hScrollPos;

                    if (setInfo)
                    {
                        ::SetScrollInfo(m_hwndMain, SB_HORZ, &scri, TRUE);
                    }

                    scri.cbSize = sizeof(scri);
                    scri.fMask = SIF_ALL;
                    scri.nMin = 0;

                    scri.nMax = m_vScrollMax;
                    scri.nPage = m_cliheight;
                    scri.nPos = m_vScrollPos;

                    if (setInfo)
                    {
                        ::SetScrollInfo(m_hwndMain, SB_VERT, &scri, TRUE);
                    }
                }

                void ClientConnection::ResizeToolbar(RECT & Rtb)
                {
                    if (!m_opts->m_ShowToolbar)
                    {
                        Rtb.top = 0;
                        Rtb.bottom = 0;
                        return;
                    }
                    ::GetWindowRect(m_hwndTBwin, &Rtb);
                    //MoveWindow(_this->m_hwndTB,
                    //	0,0,_this->m_winwidth - 106, 32,TRUE);
                    //SetWindowPos(m_hwndTBwin, HWND_TOP, 0, 0, m_winwidth, 32,SWP_FRAMECHANGED);
                    if ((m_winwidth) > 140 + 85 + 14 * 24)
                    {
                        if (m_BigToolbar == false)
                        {
                            ::DestroyWindow(m_hwndTB);
                            m_BigToolbar = true;
                            CreateButtons(false, m_fServerKnowsFileTransfer);
                        }
                    }
                    else
                    {
                        if (m_BigToolbar)
                        {
                            m_BigToolbar = false;
                            ::DestroyWindow(m_hwndTB);
                            CreateButtons(true, m_fServerKnowsFileTransfer);
                        }
                    }
                    ::SetWindowPos(m_hwndTB, HWND_TOP, 0, 0, m_winwidth - 200, 32, SWP_FRAMECHANGED);
                    if (m_TrafficMonitor)
                    {
                        ::MoveWindow(m_TrafficMonitor, m_winwidth - 55, 2, 35, 30, TRUE);
                        ::MoveWindow(m_logo_wnd, m_winwidth - 185, 2, 130, 28, TRUE);
                        ::MoveWindow(m_button_wnd, m_winwidth - 200, 10, 10, 10, TRUE);
                    }
                    if (m_logo_wnd)
                    {
                        ::MoveWindow(m_logo_wnd, m_winwidth - 185, 2, 130, 28, TRUE);
                        ::MoveWindow(m_button_wnd, m_winwidth - 200, 10, 10, 10, TRUE);
                    }
                    ::UpdateWindow(m_hwndTB);
                    if (m_logo_wnd)
                    {
                        ::UpdateWindow(m_logo_wnd);
                    }
                    if (m_button_wnd)
                    {
                        ::UpdateWindow(m_button_wnd);
                    }
                }

                void ClientConnection::Scollbar_wm_sizing(const WPARAM wParam, const LPARAM lParam)
                {
                    int hScrollSize = SB_HORZ_BOOL ? GetSystemMetrics(SM_CYHSCROLL) : 0;
                    int vSchrollSize = SB_VERT_BOOL ? GetSystemMetrics(SM_CXVSCROLL) : 0;
                    // Don't allow sizing larger than framebuffer
                    RECT* lprc = (LPRECT)lParam;
                    switch (wParam)
                    {
                    case WMSZ_RIGHT:
                    case WMSZ_TOPRIGHT:
                    case WMSZ_BOTTOMRIGHT:
                        lprc->right = min(lprc->right, lprc->left + (m_fullwinwidth + vSchrollSize) + 1);
                        break;
                    case WMSZ_LEFT:
                    case WMSZ_TOPLEFT:
                    case WMSZ_BOTTOMLEFT:
                        lprc->left = maximum(lprc->left, lprc->right - (m_fullwinwidth + vSchrollSize));
                        break;
                    }

                    switch (wParam)
                    {
                    case WMSZ_TOP:
                    case WMSZ_TOPLEFT:
                    case WMSZ_TOPRIGHT:
                        if (m_opts->m_ShowToolbar)
                        {
                            lprc->top = maximum(lprc->top, lprc->bottom - (m_fullwinheight + hScrollSize) - m_TBr.bottom);
                        }
                        else
                        {
                            lprc->top = maximum(lprc->top, lprc->bottom - (m_fullwinheight + hScrollSize));
                        }
                        break;
                    case WMSZ_BOTTOM:
                    case WMSZ_BOTTOMLEFT:
                    case WMSZ_BOTTOMRIGHT:
                        if (m_opts->m_ShowToolbar)
                        {
                            lprc->bottom = min(lprc->bottom, lprc->top + (m_fullwinheight + hScrollSize) + m_TBr.bottom);
                        }
                        else
                        {
                            lprc->bottom = min(lprc->bottom, lprc->top + (m_fullwinheight + hScrollSize));
                        }
                        break;
                    }
                }

                void ClientConnection::Scrollbar_RecalculateSize(const HWND hwnd)
                {
                    if (!InFullScreenMode() && !m_opts->m_Directx)
                    {
                        RECT rect;
                        ::GetWindowRect(hwnd, &rect);
                        int hScrollSize = SB_HORZ_BOOL ? GetSystemMetrics(SM_CYHSCROLL) : 0;
                        int vSchrollSize = SB_VERT_BOOL ? GetSystemMetrics(SM_CXVSCROLL) : 0;
                        rect.right = min(rect.right, rect.left + (m_fullwinwidth + vSchrollSize) + 1);
                        rect.left = maximum(rect.left, rect.right - (m_fullwinwidth + vSchrollSize));

                        if (m_opts->m_ShowToolbar)
                        {
                            rect.top = maximum(rect.top, rect.bottom - (m_fullwinheight + hScrollSize) - m_TBr.bottom);
                        }
                        else
                        {
                            rect.top = maximum(rect.top, rect.bottom - (m_fullwinheight + hScrollSize));
                        }

                        if (m_opts->m_ShowToolbar)
                        {
                            rect.bottom = min(rect.bottom, rect.top + (m_fullwinheight + hScrollSize) + m_TBr.bottom);
                        }
                        else
                        {
                            rect.bottom = min(rect.bottom, rect.top + (m_fullwinheight + hScrollSize));
                        }

                        ::SetWindowPos(hwnd, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                                       SWP_NOZORDER | SWP_NOMOVE);
                    }
                }

                bool ClientConnection::incorrectParameters(const CARD16 width, const CARD16 height, const CARD16 xx,
                                                           const CARD16 yy, const int framebufferWidth, const int framebufferHeight)
                {
                    return ((static_cast<int>(xx) + static_cast<int>(width) > framebufferWidth) ||
                            (static_cast<int>(yy) + static_cast<int>(height) > framebufferHeight));
                }

                void ClientConnection::checkParemeters()
                {
                    if ((m_si.framebufferWidth > 20000) || (m_si.framebufferHeight > 20000))
                    { // a screensize > 20 000 is not possible with current OS
                        BOOL somebool;
                        bool yes = yesnoUVNCMessageBox(m_hInstResDLL, nullptr, str50297.data(), str50290.data(), str50293.data(),
                                                       str50294.data(), L"", somebool);
                        if (!yes)
                        {
                            exit(0);
                        }
                        m_si.framebufferWidth = 1024;
                        m_si.framebufferHeight = 800;
                    }
                }


                // Session recording (.mp4 via Media Foundation, .avi via avilog)
                void ClientConnection::UpdateRecordMenuState(bool recording)
                {
                    HMENU hsysmenu = GetSystemMenu(m_hwndMain, FALSE);
                    if (hsysmenu)
                        ModifyMenu(hsysmenu, ID_RECORD, MF_BYCOMMAND | MF_STRING | (recording ? MF_CHECKED : MF_UNCHECKED),
                                   ID_RECORD, recording ? _T("Stop Recording") : _T("Record Session..."));
                }

                void ClientConnection::ToggleRecording(HWND hwnd)
                {
                    if (m_pSessionRecorder && m_pSessionRecorder->IsRecording())
                    {
                        KillTimer(m_hwndcn, IDT_RECORD_TIMER);
                        int frames = m_pSessionRecorder->GetFrameCount();
                        m_pSessionRecorder->Stop();
                        UpdateRecordMenuState(false);
                        TCHAR msg[256];
                        _sntprintf_s(msg, _countof(msg), _TRUNCATE, _T("Recording stopped. %d frames written."), frames);
                        MessageBox(hwnd, msg, L"UltraVNC Viewer - Record Session", MB_OK | MB_ICONINFORMATION);
                        return;
                    }

                    // Default to the snapshot folder/prefix (%hostname% token and env vars expanded)
                    const TCHAR* hostname = m_host;
                    auto expandToken = [](std::basic_string<TCHAR> s, const TCHAR* host) {
                        std::basic_string<TCHAR> safe;
                        for (const TCHAR* p = host; p && *p; p++)
                        {
                            TCHAR c = *p;
                            safe += (c < 32 || _tcschr(_T("\\/:*?\"<>|"), c)) ? _T('_') : c;
                        }
                        const TCHAR* token = _T("%hostname%");
                        const size_t tl = _tcslen(token);
                        std::basic_string<TCHAR> out;
                        for (const TCHAR* p = s.c_str(); *p;)
                        {
                            if (_tcsnicmp(p, token, tl) == 0)
                            {
                                out += safe;
                                p += tl;
                            }
                            else
                                out += *p++;
                        }
                        return out;
                    };

                    TCHAR initialDir[MAX_PATH] = _T("");
                    if (*m_opts->m_document_folder)
                    {
                        TCHAR expanded[MAX_PATH];
                        const DWORD len = ExpandEnvironmentStrings(expandToken(m_opts->m_document_folder, hostname).c_str(),
                                                                   expanded, _countof(expanded));
                        if (len && len <= _countof(expanded))
                            _tcscpy_s(initialDir, expanded);
                    }

                    SYSTEMTIME now;
                    GetLocalTime(&now);
                    TCHAR file[MAX_PATH] = _T("");
                    std::basic_string<TCHAR> prefix = *m_opts->m_prefix ? expandToken(m_opts->m_prefix, hostname) : _T("vnc");
                    _sntprintf_s(file, _countof(file), _TRUNCATE, _T("%s_%04u%02u%02u_%02u%02u%02u"), prefix.c_str(), now.wYear,
                                 now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);

                    OPENFILENAME ofn = {};
                    ofn.lStructSize = sizeof(ofn);
                    ofn.hwndOwner = hwnd;
                    ofn.lpstrFilter = _T("MP4 video (*.mp4)\0*.mp4\0AVI video (*.avi)\0*.avi\0");
                    ofn.lpstrFile = file;
                    ofn.nMaxFile = _countof(file);
                    ofn.nFilterIndex = 1;
                    ofn.lpstrDefExt = nullptr;
                    ofn.lpstrInitialDir = *initialDir ? initialDir : nullptr;
                    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
                    if (!GetSaveFileName(&ofn))
                        return;
                    const TCHAR* ext = _tcsrchr(file, _T('.'));
                    if (!ext || (_tcsicmp(ext, _T(".mp4")) != 0 && _tcsicmp(ext, _T(".avi")) != 0))
                    {
                        const TCHAR* suffix = ofn.nFilterIndex == 2 ? _T(".avi") : _T(".mp4");
                        if (_tcslen(file) + _tcslen(suffix) >= _countof(file))
                        {
                            MessageBox(hwnd, _T("The recording file name is too long."), _T("UltraVNC Viewer - Record Session"),
                                       MB_OK | MB_ICONERROR);
                            return;
                        }
                        _tcscat_s(file, suffix);
                        if (GetFileAttributes(file) != INVALID_FILE_ATTRIBUTES &&
                            MessageBox(hwnd, _T("The recording file already exists. Replace it?"),
                                       _T("UltraVNC Viewer - Record Session"), MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
                            return;
                    }

                    int width = 0, height = 0;
                    {
                        omni_mutex_lock l(m_bitmapdcMutex);
                        if (m_membitmap && m_DIBbits)
                        {
                            width = m_si.framebufferWidth;
                            height = m_si.framebufferHeight;
                        }
                    }
                    if (!width || !height)
                    {
                        MessageBox(hwnd, L"No framebuffer to record", L"UltraVNC Viewer - Record Session", MB_OK | MB_ICONERROR);
                        return;
                    }

                    // Remember the chosen folder for snapshots and future recordings
                    if (!_tcschr(m_opts->m_document_folder, _T('%')))
                    {
                        TCHAR* slash = _tcsrchr(file, _T('\\'));
                        if (slash)
                        {
                            const size_t len = slash - file + (slash == file + 2 && file[1] == _T(':'));
                            _tcsncpy_s(m_opts->m_document_folder, file, len);
                        }
                    }

                    const int fps = 10;
                    SessionRecorder* rec = new SessionRecorder();
                    if (!rec->Start(file, width, height, fps))
                    {
                        MessageBox(hwnd, rec->GetLastError(), L"UltraVNC Viewer - Record Session", MB_OK | MB_ICONERROR);
                        delete rec;
                        return;
                    }
                    if (!SetTimer(m_hwndcn, IDT_RECORD_TIMER, 1000 / fps, nullptr))
                    {
                        delete rec;
                        MessageBox(hwnd, _T("Could not start the recording timer."), _T("UltraVNC Viewer - Record Session"),
                                   MB_OK | MB_ICONERROR);
                        return;
                    }
                    delete m_pSessionRecorder;
                    m_pSessionRecorder = rec;
                    UpdateRecordMenuState(true);
                    vnclog.Print(2, _T("Recording session to %s\n"), file);
                }

                void ClientConnection::CaptureRecordFrame()
                {
                    bool resized;
                    {
                        omni_mutex_lock l(m_bitmapdcMutex);
                        if (!m_pSessionRecorder || !m_pSessionRecorder->IsRecording() || !m_membitmap || !m_DIBbits)
                            return;

                        const int w = m_si.framebufferWidth & ~1;
                        const int h = m_si.framebufferHeight & ~1;
                        resized = w != m_pSessionRecorder->GetWidth() || h != m_pSessionRecorder->GetHeight();
                        if (!resized)
                        {
                            const UINT stride = w * 4;
                            const UINT need = stride * h;
                            if (m_recBufSize < need)
                            {
                                BYTE* buffer = new (std::nothrow) BYTE[need];
                                if (!buffer)
                                    return;
                                delete[] m_recBuffer;
                                m_recBuffer = buffer;
                                m_recBufSize = need;
                            }

                            const bool topDown = m_pSessionRecorder->WantsTopDown();
                            const UINT sourceStride = m_si.framebufferWidth * 4;
                            DIBSECTION dib = {};
                            if (m_myFormat.bitsPerPixel == 32 && m_myFormat.trueColour && m_myFormat.redShift == 16 &&
                                m_myFormat.greenShift == 8 && m_myFormat.blueShift == 0 &&
                                GetObject(m_membitmap, sizeof(dib), &dib) == sizeof(dib) && dib.dsBm.bmBits == m_DIBbits &&
                                dib.dsBm.bmBitsPixel == 32 && dib.dsBm.bmWidthBytes == sourceStride &&
                                dib.dsBmih.biHeight == -m_si.framebufferHeight && dib.dsBitfields[0] == 0xff0000 &&
                                dib.dsBitfields[1] == 0xff00 && dib.dsBitfields[2] == 0xff)
                            {
                                const BYTE* source = static_cast<const BYTE*>(m_DIBbits);
                                for (int row = 0; row < h; ++row)
                                {
                                    memcpy(m_recBuffer + row * stride, source + (topDown ? row : h - 1 - row) * sourceStride,
                                           stride);
                                }
                            }
                            else
                            {
                                BITMAPINFO bi = {};
                                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                                bi.bmiHeader.biWidth = w;
                                bi.bmiHeader.biHeight = topDown ? -h : h;
                                bi.bmiHeader.biPlanes = 1;
                                bi.bmiHeader.biBitCount = 32;
                                bi.bmiHeader.biCompression = BI_RGB;

                                HDC captureDC = CreateCompatibleDC(m_hmemdc);
                                if (!captureDC)
                                    return;
                                void* bits = nullptr;
                                HBITMAP bitmap = CreateDIBSection(captureDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
                                bool captured = false;
                                if (bitmap && bits)
                                {
                                    ObjectSelector dest(captureDC, bitmap);
                                    ObjectSelector source(m_hmemdc, m_membitmap);
                                    captured = GetCurrentObject(captureDC, OBJ_BITMAP) == bitmap &&
                                               GetCurrentObject(m_hmemdc, OBJ_BITMAP) == m_membitmap &&
                                               BitBlt(captureDC, 0, 0, w, h, m_hmemdc, 0, 0, SRCCOPY) && GdiFlush();
                                    if (captured)
                                        memcpy(m_recBuffer, bits, need);
                                }
                                if (bitmap)
                                    DeleteObject(bitmap);
                                DeleteDC(captureDC);
                                if (!captured)
                                    return;
                            }
                        }
                    }

                    if (resized)
                    {
                        KillTimer(m_hwndcn, IDT_RECORD_TIMER);
                        m_pSessionRecorder->Stop();
                        UpdateRecordMenuState(false);
                        vnclog.Print(0, _T("Recording stopped: remote desktop was resized\n"));
                        MessageBox(m_hwndMain, _T("Recording stopped because the remote desktop was resized."),
                                   _T("UltraVNC Viewer - Record Session"), MB_OK | MB_ICONINFORMATION);
                        return;
                    }
                    if (!m_pSessionRecorder->AddFrame(m_recBuffer))
                    {
                        KillTimer(m_hwndcn, IDT_RECORD_TIMER);
                        m_pSessionRecorder->Stop();
                        UpdateRecordMenuState(false);
                        vnclog.Print(0, _T("Recording stopped: %s\n"), m_pSessionRecorder->GetLastError());
                        MessageBox(m_hwndMain, m_pSessionRecorder->GetLastError(), _T("UltraVNC Viewer - Record Session"),
                                   MB_OK | MB_ICONERROR);
                    }
                }
