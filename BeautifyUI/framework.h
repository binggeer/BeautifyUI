#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>

// GDI+ requires IStream (objidl.h). Must be before gdiplus.h.
#include <objidl.h>
#include <mmsystem.h>
#include <gdiplus.h>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "Msimg32.lib")
#pragma comment(lib, "winmm.lib")
