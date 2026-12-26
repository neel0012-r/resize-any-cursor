// ==WindhawkMod==
// @id              resize-any-cursor
// @name            Resize Any Cursor
// @description     Resize any custom (.cur / .ani) or system Windows cursor to any size — including much smaller than Windows' 32px limit — across all cursor types with crisp alpha, exact hotspots, and full compatibility with Pointer Afterimage Motion Blur.
// @version         1.1.0
// @author          neel0012-r
// @license         MIT
// @include         explorer.exe
// @architecture    x86-64
// @compilerOptions -luser32 -lgdi32 -lgdiplus -ladvapi32 -lole32
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# Resize Any Cursor

Windows Settings only lets you resize built-in vector cursors and never lets you
shrink cursors below 32 px. **Resize Any Cursor** resizes **every type** of your
active custom cursor pack (`.cur` and animated `.ani`) — as well as built-in
cursors — to **any size from 8 px to 256 px** (or 20%–400% scale).

## Key Features
- **Works on ALL custom `.cur` & `.ani` cursor packs** across all 17 Windows
  cursor roles (Normal, Text I-Beam, Busy, Working in Background, Link Hand,
  Precision Crosshair, Move, all Resize arrows, Unavailable, Help, Pen, Pin,
  Person, Alternate).
- **Shrink smaller than normal (down to 8 px)**: Uses transparent canvas padding
  matching `SM_CXCURSOR` so Windows never stretches tiny cursors back up to
  32 px.
- **Compatible with Pointer Afterimage Motion Blur & Shake-to-Find**: Registers
  the resized `.cur`/`.ani` files cleanly into the active Windows cursor scheme
  (while safely backing up your originals in `HKCU\Software\ResizeAnyCursor`),
  so whenever another mod calls `SPI_SETCURSORS` after shaking/hiding the
  cursor, Windows reloads your **resized** cursor — and motion blur trails match
  your exact resized cursor too!
- **Zero-glitch crisp alpha**: Premultiplied high-quality bicubic scaling with
  `WrapModeTileFlipXY` eliminates dark edge halos and jagged outlines, plus an
  optional **Pixel-Art (Nearest Neighbor)** mode for retro/Minecraft cursors.
- **Full animated `.ani` support**: Parses RIFF `ACON`, scales every frame with
  exact proportional hotspots, preserves `anih`/`rate`/`seq` timing, and loads
  as a native hardware cursor (0% CPU).
- **Live theme watcher & clean restore**: Automatically detects new cursor packs
  applied in Windows Mouse Properties, and restores your exact original cursor
  scheme when the mod is disabled.
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- sizeMode: pixels
  $name: Sizing mode
  $description: Choose an exact target size in pixels or a percentage of each cursor's native size.
  $options:
  - pixels: Exact size (px)
  - percent: Relative scale (%)
- cursorSizePx: 22
  $name: Target cursor size (px)
  $description: Exact visual cursor size in pixels (8 to 256). Values below 32 shrink cursors smaller than Windows' default without blurry upscaling.
- cursorScalePercent: 70
  $name: Target cursor scale (%)
  $description: Percentage of each cursor's native size when Sizing mode is set to Relative scale (20 to 400).
- dpiAware: false
  $name: Scale with display DPI
  $description: When off, Target cursor size (px) is exact physical pixels. Turn on to multiply by your monitor's DPI scale.
- scalingFilter: smooth
  $name: Scaling quality
  $description: Smooth (Bicubic) for regular/HD cursors; Pixel-Art (Nearest) for retro or Minecraft cursors.
  $options:
  - smooth: Smooth (High-Quality Bicubic)
  - pixelArt: Pixel-Art (Sharp Nearest Neighbor)
- includeDefaultCursors: true
  $name: Also resize built-in Windows cursors
  $description: Resize any cursor slot that does not have a custom .cur/.ani file assigned.
- watchCursorChanges: true
  $name: Auto-resize when cursor theme changes
  $description: Automatically detect when you apply a new cursor pack in Mouse Properties and resize it.
*/
// ==/WindhawkModSettings==

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr wchar_t kCursorsRegKey[] = L"Control Panel\\Cursors";
constexpr wchar_t kBackupRegKey[] = L"Software\\ResizeAnyCursor\\OriginalCursors";
constexpr wchar_t kBackupRootKey[] = L"Software\\ResizeAnyCursor";

// Standard Windows OCR_* system cursor IDs (including Help, Pen, Pin, Person)
struct CursorSlot {
    const wchar_t* regName;
    DWORD ocrId;
};

constexpr CursorSlot kSlots[] = {
    {L"Arrow", 32512},        // OCR_NORMAL
    {L"IBeam", 32513},        // OCR_IBEAM
    {L"Wait", 32514},         // OCR_WAIT
    {L"Crosshair", 32515},    // OCR_CROSS
    {L"UpArrow", 32516},      // OCR_UP
    {L"NWPen", 32631},        // OCR_PEN
    {L"SizeNWSE", 32642},     // OCR_SIZENWSE
    {L"SizeNESW", 32643},     // OCR_SIZENESW
    {L"SizeWE", 32644},       // OCR_SIZEWE
    {L"SizeNS", 32645},       // OCR_SIZENS
    {L"SizeAll", 32646},      // OCR_SIZEALL
    {L"No", 32648},           // OCR_NO
    {L"Hand", 32649},         // OCR_HAND
    {L"AppStarting", 32650},  // OCR_APPSTARTING
    {L"Help", 32651},         // OCR_HELP
    {L"Pin", 32671},          // OCR_PIN
    {L"Person", 32672},       // OCR_PERSON
};

