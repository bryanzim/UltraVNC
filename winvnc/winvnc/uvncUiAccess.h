// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
//


#ifndef G_UIACCESS_H
#define G_UIACCESS_H

#include "stdhdrs.h"

#include <sddl.h>

#pragma warning(disable : 6387)
#include <shellapi.h>

#include <array>

struct keyEventdata
{
    BYTE bVk;
    BYTE bScan;
    DWORD dwflags;
};

class mini_lock
{
public:
    explicit mini_lock(int a);
    ~mini_lock();
};

class comm_serv
{
public:
    explicit comm_serv();
    virtual ~comm_serv();
    bool Init(const char* name, int datasize_IN, int datasize_OUT, bool app, bool master);
    HANDLE GetEvent();
    char* Getsharedmem();
    void ReadData(char* databuffer);
    void SetData(char* databuffer);
    void Call_Fnction(char* databuffer_IN, char* databuffer_OUT);
    void Call_Fnction_no_feedback();
    void Call_Fnction_no_feedback_data(char* databuffer_IN, char* databuffer_OUT);
    void Call_Fnction_Long(char* databuffer_IN, char* databuffer_OUT);
    void Call_Fnction_Long_Timeout(char* databuffer_IN, char* databuffer_OUT, int timeout);
    HANDLE InitFileHandle(char* name, int IN_datasize_IN, int IN_datasize_OUT, bool app, bool master);
    void Force_unblock();
    void Release();

private:
    HANDLE event_E_IN;
    HANDLE event_E_IN_DONE;
    HANDLE event_E_OUT;
    HANDLE event_E_OUT_DONE;
    HANDLE hMapFile_IN;
    HANDLE hMapFile_OUT;
    char* data_IN;
    char* data_OUT;
    CRITICAL_SECTION CriticalSection_IN;
    CRITICAL_SECTION CriticalSection_OUT;
    SECURITY_ATTRIBUTES secAttr;
    void create_sec_attribute();
    std::array<char, 64U> filemapping_IN;
    std::array<char, 64U> filemapping_OUT;
    std::array<char, 64U> event_IN;
    std::array<char, 64U> event_IN_DONE;
    std::array<char, 64U> event_OUT;
    std::array<char, 64U> event_OUT_DONE;
    int datasize_IN;
    int datasize_OUT;
    int timeout_counter;
    bool GLOBAL_RUNNING;
};

void keybd_uni_event(_In_ BYTE bVk, _In_ BYTE bScan, _In_ DWORD dwFlags, _In_ ULONG_PTR dwExtraInfo);
void keybd_initialize();
void keybd_initialize_no_crit();
void keybd_delete();
void keepalive();
#endif
