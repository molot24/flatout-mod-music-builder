#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

/// Opens the modal "Support & Donate" dialog styled to match the application.
void showDonateDialog(HWND owner, UINT dpi);