struct Settings {
    bool usePercent = false;
    int sizePx = 22;
    int scalePercent = 70;
    bool dpiAware = false;
    bool pixelArt = false;
    bool includeDefault = true;
    bool watchChanges = true;
};

std::mutex g_settingsMtx;
Settings g_settings;

std::atomic<bool> g_stop{false};
HANDLE g_wakeEvent = nullptr;
std::thread g_worker;
std::wstring g_cacheDir;

void LoadSettings() {
    Settings s;
    PCWSTR mode = Wh_GetStringSetting(L"sizeMode");
    if (mode) {
        s.usePercent = (wcscmp(mode, L"percent") == 0);
        Wh_FreeStringSetting(mode);
    }
    s.sizePx = std::clamp(Wh_GetIntSetting(L"cursorSizePx"), 8, 256);
    s.scalePercent =
        std::clamp(Wh_GetIntSetting(L"cursorScalePercent"), 20, 400);
    s.dpiAware = Wh_GetIntSetting(L"dpiAware") != 0;
    PCWSTR filter = Wh_GetStringSetting(L"scalingFilter");
    if (filter) {
        s.pixelArt = (wcscmp(filter, L"pixelArt") == 0);
        Wh_FreeStringSetting(filter);
    }
    s.includeDefault = Wh_GetIntSetting(L"includeDefaultCursors") != 0;
    s.watchChanges = Wh_GetIntSetting(L"watchCursorChanges") != 0;

    std::lock_guard<std::mutex> lk(g_settingsMtx);
    g_settings = s;
}

Settings GetSettings() {
    std::lock_guard<std::mutex> lk(g_settingsMtx);
    return g_settings;
}

// ============================================================================
// Binary helpers for ICO / CUR / RIFF-ACON (.ani) parsing and writing
// ============================================================================
#pragma pack(push, 1)
struct IconDirHeader {
    uint16_t reserved;
    uint16_t type;   // 1 = ICO, 2 = CUR
    uint16_t count;
};

struct IconDirEntry {
    uint8_t width;   // 0 means 256
    uint8_t height;  // 0 means 256
    uint8_t colorCount;
    uint8_t reserved;
    uint16_t hotX;   // Planes in ICO, hotspot X in CUR
    uint16_t hotY;   // BitCount in ICO, hotspot Y in CUR
    uint32_t bytesInRes;
    uint32_t imageOffset;
};

struct AniHeader {
    uint32_t cbSize;      // 36
    uint32_t nFrames;
    uint32_t nSteps;
    uint32_t iWidth;
    uint32_t iHeight;
    uint32_t iBitCount;
    uint32_t nPlanes;
    uint32_t iDispRate;
    uint32_t bfAttributes;
};
#pragma pack(pop)

struct DecodedCursorFrame {
    int width = 0;
    int height = 0;
    int hotX = 0;
    int hotY = 0;
    // Top-down straight 32-bit BGRA (B, G, R, A in memory -> 0xAARRGGBB)
    std::vector<uint32_t> pixels;
};

static bool ReadFileBytes(const std::wstring& path, std::vector<uint8_t>& out) {
    std::ifstream f(std::filesystem::path(path), std::ios::binary | std::ios::ate);
    if (!f)
        return false;
    std::streamsize sz = f.tellg();
    if (sz <= 0 || sz > 32 * 1024 * 1024)
        return false;
    out.resize(size_t(sz));
    f.seekg(0, std::ios::beg);
    return bool(f.read(reinterpret_cast<char*>(out.data()), sz));
}

static bool WriteFileBytes(const std::wstring& path,
                           const std::vector<uint8_t>& data) {
    std::ofstream f(std::filesystem::path(path),
                    std::ios::binary | std::ios::trunc);
    if (!f)
        return false;
    f.write(reinterpret_cast<const char*>(data.data()),
            std::streamsize(data.size()));
    return bool(f);
}

static bool IsPngSignature(const uint8_t* p, size_t len) {
    static const uint8_t kSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    return len >= 8 && std::memcmp(p, kSig, 8) == 0;
}

static bool DecodePngFrame(const uint8_t* data,
                           size_t len,
                           DecodedCursorFrame& out) {
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, len);
    if (!hMem)
        return false;
    void* pMem = GlobalLock(hMem);
    if (!pMem) {
        GlobalFree(hMem);
        return false;
    }
    std::memcpy(pMem, data, len);
    GlobalUnlock(hMem);

    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(hMem, TRUE, &stream)) || !stream) {
        GlobalFree(hMem);
        return false;
    }

    bool ok = false;
    {
        Gdiplus::Bitmap bmp(stream);
        if (bmp.GetLastStatus() == Gdiplus::Ok && bmp.GetWidth() > 0 &&
            bmp.GetHeight() > 0) {
            int w = int(bmp.GetWidth());
            int h = int(bmp.GetHeight());
            Gdiplus::Rect rc(0, 0, w, h);
            Gdiplus::BitmapData bd{};
            if (bmp.LockBits(&rc, Gdiplus::ImageLockModeRead,
                             PixelFormat32bppARGB, &bd) == Gdiplus::Ok) {
                out.width = w;
                out.height = h;
                out.pixels.resize(size_t(w) * size_t(h));
                for (int y = 0; y < h; ++y) {
                    const uint8_t* row =
                        reinterpret_cast<const uint8_t*>(bd.Scan0) +
                        y * bd.Stride;
                    std::memcpy(&out.pixels[size_t(y) * size_t(w)], row,
                                size_t(w) * 4);
                }
                bmp.UnlockBits(&bd);
                ok = true;
            }
        }
    }
    stream->Release();
    return ok;
}

