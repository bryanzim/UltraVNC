// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
//


#include <array>
#include <cstring>

#include "repeater.h"

void error(const char* fmt, ...);

int local_resolve(const char* const host, struct sockaddr_in* addr, [[maybe_unused]] struct sockaddr_in* const ns)
{
    struct hostent* ent;
    if (strspn(host, "0123456789.") == std::strlen(host))
    {
        /* given by IPv4 address */
        addr->sin_family = AF_INET;
        addr->sin_addr.s_addr = inet_addr(host);
    }
    else
    {
        debug("resolving host by name: %s\n", host);
        ent = gethostbyname(host);
        if (ent)
        {
            std::memcpy(&addr->sin_addr, ent->h_addr, static_cast<size_t>(ent->h_length));
            addr->sin_family = ent->h_addrtype;
            debug("resolved: %s (%s)\n", host, inet_ntoa(addr->sin_addr));
        }
        else
        {
            debug("failed to resolve locally.\n");
            return -1; /* failed */
        }
    }
    return 0; /* good */
}

/* Parse an allow/refuse rule host into a network+mask pair (network byte
   order).  Accepted IPv4 forms:
     a.b.c.d    exact address
     a.b.c.d/n  CIDR prefix; missing trailing octets read as 0 ("10/8")
     a.b.c.*    '*' marks a wildcard octet (trailing octets may be omitted)
     a.b.c      leading-octet range, remaining octets wildcard - this is the
                "ip or range" format the web GUI documents (10.0.0 = /24)
   Returns FALSE when the rule is not IPv4 (e.g. a hostname). */
static BOOL ParseIpMask(const char* rule, unsigned long* net, unsigned long* mask)
{
    char buf[64];
    if (strlen(rule) >= sizeof(buf))
        return FALSE;
    strcpy_s(buf, rule);

    int prefix = -1;
    char* slash = strchr(buf, '/');
    if (slash)
    {
        *slash = '\0';
        char* end = nullptr;
        long p = strtol(slash + 1, &end, 10);
        if (end == slash + 1 || *end != '\0' || p < 0 || p > 32)
            return FALSE;
        prefix = (int)p;
    }

    /* strtok_s merges empty octets; reject them so a malformed rule does
       not silently collapse into a wider subnet. */
    size_t blen = strlen(buf);
    if (blen == 0 || buf[0] == '.' || buf[blen - 1] == '.' || strstr(buf, ".."))
        return FALSE;

    unsigned char base[4] = { 0, 0, 0, 0 };
    unsigned char oct_mask[4] = { 0, 0, 0, 0 };
    int n = 0;
    char* ctx = nullptr;
    for (char* tok = strtok_s(buf, ".", &ctx); tok; tok = strtok_s(nullptr, ".", &ctx))
    {
        if (n >= 4)
            return FALSE;
        if (strcmp(tok, "*") == 0 && prefix < 0)
        {
            /* wildcard octet: mask stays 0 */
        }
        else
        {
            char* end = nullptr;
            long v = strtol(tok, &end, 10);
            if (end == tok || *end != '\0' || v < 0 || v > 255)
                return FALSE;
            base[n] = (unsigned char)v;
            oct_mask[n] = 0xFF;
        }
        n++;
    }
    if (n == 0)
        return FALSE;

    memcpy(net, base, 4);
    if (prefix >= 0)
    {
        unsigned long m = prefix == 0 ? 0 : (0xFFFFFFFFu << (32 - prefix));
        *mask = htonl(m);
    }
    else
    {
        memcpy(mask, oct_mask, 4);
    }
    return TRUE;
}

/* Compare the resolved destination address against one rule.  Subnet rules
   match masked; anything else is resolved by name and compared exactly, so
   a bare string prefix can no longer match (10.0.0.1 rule vs 10.0.0.150). */
