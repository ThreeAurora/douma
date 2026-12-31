#pragma once

#define IDI_DOUMA 1

#ifdef __cplusplus
#include <windows.h>

inline HICON DoumaIcon(bool useSmallIcon) {
    const int width = GetSystemMetrics(useSmallIcon ? SM_CXSMICON : SM_CXICON);
    const int height = GetSystemMetrics(useSmallIcon ? SM_CYSMICON : SM_CYICON);
    auto icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_DOUMA),
                                              IMAGE_ICON, width, height, LR_SHARED));
    return icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}
#endif