// Decodes a classic DIB-based ICO/CUR image entry (1/4/8/24/32 bpp + AND mask)
static bool DecodeDibFrame(const uint8_t* data,
                           size_t len,
                           int entryW,
                           int entryH,
                           DecodedCursorFrame& out) {
    if (len < sizeof(BITMAPINFOHEADER))
        return false;
    BITMAPINFOHEADER bih{};
    std::memcpy(&bih, data, sizeof(bih));
    if (bih.biSize < sizeof(BITMAPINFOHEADER) || bih.biSize > len)
        return false;
    if (bih.biCompression != BI_RGB)
        return false;

    int w = bih.biWidth > 0 ? int(bih.biWidth) : entryW;
    int h = bih.biHeight != 0 ? std::abs(int(bih.biHeight)) / 2 : entryH;
    if (w <= 0 || h <= 0 || w > 512 || h > 512)
        return false;

    const int bpp = bih.biBitCount;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32)
        return false;

    uint32_t palEntries = 0;
    if (bpp <= 8) {
        palEntries = bih.biClrUsed ? bih.biClrUsed : (1u << bpp);
        if (palEntries > 256)
            return false;
    }

    size_t palOffset = bih.biSize;
    size_t xorOffset = palOffset + size_t(palEntries) * 4;
    size_t xorStride = ((size_t(w) * size_t(bpp) + 31) / 32) * 4;
    size_t xorSize = xorStride * size_t(h);
    size_t andOffset = xorOffset + xorSize;
    size_t andStride = ((size_t(w) + 31) / 32) * 4;
    size_t andSize = andStride * size_t(h);

    if (xorOffset + xorSize > len)
        return false;
    bool hasAndMask = (andOffset + andSize <= len);

    const uint32_t* palette =
        palEntries ? reinterpret_cast<const uint32_t*>(data + palOffset)
                   : nullptr;

    out.width = w;
    out.height = h;
    out.pixels.assign(size_t(w) * size_t(h), 0);

    bool anyNonZeroAlpha = false;
    if (bpp == 32) {
        for (int y = 0; y < h; ++y) {
            const uint8_t* srcRow = data + xorOffset + size_t(h - 1 - y) * xorStride;
            for (int x = 0; x < w; ++x) {
                if (srcRow[x * 4 + 3] != 0) {
                    anyNonZeroAlpha = true;
                    break;
                }
            }
            if (anyNonZeroAlpha)
                break;
        }
    }

    for (int y = 0; y < h; ++y) {
        int srcY = (bih.biHeight > 0) ? (h - 1 - y) : y;
        const uint8_t* xorRow = data + xorOffset + size_t(srcY) * xorStride;
        const uint8_t* andRow =
            hasAndMask ? (data + andOffset + size_t(srcY) * andStride) : nullptr;
        uint32_t* dstRow = &out.pixels[size_t(y) * size_t(w)];

        for (int x = 0; x < w; ++x) {
            bool andBit = false;
            if (andRow) {
                andBit = ((andRow[x >> 3] >> (7 - (x & 7))) & 1) != 0;
            }

            uint8_t b = 0, g = 0, r = 0, a = 255;
            if (bpp == 32) {
                b = xorRow[x * 4 + 0];
                g = xorRow[x * 4 + 1];
                r = xorRow[x * 4 + 2];
                a = anyNonZeroAlpha ? xorRow[x * 4 + 3] : (andBit ? 0 : 255);
            } else if (bpp == 24) {
                b = xorRow[x * 3 + 0];
                g = xorRow[x * 3 + 1];
                r = xorRow[x * 3 + 2];
                a = andBit ? 0 : 255;
            } else {
                uint32_t idx = 0;
                if (bpp == 8) {
                    idx = xorRow[x];
                } else if (bpp == 4) {
                    idx = (x & 1) ? (xorRow[x >> 1] & 0x0F)
                                  : (xorRow[x >> 1] >> 4);
                } else {
                    idx = (xorRow[x >> 3] >> (7 - (x & 7))) & 1;
                }
                uint32_t c = (idx < palEntries) ? palette[idx] : 0;
                b = uint8_t(c & 0xFF);
                g = uint8_t((c >> 8) & 0xFF);
                r = uint8_t((c >> 16) & 0xFF);
                if (andBit) {
                    // Handle XOR-invert monochrome cursors (e.g. classic I-Beam)
                    if (r != 0 || g != 0 || b != 0) {
                        r = g = b = 20;
                        a = 235;
                    } else {
                        a = 0;
                    }
                } else {
                    a = 255;
                }
            }
            dstRow[x] = (uint32_t(a) << 24) | (uint32_t(r) << 16) |
                        (uint32_t(g) << 8) | uint32_t(b);
        }
    }
    return true;
}

