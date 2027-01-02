// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 2002 RealVNC Ltd. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 2001 HorizonLive.com, Inc. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999 AT&T Laboratories Cambridge. All Rights Reserved.
//


// VSocket.cpp

// The VSocket class provides a platform-independent socket abstraction
// with the simple functionality required for an RFB server.

class VSocket;

////////////////////////////////////////////////////////
// System includes

#define _WINSOCK_DEPRECATED_NO_WARNINGS 1

#include "stdhdrs.h"

#include <array>
#include <cstring>
#include <iostream>
#include <stdio.h>

#ifdef __WIN32__
#include <mstcpip.h>
#include <WinSock2.h>

#include <in6addr.h>
#include <io.h>

#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <errno.h>
#include <signal.h>
#include <string.h>

#endif
#include "SettingsManager.h"
#include "vtypes.h"

#include <sys/types.h>

////////////////////////////////////////////////////////
// Custom includes
#include <assert.h>
////////////////////////////////////////////////////////
// *** Lovely hacks to make Win32 work. Hurrah!

#ifdef __WIN32__
#ifndef EWOULDBLOCK
#define EWOULDBLOCK WSAEWOULDBLOCK
#endif
#endif

////////////////////////////////////////////////////////
// Socket implementation

#include "vsocket.h"
// The socket timeout value (currently 5 seconds, for no reason...)
// *** THIS IS NOT CURRENTLY USED ANYWHERE

////////////////////////////
// Socket implementation initialisation

static WORD winsockVersion{ 0U };
bool sendall(SOCKET RemoteSocket, char* buff, unsigned int bufflen, int dummy);

VSocketSystem::VSocketSystem()
{
    // Initialise the socket subsystem
    // This is only provided for compatibility with Windows.

#ifdef __WIN32__
    // Initialise WinPoxySockets on Win32
    WORD wVersionRequested;
    WSADATA wsaData;

    wVersionRequested = MAKEWORD(2, 0);
    if (::WSAStartup(wVersionRequested, &wsaData) != 0)
    {
        m_status = VFalse;
        return;
    }

    winsockVersion = wsaData.wVersion;

#else
    // Disable the nasty read/write failure signals on UNIX
    signal(SIGPIPE, SIG_IGN);
#endif

    // If successful, or if not required, then continue!
    m_status = VTrue;
}

VSocketSystem::~VSocketSystem()
{
    if (m_status)
    {
        ::WSACleanup();
    }
}

////////////////////////////


// adzm 2010-08
int VSocket::m_defaultSocketKeepAliveTimeout = 10000;

VSocket::VSocket()
{
    // Clear out the internal socket fields

    sock4 = INVALID_SOCKET;
    sock6 = INVALID_SOCKET;
    sock = INVALID_SOCKET;

    //vnclog.Print(LL_SOCKINFO, VNCLOG("VSocket() m_pDSMPlugin = NULL \n"));
    m_pDSMPlugin = nullptr;
    //adzm 2009-06-20
    m_pPluginInterface = nullptr;
    //adzm 2010-05-10
    m_pIntegratedPluginInterface = nullptr;
    m_fUsePlugin = false;

    m_pNetRectBuf = nullptr;
    m_nNetRectBufSize = 0;
    m_fWriteToNetRectBuf = false;
    m_nNetRectBufOffset = 0;
    queuebuffersize = 0;
    std::memset(queuebuffer.data(), 0, sizeof(queuebuffer));

    //adzm 2010-09
    m_fPluginStreamingIn = false;
    m_fPluginStreamingOut = false;
    G_SENDBUFFER = settings->getSENDBUFFER_EX();
    memset(m_forwardedPeer, 0, sizeof(m_forwardedPeer));
}

////////////////////////////

VSocket::~VSocket()
{
    // Close the socket
    Close();
    if (m_pNetRectBuf != nullptr)
    {
        delete[] m_pNetRectBuf;
    }
}

////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////

VBool VSocket::CreateConnect(const char* const address, const VCard port)
{
    const int one{ 1 };
    int RetVal;
    ADDRINFO Hints, *AddrInfo, *AI;

    std::memset(&Hints, 0, sizeof(Hints));
    Hints.ai_family = AF_UNSPEC;
    Hints.ai_socktype = SOCK_STREAM;
    std::array<char, 10U> temp;
    ::_itoa_s(static_cast<int>(port), temp.data(), 10, 10);
    RetVal = getaddrinfo(address, temp.data(), &Hints, &AddrInfo);
    if (RetVal != 0)
    {
        return false;
    }

    for (AI = AddrInfo; AI != nullptr; AI = AI->ai_next)
    {
        if (AI->ai_family == AF_INET)
        {
            sock4 = socket(AI->ai_family, AI->ai_socktype, AI->ai_protocol);
            if (sock4 == INVALID_SOCKET)
            {
                continue;
            }
            setsockopt(sock4, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<char*>(const_cast<int*>(&one)), sizeof(one));
            SetDefaultSocketOptions4();
            if (connect(sock4, AI->ai_addr, static_cast<int>(AI->ai_addrlen)) != SOCKET_ERROR)
            {
                SetDefaultSocketOptions4();
                break;
            }
            else
            {
                closesocket(sock4);
                sock4 = INVALID_SOCKET;
            }
        }
        if (AI->ai_family == AF_INET6)
        {
            sock6 = socket(AI->ai_family, AI->ai_socktype, AI->ai_protocol);
            if (sock6 == INVALID_SOCKET)
            {
                continue;
            }
            setsockopt(sock6, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<char*>(const_cast<int*>(&one)), sizeof(one));
            SetDefaultSocketOptions6();
            if (connect(sock6, AI->ai_addr, static_cast<int>(AI->ai_addrlen)) != SOCKET_ERROR)
            {
                SetDefaultSocketOptions6();
                break;
            }
            else
            {
                closesocket(sock6);
                sock6 = INVALID_SOCKET;
            }
        }
    }
    freeaddrinfo(AddrInfo);
    if (AI == nullptr)
    {
        return false;
    }
    if (sock4 != INVALID_SOCKET)
    {
        sock = sock4;
    }
    else if (sock6 != INVALID_SOCKET)
    {
        sock = sock6;
    }
    return VTrue;
}
VBool VSocket::CreateBindConnect(const char* const address, const VCard port)
{
    const int one{ 1 };
    int RetVal;
    ADDRINFO Hints, *AddrInfo, *AI;

    std::memset(&Hints, 0, sizeof(Hints));
    Hints.ai_family = PF_UNSPEC;
    Hints.ai_socktype = SOCK_STREAM;
    std::array<char, 10U> temp;
    ::_itoa_s(static_cast<int>(port), temp.data(), 10, 10);
    RetVal = getaddrinfo(address, temp.data(), &Hints, &AddrInfo);
    if (RetVal != 0)
    {
        return false;
    }

    for (AI = AddrInfo; AI != nullptr; AI = AI->ai_next)
    {
        if (AI->ai_family == AF_INET)
        {
            sock4 = socket(AI->ai_family, AI->ai_socktype, AI->ai_protocol);
            if (sock4 == INVALID_SOCKET)
            {
                continue;
            }
            setsockopt(sock4, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<char*>(const_cast<int*>(&one)), sizeof(one));
            SetDefaultSocketOptions4();
            Bind4(0);
            if (connect(sock4, AI->ai_addr, static_cast<int>(AI->ai_addrlen)) != SOCKET_ERROR)
            {
                SetDefaultSocketOptions4();
                break;
            }
            else
            {
                closesocket(sock4);
                sock4 = INVALID_SOCKET;
            }
        }
        if (AI->ai_family == AF_INET6)
        {
            sock6 = socket(AI->ai_family, AI->ai_socktype, AI->ai_protocol);
            if (sock6 == INVALID_SOCKET)
            {
                continue;
            }
            setsockopt(sock6, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<char*>(const_cast<int*>(&one)), sizeof(one));
            SetDefaultSocketOptions6();
            Bind6(0);
            if (connect(sock6, AI->ai_addr, static_cast<int>(AI->ai_addrlen)) != SOCKET_ERROR)
            {
                SetDefaultSocketOptions6();
                break;
            }
            else
            {
                closesocket(sock6);
                sock6 = INVALID_SOCKET;
            }
        }
    }
    freeaddrinfo(AddrInfo);
    if (AI == nullptr)
    {
        return VFalse;
    }
    if (sock4 != INVALID_SOCKET)
    {
        sock = sock4;
    }
    else if (sock6 != INVALID_SOCKET)
    {
        sock = sock6;
    }
    return VTrue;
}

VBool VSocket::CreateBindListen(const VCard port, const VBool localOnly)
{
    const int one{ 1 };
    int RetVal, i;
    ADDRINFO Hints, *AddrInfo, *AI;
    std::array<char, 10U> temp;
    ::_itoa_s(static_cast<int>(port), temp.data(), 10, 10);

    std::memset(&Hints, 0, sizeof(Hints));
    Hints.ai_family = PF_UNSPEC;
    Hints.ai_socktype = SOCK_STREAM;
    Hints.ai_flags = AI_NUMERICHOST | AI_PASSIVE;
    RetVal = getaddrinfo(nullptr, temp.data(), &Hints, &AddrInfo);
    if (RetVal != 0)
    {
        return VFalse;
    }
    for (i = 0, AI = AddrInfo; AI != nullptr; AI = AI->ai_next)
    {
        if (i == FD_SETSIZE)
        {
            break;
        }
        if ((AI->ai_family != PF_INET) && (AI->ai_family != PF_INET6))
        {
            continue;
        }


        if (AI->ai_family == AF_INET)
        {
            sock4 = socket(AI->ai_family, AI->ai_socktype, AI->ai_protocol);
            if (sock4 == INVALID_SOCKET)
            {
                continue;
            }
            setsockopt(sock4, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<char*>(const_cast<int*>(&one)), sizeof(one));
            SetDefaultSocketOptions4();
            if (!Bind4(port, localOnly))
            {
                closesocket(sock4);
                sock4 = INVALID_SOCKET;
                continue;
            }

            if (!Listen4())
            {
                closesocket(sock4);
                sock4 = INVALID_SOCKET;
                continue;
            }
        }

        if (AI->ai_family == AF_INET6)
        {
            sock6 = socket(AI->ai_family, AI->ai_socktype, AI->ai_protocol);
            if (sock6 == INVALID_SOCKET)
            {
                continue;
            }
            setsockopt(sock6, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<char*>(const_cast<int*>(&one)), sizeof(one));
            SetDefaultSocketOptions6();
            if (!Bind6(port, localOnly))
            {
                closesocket(sock6);
                sock6 = INVALID_SOCKET;
                continue;
            }
            if (!Listen6())
            {
                closesocket(sock6);
                sock6 = INVALID_SOCKET;
                continue;
            }
        }
        ++i;
    }
    freeaddrinfo(AddrInfo);
    if (i == 0)
    {
        return VFalse;
    }
    return VTrue;
}

////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////
VBool VSocket::Create()
{
    const int one{ 1 };
    // Check that the old socket was closed
    if (sock != INVALID_SOCKET)
    {
        Close();
    }

    // Create the socket
    if ((sock = socket(AF_INET, SOCK_STREAM, 0)) == INVALID_SOCKET)
    {
        return VFalse;
    }
    if (setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<char*>(const_cast<int*>(&one)), sizeof(one)))
    {
        return VFalse;
    }

    //#endif

    // adzm 2010-08
    SetDefaultSocketOptions();
    return VTrue;
}

