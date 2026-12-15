#include "common.h"
#include <algorithm>
#include <vector>
#include <objidl.h>
namespace Gdiplus {
    using std::min;
    using std::max;
}
#include <gdiplus.h>
#include <cstdio>

static ULONG_PTR g_gdiplusToken = 0;
static HICON g_appIconBig = nullptr;
static HICON g_appIconSmall = nullptr;

static HICON LoadBaseIconForSize(int sz) {
    HICON hIcon = nullptr;
    if (!g_app.iconPath.empty()) {
        hIcon = static_cast<HICON>(LoadImageW(
            nullptr, g_app.iconPath.c_str(), IMAGE_ICON, sz, sz, LR_LOADFROMFILE));
    }
    if (!hIcon) {
        hIcon = static_cast<HICON>(LoadImageW(
            GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, sz, sz, 0));
    }
    return hIcon;
}

HICON GetAppIconBig() {
    if (!g_appIconBig) {
        int sz = GetSystemMetrics(SM_CXICON);
        if (sz < 32) sz = 32;
        g_appIconBig = LoadBaseIconForSize(sz);
    }
    return g_appIconBig;
}

HICON GetAppIconSmall() {
    if (!g_appIconSmall) {
        int sz = GetSystemMetrics(SM_CXSMICON);
        if (sz < 16) sz = 16;
        g_appIconSmall = LoadBaseIconForSize(sz);
    }
    return g_appIconSmall;
}

void InitIconEngine() {
    if (g_gdiplusToken == 0) {
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&g_gdiplusToken, &input, nullptr);
    }
}

void ShutdownIconEngine() {
    if (g_appIconBig) {
        DestroyIcon(g_appIconBig);
        g_appIconBig = nullptr;
    }
    if (g_appIconSmall) {
        DestroyIcon(g_appIconSmall);
        g_appIconSmall = nullptr;
    }
    if (g_gdiplusToken != 0) {
        Gdiplus::GdiplusShutdown(g_gdiplusToken);
        g_gdiplusToken = 0;
    }
}

static bool DrawIconViaDib(Gdiplus::Graphics& g, HICON hIcon, int targetSize) {
    if (!hIcon) return false;

    ICONINFO ii = {};
    if (!GetIconInfo(hIcon, &ii)) return false;

    bool drawn = false;
    if (ii.hbmColor) {
        BITMAP bm = {};
        if (GetObjectW(ii.hbmColor, sizeof(bm), &bm) > 0 && bm.bmWidth > 0 && bm.bmHeight > 0) {
            int w = bm.bmWidth;
            int h = bm.bmHeight;

            BITMAPINFO bi = {};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = w;
            bi.bmiHeader.biHeight = -h;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;

            std::vector<BYTE> pixels(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
            HDC hdc = GetDC(nullptr);
            int lines = GetDIBits(hdc, ii.hbmColor, 0, static_cast<UINT>(h), pixels.data(), &bi, DIB_RGB_COLORS);
            ReleaseDC(nullptr, hdc);

            if (lines > 0) {
                Gdiplus::Bitmap srcBmp(w, h, w * 4, PixelFormat32bppARGB, pixels.data());
                g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                g.DrawImage(&srcBmp, 0, 0, targetSize, targetSize);
                drawn = true;
            }
        }
    }

    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    return drawn;
}

HICON CreateBadgeIcon(int unread) {
    int size = GetSystemMetrics(SM_CXSMICON);
    if (size < 16) size = 16;

    Gdiplus::Bitmap bmp(size, size, PixelFormat32bppARGB);
    Gdiplus::Graphics g(&bmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));

    Gdiplus::FontFamily fontFamily(L"Segoe UI");
    Gdiplus::SolidBrush whiteBrush(Gdiplus::Color(255, 255, 255, 255));
    Gdiplus::StringFormat sf;
    sf.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);

    HICON baseIcon = GetAppIconSmall();
    if (!DrawIconViaDib(g, baseIcon, size)) {
        // Fallback: green circle + bold white "W"
        float pad = size * 0.06f;
        float d = size - 2.0f * pad;
        Gdiplus::SolidBrush greenBrush(Gdiplus::Color(255, 0x25, 0xD3, 0x66));
        g.FillEllipse(&greenBrush, pad, pad, d, d);

        Gdiplus::Font wFont(&fontFamily, size * 0.50f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::RectF rect(0.0f, size * 0.03f, static_cast<Gdiplus::REAL>(size), static_cast<Gdiplus::REAL>(size));
        g.DrawString(L"W", 1, &wFont, rect, &sf, &whiteBrush);
    }

    // Unread badge in top-right
    if (unread > 0) {
        wchar_t buf[8];
        if (unread > 9) {
            wcscpy_s(buf, L"9+");
        } else {
            swprintf_s(buf, L"%d", unread);
        }

        float badgeSize = size * 0.56f;
        float bx = size - badgeSize;
        float by = 0.0f;

        Gdiplus::SolidBrush redBrush(Gdiplus::Color(255, 0xE5, 0x39, 0x35));
        g.FillEllipse(&redBrush, bx, by, badgeSize, badgeSize);

        Gdiplus::Pen borderPen(Gdiplus::Color(255, 255, 255, 255), std::max(1.0f, size * 0.05f));
        g.DrawEllipse(&borderPen, bx, by, badgeSize, badgeSize);

        float fontSize = (unread > 9) ? (badgeSize * 0.56f) : (badgeSize * 0.68f);
        Gdiplus::Font bFont(&fontFamily, fontSize, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::RectF bRect(bx, by + size * 0.01f, badgeSize, badgeSize);
        g.DrawString(buf, -1, &bFont, bRect, &sf, &whiteBrush);
    }

    HICON hIcon = nullptr;
    bmp.GetHICON(&hIcon);
    return hIcon;
}

HICON CreateOverlayBadgeIcon(int unread) {
    if (unread <= 0) return nullptr;

    int size = GetSystemMetrics(SM_CXSMICON);
    if (size < 16) size = 16;

    Gdiplus::Bitmap bmp(size, size, PixelFormat32bppARGB);
    Gdiplus::Graphics g(&bmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));

    wchar_t buf[8];
    if (unread > 9) {
        wcscpy_s(buf, L"9+");
    } else {
        swprintf_s(buf, L"%d", unread);
    }

    float pad = std::max(1.0f, size * 0.05f);
    float d = size - 2.0f * pad;

    Gdiplus::SolidBrush redBrush(Gdiplus::Color(255, 0xE5, 0x39, 0x35));
    g.FillEllipse(&redBrush, pad, pad, d, d);

    Gdiplus::Pen borderPen(Gdiplus::Color(255, 255, 255, 255), pad);
    g.DrawEllipse(&borderPen, pad, pad, d, d);

    Gdiplus::FontFamily fontFamily(L"Segoe UI");
    Gdiplus::SolidBrush whiteBrush(Gdiplus::Color(255, 255, 255, 255));
    Gdiplus::StringFormat sf;
    sf.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);

    float fontSize = (unread > 9) ? (d * 0.56f) : (d * 0.68f);
    Gdiplus::Font bFont(&fontFamily, fontSize, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::RectF bRect(pad, pad + size * 0.01f, d, d);
    g.DrawString(buf, -1, &bFont, bRect, &sf, &whiteBrush);

    HICON hIcon = nullptr;
    bmp.GetHICON(&hIcon);
    return hIcon;
}