// Parses a .cur/.ico memory buffer and picks the highest-quality frame
static bool DecodeCurBuffer(const uint8_t* data,
                            size_t len,
                            int targetSize,
                            DecodedCursorFrame& out) {
    if (len < sizeof(IconDirHeader))
        return false;
    IconDirHeader hdr{};
    std::memcpy(&hdr, data, sizeof(hdr));
    if (hdr.reserved != 0 || (hdr.type != 1 && hdr.type != 2) || hdr.count == 0)
        return false;
    if (sizeof(IconDirHeader) + size_t(hdr.count) * sizeof(IconDirEntry) > len)
        return false;

    int bestIdx = -1;
    int bestScore = -1;
    for (int i = 0; i < int(hdr.count); ++i) {
        IconDirEntry e{};
        std::memcpy(&e,
                    data + sizeof(IconDirHeader) +
                        size_t(i) * sizeof(IconDirEntry),
                    sizeof(e));
        if (size_t(e.imageOffset) + size_t(e.bytesInRes) > len)
            continue;
        int w = e.width ? int(e.width) : 256;
        int h = e.height ? int(e.height) : 256;
        int dim = std::max(w, h);
        bool isPng = IsPngSignature(data + e.imageOffset, e.bytesInRes);
        int score = dim * 10 + (isPng ? 500 : 0);
        if (dim >= targetSize)
            score += 2000;
        if (score > bestScore) {
            bestScore = score;
            bestIdx = i;
        }
    }
    if (bestIdx < 0)
        return false;

    IconDirEntry e{};
    std::memcpy(&e,
                data + sizeof(IconDirHeader) +
                    size_t(bestIdx) * sizeof(IconDirEntry),
                sizeof(e));
    int ew = e.width ? int(e.width) : 256;
    int eh = e.height ? int(e.height) : 256;
    const uint8_t* imgPtr = data + e.imageOffset;
    size_t imgLen = e.bytesInRes;

    bool ok = false;
    if (IsPngSignature(imgPtr, imgLen)) {
        ok = DecodePngFrame(imgPtr, imgLen, out);
    } else {
        ok = DecodeDibFrame(imgPtr, imgLen, ew, eh, out);
    }
    if (!ok)
        return false;

    if (hdr.type == 2) {
        out.hotX = std::clamp(int(e.hotX), 0, std::max(0, out.width - 1));
        out.hotY = std::clamp(int(e.hotY), 0, std::max(0, out.height - 1));
    } else {
        out.hotX = 0;
        out.hotY = 0;
    }
    return true;
}

// Captures a live HCURSOR (used for built-in default Windows cursor slots)
static bool CaptureHcursorFrame(HCURSOR hcur, DecodedCursorFrame& out) {
    if (!hcur)
        return false;
    ICONINFO ii{};
    if (!GetIconInfo(hcur, &ii))
        return false;

    bool ok = false;
    BITMAP bm{};
    HBITMAP refBmp = ii.hbmColor ? ii.hbmColor : ii.hbmMask;
    if (refBmp && GetObjectW(refBmp, sizeof(bm), &bm) > 0) {
        int w = bm.bmWidth;
        int h = ii.hbmColor ? std::abs(bm.bmHeight) : (std::abs(bm.bmHeight) / 2);
        if (w > 0 && h > 0 && w <= 512 && h <= 512) {
            HDC scr = GetDC(nullptr);
            HDC mem = CreateCompatibleDC(scr);
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = w;
            bi.bmiHeader.biHeight = -h;  // top-down
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            void* bits = nullptr;
            HBITMAP dib = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, &bits,
                                           nullptr, 0);
            if (dib && bits) {
                HGDIOBJ old = SelectObject(mem, dib);
                std::memset(bits, 0, size_t(w) * size_t(h) * 4);
                DrawIconEx(mem, 0, 0, hcur, w, h, 0, nullptr, DI_NORMAL);
                out.width = w;
                out.height = h;
                out.hotX = std::clamp(int(ii.xHotspot), 0, w - 1);
                out.hotY = std::clamp(int(ii.yHotspot), 0, h - 1);
                out.pixels.resize(size_t(w) * size_t(h));
                std::memcpy(out.pixels.data(), bits, size_t(w) * size_t(h) * 4);
                SelectObject(mem, old);
                DeleteObject(dib);
                ok = true;
            }
            DeleteDC(mem);
            ReleaseDC(nullptr, scr);
        }
    }
    if (ii.hbmColor)
        DeleteObject(ii.hbmColor);
    if (ii.hbmMask)
        DeleteObject(ii.hbmMask);
    return ok;
}