////////////////////////////

VBool VSocket::CloseIPV6()
{
    if (sock4 != INVALID_SOCKET)
    {
        Close4();
    }
    if (sock6 != INVALID_SOCKET)
    {
        Close6();
    }
    return true;
}
VBool VSocket::Close4()
{
    vnclog.Print(LL_SOCKINFO, VNCLOG("closing socket\n"));
    shutdown(sock4, SD_BOTH);
    closesocket(sock4);
    sock4 = INVALID_SOCKET;

    //adzm 2009-06-20
    if (m_pPluginInterface)
    {
        delete m_pPluginInterface;
        m_pPluginInterface = nullptr;
        //adzm 2010-05-10
        m_pIntegratedPluginInterface = nullptr;
    }
    return VTrue;
}
VBool VSocket::Close6()
{
    vnclog.Print(LL_SOCKINFO, VNCLOG("closing socket\n"));
    shutdown(sock6, SD_BOTH);
    closesocket(sock6);
    sock6 = INVALID_SOCKET;

    //adzm 2009-06-20
    if (m_pPluginInterface)
    {
        delete m_pPluginInterface;
        m_pPluginInterface = nullptr;
        //adzm 2010-05-10
        m_pIntegratedPluginInterface = nullptr;
    }
    return VTrue;
}

VBool VSocket::CloseIPV4()
{
    if (sock != INVALID_SOCKET)
    {
        vnclog.Print(LL_SOCKINFO, VNCLOG("closing socket\n"));
        shutdown(sock, SD_BOTH);
#ifdef __WIN32__
        closesocket(sock);
#else
        close(sock);
#endif
        sock = INVALID_SOCKET;
    }

    //adzm 2009-06-20
    if (m_pPluginInterface)
    {
        delete m_pPluginInterface;
        m_pPluginInterface = nullptr;
        //adzm 2010-05-10
        m_pIntegratedPluginInterface = nullptr;
    }
    return VTrue;
}


VBool VSocket::Close()
{
    if (settings->getIPV6())
    {
        return CloseIPV6();
    }
    else
    {
        return CloseIPV4();
    }
}


////////////////////////////

VBool VSocket::ShutdownIPV6()
{
    //shutdown both, if not used sock=-1
    if (sock4 != INVALID_SOCKET)
    {
        Shutdown4();
    }
    if (sock6 != INVALID_SOCKET)
    {
        Shutdown6();
    }
    return true;
}
VBool VSocket::Shutdown4()
{
    vnclog.Print(LL_SOCKINFO, VNCLOG("shutdown socket\n"));
    shutdown(sock4, SD_BOTH);
    return VTrue;
}
VBool VSocket::Shutdown6()
{
    vnclog.Print(LL_SOCKINFO, VNCLOG("shutdown socket\n"));
    shutdown(sock6, SD_BOTH);
    return VTrue;
}

VBool VSocket::ShutdownIPV4()
{
    if (sock != INVALID_SOCKET)
    {
        vnclog.Print(LL_SOCKINFO, VNCLOG("shutdown socket\n"));

        shutdown(sock, SD_BOTH);
        closesocket(sock);
        //	  sock = INVALID_SOCKET;
    }
    return VTrue;
}

VBool VSocket::Shutdown()
{
    if (settings->getIPV6())
    {
        return ShutdownIPV6();
    }
    else
    {
        return ShutdownIPV4();
    }
}
////////////////////////////

VBool VSocket::Bind4(const VCard port, const VBool localOnly)
{
    struct sockaddr_in addr;

    // Check that the socket is open!
    if (sock4 == INVALID_SOCKET)
    {
        return VFalse;
    }

    // Set up the address to bind the socket to
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(port));
    if (localOnly)
    {
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    }
    else
    {
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
    }

    // And do the binding
    if (bind(sock4, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR)
    {
        return VFalse;
    }

    return VTrue;
}
VBool VSocket::Bind6(const VCard port, const VBool localOnly)
{
    struct sockaddr_in6 addr;
    std::memset(&addr, 0, sizeof(addr));
    // Check that the socket is open!
    if (sock6 == INVALID_SOCKET)
    {
        return VFalse;
    }

    // Set up the address to bind the socket to
    addr.sin6_family = AF_INET6;
    addr.sin6_port = htons(static_cast<u_short>(port));
    if (localOnly)
    {
        addr.sin6_addr = in6addr_loopback;
    }
    else
    {
        addr.sin6_addr = in6addr_any;
    }

    // And do the binding
    if (bind(sock6, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR)
    {
        [[maybe_unused]] DWORD lerror = static_cast<DWORD>(::WSAGetLastError());
        return VFalse;
    }

    return VTrue;
}

VBool VSocket::Bind(const VCard port, const VBool localOnly)
{
    struct sockaddr_in addr;

    // Check that the socket is open!
    if (sock == INVALID_SOCKET)
    {
        return VFalse;
    }

    // Set up the address to bind the socket to
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(port));
    if (localOnly)
    {
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    }
    else
    {
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
    }

    // And do the binding
    if (bind(sock, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR)
    {
        return VFalse;
    }

    return VTrue;
}


////////////////////////////
VBool VSocket::Connect(const char* const address, const VCard port)
{
    // Check the socket
    if (sock == INVALID_SOCKET)
    {
        return VFalse;
    }

    // Create an address structure and clear it
    struct sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));

    // Fill in the address if possible
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = inet_addr(address);

    // Was the string a valid IP address?
    if (static_cast<int>(addr.sin_addr.s_addr) == -1)
    {
        // No, so get the actual IP address of the host name specified
        struct hostent* pHost = nullptr;
        pHost = gethostbyname(address);
        if (pHost != nullptr)
        {
            if (pHost->h_addr == nullptr)
            {
                return VFalse;
            }
            addr.sin_addr.s_addr = (reinterpret_cast<struct in_addr*>(pHost->h_addr))->s_addr;
        }
        else
        {
            return VFalse;
        }
    }

    // Set the port number in the correct format
    addr.sin_port = htons(static_cast<u_short>(port));

    // Actually connect the socket
    if (connect(sock, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0)
    {
        return VFalse;
    }
    // adzm 2010-08
    SetDefaultSocketOptions();

    return VTrue;
}

////////////////////////////
VBool VSocket::Listen4()
{
    // Check socket
    if (sock4 == INVALID_SOCKET)
    {
        return VFalse;
    }

    // Set it to listen
    if (listen(sock4, 5) == SOCKET_ERROR)
    {
        return VFalse;
    }

    return VTrue;
}
VBool VSocket::Listen6()
{
    // Check socket
    if (sock6 == INVALID_SOCKET)
    {
        return VFalse;
    }

    // Set it to listen
    if (listen(sock6, 5) == SOCKET_ERROR)
    {
        return VFalse;
    }

    return VTrue;
}

VBool VSocket::Listen()
{
    // Check socket
    if (sock == INVALID_SOCKET)
    {
        return VFalse;
    }

    // Set it to listen
    if (listen(sock, 5) == SOCKET_ERROR)
    {
        return VFalse;
    }

    return VTrue;
}
////////////////////////////
VSocket* VSocket::AcceptIPV6()
{
    fd_set SockSet;

    if ((sock4 != INVALID_SOCKET) && (sock6 != INVALID_SOCKET))
    {
        FD_ZERO(&SockSet);
        while (1)
        {
            FD_SET(sock4, &SockSet);
            FD_SET(sock6, &SockSet);
            int result = select(2, &SockSet, nullptr, nullptr, nullptr);
            if (result == SOCKET_ERROR)
            {
                return nullptr;
            }
            if (FD_ISSET(sock4, &SockSet))
            {
                FD_CLR(sock4, &SockSet);
                return Accept4();
            }
            else if (FD_ISSET(sock6, &SockSet))
            {
                FD_CLR(sock6, &SockSet);
                return Accept6();
            }
        }
    }

    else if (sock4 != INVALID_SOCKET)
    {
        return Accept4();
    }
    else if (sock6 != INVALID_SOCKET)
    {
        return Accept6();
    }
    return nullptr;
}

VSocket* VSocket::Accept4()
{
    int new_socket_id;
    VSocket* new_socket;

    // Check this socket
    if (sock4 == INVALID_SOCKET)
    {
        return nullptr;
    }

    VString VSocket::GetPeerName(bool naam)
    {
        if (m_forwardedPeer[0])
            return m_forwardedPeer;
        if (settings->getIPV6())
            return GetPeerNameIPV6(naam);
        else
            return GetPeerNameIPV4(naam);
    }
    ////////////////////////////
    VString VSocket::GetSockNameIPV6()
    {
        if (sock4 != INVALID_SOCKET)
            return GetSockName4();
        if (sock6 != INVALID_SOCKET)
            return GetSockName6();
        return "<unavailable>";
    }

    // Accept an incoming connection
    if ((new_socket_id = accept(sock4, nullptr, nullptr)) == INVALID_SOCKET)
    {
        return nullptr;
    }

    // Create a new VSocket and return it
    new_socket = new VSocket;
    if (new_socket != nullptr)
    {
        new_socket->sock4 = static_cast<SOCKET>(new_socket_id);
    }
    else
    {
        shutdown(static_cast<SOCKET>(new_socket_id), SD_BOTH);
        closesocket(static_cast<SOCKET>(new_socket_id));
        return nullptr;
    }
    // adzm 2010-08
    new_socket->SetDefaultSocketOptions4();

    // Put the socket into non-blocking mode
    return new_socket;
}
VSocket* VSocket::Accept6()
{
    int new_socket_id;
    VSocket* new_socket;

    // Check this socket
    if (sock6 == INVALID_SOCKET)
    {
        return nullptr;
    }

    int optVal;
    int optLen = sizeof(int);
    getsockopt(sock6, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<char*>(&optVal), &optLen);
    optVal = 32 * 1024;
    setsockopt(sock6, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<char*>(&optVal), optLen);

    // Accept an incoming connection
    if ((new_socket_id = accept(sock6, nullptr, nullptr)) == INVALID_SOCKET)
    {
        return nullptr;
    }

    // Create a new VSocket and return it
    new_socket = new VSocket;
    if (new_socket != nullptr)
    {
        new_socket->sock6 = static_cast<SOCKET>(new_socket_id);
    }
    else
    {
        shutdown(static_cast<SOCKET>(new_socket_id), SD_BOTH);
        closesocket(static_cast<SOCKET>(new_socket_id));
        return nullptr;
    }
    // adzm 2010-08
    new_socket->SetDefaultSocketOptions6();

    // Put the socket into non-blocking mode
    return new_socket;
}

void VSocket::SetForwardedPeerName(const char* name) { strncpy_s(m_forwardedPeer, name ? name : "", _TRUNCATE); }

VBool VSocket::CreateBindLoopback4()
{
    if (sock != INVALID_SOCKET || sock4 != INVALID_SOCKET)
        return VFalse;

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET)
        return VFalse;
    const int one = 1;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char*)&one, sizeof(one));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = 0;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, (struct sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR)
    {
        closesocket(s);
        return VFalse;
    }
    sock4 = s;
    sock = s;
    return VTrue;
}

