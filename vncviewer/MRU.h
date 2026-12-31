// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
//


//
// MRU maintains a list of 'Most Recently Used' strings in the registry
//

#ifndef MRU_H
#define MRU_H

#pragma once
#include "stdhdrs.h"

#include "VNCOptions.h"

#include <WinSock2.h>

#include <Windows.h>

#include <tchar.h>

#include <array>

class MRU
{
public:
    // Create an MRU and initialise it from the key.
    // Key created if not existant.

    explicit MRU(LPCTSTR keyname, unsigned int maxnum = 8U);

    // Add the item specified at the front of the list
    // Move it there if not already. If this makes the
    // list longer than the maximum, older ones are deleted.
    void AddItem(LPCTSTR txt);

    // How many items are on the list?
    int NumItems();

    // Return them in order. 0 is the newest.
    // NumItems()-1 is the oldest.
    int GetItem(int index, LPTSTR buf, int buflen);

    // Remove the specified item if it exists.
    void RemoveItem(LPCTSTR txt);

    // Remove the item with the given index.
    // If this is greater than NumItems()-1 it will be ignored.
    void RemoveItem(int index);
    void SetPos(LPCTSTR txt, int x, int y, int w, int h);
    int Get_x(LPCTSTR txt);
    int Get_y(LPCTSTR txt);
    int Get_w(LPCTSTR txt);
    int Get_h(LPCTSTR txt);

    virtual ~MRU();

private:
    void ReadIndex();

    std::array<TCHAR, 257U> m_index{}; // allow a bit of workspace beyond maximum of 26
    unsigned int m_maxnum;
    TCHAR m_optionfile[MAX_PATH];

protected:
    void WriteIndex();
};

#endif