// ============================================================================
// High-quality premultiplied alpha scaler + SM_CXCURSOR canvas padding
// ============================================================================
static std::vector<uint8_t> BuildResizedCurBytes(const DecodedCursorFrame& src,
                                                 int targetSize,
                                                 int minCanvasSize,
                                                 bool pixelArt) {
    targetSize = std::clamp(targetSize, 8, 256);
    // CRITICAL: Pad canvas to at least SM_CXCURSOR so Windows renders 1:1
    // without stretching cursors smaller than 32px back up to 32px!
    int canvas = std::clamp(std::max(targetSize, minCanvasSize), 8, 256);

    int drawW = targetSize;
    int drawH = targetSize;
    if (src.width > 0 && src.height > 0 && src.width != src.height) {
        if (src.width > src.height) {
            drawH = std::max(1, int(std::lround(double(targetSize) * src.height /
                                                src.width)));
        } else {
            drawW = std::max(1, int(std::lround(double(targetSize) * src.width /
                                                src.height)));
        }
    }

    // Premultiply alpha before bicubic scaling so transparent black never bleeds
    std::vector<uint32_t> srcPargb(size_t(src.width) * size_t(src.height));
    for (size_t i = 0; i < src.pixels.size(); ++i) {
        uint32_t p = src.pixels[i];
        uint32_t a = (p >> 24) & 0xFF;
        uint32_t r = (((p >> 16) & 0xFF) * a + 127) / 255;
        uint32_t g = (((p >> 8) & 0xFF) * a + 127) / 255;
        uint32_t b = ((p & 0xFF) * a + 127) / 255;
        srcPargb[i] = (a << 24) | (r << 16) | (g << 8) | b;
    }

    Gdiplus::Bitmap srcBmp(src.width, src.height, src.width * 4,
                           PixelFormat32bppPARGB,
                           reinterpret_cast<BYTE*>(srcPargb.data()));

    std::vector<uint32_t> dstPargb(size_t(canvas) * size_t(canvas), 0);
    {
        Gdiplus::Bitmap dstBmp(canvas, canvas, canvas * 4,
                               PixelFormat32bppPARGB,
                               reinterpret_cast<BYTE*>(dstPargb.data()));
        Gdiplus::Graphics g(&dstBmp);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));
        g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
        g.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        if (pixelArt) {
            g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
            g.SetSmoothingMode(Gdiplus::SmoothingModeNone);
        } else {
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        }
        Gdiplus::ImageAttributes ia;
        ia.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
        g.DrawImage(&srcBmp, Gdiplus::Rect(0, 0, drawW, drawH), 0, 0, src.width,
                    src.height, Gdiplus::UnitPixel, &ia);
        g.Flush();
    }

    int newHotX = 0, newHotY = 0;
    if (src.width > 0)
        newHotX = int(std::lround(double(src.hotX) * drawW / src.width));
    if (src.height > 0)
        newHotY = int(std::lround(double(src.hotY) * drawH / src.height));
    newHotX = std::clamp(newHotX, 0, canvas - 1);
    newHotY = std::clamp(newHotY, 0, canvas - 1);

    size_t xorBytes = size_t(canvas) * size_t(canvas) * 4;
    size_t andStride = ((size_t(canvas) + 31) / 32) * 4;
    size_t andBytes = andStride * size_t(canvas);
    size_t dibBytes = sizeof(BITMAPINFOHEADER) + xorBytes + andBytes;
    size_t totalBytes = sizeof(IconDirHeader) + sizeof(IconDirEntry) + dibBytes;

    std::vector<uint8_t> buf(totalBytes, 0);
    IconDirHeader hdr{0, 2, 1};
    IconDirEntry ent{};
    ent.width = (canvas >= 256) ? 0 : uint8_t(canvas);
    ent.height = (canvas >= 256) ? 0 : uint8_t(canvas);
    ent.hotX = uint16_t(newHotX);
    ent.hotY = uint16_t(newHotY);
    ent.bytesInRes = uint32_t(dibBytes);
    ent.imageOffset = sizeof(IconDirHeader) + sizeof(IconDirEntry);

    BITMAPINFOHEADER bih{};
    bih.biSize = sizeof(BITMAPINFOHEADER);
    bih.biWidth = canvas;
    bih.biHeight = canvas * 2;
    bih.biPlanes = 1;
    bih.biBitCount = 32;
    bih.biCompression = BI_RGB;
    bih.biSizeImage = uint32_t(xorBytes + andBytes);

    std::memcpy(buf.data(), &hdr, sizeof(hdr));
    std::memcpy(buf.data() + sizeof(hdr), &ent, sizeof(ent));
    size_t dibOff = sizeof(hdr) + sizeof(ent);
    std::memcpy(buf.data() + dibOff, &bih, sizeof(bih));

    uint8_t* xorDst = buf.data() + dibOff + sizeof(bih);
    uint8_t* andDst = xorDst + xorBytes;

    for (int y = 0; y < canvas; ++y) {
        int dstY = canvas - 1 - y;
        uint8_t* xRow = xorDst + size_t(dstY) * size_t(canvas) * 4;
        uint8_t* aRow = andDst + size_t(dstY) * andStride;
        for (int x = 0; x < canvas; ++x) {
            uint32_t p = dstPargb[size_t(y) * size_t(canvas) + size_t(x)];
            uint32_t a = (p >> 24) & 0xFF;
            uint8_t r = 0, g = 0, b = 0;
            if (a > 0) {
                uint32_t pr = (p >> 16) & 0xFF;
                uint32_t pg = (p >> 8) & 0xFF;
                uint32_t pb = p & 0xFF;
                r = uint8_t(std::min<uint32_t>(255, (pr * 255 + a / 2) / a));
                g = uint8_t(std::min<uint32_t>(255, (pg * 255 + a / 2) / a));
                b = uint8_t(std::min<uint32_t>(255, (pb * 255 + a / 2) / a));
            } else {
                aRow[x >> 3] |= uint8_t(1u << (7 - (x & 7)));
            }
            xRow[x * 4 + 0] = b;
            xRow[x * 4 + 1] = g;
            xRow[x * 4 + 2] = r;
            xRow[x * 4 + 3] = uint8_t(a);
        }
    }
    return buf;
}

// ============================================================================
// RIFF ACON (.ani) full animated cursor resizer
// ============================================================================
static void AppendChunk(std::vector<uint8_t>& dst,
                        const char id[4],
                        const uint8_t* payload,
                        uint32_t sz) {
    dst.insert(dst.end(), id, id + 4);
    uint8_t lenBytes[4];
    std::memcpy(lenBytes, &sz, 4);
    dst.insert(dst.end(), lenBytes, lenBytes + 4);
    if (sz > 0 && payload)
        dst.insert(dst.end(), payload, payload + sz);
    if (sz & 1)
        dst.push_back(0);
}

static bool IsAniBuffer(const std::vector<uint8_t>& data) {
    return data.size() >= 12 && std::memcmp(data.data(), "RIFF", 4) == 0 &&
           std::memcmp(data.data() + 8, "ACON", 4) == 0;
}

static int ComputeTargetSizeForSource(const Settings& s,
                                      int srcDim,
                                      int dpi) {
    int target = s.sizePx;
    if (s.usePercent) {
        int base = (srcDim > 0) ? srcDim : 32;
        target = int(std::lround(double(base) * s.scalePercent / 100.0));
    }
    if (s.dpiAware && dpi > 0) {
        target = MulDiv(target, dpi, 96);
    }
    return std::clamp(target, 8, 256);
}