VBool VSocket::ConnectLoopback4(const VCard port)
{
    if (sock4 == INVALID_SOCKET)
        return VFalse;

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(sock4, (struct sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR)
        return VFalse;

    SetDefaultSocketOptions4();
    return VTrue;
}

static VCard SocketPort(SOCKET s, bool peer)
{
    if (s == INVALID_SOCKET)
        return 0;

    struct sockaddr_storage addr;
    int addrsize = sizeof(addr);
    memset(&addr, 0, sizeof(addr));
    int r = peer ? getpeername(s, (struct sockaddr*)&addr, &addrsize) : getsockname(s, (struct sockaddr*)&addr, &addrsize);
    if (r != 0)
        return 0;
    if (addr.ss_family == AF_INET)
        return ntohs(((struct sockaddr_in*)&addr)->sin_port);
    if (addr.ss_family == AF_INET6)
        return ntohs(((struct sockaddr_in6*)&addr)->sin6_port);
    return 0;
}

VCard VSocket::GetSockPort()
{
    if (settings->getIPV6())
        return SocketPort(sock4 != INVALID_SOCKET ? sock4 : sock6, false);
    return SocketPort(sock, false);
}

VCard VSocket::GetPeerPort()
{
    if (settings->getIPV6())
        return SocketPort(sock4 != INVALID_SOCKET ? sock4 : sock6, true);
    return SocketPort(sock, true);
}
// 25 January 2008 jdp

VSocket* VSocket::AcceptIPV4()
{
    SOCKET new_socket_id;
    VSocket* new_socket;

    // Check this socket
    if (sock == INVALID_SOCKET)
    {
        return nullptr;
    }

    int optVal;
    int optLen = sizeof(int);
    getsockopt(sock, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<char*>(&optVal), &optLen);
    optVal = 32 * 1024;
    setsockopt(sock, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<char*>(&optVal), optLen);

    // Accept an incoming connection
    if ((new_socket_id = accept(sock, nullptr, nullptr)) == INVALID_SOCKET)
    {
        return nullptr;
    }

    // Create a new VSocket and return it
    new_socket = new VSocket;
    if (new_socket != nullptr)
    {
        new_socket->sock = new_socket_id;
    }
    else
    {
        shutdown(new_socket_id, SD_BOTH);
        closesocket(new_socket_id);
        return nullptr;
    }
    // adzm 2010-08
    new_socket->SetDefaultSocketOptions();

    // Put the socket into non-blocking mode
    return new_socket;
}

VSocket* VSocket::Accept()
{
    if (settings->getIPV6())
    {
        return AcceptIPV6();
    }
    else
    {
        return AcceptIPV4();
    }
}

////////////////////////////
////////////////////////////

VString VSocket::GetPeerNameIPV6(const bool naam)
{
    if (sock4 != INVALID_SOCKET)
    {
        return GetPeerName4(naam);
    }
    if (sock6 != INVALID_SOCKET)
    {
        return GetPeerName6(naam);
    }
    return const_cast<VString>("<unavailable>");
}
VString VSocket::GetPeerName4([[maybe_unused]] const bool naam)
{
    struct sockaddr_in sockinfo;
    struct in_addr address;
    int sockinfosize = sizeof(sockinfo);
    VString name;

    // Get the peer address for the client socket
    getpeername(sock4, reinterpret_cast<struct sockaddr*>(&sockinfo), &sockinfosize);
    std::memcpy(&address, &sockinfo.sin_addr, sizeof(address));

    name = inet_ntoa(address);
    if (name == nullptr)
    {
        return const_cast<VString>("<unavailable>");
    }
    else
    {
        return name;
    }
}

std::array<char, INET6_ADDRSTRLEN> straddr;
VString VSocket::GetPeerName6([[maybe_unused]] const bool naam)
{
    struct sockaddr_in6 sockinfo;
    struct in6_addr address;
    int sockinfosize = sizeof(sockinfo);
    std::memset(straddr.data(), 0, INET6_ADDRSTRLEN);
    std::memset(&sockinfo, 0, sizeof(sockinfo));
    std::memset(&address, 0, sizeof(address));
    // Get the peer address for the client socket
    getpeername(sock6, reinterpret_cast<struct sockaddr*>(&sockinfo), &sockinfosize);
    std::memcpy(&address, &sockinfo.sin6_addr, sizeof(address));
    inet_ntop(AF_INET6, &address, straddr.data(), sizeof(straddr));
    if (std::strlen(straddr.data()) == 0)
    {
        return const_cast<VString>("<unavailable>");
    }
    else
    {
        return straddr.data();
    }
}

VString VSocket::GetPeerNameIPV4(bool naam)
{
    // the lookup is to slow
    naam = false;
    struct sockaddr_in sockinfo{};
    struct in_addr address{};
    int sockinfosize = sizeof(sockinfo);
    VString name{};

    // Get the peer address for the client socket
    getpeername(sock, reinterpret_cast<struct sockaddr*>(&sockinfo), &sockinfosize);
    std::memcpy(&address, &sockinfo.sin_addr, sizeof(address));



    if (naam)
    {
        struct hostent* remoteHost = gethostbyaddr(reinterpret_cast<char*>(&address), sizeof(address), AF_INET);
        if (remoteHost != nullptr)
        {
            name = remoteHost->h_name;
            return name;
        }
    }

    name = inet_ntoa(address);
    
    if (name == nullptr)
    {
        return const_cast<VString>("<unavailable>");
    }
    else
    {
        return name;
    }
}


VString VSocket::GetPeerName(const bool naam)
{
    if (settings->getIPV6())
    {
        return GetPeerNameIPV6(naam);
    }
    else
    {
        return GetPeerNameIPV4(naam);
    }
}
////////////////////////////
VString VSocket::GetSockNameIPV6()
{
    if (sock4 != INVALID_SOCKET)
    {
        return GetSockName4();
    }
    if (sock6 != INVALID_SOCKET)
    {
        return GetSockName6();
    }
    return const_cast<VString>("<unavailable>");
}

VString VSocket::GetSockName4()
{
    struct sockaddr_in sockinfo;
    struct in_addr address;
    int sockinfosize = sizeof(sockinfo);
    VString name;

    // Get the peer address for the client socket
    getsockname(sock4, reinterpret_cast<struct sockaddr*>(&sockinfo), &sockinfosize);
    std::memcpy(&address, &sockinfo.sin_addr, sizeof(address));

    name = inet_ntoa(address);
    if (name == nullptr)
    {
        return const_cast<VString>("<unavailable>");
    }
    else
    {
        return name;
    }
}
std::array<char, INET6_ADDRSTRLEN> straddr2;
VString VSocket::GetSockName6()
{
    struct sockaddr_in6 sockinfo;
    struct in6_addr address;
    int sockinfosize = sizeof(sockinfo);

    std::memset(straddr2.data(), 0, INET6_ADDRSTRLEN);
    std::memset(&sockinfo, 0, sizeof(sockinfo));
    std::memset(&address, 0, sizeof(address));
    // Get the peer address for the client socket
    getsockname(sock6, reinterpret_cast<struct sockaddr*>(&sockinfo), &sockinfosize);
    std::memcpy(&address, &sockinfo.sin6_addr, sizeof(address));
    inet_ntop(AF_INET6, &address, straddr2.data(), sizeof(straddr2));

    if (std::strlen(straddr2.data()) == 0)
    {
        return const_cast<VString>("<unavailable>");
    }
    else
    {
        return straddr2.data();
    }
}

VString VSocket::GetSockNameIPV4()
{
    struct sockaddr_in sockinfo;
    struct in_addr address;
    int sockinfosize = sizeof(sockinfo);
    VString name;

    // Get the peer address for the client socket
    getsockname(sock, reinterpret_cast<struct sockaddr*>(&sockinfo), &sockinfosize);
    std::memcpy(&address, &sockinfo.sin_addr, sizeof(address));

    name = inet_ntoa(address);
    if (name == nullptr)
    {
        return const_cast<VString>("<unavailable>");
    }
    else
    {
        return name;
    }
}

VString VSocket::GetSockName()
{
    if (settings->getIPV6())
    {
        return GetSockNameIPV6();
    }
    else
    {
        return GetSockNameIPV4();
    }
}
// 25 January 2008 jdp

bool VSocket::GetPeerAddress4(char* const address, int size)
{
    struct sockaddr_in addr;
    int addrsize = sizeof(sockaddr_in);

    if (sock4 == INVALID_SOCKET)
    {
        return false;
    }

    if (getpeername(sock4, reinterpret_cast<struct sockaddr*>(&addr), &addrsize) != 0)
    {
        return false;
    }

    ::_snprintf_s(address, static_cast<size_t>(size), static_cast<size_t>(size), "%s:%d", inet_ntoa(addr.sin_addr), ntohs(addr.sin_port));

    return true;
}
bool VSocket::GetPeerAddress6(char* const address, int size)
{
    struct sockaddr_in6 addr;
    std::memset(&addr, 0, sizeof(addr));
    int addrsize = sizeof(sockaddr_in6);
    std::array<char, INET6_ADDRSTRLEN> straddrLocal;
    std::memset(straddrLocal.data(), 0, INET6_ADDRSTRLEN);
    if (sock6 == INVALID_SOCKET)
    {
        return false;
    }
    if (getpeername(sock6, reinterpret_cast<struct sockaddr*>(&addr), &addrsize) != 0)
    {
        return false;
    }
    inet_ntop(AF_INET6, &addr.sin6_addr, straddrLocal.data(), sizeof(straddrLocal));
    ::_snprintf_s(address, static_cast<size_t>(size), static_cast<size_t>(size), "%s:%d", straddrLocal.data(), ntohs(addr.sin6_port));

    return true;
}

bool VSocket::GetPeerAddress(char* const address, int size)
{
    struct sockaddr_in addr;
    int addrsize = sizeof(sockaddr_in);

    if (sock == INVALID_SOCKET)
    {
        return false;
    }

    if (getpeername(sock, reinterpret_cast<struct sockaddr*>(&addr), &addrsize) != 0)
    {
        return false;
    }

    ::_snprintf_s(address, static_cast<size_t>(size), static_cast<size_t>(size), "%s:%d", inet_ntoa(addr.sin_addr), ntohs(addr.sin_port));

    return true;
}

////////////////////////////

VCard32 VSocket::Resolve4(const char* const address)
{
    VCard32 addr;

    // Try converting the address as IP
    addr = inet_addr(address);

    // Was it a valid IP address?
    if (addr == INADDR_NONE)
    {
        // No, so get the actual IP address of the host name specified
        struct hostent* pHost = nullptr;
        pHost = gethostbyname(address);
        if (pHost != nullptr)
        {
            if (pHost->h_addr == nullptr)
            {
                return 0;
            }
            addr = (reinterpret_cast<struct in_addr*>(pHost->h_addr))->s_addr;
        }
        else
        {
            return 0;
        }
    }

    // Return the resolved IP address as an integer
    return addr;
}
bool VSocket::Resolve6(const char* const address, in6_addr* const addr)
{
    struct addrinfo hint, *info = nullptr;
    std::memset(&hint, 0, sizeof(hint));

    hint.ai_family = AF_UNSPEC;
    hint.ai_flags = AI_NUMERICHOST;
    bool IsIpv6{ false };
    if (getaddrinfo(address, nullptr, &hint, &info) == 0)
    {
        if (info->ai_family == AF_INET6)
        {
            IsIpv6 = true;
            inet_pton(AF_INET6, address, addr);
        }
    }
    freeaddrinfo(info);

    if (!IsIpv6)
    {
        struct addrinfo* serverinfo = nullptr;
        std::memset(&hint, 0, sizeof(hint));
        hint.ai_family = AF_UNSPEC;
        hint.ai_socktype = SOCK_STREAM;
        hint.ai_protocol = IPPROTO_TCP;
        struct sockaddr_in6* pIpv6Addr;
        if (getaddrinfo(address, nullptr, &hint, &serverinfo) == 0)
        {
            struct addrinfo* p;
            for (p = serverinfo; p != nullptr; p = p->ai_next)
            {
                switch (p->ai_family)
                {
                case AF_INET6:
                    IsIpv6 = true;
                    pIpv6Addr = reinterpret_cast<struct sockaddr_in6*>(p->ai_addr);
                    std::memcpy(addr, &(pIpv6Addr->sin6_addr), sizeof(in6_addr));
                    break;
                default:
                    break;
                }
            }
        }
        freeaddrinfo(serverinfo);
    }

    return IsIpv6;
}

VCard32 VSocket::Resolve(const char* const address)
{
    VCard32 addr;

    // Try converting the address as IP
    addr = inet_addr(address);

    // Was it a valid IP address?
    if (addr == INADDR_NONE)
    {
        // No, so get the actual IP address of the host name specified
        struct hostent* pHost = nullptr;
        pHost = gethostbyname(address);
        if (pHost != nullptr)
        {
            if (pHost->h_addr == nullptr)
            {
                return 0;
            }
            addr = (reinterpret_cast<struct in_addr*>(pHost->h_addr))->s_addr;
        }
        else
        {
            return 0;
        }
    }

    // Return the resolved IP address as an integer
    return addr;
}

////////////////////////////
// adzm 2010-08
VBool VSocket::SetDefaultSocketOptions4()
{
    VBool result = VTrue;

    const int one{ 1 };

    if (setsockopt(sock4, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one)))
    {
        result = VFalse;
    }

    int defaultSocketKeepAliveTimeout = m_defaultSocketKeepAliveTimeout;
    if (defaultSocketKeepAliveTimeout > 0)
    {
        if (setsockopt(sock4, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char*>(&one), sizeof(one)))
        {
            result = VFalse;
        }
        else
        {
            DWORD bytes_returned{ 0U };
            tcp_keepalive keepalive_requested;
            tcp_keepalive keepalive_returned;
            ::ZeroMemory(&keepalive_requested, sizeof(keepalive_requested));
            ::ZeroMemory(&keepalive_returned, sizeof(keepalive_returned));

            keepalive_requested.onoff = 1;
            keepalive_requested.keepalivetime = static_cast<ULONG>(defaultSocketKeepAliveTimeout);
            keepalive_requested.keepaliveinterval = 1000;
            // 10 probes always used by default in Windows Vista+; not changeable.

            if (0 != ::WSAIoctl(sock4, SIO_KEEPALIVE_VALS, &keepalive_requested, sizeof(keepalive_requested), &keepalive_returned,
                                sizeof(keepalive_returned), &bytes_returned, nullptr, nullptr))
            {
                result = VFalse;
            }
        }
    }

    assert(result);
    return result;
}
VBool VSocket::SetDefaultSocketOptions6()
{
    VBool result = VTrue;

    const int one{ 1 };

    if (setsockopt(sock6, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one)))
    {
        result = VFalse;
    }

    int defaultSocketKeepAliveTimeout = m_defaultSocketKeepAliveTimeout;
    if (defaultSocketKeepAliveTimeout > 0)
    {
        if (setsockopt(sock6, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char*>(&one), sizeof(one)))
        {
            result = VFalse;
        }
        else
        {
            DWORD bytes_returned{ 0U };
            tcp_keepalive keepalive_requested;
            tcp_keepalive keepalive_returned;
            ::ZeroMemory(&keepalive_requested, sizeof(keepalive_requested));
            ::ZeroMemory(&keepalive_returned, sizeof(keepalive_returned));

            keepalive_requested.onoff = 1;
            keepalive_requested.keepalivetime = static_cast<ULONG>(defaultSocketKeepAliveTimeout);
            keepalive_requested.keepaliveinterval = 1000;
            // 10 probes always used by default in Windows Vista+; not changeable.

            if (0 != ::WSAIoctl(sock6, SIO_KEEPALIVE_VALS, &keepalive_requested, sizeof(keepalive_requested), &keepalive_returned,
                                sizeof(keepalive_returned), &bytes_returned, nullptr, nullptr))
            {
                result = VFalse;
            }
        }
    }

    assert(result);
    return result;
}