static BOOL MatchIpRule(const char* rule, const struct in_addr* addr)
{
    unsigned long net, mask;
    if (ParseIpMask(rule, &net, &mask))
        return (addr->s_addr & mask) == (net & mask);
    struct sockaddr_in rule_addr;
    return local_resolve(rule, &rule_addr, nullptr) == 0 && rule_addr.sin_addr.s_addr == addr->s_addr;
}

SOCKET
open_connection(const char* const host, u_short port)
{
    BOOL found;
    int i;
    SOCKET s;
    struct sockaddr_in saddr;

    if (local_resolve(host, &saddr, nullptr) < 0)
    {
        error("can't resolve hostname: %s\n", host);
        return static_cast<SOCKET>(SOCKET_ERROR);
    }
    saddr.sin_port = htons(port);

    debug("connecting to %s:%u\n", inet_ntoa(saddr.sin_addr), port);
    found = FALSE;
    if (!saved_allow)
        found = TRUE;
    else
    {
        for (i = 0; i < rule1; i++)
        {
            TCHAR myhost[256] = "";
            int myport = 0;
            if (ParseDisplay(temp1[i], sizeof(temp1[i]), myhost, 255, &myport))
            {
                // Exact resolved-IP match or explicit subnet rule (CIDR,
                // wildcard or leading-octet range, see MatchIpRule).  A bare
                // string prefix no longer matches e.g. 10.0.0.150 when only
                // 10.0.0.1 was listed; use 10.0.0.0/24 or 10.0.0.* instead.
                if (port == myport && MatchIpRule(myhost, &saddr.sin_addr))
                    found = TRUE;
            }
        }
    }
    if (saved_refuse)
    {
        for (i = 0; i < rule2; i++)
        {
            TCHAR myhost[256] = "";
            int myport = 0;
            if (ParseDisplay(temp2[i], sizeof(temp2[i]), myhost, 255, &myport))
            {
                // Port-insensitive, as before: a refused host or subnet is
                // refused regardless of the requested port.
                if (MatchIpRule(myhost, &saddr.sin_addr))
                    found = FALSE;
            }
        }
    }
    if (!found)
        return SOCKET_ERROR;
    s = socket(AF_INET, SOCK_STREAM, 0);
    // NAGLE
    const int one = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char*)&one, sizeof(one));

    if (connect(s, reinterpret_cast<struct sockaddr*>(&saddr), sizeof(saddr)) == SOCKET_ERROR)
    {
        debug("connect() failed.\n");
        return static_cast<SOCKET>(SOCKET_ERROR);
    }
    return s;
}

HANDLE hmode12listener = nullptr;
int sock{ 0 };