static bool ResizeAniBuffer(const std::vector<uint8_t>& in,
                            const Settings& s,
                            int minCanvasSize,
                            int dpi,
                            std::vector<uint8_t>& out) {
    if (!IsAniBuffer(in))
        return false;

    std::vector<uint8_t> anihChunk;
    std::vector<uint8_t> rateChunk;
    std::vector<uint8_t> seqChunk;
    std::vector<std::vector<uint8_t>> resizedFrames;

    size_t pos = 12;
    int finalCanvas = minCanvasSize;

    while (pos + 8 <= in.size()) {
        const char* cid = reinterpret_cast<const char*>(in.data() + pos);
        uint32_t csz = 0;
        std::memcpy(&csz, in.data() + pos + 4, 4);
        pos += 8;
        if (pos + csz > in.size())
            break;

        if (std::memcmp(cid, "anih", 4) == 0) {
            anihChunk.assign(in.data() + pos, in.data() + pos + csz);
        } else if (std::memcmp(cid, "rate", 4) == 0) {
            rateChunk.assign(in.data() + pos, in.data() + pos + csz);
        } else if (std::memcmp(cid, "seq ", 4) == 0) {
            seqChunk.assign(in.data() + pos, in.data() + pos + csz);
        } else if (std::memcmp(cid, "LIST", 4) == 0 && csz >= 4 &&
                   std::memcmp(in.data() + pos, "fram", 4) == 0) {
            size_t fpos = pos + 4;
            size_t fend = pos + csz;
            while (fpos + 8 <= fend) {
                const char* fid =
                    reinterpret_cast<const char*>(in.data() + fpos);
                uint32_t fsz = 0;
                std::memcpy(&fsz, in.data() + fpos + 4, 4);
                fpos += 8;
                if (fpos + fsz > fend)
                    break;
                if (std::memcmp(fid, "icon", 4) == 0) {
                    DecodedCursorFrame frame;
                    if (DecodeCurBuffer(in.data() + fpos, fsz, s.sizePx,
                                        frame)) {
                        int tgt = ComputeTargetSizeForSource(
                            s, std::max(frame.width, frame.height), dpi);
                        finalCanvas = std::clamp(
                            std::max(tgt, minCanvasSize), 8, 256);
                        resizedFrames.push_back(BuildResizedCurBytes(
                            frame, tgt, minCanvasSize, s.pixelArt));
                    }
                }
                fpos += fsz + (fsz & 1);
            }
        }
        pos += csz + (csz & 1);
    }

    if (resizedFrames.empty() || anihChunk.size() < sizeof(AniHeader))
        return false;

    AniHeader ah{};
    std::memcpy(&ah, anihChunk.data(), sizeof(ah));
    ah.iWidth = uint32_t(finalCanvas);
    ah.iHeight = uint32_t(finalCanvas);
    ah.iBitCount = 32;
    ah.nPlanes = 1;
    ah.nFrames = uint32_t(resizedFrames.size());
    std::memcpy(anihChunk.data(), &ah, sizeof(ah));

    std::vector<uint8_t> framList;
    framList.insert(framList.end(), {'f', 'r', 'a', 'm'});
    for (const auto& f : resizedFrames) {
        AppendChunk(framList, "icon", f.data(), uint32_t(f.size()));
    }

    std::vector<uint8_t> body;
    body.insert(body.end(), {'A', 'C', 'O', 'N'});
    AppendChunk(body, "anih", anihChunk.data(), uint32_t(anihChunk.size()));
    if (!rateChunk.empty())
        AppendChunk(body, "rate", rateChunk.data(), uint32_t(rateChunk.size()));
    if (!seqChunk.empty())
        AppendChunk(body, "seq ", seqChunk.data(), uint32_t(seqChunk.size()));
    AppendChunk(body, "LIST", framList.data(), uint32_t(framList.size()));

    out.clear();
    out.insert(out.end(), {'R', 'I', 'F', 'F'});
    uint32_t riffSz = uint32_t(body.size());
    uint8_t szBytes[4];
    std::memcpy(szBytes, &riffSz, 4);
    out.insert(out.end(), szBytes, szBytes + 4);
    out.insert(out.end(), body.begin(), body.end());
    return true;
}

// ============================================================================
// Registry-Backed Scheme Manager (survives SPI_SETCURSORS & Motion Blur!)
// ============================================================================
static std::wstring ToLower(std::wstring s) {
    for (auto& ch : s)
        ch = towlower(ch);
    return s;
}

static std::wstring EnsureCacheDir() {
    if (!g_cacheDir.empty())
        return g_cacheDir;
    wchar_t base[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, ARRAYSIZE(base));
    if (n == 0 || n >= ARRAYSIZE(base)) {
        GetTempPathW(ARRAYSIZE(base), base);
    }
    std::wstring dir = base;
    if (!dir.empty() && dir.back() != L'\\')
        dir.push_back(L'\\');
    dir += L"ResizeAnyCursor";
    CreateDirectoryW(dir.c_str(), nullptr);
    g_cacheDir = dir;
    return g_cacheDir;
}

static bool IsOurCachePath(const std::wstring& path) {
    if (path.empty())
        return false;
    std::wstring p = ToLower(path);
    std::wstring dir = ToLower(EnsureCacheDir());
    return p.size() >= dir.size() && p.compare(0, dir.size(), dir) == 0;
}

static std::wstring ExpandPath(const std::wstring& raw) {
    if (raw.empty())
        return L"";
    wchar_t expanded[MAX_PATH * 2]{};
    DWORD n = ExpandEnvironmentStringsW(raw.c_str(), expanded,
                                        ARRAYSIZE(expanded));
    if (n > 0 && n < ARRAYSIZE(expanded))
        return expanded;
    return raw;
}