VBool VSocket::SetDefaultSocketOptions()
{
    VBool result = VTrue;

    const int one{ 1 };

    if (setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one)))
    {
        result = VFalse;
    }

    int defaultSocketKeepAliveTimeout = m_defaultSocketKeepAliveTimeout;
    if (defaultSocketKeepAliveTimeout > 0)
    {
        if (setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char*>(&one), sizeof(one)))
        {
            result = VFalse;
        }
        else
        {
            DWORD bytes_returned{ 0U };
            tcp_keepalive keepalive_requested;
            tcp_keepalive keepalive_returned;
            ::ZeroMemory(&keepalive_requested, sizeof(keepalive_requested));
            ::ZeroMemory(&keepalive_returned, sizeof(keepalive_returned));

            keepalive_requested.onoff = 1;
            keepalive_requested.keepalivetime = static_cast<ULONG>(defaultSocketKeepAliveTimeout);
            keepalive_requested.keepaliveinterval = 1000;
            // 10 probes always used by default in Windows Vista+; not changeable.

            if (0 != ::WSAIoctl(sock, SIO_KEEPALIVE_VALS, &keepalive_requested, sizeof(keepalive_requested), &keepalive_returned,
                                sizeof(keepalive_returned), &bytes_returned, nullptr, nullptr))
            {
                result = VFalse;
            }
        }
    }
    return result;
}

////////////////////////////
VBool VSocket::SetTimeoutIPV6(const VCard32 msecs)
{
    if (sock4 != INVALID_SOCKET)
    {
        SetTimeout4(msecs);
    }
    if (sock6 != INVALID_SOCKET)
    {
        SetTimeout6(msecs);
    }
    return true;
}

VBool VSocket::SetTimeout4(const VCard32 msecs)
{
    if (LOBYTE(winsockVersion) < 2)
    {
        return VFalse;
    }
    int timeout = static_cast<int>(msecs);
    if (setsockopt(sock4, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char*>(&timeout), sizeof(timeout)) == SOCKET_ERROR)
    {
        return VFalse;
    }
    if (setsockopt(sock4, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<char*>(&timeout), sizeof(timeout)) == SOCKET_ERROR)
    {
        return VFalse;
    }
    return VTrue;
}

VBool VSocket::SetSendTimeoutIPV6(const VCard32 msecs)
{
    if (sock4 != INVALID_SOCKET)
    {
        SetTimeout4(msecs);
    }
    if (sock6 != INVALID_SOCKET)
    {
        SetTimeout6(msecs);
    }
    return true;
}

VBool VSocket::SetRecvTimeoutIPV6(const VCard32 msecs)
{

    if (sock4 != INVALID_SOCKET)
    {
        SetTimeout4(msecs);
    }
    if (sock6 != INVALID_SOCKET)
    {
        SetTimeout6(msecs);
    }
    return true;
}

VBool VSocket::SetSendTimeout4(const VCard32 msecs) { return SetTimeout4(msecs); }

VBool VSocket::SetRecvTimeout4(const VCard32 msecs) { return SetTimeout4(msecs); }
VBool VSocket::SetTimeout6(const VCard32 msecs)
{
    if (LOBYTE(winsockVersion) < 2)
    {
        return VFalse;
    }
    int timeout = static_cast<int>(msecs);
    if (setsockopt(sock6, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char*>(&timeout), sizeof(timeout)) == SOCKET_ERROR)
    {
        return VFalse;
    }
    if (setsockopt(sock6, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<char*>(&timeout), sizeof(timeout)) == SOCKET_ERROR)
    {
        return VFalse;
    }
    return VTrue;
}

VBool VSocket::SetSendTimeout6(const VCard32 msecs) { return SetTimeout6(msecs); }

VBool VSocket::SetRecvTimeout6(const VCard32 msecs) { return SetTimeout6(msecs); }

VBool VSocket::SetTimeoutIPV4(const VCard32 msecs)
{
    if (LOBYTE(winsockVersion) < 2)
    {
        return VFalse;
    }
    DWORD timeout = msecs;
    if (setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char*>(&timeout), sizeof(timeout)) == SOCKET_ERROR)
    {
        return VFalse;
    }
    if (setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<char*>(&timeout), sizeof(timeout)) == SOCKET_ERROR)
    {
        return VFalse;
    }
    return VTrue;
}

VBool VSocket::SetSendTimeoutIPV4(const VCard32 msecs) { return SetTimeout(msecs); }

VBool VSocket::SetRecvTimeoutIPV4(const VCard32 msecs) { return SetTimeout(msecs); }


VBool VSocket::SetTimeout(const VCard32 msecs)
{
    if (settings->getIPV6())
    {
        return SetTimeoutIPV6(msecs);
    }
    else
    {
        return SetTimeoutIPV4(msecs);
    }
}

VBool VSocket::SetSendTimeout(const VCard32 msecs)
{
    if (settings->getIPV6())
    {
        return SetSendTimeoutIPV6(msecs);
    }
    else
    {
        return SetSendTimeoutIPV4(msecs);
    }
}

VBool VSocket::SetRecvTimeout(const VCard32 msecs)
{
    if (settings->getIPV6())
    {
        return SetRecvTimeoutIPV6(msecs);
    }
    else
    {
        return SetRecvTimeoutIPV4(msecs);
    }
}
////////////////////////////
VInt VSocket::SendIPV6(const char* const buff, const VCard bufflen)
{

    if (sock4 != INVALID_SOCKET)
    {
        return SendSock(buff, bufflen, sock4);
    }
    if (sock6 != INVALID_SOCKET)
    {
        return SendSock(buff, bufflen, sock6);
    }
    return false;
}
VInt VSocket::SendSock(const char* const buff, const VCard bufflen, const SOCKET allsock)
{
    //adzm 2010-08-01
    m_LastSentTick = ::GetTickCount();

    unsigned int newsize = queuebuffersize + bufflen;
    char* buff2;
    buff2 = const_cast<char*>(buff);
    unsigned int bufflen2 = bufflen;

    // adzm 2010-09 - flush as soon as we have a full buffer, not if we have exceeded it.
    if (newsize >= G_SENDBUFFER)
    {
        std::memcpy(queuebuffer.data() + queuebuffersize, buff2, G_SENDBUFFER - queuebuffersize);
        if (!sendall(allsock, queuebuffer.data(), G_SENDBUFFER, 0))
        {
            return FALSE;
        }
        //			vnclog.Print(LL_SOCKERR, VNCLOG("SEND  %i\n") ,G_SENDBUFFER);
        buff2 += (G_SENDBUFFER - queuebuffersize);
        bufflen2 -= (G_SENDBUFFER - queuebuffersize);
        queuebuffersize = 0;
        // adzm 2010-09 - flush as soon as we have a full buffer, not if we have exceeded it.
        while (bufflen2 >= G_SENDBUFFER)
        {
            if (!sendall(allsock, buff2, G_SENDBUFFER, 0))
            {
                return false;
            }
            //				vnclog.Print(LL_SOCKERR, VNCLOG("SEND 1 %i\n") ,G_SENDBUFFER);
            buff2 += G_SENDBUFFER;
            bufflen2 -= G_SENDBUFFER;
        }
    }
    std::memcpy(queuebuffer.data() + queuebuffersize, buff2, bufflen2);
    queuebuffersize += bufflen2;
    if (queuebuffersize > 0)
    {
        if (!sendall(allsock, queuebuffer.data(), queuebuffersize, 0))
        {
            return false;
        }
    }
    //	vnclog.Print(LL_SOCKERR, VNCLOG("SEND 2 %i\n") ,queuebuffersize);
    queuebuffersize = 0;
    return static_cast<VInt>(bufflen);
}