DWORD WINAPI mode12listener([[maybe_unused]] const LPVOID lpParam)
{
    std::array<TCHAR, 256U> dest_host{};
    u_short dest_port;
    struct sockaddr_in name;
    struct sockaddr_in client;
    int socklen;
    const int one{ 1 };
    int connection;
    rfbProtocolVersionMsg pv;
    std::array<TCHAR, 256U> proxyadress{};
    std::array<TCHAR, 256U> remotehost{};
    int remoteport;
    SOCKET local_in;  /* Local input */
    SOCKET local_out; /* Local output */
    SOCKET remote;
    mystruct teststruct{};
    DWORD dwThreadId;
    BOOL found2;
    char* ip_peer;

    sock = static_cast<int>(socket(PF_INET, SOCK_STREAM, 0));
    if (sock < 0)
    {
        fatal("socket() failed, errno=%d\n", socket_errno());
    }
    else
    {
        debug("socket() initialized\n");
    }

    setsockopt(static_cast<SOCKET>(sock), IPPROTO_TCP, TCP_NODELAY, const_cast<char*>(reinterpret_cast<const char *>(&one)), sizeof(one));

    name.sin_family = AF_INET;
    name.sin_port = htons(static_cast<u_short>(saved_portA));
    name.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(static_cast<SOCKET>(sock), reinterpret_cast<struct sockaddr*>(&name), sizeof(name)) < 0)
    {
        fatal("bind() failed, errno=%d\n", socket_errno());
    }
    else
    {
        debug("bind() succeded to port %i\n", saved_portA);
    }
    if (listen(static_cast<SOCKET>(sock), 1) < 0)
    {
        fatal("listen() failed, errno=%d\n", socket_errno());
    }
    else
    {
        debug("listen() succeded\n");
    }
    socklen = sizeof(client);

    while (notstopped)
    {
        std::memset(dest_host.data(), 0, 256);
        std::memset(proxyadress.data(), 0, 256);
        std::memset(remotehost.data(), 0, 256);
        std::memset(pv, 0, sizeof(pv));
        //		debug ("Waiting for Viewer connection...\n");
        connection = static_cast<int>(accept(static_cast<SOCKET>(sock), reinterpret_cast<struct sockaddr*>(&client), &socklen));
        ::Sleep(1000);
        ip_peer = inet_ntoa(client.sin_addr);
        if (connection < 0)
        {
            debug("accept() failed, errno=%d\n", socket_errno());
            debug("Check if port is not already in use port=%i ", saved_portA);
            ::Sleep(500);
        }
        else
        {
            // NAGLE
            const int one_local{ 1 };
            setsockopt(static_cast<SOCKET>(connection), IPPROTO_TCP, TCP_NODELAY, const_cast<char*>(reinterpret_cast<const char *>(&one_local)), sizeof(one_local));
            DWORD ii{ 5000U }; // disable
            setsockopt(static_cast<SOCKET>(connection), SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char*>(&ii), sizeof(ii));
            setsockopt(static_cast<SOCKET>(connection), SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<char*>(&ii), sizeof(ii));

            debug("accept() connection \n");
            ::sprintf_s(pv, rfbProtocolVersionFormat, rfbProtocolMajorVersion, rfbProtocolMinorVersion);
            if (WriteExact(connection, pv, sz_rfbProtocolVersionMsg) < 0)
            {
                debug("Writing protocol version error");
                closesocket(static_cast<SOCKET>(connection));
                goto end;
            }
            if (ReadExact(connection, proxyadress.data(), MAX_HOST_NAME_LEN) < 0)
            {
                debug("Reading Proxy settings error");
                closesocket(static_cast<SOCKET>(connection));
                goto end;
            }
            DWORD i{ 0U }; // disable
            setsockopt(static_cast<SOCKET>(connection), SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char*>(&i), sizeof(i));
            setsockopt(static_cast<SOCKET>(connection), SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<char*>(&i), sizeof(i));
            if (!ParseDisplay(proxyadress.data(), 255, remotehost.data(), 255, &remoteport))
            {
                debug("ParseDisplay failed");
                shutdown(static_cast<SOCKET>(sock), 2);
                closesocket(static_cast<SOCKET>(connection));
                continue;
            }
            ::strcpy_s(dest_host.data(), dest_host.size(), remotehost.data());
            dest_port = static_cast<u_short>(remoteport);
            //debug ("Server %s port %d \n", dest_host,remoteport);
            shutdown(static_cast<SOCKET>(sock), 2);
            local_in = local_out = static_cast<SOCKET>(connection);
            char* pch;
            char* comm;
            char* posn;
            pch = ::strtok_s(dest_host.data(), "+", &posn);
            comm = ::strtok_s(nullptr, ":", &posn);

            bool alsoID{ false };

            if (pch == nullptr)
            {
                closesocket(static_cast<SOCKET>(connection));
                debug("ID refused %i \n", remoteport);
                goto end;
            }

            if (saved_usecom && (std::strcmp(pch, "ID") == 0) && (comm != nullptr))
            {
                alsoID = true;
                if (comm)
                {
                    if (lookup_comment(static_cast<ULONG>(remoteport)) == nullptr)
                    {
                        closesocket(static_cast<SOCKET>(connection));
                        debug("ID-XXX refused %i , ID not in use.\n", remoteport, comm);
                        goto end;
                    }
                    if (std::strcmp(lookup_comment(static_cast<ULONG>(remoteport)), comm) != 0)
                    {
                        closesocket(static_cast<SOCKET>(connection));
                        debug("ID-XXX refused %i , incorrect %s\n", remoteport, comm);
                        goto end;
                    }
                }
                else
                {
                    closesocket(static_cast<SOCKET>(connection));
                    debug("ID- refused %i\n", remoteport);
                    goto end;
                }
            }

            //

            if ((std::strcmp(dest_host.data(), "ID") == 0) || alsoID)
            {
                found2 = TRUE;
                if (saved_refuse2)
                {
                    found2 = FALSE;
                    for (i = 0; static_cast<int>(i) < rule3; ++i)
                    {
                        if (atoi(temp3[i]) == remoteport)
                        {
                            found2 = 1;
                        }
                    }
                }
                if (!found2)
                {
                    closesocket(static_cast<SOCKET>(connection));
                    debug("ID refused %i \n", remoteport);
                }
                if (found2)
                {
                    teststruct.local_in = local_in;
                    teststruct.local_out = local_out;
                    teststruct.code = static_cast<ULONG>(remoteport);
                    ::strcpy_s(teststruct.hostname, ip_peer);
                    Add_viewer_list(&teststruct);
                    debug("ID added %i \n", remoteport);


                    if (Find_server_list(&teststruct) != MAX_LIST + 1)
                    {
                        //found
                        //initiate connection
                        Find_viewer_list(&teststruct);
                        teststruct.local_in = local_in;
                        teststruct.local_out = local_out;
                        teststruct.remote = Servers[Find_server_list(&teststruct)].remote;
                        teststruct.server = 0;
                        teststruct.server_nummer = static_cast<int>(Find_server_list(&teststruct));
                        teststruct.viewer_nummer = static_cast<int>(Find_viewer_list(&teststruct));
                        ::CreateThread(nullptr, 0, do_repeater, reinterpret_cast<LPVOID>(&teststruct), 0, &dwThreadId);
                    }
                    else
                    {
                        if (Find_viewer_list_id(&teststruct) != MAX_LIST + 1)
                        {
                            teststruct.server = 0;
                            teststruct.remote = local_in;
                            if (teststruct.waitingThread == 0)
                            {
                                ::CreateThread(nullptr, 0, do_repeater_wait, reinterpret_cast<LPVOID>(&teststruct), 0, &dwThreadId);
                            }
                        }
                    }
                }
            }
            else if (saved_mode1)
            {
                remote = open_connection(dest_host.data(), dest_port);
                if (remote == SOCKET_ERROR)
                {
                    debug("Unable to connect to destination host, errno=%d\n", socket_errno());
                    closesocket(static_cast<SOCKET>(connection));
                    goto end;
                }
                debug("connected\n");
                debug("start relaying.\n");
                teststruct.local_in = local_in;
                teststruct.local_out = local_out;
                teststruct.remote = remote;
                ::CreateThread(nullptr, 0, do_repeater, reinterpret_cast<LPVOID>(&teststruct), 0, &dwThreadId);
            }
            //do_repeater(local_in, local_out, remote);
        }
    end:;
    }
    notstopped = 0;
    debug("relaying done mode12listener.\n");
    return 0;
}

void Start_mode12listenerThread()
{
    notstopped = 1;
    DWORD iID;
    hmode12listener = ::CreateThread(nullptr, 0, mode12listener, nullptr, 0, &iID);
}

void Stop_mode12listenerThread()
{
    closesocket(static_cast<SOCKET>(sock));
    notstopped = 0;

    ::WaitForSingleObject(hmode12listener, 5000);
    ::CloseHandle(hmode12listener);
}