static bool ReadRegString(const wchar_t* subKey,
                          const wchar_t* valueName,
                          std::wstring& out) {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD bytes = sizeof(buf);
    LSTATUS st = RegGetValueW(
        HKEY_CURRENT_USER, subKey, valueName,
        RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, nullptr, buf,
        &bytes);
    if (st != ERROR_SUCCESS) {
        out.clear();
        return false;
    }
    out = buf;
    return true;
}

static void WriteRegString(HKEY key,
                           const wchar_t* valueName,
                           const std::wstring& val) {
    DWORD bytes = DWORD((val.size() + 1) * sizeof(wchar_t));
    RegSetValueExW(key, valueName, 0, REG_SZ,
                   reinterpret_cast<const BYTE*>(val.c_str()), bytes);
}

// Saves any real (non-cache) cursor path from Control Panel\Cursors into our
// backup key so we never lose the user's originals even across crashes.
static void SyncOriginalsFromRegistry() {
    HKEY hBackup = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kBackupRegKey, 0, nullptr, 0,
                        KEY_SET_VALUE | KEY_QUERY_VALUE, nullptr, &hBackup,
                        nullptr) != ERROR_SUCCESS) {
        return;
    }
    for (const auto& slot : kSlots) {
        std::wstring cur;
        bool exists = ReadRegString(kCursorsRegKey, slot.regName, cur);
        if (!exists)
            cur.clear();
        if (!IsOurCachePath(cur)) {
            WriteRegString(hBackup, slot.regName, cur);
        }
    }
    RegCloseKey(hBackup);
}

// Returns true if an external tool/user changed any cursor slot to a new theme
static bool HasExternalThemeChange() {
    for (const auto& slot : kSlots) {
        std::wstring cur;
        ReadRegString(kCursorsRegKey, slot.regName, cur);
        if (IsOurCachePath(cur))
            continue;
        std::wstring orig;
        ReadRegString(kBackupRegKey, slot.regName, orig);
        if (ToLower(cur) != ToLower(orig))
            return true;
    }
    return false;
}

static void RestoreOriginalsToRegistry(bool deleteBackup) {
    HKEY hCursors = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kCursorsRegKey, 0, KEY_SET_VALUE,
                      &hCursors) == ERROR_SUCCESS) {
        for (const auto& slot : kSlots) {
            std::wstring orig;
            if (ReadRegString(kBackupRegKey, slot.regName, orig)) {
                WriteRegString(hCursors, slot.regName, orig);
            }
        }
        RegCloseKey(hCursors);
    }
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
    SendNotifyMessageW(HWND_BROADCAST, WM_SETTINGCHANGE, SPI_SETCURSORS, 0);

    if (deleteBackup) {
        RegDeleteTreeW(HKEY_CURRENT_USER, kBackupRootKey);
    }
}

static void CleanupCacheDir() {
    if (g_cacheDir.empty())
        return;
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::path(g_cacheDir), ec);
}

static int GetPrimaryDpi() {
    HDC dc = GetDC(nullptr);
    int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc)
        ReleaseDC(nullptr, dc);
    return dpi > 0 ? dpi : 96;
}

static void ApplyAllResizedCursors() {
    Settings s = GetSettings();
    int dpi = GetPrimaryDpi();
    int sysCursorCx = GetSystemMetrics(SM_CXCURSOR);
    if (sysCursorCx <= 0)
        sysCursorCx = 32;

    // 1. Snapshot any real/newly-selected cursor paths into our safe backup
    SyncOriginalsFromRegistry();

    // Check if any slot needs built-in default cursor capture
    bool needBuiltinCapture = false;
    if (s.includeDefault) {
        for (const auto& slot : kSlots) {
            std::wstring orig;
            ReadRegString(kBackupRegKey, slot.regName, orig);
            if (orig.empty()) {
                needBuiltinCapture = true;
                break;
            }
        }
    }
    if (needBuiltinCapture) {
        // Temporarily restore originals so built-in slots capture clean unscaled arrows
        RestoreOriginalsToRegistry(false);
    }

    std::wstring dir = EnsureCacheDir();
    static std::atomic<uint32_t> s_gen{0};
    uint32_t gen = ++s_gen;

    std::vector<std::pair<const wchar_t*, std::wstring>> newRegPaths;
    newRegPaths.reserve(ARRAYSIZE(kSlots));

    for (const auto& slot : kSlots) {
        std::wstring origRaw;
        ReadRegString(kBackupRegKey, slot.regName, origRaw);
        std::wstring path = ExpandPath(origRaw);
        std::vector<uint8_t> outBytes;
        bool isAni = false;

        if (!path.empty()) {
            std::vector<uint8_t> fileBytes;
            if (ReadFileBytes(path, fileBytes)) {
                if (IsAniBuffer(fileBytes)) {
                    if (ResizeAniBuffer(fileBytes, s, sysCursorCx, dpi,
                                        outBytes)) {
                        isAni = true;
                    }
                } else {
                    DecodedCursorFrame frame;
                    if (DecodeCurBuffer(fileBytes.data(), fileBytes.size(),
                                        s.sizePx, frame)) {
                        int tgt = ComputeTargetSizeForSource(
                            s, std::max(frame.width, frame.height), dpi);
                        outBytes = BuildResizedCurBytes(frame, tgt, sysCursorCx,
                                                        s.pixelArt);
                    }
                }
            }
        } else if (s.includeDefault) {
            HCURSOR hOrig = reinterpret_cast<HCURSOR>(LoadImageW(
                nullptr, MAKEINTRESOURCEW(slot.ocrId), IMAGE_CURSOR, 0, 0,
                LR_SHARED));
            DecodedCursorFrame frame;
            if (hOrig && CaptureHcursorFrame(hOrig, frame)) {
                int tgt = ComputeTargetSizeForSource(
                    s, std::max(frame.width, frame.height), dpi);
                outBytes = BuildResizedCurBytes(frame, tgt, sysCursorCx,
                                                s.pixelArt);
            }
        }

        if (outBytes.empty())
            continue;

        std::wstring outFile = dir + L"\\" + slot.regName + L"_" +
                               std::to_wstring(gen) +
                               (isAni ? L".ani" : L".cur");
        if (WriteFileBytes(outFile, outBytes)) {
            newRegPaths.emplace_back(slot.regName, outFile);
        }
    }

    // 2. Write our resized cursor paths directly into HKCU\Control Panel\Cursors
    //    as REG_SZ so ANY call to SPI_SETCURSORS (e.g., Pointer Afterimage
    //    Motion Blur, Shake-to-Find, UAC, Lock Screen) reloads OUR resized
    //    cursors instead of resetting back to normal size!
    if (!newRegPaths.empty()) {
        HKEY hCursors = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kCursorsRegKey, 0, KEY_SET_VALUE,
                          &hCursors) == ERROR_SUCCESS) {
            for (const auto& kv : newRegPaths) {
                WriteRegString(hCursors, kv.first, kv.second);
            }
            RegCloseKey(hCursors);
        }
        SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
        // Notify Pointer Afterimage Motion Blur & shell to refresh cached sprites
        SendNotifyMessageW(HWND_BROADCAST, WM_SETTINGCHANGE, SPI_SETCURSORS, 0);
    }

    // 3. Remove previous generation cache files
    std::error_code ec;
    std::wstring keepSuffix = L"_" + std::to_wstring(gen);
    for (const auto& entry :
         std::filesystem::directory_iterator(std::filesystem::path(dir), ec)) {
        if (ec)
            break;
        std::wstring name = entry.path().filename().wstring();
        if (name.find(keepSuffix) == std::wstring::npos) {
            std::filesystem::remove(entry.path(), ec);
        }
    }

    Wh_Log(L"Resize Any Cursor: applied %zu cursor slots (target=%d%s, canvas>=%d)",
           newRegPaths.size(), s.usePercent ? s.scalePercent : s.sizePx,
           s.usePercent ? L"%" : L"px", sysCursorCx);
}