VInt VSocket::SendIPV4(const char* const buff, const VCard bufflen)
{
    //adzm 2010-08-01
    m_LastSentTick = ::GetTickCount();

    unsigned int newsize = queuebuffersize + bufflen;
    char* buff2;
    buff2 = const_cast<char*>(buff);
    unsigned int bufflen2 = bufflen;

    // adzm 2010-09 - flush as soon as we have a full buffer, not if we have exceeded it.
    if (newsize >= G_SENDBUFFER)
    {
        std::memcpy(queuebuffer.data() + queuebuffersize, buff2, G_SENDBUFFER - queuebuffersize);
        if (!sendall(sock, queuebuffer.data(), G_SENDBUFFER, 0))
        {
            return FALSE;
        }
        //			vnclog.Print(LL_SOCKERR, VNCLOG("SEND  %i\n") ,G_SENDBUFFER);
        buff2 += (G_SENDBUFFER - queuebuffersize);
        bufflen2 -= (G_SENDBUFFER - queuebuffersize);
        queuebuffersize = 0;
        // adzm 2010-09 - flush as soon as we have a full buffer, not if we have exceeded it.
        while (bufflen2 >= G_SENDBUFFER)
        {
            if (!sendall(sock, buff2, G_SENDBUFFER, 0))
            {
                return false;
            }
            //				vnclog.Print(LL_SOCKERR, VNCLOG("SEND 1 %i\n") ,G_SENDBUFFER);
            buff2 += G_SENDBUFFER;
            bufflen2 -= G_SENDBUFFER;
        }
    }
    std::memcpy(queuebuffer.data() + queuebuffersize, buff2, bufflen2);
    queuebuffersize += bufflen2;
    if (queuebuffersize > 0)
    {
        if (!sendall(sock, queuebuffer.data(), queuebuffersize, 0))
        {
            return false;
        }
    }
    //	vnclog.Print(LL_SOCKERR, VNCLOG("SEND 2 %i\n") ,queuebuffersize);
    queuebuffersize = 0;
    return static_cast<VInt>(bufflen);
}


VInt VSocket::Send(const char* const buff, const VCard bufflen)
{
    if (settings->getIPV6())
    {
        return SendIPV6(buff, bufflen);
    }
    else
    {
        return SendIPV4(buff, bufflen);
    }
}

////////////////////////////
VInt VSocket::SendQueuedIPV6(const char* const buff, const VCard bufflen)
{
    if (sock4 != INVALID_SOCKET)
    {
        return SendQueuedSock(buff, bufflen, sock4);
    }
    if (sock6 != INVALID_SOCKET)
    {
        return SendQueuedSock(buff, bufflen, sock6);
    }
    return false;
}

VInt VSocket::SendQueuedSock(const char* const buff, const VCard bufflen, const SOCKET allsock)
{
    unsigned int newsize = queuebuffersize + bufflen;
    char* buff2;
    buff2 = const_cast<char*>(buff);
    unsigned int bufflen2 = bufflen;

    // adzm 2010-09 - flush as soon as we have a full buffer, not if we have exceeded it.
    if (newsize >= G_SENDBUFFER)
    {
        //adzm 2010-08-01
        m_LastSentTick = ::GetTickCount();

        std::memcpy(queuebuffer.data() + queuebuffersize, buff2, G_SENDBUFFER - queuebuffersize);
        if (!sendall(allsock, queuebuffer.data(), G_SENDBUFFER, 0))
        {
            return FALSE;
        }
        //	vnclog.Print(LL_SOCKERR, VNCLOG("SEND Q  %i\n") ,G_SENDBUFFER);
        buff2 += (G_SENDBUFFER - queuebuffersize);
        bufflen2 -= (G_SENDBUFFER - queuebuffersize);
        queuebuffersize = 0;

        // adzm 2010-09 - flush as soon as we have a full buffer, not if we have exceeded it.
        while (bufflen2 >= G_SENDBUFFER)
        {
            if (!sendall(allsock, buff2, G_SENDBUFFER, 0))
            {
                return false;
            }
            //adzm 2010-08-01
            m_LastSentTick = ::GetTickCount();
            //	vnclog.Print(LL_SOCKERR, VNCLOG("SEND Q  %i\n") ,G_SENDBUFFER);
            buff2 += G_SENDBUFFER;
            bufflen2 -= G_SENDBUFFER;
        }
    }
    std::memcpy(queuebuffer.data() + queuebuffersize, buff2, bufflen2);
    queuebuffersize += bufflen2;
    return static_cast<VInt>(bufflen);
}

VInt VSocket::SendQueuedIPV4(const char* const buff, const VCard bufflen)
{
    unsigned int newsize = queuebuffersize + bufflen;
    char* buff2;
    buff2 = const_cast<char*>(buff);
    unsigned int bufflen2 = bufflen;

    // adzm 2010-09 - flush as soon as we have a full buffer, not if we have exceeded it.
    if (newsize >= G_SENDBUFFER)
    {
        //adzm 2010-08-01
        m_LastSentTick = ::GetTickCount();

        std::memcpy(queuebuffer.data() + queuebuffersize, buff2, G_SENDBUFFER - queuebuffersize);
        if (!sendall(sock, queuebuffer.data(), G_SENDBUFFER, 0))
        {
            return FALSE;
        }
        //	vnclog.Print(LL_SOCKERR, VNCLOG("SEND Q  %i\n") ,G_SENDBUFFER);
        buff2 += (G_SENDBUFFER - queuebuffersize);
        bufflen2 -= (G_SENDBUFFER - queuebuffersize);
        queuebuffersize = 0;

        // adzm 2010-09 - flush as soon as we have a full buffer, not if we have exceeded it.
        while (bufflen2 >= G_SENDBUFFER)
        {
            if (!sendall(sock, buff2, G_SENDBUFFER, 0))
            {
                return false;
            }
            //adzm 2010-08-01
            m_LastSentTick = ::GetTickCount();
            //	vnclog.Print(LL_SOCKERR, VNCLOG("SEND Q  %i\n") ,G_SENDBUFFER);
            buff2 += G_SENDBUFFER;
            bufflen2 -= G_SENDBUFFER;
        }
    }
    std::memcpy(queuebuffer.data() + queuebuffersize, buff2, bufflen2);
    queuebuffersize += bufflen2;
    return static_cast<VInt>(bufflen);
}


VInt VSocket::SendQueued(const char* const buff, const VCard bufflen)
{
    if (settings->getIPV6())
    {
        return SendQueuedIPV6(buff, bufflen);
    }
    else
    {
        return SendQueuedIPV4(buff, bufflen);
    }
}
/////////////////////////////

// sf@2002 - DSMPlugin
VBool VSocket::SendExactIPV6(const char* const buff, const VCard bufflen, const unsigned char msgType)
{
    if (sock4 != INVALID_SOCKET)
    {
        return SendExactSock(buff, bufflen, msgType, sock4);
    }
    if (sock6 != INVALID_SOCKET)
    {
        return SendExactSock(buff, bufflen, msgType, sock6);
    }
    return false;
}
VBool VSocket::SendExactSock(const char* const buff, const VCard bufflen, const unsigned char msgType, const SOCKET allsock)
{
    if (allsock == -1)
    {
        return VFalse;
    }
    //vnclog.Print(LL_SOCKERR, VNCLOG("SendExactMsg %i\n") ,bufflen);
    // adzm 2010-09
    if (!IsPluginStreamingOut() && m_fUsePlugin && m_pDSMPlugin->IsEnabled())
    {
        // Send the transformed message type first
        char t = static_cast<char>(msgType);
        SendExact(&t, 1);
        // Then we send the transformed rfb message content
        SendExact(buff, bufflen);
    }
    else
    {
        SendExact(buff, bufflen);
    }

    return VTrue;
}

VBool VSocket::SendExactIPV4(const char* const buff, const VCard bufflen, const unsigned char msgType)
{
    if (sock == -1)
    {
        return VFalse;
    }
    //vnclog.Print(LL_SOCKERR, VNCLOG("SendExactMsg %i\n") ,bufflen);
    // adzm 2010-09
    if (!IsPluginStreamingOut() && m_fUsePlugin && m_pDSMPlugin->IsEnabled())
    {
        // Send the transformed message type first
        char t = static_cast<char>(msgType);
        SendExact(&t, 1);
        // Then we send the transformed rfb message content
        SendExact(buff, bufflen);
    }
    else
    {
        SendExact(buff, bufflen);
    }

    return VTrue;
}

VInt VSocket::SendExact(const char* const buff, const VCard bufflen, const unsigned char msgType)
{
    if (settings->getIPV6())
    {
        return SendExactIPV6(buff, bufflen, msgType);
    }
    else
    {
        return SendExactIPV4(buff, bufflen, msgType);
    }
}


VBool VSocket::SendExactQueueIPV6(const char* const buff, const VCard bufflen, const unsigned char msgType)
{
    if (sock4 != INVALID_SOCKET)
    {
        return SendExactQueueSock(buff, bufflen, msgType, sock4);
    }
    if (sock6 != INVALID_SOCKET)
    {
        return SendExactQueueSock(buff, bufflen, msgType, sock6);
    }
    return false;
}
VBool VSocket::SendExactQueueSock(const char* const buff, const VCard bufflen, const unsigned char msgType, const SOCKET allsock)
{
    if (allsock == -1)
    {
        return VFalse;
    }
    //vnclog.Print(LL_SOCKERR, VNCLOG("SendExactMsg %i\n") ,bufflen);
    // adzm 2010-09
    if (!IsPluginStreamingOut() && m_fUsePlugin && m_pDSMPlugin->IsEnabled())
    {
        // Send the transformed message type first
        char t = static_cast<char>(msgType);
        SendExactQueue(&t, 1);
        // Then we send the transformed rfb message content
        SendExactQueue(buff, bufflen);
    }
    else
    {
        SendExactQueue(buff, bufflen);
    }

    return VTrue;
}

//adzm 2010-09 - minimize packets. SendExact flushes the queue.
VBool VSocket::SendExactQueueIPV4(const char* const buff, const VCard bufflen, const unsigned char msgType)
{
    if (sock == -1)
    {
        return VFalse;
    }
    //vnclog.Print(LL_SOCKERR, VNCLOG("SendExactMsg %i\n") ,bufflen);
    // adzm 2010-09
    if (!IsPluginStreamingOut() && m_fUsePlugin && m_pDSMPlugin->IsEnabled())
    {
        // Send the transformed message type first
        char t = static_cast<char>(msgType);
        SendExactQueue(&t, 1);
        // Then we send the transformed rfb message content
        SendExactQueue(buff, bufflen);
    }
    else
    {
        SendExactQueue(buff, bufflen);
    }

    return VTrue;
}


VInt VSocket::SendExactQueue(const char* const buff, const VCard bufflen, const unsigned char msgType)
{
    if (settings->getIPV6())
    {
        return SendExactQueueIPV6(buff, bufflen, msgType);
    }
    else
    {
        return SendExactQueueIPV4(buff, bufflen, msgType);
    }
}
//////////////////////////////////////////
VBool VSocket::SendExactIPV6(const char* const buff, const VCard bufflen)
{
    if (m_tlsCallbacks && m_tlsCallbacks->send)
    {
        if (bufflen <= 0)
        {
            return VTrue;
        }
        return m_tlsCallbacks->send(buff, static_cast<int>(bufflen)) ? VTrue : VFalse;
    }
    if (sock4 != INVALID_SOCKET)
    {
        return SendExactSock(buff, bufflen, sock4);
    }
    if (sock6 != INVALID_SOCKET)
    {
        return SendExactSock(buff, bufflen, sock6);
    }
    return false;
}

VBool VSocket::SendExactSock(const char* const buff, const VCard bufflen, const SOCKET allsock)
{
    if (allsock == -1)
    {
        return VFalse;
    }
    //adzm 2010-09
    if (bufflen <= 0)
    {
        return VTrue;
    }
    //	vnclog.Print(LL_SOCKERR, VNCLOG("SendExact %i\n") ,bufflen);
    // sf@2002 - DSMPlugin
    VCard nBufflen = bufflen;
    char* pBuffer{ nullptr };
    if (m_fUsePlugin && m_pDSMPlugin->IsEnabled())
    {
        // omni_mutex_lock l(m_TransMutex);

        // If required to store data into memory
        if (m_fWriteToNetRectBuf)
        {
            std::memcpy(reinterpret_cast<char*>((m_pNetRectBuf + m_nNetRectBufOffset)), buff, bufflen);
            m_nNetRectBufOffset += bufflen;
            return VTrue;
        }
        else // Tell the plugin to transform data
        {
            int nTransDataLen{ 0 };
            //adzm 2009-06-20
            pBuffer = reinterpret_cast<char*>(TransformBuffer(reinterpret_cast<BYTE*>(const_cast<char*>(buff)), static_cast<int>(bufflen), &nTransDataLen));
            if ((pBuffer == nullptr) || ((bufflen > 0) && (nTransDataLen == 0)))
            {
                // throw WarningException("SendExact: DSMPlugin-TransformBuffer Error.");
            }
            nBufflen = static_cast<VCard>(nTransDataLen);
        }
    }
    else
    {
        pBuffer = const_cast<char*>(buff);
    }

    VInt result = Send(pBuffer, nBufflen);
    return result == static_cast<VInt>(nBufflen);
}

VBool VSocket::SendExactIPV4(const char* const buff, const VCard bufflen)
{
    if (sock == -1)
    {
        return VFalse;
    }
    //adzm 2010-09
    if (bufflen <= 0)
    {
        return VTrue;
    }
    // Native TLS: encrypt and send directly, bypassing DSMPlugin.
    if (m_tlsCallbacks && m_tlsCallbacks->send)
    {
        return m_tlsCallbacks->send(buff, static_cast<int>(bufflen)) ? VTrue : VFalse;
    }
    //	vnclog.Print(LL_SOCKERR, VNCLOG("SendExact %i\n") ,bufflen);
    // sf@2002 - DSMPlugin
    VCard nBufflen = bufflen;
    char* pBuffer{ nullptr };
    if (m_fUsePlugin && m_pDSMPlugin->IsEnabled())
    {
        // omni_mutex_lock l(m_TransMutex);

        // If required to store data into memory
        if (m_fWriteToNetRectBuf)
        {
            std::memcpy(reinterpret_cast<char*>((m_pNetRectBuf + m_nNetRectBufOffset)), buff, bufflen);
            m_nNetRectBufOffset += bufflen;
            return VTrue;
        }
        else // Tell the plugin to transform data
        {
            int nTransDataLen{ 0 };
            //adzm 2009-06-20
            pBuffer = reinterpret_cast<char*>(TransformBuffer(reinterpret_cast<BYTE*>(const_cast<char*>(buff)), static_cast<int>(bufflen), &nTransDataLen));
            if ((pBuffer == nullptr) || ((bufflen > 0) && (nTransDataLen == 0)))
            {
                // throw WarningException("SendExact: DSMPlugin-TransformBuffer Error.");
            }
            nBufflen = static_cast<VCard>(nTransDataLen);
        }
    }
    else
    {
        pBuffer = const_cast<char*>(buff);
    }

    VInt result = Send(pBuffer, nBufflen);
    return result == static_cast<VInt>(nBufflen);
}


VInt VSocket::SendExact(const char* const buff, const VCard bufflen)
{
    if (settings->getIPV6())
    {
        return SendExactIPV6(buff, bufflen);
    }
    else
    {
        return SendExactIPV4(buff, bufflen);
    }
}
///////////////////////////////////////

VBool VSocket::SendExactQueueIPV6(const char* const buff, const VCard bufflen)
{
    if (m_tlsCallbacks && m_tlsCallbacks->send)
    {
        if (bufflen <= 0)
        {
            return VTrue;
        }
        return m_tlsCallbacks->send(buff, static_cast<int>(bufflen)) ? VTrue : VFalse;
    }
    if (sock4 != INVALID_SOCKET)
    {
        return SendExactQueueSock(buff, bufflen, sock4);
    }
    if (sock6 != INVALID_SOCKET)
    {
        return SendExactQueueSock(buff, bufflen, sock6);
    }
    return false;
}
VBool VSocket::SendExactQueueSock(const char* const buff, const VCard bufflen, const SOCKET allsock)
{
    if (allsock == -1)
    {
        return VFalse;
    }
    //adzm 2010-09
    if (bufflen <= 0)
    {
        return VTrue;
    }
    //	vnclog.Print(LL_SOCKERR, VNCLOG("SendExactQueue %i %i\n") ,bufflen,queuebuffersize);
    //	vnclog.Print(LL_SOCKERR, VNCLOG("socket size %i\n") ,bufflen);
    // sf@2002 - DSMPlugin
    VCard nBufflen = bufflen;
    char* pBuffer{ nullptr };
    if (m_fUsePlugin && m_pDSMPlugin->IsEnabled())
    {
        // omni_mutex_lock l(m_TransMutex);

        // If required to store data into memory
        if (m_fWriteToNetRectBuf)
        {
            std::memcpy(reinterpret_cast<char*>((m_pNetRectBuf + m_nNetRectBufOffset)), buff, bufflen);
            m_nNetRectBufOffset += bufflen;
            return VTrue;
        }
        else // Tell the plugin to transform data
        {
            int nTransDataLen{ 0 };
            //adzm 2009-06-20
            pBuffer = reinterpret_cast<char*>(TransformBuffer(reinterpret_cast<BYTE*>(const_cast<char*>(buff)), static_cast<int>(bufflen), &nTransDataLen));
            if ((pBuffer == nullptr) || ((bufflen > 0) && (nTransDataLen == 0)))
            {
                // throw WarningException("SendExact: DSMPlugin-TransformBuffer Error.");
            }
            nBufflen = static_cast<VCard>(nTransDataLen);
        }
    }
    else
    {
        pBuffer = const_cast<char*>(buff);
    }

    VInt result = SendQueued(pBuffer, nBufflen);
    return result == static_cast<VInt>(nBufflen);
}

VBool VSocket::SendExactQueueIPV4(const char* const buff, const VCard bufflen)
{
    if (sock == -1)
    {
        return VFalse;
    }
    //adzm 2010-09
    if (bufflen <= 0)
    {
        return VTrue;
    }
    // Native TLS: send immediately; the queue is not used with TLS.
    if (m_tlsCallbacks && m_tlsCallbacks->send)
    {
        return m_tlsCallbacks->send(buff, static_cast<int>(bufflen)) ? VTrue : VFalse;
    }
    //	vnclog.Print(LL_SOCKERR, VNCLOG("SendExactQueue %i %i\n") ,bufflen,queuebuffersize);
    //	vnclog.Print(LL_SOCKERR, VNCLOG("socket size %i\n") ,bufflen);
    // sf@2002 - DSMPlugin
    VCard nBufflen = bufflen;
    char* pBuffer{ nullptr };
    if (m_fUsePlugin && m_pDSMPlugin->IsEnabled())
    {
        // omni_mutex_lock l(m_TransMutex);

        // If required to store data into memory
        if (m_fWriteToNetRectBuf)
        {
            std::memcpy(reinterpret_cast<char*>((m_pNetRectBuf + m_nNetRectBufOffset)), buff, bufflen);
            m_nNetRectBufOffset += bufflen;
            return VTrue;
        }
        else // Tell the plugin to transform data
        {
            int nTransDataLen{ 0 };
            //adzm 2009-06-20
            pBuffer = reinterpret_cast<char*>(TransformBuffer(reinterpret_cast<BYTE*>(const_cast<char*>(buff)), static_cast<int>(bufflen), &nTransDataLen));
            if ((pBuffer == nullptr) || ((bufflen > 0) && (nTransDataLen == 0)))
            {
                // throw WarningException("SendExact: DSMPlugin-TransformBuffer Error.");
            }
            nBufflen = static_cast<VCard>(nTransDataLen);
        }
    }
    else
    {
        pBuffer = const_cast<char*>(buff);
    }

    VInt result = SendQueued(pBuffer, nBufflen);
    return result == static_cast<VInt>(nBufflen);
}

VInt VSocket::SendExactQueue(const char* const buff, const VCard bufflen)
{
    if (settings->getIPV6())
    {
        return SendExactQueueIPV6(buff, bufflen);
    }
    else
    {
        return SendExactQueueIPV4(buff, bufflen);
    }
}
//////////////////////////////////////////
VBool VSocket::SendExactIPV6(const char* buff, const VCard bufflen)
{
    if (m_tlsCallbacks && m_tlsCallbacks->send)
    {
        if (bufflen <= 0)
            return VTrue;
        return m_tlsCallbacks->send(buff, (int)bufflen) ? VTrue : VFalse;
    }
    if (sock4 != INVALID_SOCKET)
        return SendExactSock(buff, bufflen, sock4);
    if (sock6 != INVALID_SOCKET)
        return SendExactSock(buff, bufflen, sock6);
    return false;
}