static void WorkerMain() {
    ULONG_PTR gdipToken = 0;
    Gdiplus::GdiplusStartupInput gsi;
    if (Gdiplus::GdiplusStartup(&gdipToken, &gsi, nullptr) != Gdiplus::Ok) {
        Wh_Log(L"Resize Any Cursor: GdiplusStartup failed");
        return;
    }

    // Initial apply
    ApplyAllResizedCursors();

    HKEY hCursorsKey = nullptr;
    HANDLE regEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    bool watching = false;

    auto armWatch = [&]() {
        if (!regEvent)
            return;
        if (!hCursorsKey) {
            RegOpenKeyExW(HKEY_CURRENT_USER, kCursorsRegKey, 0, KEY_NOTIFY,
                          &hCursorsKey);
        }
        if (hCursorsKey) {
            watching = (RegNotifyChangeKeyValue(
                            hCursorsKey, FALSE, REG_NOTIFY_CHANGE_LAST_SET,
                            regEvent, TRUE) == ERROR_SUCCESS);
        }
    };

    armWatch();

    while (!g_stop.load()) {
        HANDLE waits[2] = {g_wakeEvent, regEvent};
        DWORD count = (watching && regEvent) ? 2 : 1;
        DWORD res = WaitForMultipleObjects(count, waits, FALSE, INFINITE);
        if (g_stop.load())
            break;

        if (res == WAIT_OBJECT_0) {
            // Mod settings updated
            Sleep(120);
            if (!g_stop.load()) {
                ApplyAllResizedCursors();
                // Drain our own registry write notification & re-arm
                if (regEvent)
                    ResetEvent(regEvent);
                armWatch();
            }
        } else if (res == WAIT_OBJECT_0 + 1) {
            // Registry changed — only re-apply if an EXTERNAL theme change occurred
            if (GetSettings().watchChanges && HasExternalThemeChange()) {
                Sleep(300);  // Debounce batch registry writes
                if (!g_stop.load()) {
                    ApplyAllResizedCursors();
                }
            }
            if (regEvent)
                ResetEvent(regEvent);
            armWatch();
        }
    }

    if (hCursorsKey)
        RegCloseKey(hCursorsKey);
    if (regEvent)
        CloseHandle(regEvent);

    // Restore exact original cursor scheme on unload and delete cache
    RestoreOriginalsToRegistry(true);
    CleanupCacheDir();

    Gdiplus::GdiplusShutdown(gdipToken);
}

}  // namespace

BOOL Wh_ModInit() {
    LoadSettings();
    g_stop = false;
    g_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_wakeEvent)
        return FALSE;
    try {
        g_worker = std::thread(WorkerMain);
    } catch (...) {
        CloseHandle(g_wakeEvent);
        g_wakeEvent = nullptr;
        return FALSE;
    }
    return TRUE;
}

void Wh_ModUninit() {
    g_stop = true;
    if (g_wakeEvent)
        SetEvent(g_wakeEvent);
    if (g_worker.joinable())
        g_worker.join();
    if (g_wakeEvent) {
        CloseHandle(g_wakeEvent);
        g_wakeEvent = nullptr;
    }
}

void Wh_ModSettingsChanged() {
    LoadSettings();
    if (g_wakeEvent)
        SetEvent(g_wakeEvent);
}