VBool VSocket::SendExactSock(const char* buff, const VCard bufflen, SOCKET allsock)
{
    if (allsock == -1)
        return VFalse;
    //adzm 2010-09
    if (bufflen <= 0)
    {
        return VTrue;
    }
    // Native TLS: encrypt and send directly, bypassing DSMPlugin.
    if (m_tlsCallbacks && m_tlsCallbacks->send)
        return m_tlsCallbacks->send(buff, (int)bufflen) ? VTrue : VFalse;
    //	vnclog.Print(LL_SOCKERR, VNCLOG("SendExact %i\n") ,bufflen);
    // sf@2002 - DSMPlugin
    VCard nBufflen = bufflen;
    char* pBuffer = nullptr;
    if (m_fUsePlugin && m_pDSMPlugin->IsEnabled())
    {
        // omni_mutex_lock l(m_TransMutex);

        // If required to store data into memory
        if (m_fWriteToNetRectBuf)
        {
            memcpy((char*)(m_pNetRectBuf + m_nNetRectBufOffset), buff, bufflen);
            m_nNetRectBufOffset += bufflen;
            return VTrue;
        }
        else // Tell the plugin to transform data
        {
            int nTransDataLen = 0;
            //adzm 2009-06-20
            pBuffer = (char*)(TransformBuffer((BYTE*)buff, bufflen, &nTransDataLen));
            if (pBuffer == nullptr || (bufflen > 0 && nTransDataLen == 0))
            {
                // throw WarningException("SendExact: DSMPlugin-TransformBuffer Error.");
            }
            nBufflen = nTransDataLen;
        }
    }
    else
        pBuffer = (char*)buff;

    VInt result = Send(pBuffer, nBufflen);
    return result == (VInt)nBufflen;
}

VBool VSocket::SendExactIPV4(const char* buff, const VCard bufflen)
{
    if (sock == -1)
        return VFalse;
    //adzm 2010-09
    if (bufflen <= 0)
    {
        return VTrue;
    }
    if (m_tlsCallbacks && m_tlsCallbacks->send)
        return m_tlsCallbacks->send(buff, (int)bufflen) ? VTrue : VFalse;
    //	vnclog.Print(LL_SOCKERR, VNCLOG("SendExact %i\n") ,bufflen);
    // sf@2002 - DSMPlugin
    VCard nBufflen = bufflen;
    char* pBuffer = nullptr;
    if (m_fUsePlugin && m_pDSMPlugin->IsEnabled())
    {
        // omni_mutex_lock l(m_TransMutex);

        // If required to store data into memory
        if (m_fWriteToNetRectBuf)
        {
            memcpy((char*)(m_pNetRectBuf + m_nNetRectBufOffset), buff, bufflen);
            m_nNetRectBufOffset += bufflen;
            return VTrue;
        }
        else // Tell the plugin to transform data
        {
            int nTransDataLen = 0;
            //adzm 2009-06-20
            pBuffer = (char*)(TransformBuffer((BYTE*)buff, bufflen, &nTransDataLen));
            if (pBuffer == nullptr || (bufflen > 0 && nTransDataLen == 0))
            {
                // throw WarningException("SendExact: DSMPlugin-TransformBuffer Error.");
            }
            nBufflen = nTransDataLen;
        }
    }
    else
        pBuffer = (char*)buff;

    VInt result = Send(pBuffer, nBufflen);
    return result == (VInt)nBufflen;
}


VInt VSocket::SendExact(const char* buff, const VCard bufflen)
{
    if (settings->getIPV6())
        return SendExactIPV6(buff, bufflen);
    else
        return SendExactIPV4(buff, bufflen);
}

VBool VSocket::ClearQueueSock(const SOCKET allsock)
{
    if (allsock == -1)
    {
        return VFalse;
    }
    if (queuebuffersize != 0)
    {
        //adzm 2010-08-01
        m_LastSentTick = ::GetTickCount();
        //adzm 2010-09 - return a bool in ClearQueue
        if (!sendall(allsock, queuebuffer.data(), queuebuffersize, 0))
        {
            return VFalse;
        }
        queuebuffersize = 0;
    }
    GetOptimalSndBuf();
    return VTrue;
}
VBool VSocket::ClearQueueIPV4()
{
    if (sock == -1)
    {
        return VFalse;
    }
    if (queuebuffersize != 0)
    {
        //adzm 2010-08-01
        m_LastSentTick = ::GetTickCount();
        //adzm 2010-09 - return a bool in ClearQueue
        if (!sendall(sock, queuebuffer.data(), queuebuffersize, 0))
        {
            return VFalse;
        }
        queuebuffersize = 0;
    }
    GetOptimalSndBuf();
    return VTrue;
}

VInt VSocket::ClearQueue()
{
    if (settings->getIPV6())
    {
        return ClearQueueIPV6();
    }
    else
    {
        return ClearQueueIPV4();
    }
}
////////////////////////////
VInt VSocket::ReadIPV6(char* const buff, const VCard bufflen)
{
    if (sock4 != INVALID_SOCKET)
    {
        return ReadSock(buff, bufflen, sock4);
    }
    if (sock6 != INVALID_SOCKET)
    {
        return ReadSock(buff, bufflen, sock6);
    }
    return false;
}
VInt VSocket::ReadSock(char* const buff, const VCard bufflen, const SOCKET allsock)
{
    if (allsock == -1)
    {
        return static_cast<VInt>(allsock);
    }
    [[maybe_unused]] const int counter{ 0 };
    int s{ 0 };
    s = recv(allsock, buff, static_cast<int>(bufflen), 0);
    return s;
}

VInt VSocket::ReadIPV4(char* const buff, const VCard bufflen)
{
    if (sock == -1)
    {
        return -1;
    }
    int s{ 0 };
    s = recv(sock, buff, static_cast<int>(bufflen), 0);
    return s;
}


VInt VSocket::Read(char* const buff, const VCard bufflen)
{
    if (settings->getIPV6())
    {
        return ReadIPV6(buff, bufflen);
    }
    else
    {
        return ReadIPV4(buff, bufflen);
    }
}
////////////////////////////

VBool VSocket::ReadExactIPV6(char* buff, const VCard bufflen)
{
    if (m_tlsCallbacks && m_tlsCallbacks->recv)
    {
        if (bufflen <= 0)
        {
            return VTrue;
        }
        VCard remaining = bufflen;
        while (remaining > 0)
        {
            int got{ 0 };
            if (!m_tlsCallbacks->recv(buff, static_cast<int>(remaining), &got) || (got == 0))
            {
                return VFalse;
            }
            buff += got;
            remaining -= static_cast<VCard>(got);
        }
        return VTrue;
    }
    if (sock4 != INVALID_SOCKET)
    {
        return ReadExactSock(buff, bufflen, sock4);
    }
    if (sock6 != INVALID_SOCKET)
    {
        return ReadExactSock(buff, bufflen, sock6);
    }
    return false;
}
VBool VSocket::ReadExactSock(char* buff, const VCard bufflen, const SOCKET allsock)
{
    if (allsock == -1)
    {
        return VFalse;
    }
    //adzm 2010-09
    if (bufflen <= 0)
    {
        return VTrue;
    }
    int n;
    VCard currlen = bufflen;

    // sf@2002 - DSM Plugin
    if (m_fUsePlugin && m_pDSMPlugin->IsEnabled())
    {
        //omni_mutex_lock l(m_pDSMPlugin->m_RestMutex);
        //adzm 2009-06-20 - don't lock if we are using the new interface
        omni_mutex_conditional_lock l(m_pDSMPlugin->m_RestMutex, m_pPluginInterface ? false : true);

        // Get the DSMPlugin destination buffer where to put transformed incoming data
        // The number of bytes to read calculated from bufflen is given back in nTransDataLen
        int nTransDataLen{ 0 };
        //adzm 2009-06-20
        BYTE* pTransBuffer = RestoreBufferStep1(nullptr, static_cast<int>(bufflen), &nTransDataLen);
        if (pTransBuffer == nullptr)
        {
            // m_pDSMPlugin->RestoreBufferUnlock();
            // throw WarningException("WriteExact: DSMPlugin-RestoreBuffer Alloc Error.");
            vnclog.Print(LL_SOCKERR, VNCLOG("WriteExact: DSMPlugin-RestoreBuffer Alloc Error\n"));
            return VFalse;
        }

        // Read bytes directly into Plugin Dest Rest. buffer
        const int nTransDataLenSave = nTransDataLen;
        while (nTransDataLen > 0)
        {
            // Try to read some data in
            n = Read(reinterpret_cast<char*>(pTransBuffer), static_cast<VCard>(nTransDataLen));
            if (n > 0)
            {
                // Adjust the buffer position and size
                pTransBuffer += n;
                nTransDataLen -= n;
            }
            else if (n == 0)
            {
                //m_pDSMPlugin->RestoreBufferUnlock();
                vnclog.Print(LL_SOCKERR, VNCLOG("zero bytes read1\n"));
                return VFalse;
            }
            else
            {
                if (::WSAGetLastError() != WSAEWOULDBLOCK)
                {
                    //m_pDSMPlugin->RestoreBufferUnlock();
                    vnclog.Print(LL_SOCKERR, VNCLOG("socket error 1: %d\n"), ::WSAGetLastError());
                    return VFalse;
                }
            }
        }

        // Ask plugin to restore data from rest. buffer into inbuf
        int nRestDataLen{ 0 };
        nTransDataLen = nTransDataLenSave;
        //adzm 2009-06-20
        [[maybe_unused]] BYTE* pPipo = RestoreBufferStep2(reinterpret_cast<BYTE*>(buff), nTransDataLen, &nRestDataLen);

        // Check if we actually get the real original data length
        if (static_cast<VCard>(nRestDataLen) != bufflen)
        {
            // throw WarningException("WriteExact: DSMPlugin-RestoreBuffer Error.");
        }
    }
    else // Non-Transformed
    {
        while (currlen > 0)
        {
            // Try to read some data in
            n = Read(buff, currlen);

            if (n > 0)
            {
                // Adjust the buffer position and size
                buff += n;
                currlen -= static_cast<VCard>(n);
            }
            else if (n == 0)
            {
                vnclog.Print(LL_SOCKERR, VNCLOG("zero bytes read2\n"));

                return VFalse;
            }
            else
            {
                if (::WSAGetLastError() != WSAEWOULDBLOCK)
                {
                    //int aa=WSAGetLastError();
                    //vnclog.Print(LL_SOCKERR, VNCLOG("socket error 2: %d\n"), aa);
                    return VFalse;
                }
            }
        }
    }

    return VTrue;
}

VBool VSocket::ReadExactIPV4(char* buff, const VCard bufflen)
{
    if (sock == -1)
    {
        vnclog.Print(LL_CONNERR, VNCLOG("ReadExactIPV4: sock==-1 (closed)\n"));
        return VFalse;
    }
    //adzm 2010-09
    if (bufflen <= 0)
    {
        return VTrue;
    }
    // Native TLS: decrypt exactly bufflen bytes.
    if (m_tlsCallbacks && m_tlsCallbacks->recv)
    {
        VCard remaining = bufflen;
        while (remaining > 0)
        {
            int got{ 0 };
            if (!m_tlsCallbacks->recv(buff, static_cast<int>(remaining), &got) || (got == 0))
            {
                vnclog.Print(LL_CONNERR, VNCLOG("ReadExactIPV4: TLS recv failed, remaining=%u got=%d\n"),
                             static_cast<unsigned>(remaining), got);
                return VFalse;
            }
            buff += got;
            remaining -= static_cast<VCard>(got);
        }
        return VTrue;
    }
    int n;
    VCard currlen = bufflen;

    // sf@2002 - DSM Plugin
    if (m_fUsePlugin && m_pDSMPlugin->IsEnabled())
    {
        //omni_mutex_lock l(m_pDSMPlugin->m_RestMutex);
        //adzm 2009-06-20 - don't lock if we are using the new interface
        omni_mutex_conditional_lock l(m_pDSMPlugin->m_RestMutex, m_pPluginInterface ? false : true);

        // Get the DSMPlugin destination buffer where to put transformed incoming data
        // The number of bytes to read calculated from bufflen is given back in nTransDataLen
        int nTransDataLen{ 0 };
        //adzm 2009-06-20
        BYTE* pTransBuffer = RestoreBufferStep1(nullptr, static_cast<int>(bufflen), &nTransDataLen);
        if (pTransBuffer == nullptr)
        {
            // m_pDSMPlugin->RestoreBufferUnlock();
            // throw WarningException("WriteExact: DSMPlugin-RestoreBuffer Alloc Error.");
            vnclog.Print(LL_SOCKERR, VNCLOG("WriteExact: DSMPlugin-RestoreBuffer Alloc Error\n"));
            return VFalse;
        }

        // Read bytes directly into Plugin Dest Rest. buffer
        const int nTransDataLenSave = nTransDataLen;
        while (nTransDataLen > 0)
        {
            // Try to read some data in
            n = Read(reinterpret_cast<char*>(pTransBuffer), static_cast<VCard>(nTransDataLen));
            if (n > 0)
            {
                // Adjust the buffer position and size
                pTransBuffer += n;
                nTransDataLen -= n;
            }
            else if (n == 0)
            {
                //m_pDSMPlugin->RestoreBufferUnlock();
                vnclog.Print(LL_SOCKERR, VNCLOG("zero bytes read1\n"));
                return VFalse;
            }
            else
            {
                if (::WSAGetLastError() != WSAEWOULDBLOCK)
                {
                    //m_pDSMPlugin->RestoreBufferUnlock();
                    vnclog.Print(LL_SOCKERR, VNCLOG("socket error 1: %d\n"), ::WSAGetLastError());
                    return VFalse;
                }
            }
        }

        // Ask plugin to restore data from rest. buffer into inbuf
        int nRestDataLen{ 0 };
        nTransDataLen = nTransDataLenSave;
        //adzm 2009-06-20
        RestoreBufferStep2(reinterpret_cast<BYTE*>(buff), nTransDataLen, &nRestDataLen);

        // Check if we actually get the real original data length
        if (static_cast<VCard>(nRestDataLen) != bufflen)
        {
            // throw WarningException("WriteExact: DSMPlugin-RestoreBuffer Error.");
        }
    }
    else // Non-Transformed
    {
        while (currlen > 0)
        {
            // Try to read some data in
            n = Read(buff, currlen);

            if (n > 0)
            {
                // Adjust the buffer position and size
                buff += n;
                currlen -= static_cast<VCard>(n);
            }
            else if (n == 0)
            {
                vnclog.Print(LL_SOCKERR, VNCLOG("zero bytes read2\n"));

                return VFalse;
            }
            else
            {
                if (::WSAGetLastError() != WSAEWOULDBLOCK)
                {
                    vnclog.Print(LL_SOCKERR, VNCLOG("ReadExact sock error: %d\n"), ::WSAGetLastError());
                    return VFalse;
                }
            }
        }
    }

    return VTrue;
}



VBool VSocket::ReadExact(char* const buff, const VCard bufflen)
{
    if (settings->getIPV6())
    {
        return ReadExactIPV6(buff, bufflen);
    }
    else
    {
        return ReadExactIPV4(buff, bufflen);
    }
}

//
// sf@2002 - DSMPlugin
//

//adzm 2009-06-20
void VSocket::SetDSMPluginPointer(CDSMPlugin* pDSMPlugin)
{
    m_pDSMPlugin = pDSMPlugin;

    if (m_pPluginInterface)
    {
        delete m_pPluginInterface;
        m_pPluginInterface = nullptr;
        //adzm 2010-05-10
        m_pIntegratedPluginInterface = nullptr;
    }

    if (m_pDSMPlugin && m_pDSMPlugin->SupportsMultithreaded())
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
        m_pPluginInterface = nullptr;
        m_pIntegratedPluginInterface = nullptr;
    }
}

//adzm 2010-05-12 - dsmplugin config
void VSocket::SetDSMPluginConfig(char* const szDSMPluginConfig)
{
    if (m_pIntegratedPluginInterface)
    {
        m_pIntegratedPluginInterface->SetServerOptions(szDSMPluginConfig);
    }
}

//
// Tell the plugin to do its transformation on the source data buffer
// Return: pointer on the new transformed buffer (allocated by the plugin)
// nTransformedDataLen is the number of bytes contained in the transformed buffer
//adzm 2009-06-20
BYTE* VSocket::TransformBuffer(BYTE* const pDataBuffer, const int nDataLen, int* const pnTransformedDataLen)
{
    if (m_pPluginInterface)
    {
        return m_pPluginInterface->TransformBuffer(pDataBuffer, nDataLen, pnTransformedDataLen);
    }
    else
    {
        return m_pDSMPlugin->TransformBuffer(pDataBuffer, nDataLen, pnTransformedDataLen);
    }
}


// - If pRestoredDataBuffer = NULL, the plugin check its local buffer and return the pointer
// - Otherwise, restore data contained in its rest. buffer and put the result in pRestoredDataBuffer
//   pnRestoredDataLen is the number bytes put in pRestoredDataBuffers
//adzm 2009-06-20
BYTE* VSocket::RestoreBufferStep1(BYTE* const pRestoredDataBuffer, const int nDataLen, int* const pnRestoredDataLen)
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

//adzm 2009-06-20
BYTE* VSocket::RestoreBufferStep2(BYTE* const pRestoredDataBuffer, const int nDataLen, int* const pnRestoredDataLen)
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
void VSocket::CheckNetRectBufferSize(const int nBufSize)
{
    omni_mutex_lock l(m_CheckMutex, 3);

    if (m_nNetRectBufSize > nBufSize)
    {
        return;
    }

    BYTE* newbuf = new BYTE[static_cast<unsigned long long>(nBufSize + 256)];
    if (newbuf == nullptr)
    {
        // throw ErrorException("Insufficient memory to allocate network crypt buffer.");
    }

    if (m_pNetRectBuf != nullptr)
    {
        // memcpy(newbuf, m_pNetRectBuf, m_nNetRectBufSize);
        delete[] m_pNetRectBuf;
    }

    m_pNetRectBuf = newbuf;
    m_nNetRectBufSize = nBufSize + 256;
    // vnclog.Print(4, _T("crypt bufsize expanded to %d\n"), m_netbufsize);
}


// sf@2002 - DSMPlugin
// Necessary for HTTP server (we'll see later if we can do something more intelligent...

VBool VSocket::SendExactHTTP(const char* const buff, const VCard bufflen)
{
    if (m_tlsCallbacks && m_tlsCallbacks->send)
    {
        return m_tlsCallbacks->send(buff, static_cast<int>(bufflen)) ? VTrue : VFalse;
    }
    return Send(buff, bufflen) == static_cast<VInt>(bufflen);
}


////////////////////////////

VBool VSocket::ReadExactHTTP(char* buff, const VCard bufflen)
{
    if (m_tlsCallbacks && m_tlsCallbacks->recv)
    {
        VCard remaining = bufflen;
        while (remaining > 0)
        {
            int got{ 0 };
            if (!m_tlsCallbacks->recv(buff, static_cast<int>(remaining), &got) || (got == 0))
            {
                return VFalse;
            }
            buff += got;
            remaining -= static_cast<VCard>(got);
        }
        return VTrue;
    }

    int n;
    VCard currlen = bufflen;

    while (currlen > 0)
    {
        // Try to read some data in
        n = Read(buff, currlen);

        if (n > 0)
        {
            // Adjust the buffer position and size
            buff += n;
            currlen -= static_cast<VCard>(n);
        }
        else if (n == 0)
        {
            vnclog.Print(LL_SOCKERR, VNCLOG("zero bytes read3\n"));

            return VFalse;
        }
        else
        {
            if (::WSAGetLastError() != WSAEWOULDBLOCK)
            {
                vnclog.Print(LL_SOCKERR, VNCLOG("HTTP socket error: %d\n"), ::WSAGetLastError());
                return VFalse;
            }
        }
    }

    return VTrue;
}

VBool VSocket::ReadSelectIPV6(const VCard to)
{
    if (sock4 != INVALID_SOCKET)
    {
        return ReadSelectSock(to, sock4);
    }
    if (sock6 != INVALID_SOCKET)
    {
        return ReadSelectSock(to, sock6);
    }
    return false;
}

VBool VSocket::ReadSelectSock(const VCard to, const SOCKET allsock)
{
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(static_cast<unsigned long>(allsock), &fds);
    struct timeval tv;
    tv.tv_sec = to / 1000;
    tv.tv_usec = (to % 1000) * 1000;
    int rc = select(static_cast<int>(allsock + 1), &fds, nullptr, nullptr, &tv);
    if (rc > 0)
    {
        return true;
    }
    return false;
}

VBool VSocket::ReadSelectIPV4(const VCard to)
{
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(static_cast<unsigned long>(sock), &fds);
    struct timeval tv;
    tv.tv_sec = to / 1000;
    tv.tv_usec = (to % 1000) * 1000;
    int rc = select(static_cast<int>((sock + 1)), &fds, nullptr, nullptr, &tv);
    if (rc > 0)
    {
        return true;
    }
    return false;
}

VBool VSocket::ReadSelect(const VCard to)
{
    if (settings->getIPV6())
    {
        return ReadSelectIPV6(to);
    }
    else
    {
        return ReadSelectIPV4(to);
    }
}


extern bool fShutdownOrdered;
bool sendall(const SOCKET RemoteSocket, char* const buff, const unsigned int bufflen, [[maybe_unused]] const int dummy)
{
    int val{ 0 };
    unsigned int totsend{ 0U };
    while (totsend < bufflen)
    {
        struct fd_set write_fds;
        struct timeval tm;
        tm.tv_sec = 1;
        tm.tv_usec = 0;

        int count;
        int aa{ 0 };
        do
        {
            FD_ZERO(&write_fds);
            FD_SET(RemoteSocket, &write_fds);
            count = select(static_cast<int>((RemoteSocket + 1)), nullptr, &write_fds, nullptr, &tm);
            ++aa;
        } while ((count == 0) && !fShutdownOrdered && (aa < 600));
        if (aa >= 600)
        {
            return 0;
        }
        if (fShutdownOrdered)
        {
            return 0;
        }
        if ((count < 0) || (count > 1))
        {
            return 0;
        }
        if (FD_ISSET(RemoteSocket, &write_fds))
        {
            val = send(RemoteSocket, buff + totsend, static_cast<int>(bufflen - totsend), 0);
        }
        if (val == 0)
        {
            return false;
        }
        if (val == SOCKET_ERROR)
        {
            return false;
        }
        totsend += static_cast<unsigned int>(val);
    }
    return 1;
}

//method to get congestion window
bool VSocket::GetOptimalSndBuf()
{
    G_SENDBUFFER = settings->getSENDBUFFER_EX();
    return TRUE;
}
