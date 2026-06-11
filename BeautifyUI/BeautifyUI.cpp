#include "pch.h"
#include "EplInterop.h"
#include "GbkDefaults.h"

#include <algorithm>
#include <memory>
#include <string>
#include <uxtheme.h>

#pragma comment(lib, "uxtheme.lib")

namespace
{
    inline int IMax(int a, int b) { return a > b ? a : b; }
    inline int IMin(int a, int b) { return a < b ? a : b; }

    constexpr int kPadding = 16;
    constexpr int kTitleRowH = 36;
    constexpr int kTitleIconSize = 16;
    constexpr int kBodyIconSize = 52;
    constexpr int kBodyIconGap = 12;
    constexpr int kCloseSize = 28;
    constexpr int kBtnHeight = 32;
    constexpr int kBtnGap = 10;
    constexpr int kBtnRadius = 4;
    constexpr int kMinWidth = 340;
    constexpr int kMaxWidth = 420;
    constexpr int kCornerRadius = 6;
    constexpr int kShadowPad = 10;
    constexpr int kEditInset = 2;
    constexpr int kSingleLineEditBoxHeight = 32;
    constexpr int kMultiLineEditBoxHeight = 96;
    constexpr int kScrollBarWidth = 6;
    constexpr int kScrollBarRightInset = 2;
    constexpr int kScrollBarTextGap = 4;
    constexpr int kInputEditRightExtra = 12;
    constexpr UINT_PTR kTimerAutoClose = 1001;
    constexpr UINT WM_BEAUTIFY_OK = WM_USER + 0x5A02;
    constexpr UINT WM_BEAUTIFY_CANCEL = WM_USER + 0x5A03;
    constexpr UINT_PTR kEditId = 1001;

    WNDPROC g_oldEditProc = nullptr;

    enum class TipType
    {
        Default = 0,
        Success = 1,
        Wait = 2,
        Question = 3,
        Warning = 4,
        Error = 5,
        Input = 6
    };

    struct ButtonInfo
    {
        std::wstring text;
        RECT rect{};
        bool hover = false;
    };

    struct DialogContext
    {
        HWND hwnd = nullptr;
        HWND hwndEdit = nullptr;
        bool isInput = false;
        bool centerText = false;
        bool playSound = false;
        bool dragging = false;
        int tipType = 0;
        int timeoutMs = 0;
        int result = 0;
        int fontSize = 10;
        bool multiLine = false;
        int contentHeight = 0;
        int windowWidth = kMinWidth;
        int windowHeight = 0;
        int bodyTop = 0;
        int bodyBlockH = 0;
        RECT closeBtnRect{};
        RECT scrollTrackRect{};
        RECT scrollThumbRect{};
        bool closeHover = false;
        bool scrollHover = false;
        bool scrollDragging = false;
        int scrollDragOffsetY = 0;
        bool scrollVisible = false;
        POINT dragStartCursor{};
        RECT dragStartRect{};
        std::wstring title;
        std::wstring content;
        std::wstring defaultText;
        std::wstring fontName;
        std::vector<ButtonInfo> buttons;
        std::unique_ptr<Gdiplus::Image> customIcon;
        Gdiplus::FontFamily* fontFamily = nullptr;
        HFONT hFont = nullptr;
        HFONT hFontTitle = nullptr;
        char* outText = nullptr;
    };

    DialogContext* GetCtx(HWND hwnd)
    {
        return reinterpret_cast<DialogContext*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    Gdiplus::Color AccentGdi(TipType type)
    {
        COLORREF c = RGB(26, 178, 178);
        switch (type)
        {
        case TipType::Success: c = RGB(34, 168, 92); break;
        case TipType::Wait: c = RGB(66, 133, 244); break;
        case TipType::Question: c = RGB(26, 178, 178); break;
        case TipType::Input: c = RGB(26, 178, 178); break;
        case TipType::Warning: c = RGB(240, 162, 48); break;
        case TipType::Error: c = RGB(234, 84, 84); break;
        default: break;
        }
        return Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c));
    }

    std::wstring GbkToWide(const std::string& gbk)
    {
        if (gbk.empty())
            return L"";
        int len = MultiByteToWideChar(936, 0, gbk.c_str(), -1, nullptr, 0);
        if (len <= 0)
            return L"";
        std::wstring out(len - 1, L'\0');
        MultiByteToWideChar(936, 0, gbk.c_str(), -1, out.data(), len);
        return out;
    }

    std::string WideToGbk(const std::wstring& wide)
    {
        if (wide.empty())
            return "";
        int len = WideCharToMultiByte(936, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
        if (len <= 0)
            return "";
        std::string out(len - 1, '\0');
        WideCharToMultiByte(936, 0, wide.c_str(), -1, out.data(), len, nullptr, nullptr);
        return out;
    }

    std::unique_ptr<Gdiplus::Image> ImageFromByteSet(const EplByteSet* bs)
    {
        if (!EplByteSetValid(bs))
            return nullptr;

        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bs->Length);
        if (!hMem)
            return nullptr;

        void* p = GlobalLock(hMem);
        if (!p)
        {
            GlobalFree(hMem);
            return nullptr;
        }
        memcpy(p, bs->Data, bs->Length);
        GlobalUnlock(hMem);

        IStream* stream = nullptr;
        if (CreateStreamOnHGlobal(hMem, TRUE, &stream) != S_OK)
            return nullptr;

        auto img = std::make_unique<Gdiplus::Image>(stream);
        stream->Release();
        if (img->GetLastStatus() != Gdiplus::Ok)
            return nullptr;
        return img;
    }

    void AddRoundRect(Gdiplus::GraphicsPath& path, int x, int y, int w, int h, int r)
    {
        int d = r * 2;
        path.AddArc(x, y, d, d, 180, 90);
        path.AddArc(x + w - d, y, d, d, 270, 90);
        path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
        path.AddArc(x, y + h - d, d, d, 90, 90);
        path.CloseFigure();
    }

    void FillCircle(Gdiplus::Graphics& g, int x, int y, int size, Gdiplus::Color fill)
    {
        Gdiplus::SolidBrush brush(fill);
        g.FillEllipse(&brush, (Gdiplus::REAL)x, (Gdiplus::REAL)y, (Gdiplus::REAL)size, (Gdiplus::REAL)size);
    }

    void DrawCircleImage(Gdiplus::Graphics& g, Gdiplus::Image* img, int x, int y, int size)
    {
        if (!img)
            return;
        Gdiplus::GraphicsPath clipPath;
        clipPath.AddEllipse((Gdiplus::REAL)x, (Gdiplus::REAL)y, (Gdiplus::REAL)size, (Gdiplus::REAL)size);
        g.SetClip(&clipPath);
        g.DrawImage(img, x, y, size, size);
        g.ResetClip();
        Gdiplus::Pen pen(Gdiplus::Color(30, 0, 0, 0), 1.0f);
        g.DrawEllipse(&pen, (Gdiplus::REAL)x + 0.5f, (Gdiplus::REAL)y + 0.5f,
            (Gdiplus::REAL)size - 1.0f, (Gdiplus::REAL)size - 1.0f);
    }

    void FillRoundRect(Gdiplus::Graphics& g, int x, int y, int w, int h, int r, Gdiplus::Color fill)
    {
        Gdiplus::GraphicsPath path;
        AddRoundRect(path, x, y, w, h, r);
        Gdiplus::SolidBrush brush(fill);
        g.FillPath(&brush, &path);
    }

    void StrokeRoundRect(Gdiplus::Graphics& g, int x, int y, int w, int h, int r, Gdiplus::Color stroke, float width = 1.0f)
    {
        Gdiplus::GraphicsPath path;
        AddRoundRect(path, x, y, w, h, r);
        Gdiplus::Pen pen(stroke, width);
        g.DrawPath(&pen, &path);
    }

    void DrawDefaultIcon(Gdiplus::Graphics& g, TipType type, int x, int y, int size)
    {
        Gdiplus::Color accent = AccentGdi(type);
        FillCircle(g, x, y, size, accent);

        if (type == TipType::Input)
        {
            int pad = size * 22 / 100;
            int bw = size - pad * 2;
            int bh = IMax(8, size * 28 / 100);
            int bx = x + pad;
            int by = y + (size - bh) / 2;
            FillRoundRect(g, bx, by, bw, bh, bh / 4, Gdiplus::Color(255, 255, 255, 255));
            int cx = bx + bw * 35 / 100;
            Gdiplus::Pen cursorPen(accent, 1.6f);
            int cy1 = by + bh * 25 / 100;
            int cy2 = by + bh * 75 / 100;
            g.DrawLine(&cursorPen, cx, cy1, cx, cy2);
            return;
        }

        Gdiplus::FontFamily ff(L"Segoe UI Symbol");
        Gdiplus::Font font(&ff, size * 0.52f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush white(Gdiplus::Color(255, 255, 255, 255));
        Gdiplus::StringFormat fmt;
        fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
        fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);

        const wchar_t* symbol = L"i";
        switch (type)
        {
        case TipType::Success: symbol = L"\u2713"; break;
        case TipType::Wait: symbol = L"\u23F3"; break;
        case TipType::Question: symbol = L"?"; break;
        case TipType::Warning: symbol = L"!"; break;
        case TipType::Error: symbol = L"\u2715"; break;
        default: break;
        }
        g.DrawString(symbol, -1, &font,
            Gdiplus::RectF((Gdiplus::REAL)x, (Gdiplus::REAL)y, (Gdiplus::REAL)size, (Gdiplus::REAL)size),
            &fmt, &white);
    }

    void DrawCloseButton(Gdiplus::Graphics& g, const RECT& rc, bool hover)
    {
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        if (hover)
            FillCircle(g, rc.left, rc.top, w, Gdiplus::Color(255, 240, 242, 245));
        Gdiplus::Pen pen(Gdiplus::Color(255, 160, 168, 178), 1.8f);
        int cx = (rc.left + rc.right) / 2;
        int cy = (rc.top + rc.bottom) / 2;
        int d = 5;
        g.DrawLine(&pen, cx - d, cy - d, cx + d, cy + d);
        g.DrawLine(&pen, cx + d, cy - d, cx - d, cy + d);
    }

    int MeasureContentHeight(HDC hdc, HFONT font, int maxTextWidth, const std::wstring& text)
    {
        if (text.empty())
            return 0;
        HFONT old = (HFONT)SelectObject(hdc, font);
        RECT rc{ 0, 0, maxTextWidth, 0 };
        DrawTextW(hdc, text.c_str(), -1, &rc, DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
        SelectObject(hdc, old);
        int h = rc.bottom - rc.top;
        return h > 0 ? h + 4 : 0;
    }

    int BodyTextWidth(const DialogContext* ctx)
    {
        return ctx->windowWidth - kPadding * 2 - kBodyIconSize - kBodyIconGap;
    }

    bool IsInTitleDragArea(const DialogContext* ctx, POINT pt)
    {
        if (pt.x < 0 || pt.y < 0 || pt.x >= ctx->windowWidth || pt.y >= ctx->windowHeight)
            return false;
        if (pt.y >= kTitleRowH)
            return false;
        if (PtInRect(&ctx->closeBtnRect, pt))
            return false;
        for (const auto& b : ctx->buttons)
        {
            if (PtInRect(&b.rect, pt))
                return false;
        }
        return true;
    }

    void ConfirmInput(DialogContext* ctx)
    {
        if (!ctx || !ctx->isInput || !ctx->hwndEdit)
            return;
        wchar_t buf[4096]{};
        GetWindowTextW(ctx->hwndEdit, buf, 4095);
        if (buf[0] == L'\0')
        {
            ctx->result = 0;
        }
        else
        {
            if (ctx->outText)
                EplWriteText(ctx->outText, WideToGbk(buf));
            ctx->result = 1;
        }
        if (ctx->timeoutMs > 0)
            KillTimer(ctx->hwnd, kTimerAutoClose);
        HWND h = ctx->hwnd;
        ctx->hwnd = nullptr;
        if (h)
            DestroyWindow(h);
    }

    void CancelDialog(DialogContext* ctx)
    {
        if (!ctx || !ctx->hwnd)
            return;
        ctx->result = 0;
        if (ctx->timeoutMs > 0)
            KillTimer(ctx->hwnd, kTimerAutoClose);
        HWND h = ctx->hwnd;
        ctx->hwnd = nullptr;
        if (h)
            DestroyWindow(h);
    }

    void EndDialogWithButton(DialogContext* ctx, int btnIndex)
    {
        if (!ctx || !ctx->hwnd)
            return;
        if (ctx->isInput)
        {
            if (btnIndex >= 2 && ctx->buttons.size() >= 2)
                CancelDialog(ctx);
            else
                ConfirmInput(ctx);
            return;
        }
        ctx->result = btnIndex;
        if (ctx->timeoutMs > 0)
            KillTimer(ctx->hwnd, kTimerAutoClose);
        HWND h = ctx->hwnd;
        ctx->hwnd = nullptr;
        if (h)
            DestroyWindow(h);
    }

    int GetInputContentX()
    {
        return kPadding + kBodyIconSize + kBodyIconGap;
    }

    int GetInputContentWidth(const DialogContext* ctx)
    {
        return ctx->windowWidth - GetInputContentX() - kPadding;
    }

    int GetBodyZoneHeight(const DialogContext* ctx)
    {
        int editExtra = ctx->isInput ? 18 : 0;
        return ctx->bodyBlockH + editExtra + 18;
    }

    int GetBodyIconY(const DialogContext* ctx)
    {
        return ctx->bodyTop + (GetBodyZoneHeight(ctx) - kBodyIconSize) / 2;
    }

    int GetInputEditBoxHeight(const DialogContext* ctx)
    {
        return ctx->multiLine ? kMultiLineEditBoxHeight : kSingleLineEditBoxHeight;
    }

    int GetInputEditTop(const DialogContext* ctx)
    {
        if (!ctx->content.empty())
            return ctx->bodyTop + ctx->contentHeight + 8;
        return ctx->bodyTop;
    }

    int GetInputIconY(const DialogContext* ctx)
    {
        return GetBodyIconY(ctx);
    }

    void GetEditLayout(const DialogContext* ctx, int& x, int& y, int& w, int& h)
    {
        int editH = GetInputEditBoxHeight(ctx);
        h = editH;
        x = GetInputContentX();
        w = GetInputContentWidth(ctx) - kInputEditRightExtra;
        if (ctx->content.empty())
            y = ctx->bodyTop + (ctx->bodyBlockH - editH) / 2;
        else
            y = GetInputEditTop(ctx);
    }

    void LayoutWindow(DialogContext* ctx)
    {
        HDC hdc = GetDC(nullptr);
        HFONT old = (HFONT)SelectObject(hdc, ctx->hFont);

        int maxBodyTextW = kMaxWidth - kPadding * 2 - kBodyIconSize - kBodyIconGap;

        for (auto& b : ctx->buttons)
        {
            SIZE sz{};
            GetTextExtentPoint32W(hdc, b.text.c_str(), (int)b.text.size(), &sz);
            b.rect.right = IMax(72, (int)sz.cx + 28);
        }

        int totalBtnW = 0;
        for (size_t i = 0; i < ctx->buttons.size(); ++i)
        {
            if (i > 0)
                totalBtnW += kBtnGap;
            totalBtnW += ctx->buttons[i].rect.right;
        }

        SIZE titleSz{};
        GetTextExtentPoint32W(hdc, ctx->title.c_str(), (int)ctx->title.size(), &titleSz);
        int titleRowW = kPadding + kTitleIconSize + 8 + titleSz.cx + kCloseSize + kPadding + 8;
        int bodyRowW = kPadding + kBodyIconSize + kBodyIconGap + maxBodyTextW + kPadding;
        if (ctx->isInput)
        {
            int editRowW = kPadding + kBodyIconSize + kBodyIconGap + 180 + kPadding;
            int promptRowW = kPadding + kBodyIconSize + kBodyIconGap + maxBodyTextW + kPadding;
            bodyRowW = IMax(editRowW, promptRowW);
        }

        int innerW = IMax(titleRowW, IMax(bodyRowW, totalBtnW + kPadding * 2));
        ctx->windowWidth = IMax(kMinWidth, IMin(kMaxWidth, innerW));

        if (ctx->isInput)
        {
            int promptW = GetInputContentWidth(ctx);
            ctx->contentHeight = MeasureContentHeight(hdc, ctx->hFont, promptW, ctx->content);
            int promptBlock = ctx->content.empty() ? 0 : ctx->contentHeight + 8;
            int editH = GetInputEditBoxHeight(ctx);
            int rightColH = promptBlock + editH;
            ctx->bodyBlockH = IMax(kBodyIconSize, rightColH);
        }
        else
        {
            int bodyTextW = BodyTextWidth(ctx);
            ctx->contentHeight = MeasureContentHeight(hdc, ctx->hFont, bodyTextW, ctx->content);
            if (ctx->content.empty())
                ctx->bodyBlockH = kBodyIconSize;
            else
                ctx->bodyBlockH = IMax(kBodyIconSize, ctx->contentHeight);
        }

        int editExtra = 0;
        if (ctx->isInput)
            editExtra = 18;
        else
            editExtra = 0;

        ctx->bodyTop = kTitleRowH + 10;
        ctx->windowHeight = ctx->bodyTop + ctx->bodyBlockH + editExtra + 18 + kBtnHeight + kPadding;

        int closeTop = (kTitleRowH - kCloseSize) / 2;
        ctx->closeBtnRect = {
            ctx->windowWidth - kPadding - kCloseSize, closeTop,
            ctx->windowWidth - kPadding, closeTop + kCloseSize
        };

        int btnY = ctx->windowHeight - kPadding - kBtnHeight;
        int btnX = ctx->windowWidth - kPadding;
        for (int i = (int)ctx->buttons.size() - 1; i >= 0; --i)
        {
            int bw = ctx->buttons[i].rect.right;
            btnX -= bw;
            ctx->buttons[i].rect = { btnX, btnY, btnX + bw, btnY + kBtnHeight };
            btnX -= kBtnGap;
        }

        SelectObject(hdc, old);
        ReleaseDC(nullptr, hdc);
    }

    POINT ClientToPanel(POINT pt, const DialogContext* ctx)
    {
        if (!ctx || !ctx->isInput)
        {
            pt.x -= kShadowPad;
            pt.y -= kShadowPad;
        }
        return pt;
    }

    void ApplyRoundWindowRgn(HWND hwnd, int w, int h)
    {
        if (!hwnd || w <= 0 || h <= 0)
            return;
        HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, kCornerRadius * 2, kCornerRadius * 2);
        if (rgn)
            SetWindowRgn(hwnd, rgn, TRUE);
    }

    void DrawPanelShadow(Gdiplus::Graphics& g, int pw, int ph)
    {
        const int spread = kShadowPad;

        for (int i = spread; i >= 1; --i)
        {
            float t = (float)(spread - i + 1) / (float)spread;
            BYTE alpha = (BYTE)IMax(1, (int)(1.0f + 6.0f * t * t));
            FillRoundRect(g, -i, -i, pw + i * 2, ph + i * 2,
                kCornerRadius + i / 2 + 1, Gdiplus::Color(alpha, 0, 0, 0));
        }
    }

    int MeasureFontLineHeight(HFONT hFont)
    {
        if (!hFont)
            return 16;
        HDC hdc = GetDC(nullptr);
        HFONT oldFont = (HFONT)SelectObject(hdc, hFont);
        RECT rc{ 0, 0, 0, 0 };
        DrawTextW(hdc, L"\u5f08g", -1, &rc, DT_SINGLELINE | DT_CALCRECT | DT_NOPREFIX);
        SelectObject(hdc, oldFont);
        ReleaseDC(nullptr, hdc);
        int h = rc.bottom - rc.top;
        return h > 0 ? h : 16;
    }

    int GetEditVisibleLineCount(const DialogContext* ctx)
    {
        if (!ctx || !ctx->hwndEdit || !ctx->hFont)
            return 1;
        RECT rc{};
        GetClientRect(ctx->hwndEdit, &rc);
        int lineH = IMax(1, MeasureFontLineHeight(ctx->hFont));
        return IMax(1, (int)(rc.bottom - rc.top) / lineH);
    }

    void UpdateScrollMetrics(DialogContext* ctx)
    {
        if (!ctx || !ctx->multiLine || !ctx->hwndEdit)
            return;

        int boxX = 0, boxY = 0, boxW = 0, boxH = 0;
        GetEditLayout(ctx, boxX, boxY, boxW, boxH);

        constexpr int padX = 8;
        int trackX = boxX + boxW - kScrollBarWidth - kScrollBarRightInset;
        int trackY = boxY + kEditInset + 2;
        int trackH = IMax(0, boxH - kEditInset * 2 - 4);
        ctx->scrollTrackRect = { trackX, trackY, trackX + kScrollBarWidth, trackY + trackH };

        int lineCount = (int)SendMessageW(ctx->hwndEdit, EM_GETLINECOUNT, 0, 0);
        int firstLine = (int)SendMessageW(ctx->hwndEdit, EM_GETFIRSTVISIBLELINE, 0, 0);
        int visibleLines = GetEditVisibleLineCount(ctx);
        int maxFirst = IMax(0, lineCount - visibleLines);
        ctx->scrollVisible = maxFirst > 0;

        if (!ctx->scrollVisible || trackH <= 0)
        {
            ctx->scrollThumbRect = ctx->scrollTrackRect;
            return;
        }

        int thumbH = IMax(18, trackH * visibleLines / IMax(1, lineCount));
        if (thumbH > trackH)
            thumbH = trackH;
        int travel = trackH - thumbH;
        int thumbY = trackY + (maxFirst > 0 ? travel * firstLine / maxFirst : 0);
        ctx->scrollThumbRect = { trackX, thumbY, trackX + kScrollBarWidth, thumbY + thumbH };
    }

    void ScrollEditToFirstLine(DialogContext* ctx, int targetFirstLine)
    {
        if (!ctx || !ctx->hwndEdit)
            return;
        int lineCount = (int)SendMessageW(ctx->hwndEdit, EM_GETLINECOUNT, 0, 0);
        int visibleLines = GetEditVisibleLineCount(ctx);
        int maxFirst = IMax(0, lineCount - visibleLines);
        targetFirstLine = IMax(0, IMin(maxFirst, targetFirstLine));
        int firstLine = (int)SendMessageW(ctx->hwndEdit, EM_GETFIRSTVISIBLELINE, 0, 0);
        int delta = targetFirstLine - firstLine;
        if (delta != 0)
            SendMessageW(ctx->hwndEdit, EM_LINESCROLL, 0, delta);
    }

    void InvalidateScrollArea(HWND hwnd, DialogContext* ctx)
    {
        if (!ctx || !ctx->multiLine)
            return;
        RECT rc = ctx->scrollTrackRect;
        InflateRect(&rc, 2, 0);
        if (!ctx->isInput)
            OffsetRect(&rc, kShadowPad, kShadowPad);
        InvalidateRect(hwnd, &rc, FALSE);
    }

    void RequestInputRepaint(HWND hwnd, DialogContext* ctx)
    {
        if (!ctx)
            return;
        if (ctx->multiLine)
            UpdateScrollMetrics(ctx);
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void DrawCustomScrollBar(Gdiplus::Graphics& g, DialogContext* ctx)
    {
        if (!ctx->multiLine)
            return;

        UpdateScrollMetrics(ctx);

        const RECT& track = ctx->scrollTrackRect;
        int tw = track.right - track.left;
        int th = track.bottom - track.top;
        if (tw <= 0 || th <= 0)
            return;

        if (!ctx->scrollVisible)
            return;

        const RECT& thumb = ctx->scrollThumbRect;
        int thumbW = thumb.right - thumb.left;
        int thumbH = thumb.bottom - thumb.top;
        if (thumbW <= 0 || thumbH <= 0)
            return;

        Gdiplus::Color thumbColor(255, 110, 114, 120);
        if (ctx->scrollDragging || ctx->scrollHover)
            thumbColor = Gdiplus::Color(255, 130, 134, 140);
        FillRoundRect(g, thumb.left, thumb.top, thumbW, thumbH, kScrollBarWidth / 2, thumbColor);
    }

    void FlattenEditBorder(HWND hwndEdit)
    {
        if (!hwndEdit)
            return;

        SetWindowTheme(hwndEdit, L"", L"");

        LONG style = GetWindowLongW(hwndEdit, GWL_STYLE);
        style &= ~(WS_BORDER | WS_DLGFRAME);
        SetWindowLongW(hwndEdit, GWL_STYLE, style);

        LONG exStyle = GetWindowLongW(hwndEdit, GWL_EXSTYLE);
        exStyle &= ~(WS_EX_CLIENTEDGE | WS_EX_STATICEDGE | WS_EX_WINDOWEDGE | WS_EX_DLGMODALFRAME);
        SetWindowLongW(hwndEdit, GWL_EXSTYLE, exStyle);

        SetWindowPos(hwndEdit, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }

    void GetEditChildRect(const DialogContext* ctx, HFONT hFont, int& x, int& y, int& w, int& h)
    {
        int boxX = 0, boxY = 0, boxW = 0, boxH = 0;
        GetEditLayout(ctx, boxX, boxY, boxW, boxH);

        constexpr int padX = 8;
        if (ctx->multiLine)
        {
            x = boxX + padX;
            y = boxY + kEditInset;
            w = boxW - padX - kScrollBarWidth - kScrollBarRightInset - kScrollBarTextGap;
            h = boxH - kEditInset * 2;
            return;
        }

        int lineH = MeasureFontLineHeight(hFont);
        int childH = lineH + 2;
        if (childH > boxH)
            childH = boxH;

        x = boxX + padX;
        y = boxY + (boxH - childH) / 2;
        w = boxW - padX * 2;
        h = childH;
    }

    void StyleSingleLineEdit(HWND hwndEdit, HFONT hFont)
    {
        if (!hwndEdit || !hFont)
            return;
        if (GetWindowLongW(hwndEdit, GWL_STYLE) & ES_MULTILINE)
            return;

        SetWindowTheme(hwndEdit, L"", L"");

        HDC hdc = GetDC(hwndEdit);
        HFONT oldFont = (HFONT)SelectObject(hdc, hFont);
        TEXTMETRICW tm{};
        GetTextMetricsW(hdc, &tm);
        SelectObject(hdc, oldFont);
        ReleaseDC(hwndEdit, hdc);

        RECT rc{};
        GetClientRect(hwndEdit, &rc);
        int clientH = rc.bottom - rc.top;
        int textH = tm.tmAscent + tm.tmDescent;
        if (textH <= 0)
            textH = tm.tmHeight;
        int padY = IMax(0, (clientH - textH) / 2);
        rc.top = padY;
        rc.bottom = clientH - padY;
        rc.left = 0;
        SendMessageW(hwndEdit, EM_SETRECTNP, 0, (LPARAM)&rc);
    }

    void InvalidateDialogChrome(HWND hwnd, const DialogContext* ctx)
    {
        if (!ctx->isInput)
        {
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }

        RECT rcTitle{
            0, 0,
            ctx->windowWidth, kTitleRowH
        };
        InvalidateRect(hwnd, &rcTitle, FALSE);

        int btnY = ctx->windowHeight - kPadding - kBtnHeight;
        RECT rcFooter{
            0, btnY - 12,
            ctx->windowWidth, ctx->windowHeight
        };
        InvalidateRect(hwnd, &rcFooter, FALSE);
    }

    void DrawDialogContent(Gdiplus::Graphics& g, DialogContext* ctx, int pw)
    {
        Gdiplus::Color accent = AccentGdi((TipType)ctx->tipType);

        int titleIconY = (kTitleRowH - kTitleIconSize) / 2;
        if (ctx->customIcon)
            DrawCircleImage(g, ctx->customIcon.get(), kPadding, titleIconY, kTitleIconSize);
        else
            DrawDefaultIcon(g, (TipType)ctx->tipType, kPadding, titleIconY, kTitleIconSize);

        Gdiplus::Font titleFont(ctx->fontFamily, (Gdiplus::REAL)(ctx->fontSize + 1),
            Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
        Gdiplus::Font bodyFont(ctx->fontFamily, (Gdiplus::REAL)ctx->fontSize,
            Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
        Gdiplus::SolidBrush titleBrush(accent);
        Gdiplus::SolidBrush bodyBrush(Gdiplus::Color(255, 45, 55, 72));
        Gdiplus::StringFormat leftFmt;
        leftFmt.SetAlignment(Gdiplus::StringAlignmentNear);
        leftFmt.SetLineAlignment(Gdiplus::StringAlignmentNear);
        Gdiplus::StringFormat centerFmt;
        centerFmt.SetAlignment(Gdiplus::StringAlignmentCenter);
        centerFmt.SetLineAlignment(Gdiplus::StringAlignmentNear);

        int titleTextX = kPadding + kTitleIconSize + 8;
        g.DrawString(ctx->title.c_str(), -1, &titleFont,
            Gdiplus::PointF((Gdiplus::REAL)titleTextX, (Gdiplus::REAL)titleIconY), &leftFmt, &titleBrush);

        DrawCloseButton(g, ctx->closeBtnRect, ctx->closeHover);

        if (ctx->isInput)
        {
            if (!ctx->content.empty())
            {
                int contentX = GetInputContentX();
                int contentW = pw - contentX - kPadding;
                Gdiplus::RectF promptRect((Gdiplus::REAL)contentX, (Gdiplus::REAL)ctx->bodyTop,
                    (Gdiplus::REAL)contentW, (Gdiplus::REAL)ctx->contentHeight);
                g.DrawString(ctx->content.c_str(), -1, &bodyFont, promptRect, &leftFmt, &bodyBrush);
            }

            int iconY = GetInputIconY(ctx);
            if (ctx->customIcon)
                DrawCircleImage(g, ctx->customIcon.get(), kPadding, iconY, kBodyIconSize);
            else
                DrawDefaultIcon(g, (TipType)ctx->tipType, kPadding, iconY, kBodyIconSize);

            int ex = 0, ey = 0, ew = 0, eh = 0;
            GetEditLayout(ctx, ex, ey, ew, eh);
            FillRoundRect(g, ex, ey, ew, eh, 3, Gdiplus::Color(255, 255, 255, 255));
            StrokeRoundRect(g, ex, ey, ew, eh, 3, Gdiplus::Color(255, 200, 206, 214), 1.0f);
            DrawCustomScrollBar(g, ctx);
        }
        else
        {
            int bodyIconY = GetBodyIconY(ctx);
            int bodyTextY = ctx->bodyTop;
            if (!ctx->content.empty())
                bodyTextY = ctx->bodyTop + (GetBodyZoneHeight(ctx) - ctx->contentHeight) / 2;

            if (ctx->customIcon)
                DrawCircleImage(g, ctx->customIcon.get(), kPadding, bodyIconY, kBodyIconSize);
            else if (ctx->bodyBlockH > 0)
                DrawDefaultIcon(g, (TipType)ctx->tipType, kPadding, bodyIconY, kBodyIconSize);

            if (!ctx->content.empty())
            {
                int bodyTextX = kPadding + kBodyIconSize + kBodyIconGap;
                int bodyTextW = pw - bodyTextX - kPadding;
                Gdiplus::RectF bodyRect((Gdiplus::REAL)bodyTextX, (Gdiplus::REAL)bodyTextY,
                    (Gdiplus::REAL)bodyTextW, (Gdiplus::REAL)ctx->bodyBlockH);
                g.DrawString(ctx->content.c_str(), -1, &bodyFont, bodyRect,
                    ctx->centerText ? &centerFmt : &leftFmt, &bodyBrush);
            }
        }

        for (size_t i = 0; i < ctx->buttons.size(); ++i)
        {
            const auto& b = ctx->buttons[i];
            int bw = b.rect.right - b.rect.left;
            int bh = b.rect.bottom - b.rect.top;
            Gdiplus::Color fill = b.hover
                ? Gdiplus::Color(230, accent.GetR(), accent.GetG(), accent.GetB())
                : accent;
            FillRoundRect(g, b.rect.left, b.rect.top, bw, bh, kBtnRadius, fill);

            Gdiplus::SolidBrush btnText(Gdiplus::Color(255, 255, 255, 255));
            Gdiplus::StringFormat btnFmt;
            btnFmt.SetAlignment(Gdiplus::StringAlignmentCenter);
            btnFmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            g.DrawString(b.text.c_str(), -1, &bodyFont,
                Gdiplus::RectF((Gdiplus::REAL)b.rect.left, (Gdiplus::REAL)b.rect.top,
                    (Gdiplus::REAL)bw, (Gdiplus::REAL)bh),
                &btnFmt, &btnText);
        }
    }

    void PaintDialogSurface(Gdiplus::Graphics& g, DialogContext* ctx, int pw, int ph, bool drawShadow)
    {
        if (drawShadow)
            DrawPanelShadow(g, pw, ph);
        FillRoundRect(g, 0, 0, pw, ph, kCornerRadius, Gdiplus::Color(255, 255, 255, 255));
        StrokeRoundRect(g, 0, 0, pw, ph, kCornerRadius, Gdiplus::Color(255, 228, 232, 238), 1.0f);
        DrawDialogContent(g, ctx, pw);
    }

    void PaintDialogToHdc(HWND hwnd, DialogContext* ctx, HDC hdc)
    {
        RECT rc{};
        GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        if (w <= 0 || h <= 0)
            return;

        HDC memDC = CreateCompatibleDC(hdc);
        HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
        HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, memBmp);

        Gdiplus::Graphics g(memDC);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
        g.Clear(Gdiplus::Color(255, 255, 255, 255));
        PaintDialogSurface(g, ctx, ctx->windowWidth, ctx->windowHeight, false);

        BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
        SelectObject(memDC, oldBmp);
        DeleteObject(memBmp);
        DeleteDC(memDC);
    }

    void PresentLayeredWindow(HWND hwnd, DialogContext* ctx)
    {
        int pw = ctx->windowWidth;
        int ph = ctx->windowHeight;
        int tw = pw + kShadowPad * 2;
        int th = ph + kShadowPad * 2;

        Gdiplus::Bitmap bmp(tw, th, PixelFormat32bppPARGB);
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        g.TranslateTransform((Gdiplus::REAL)kShadowPad, (Gdiplus::REAL)kShadowPad);
        PaintDialogSurface(g, ctx, pw, ph, true);

        HBITMAP hbmp = nullptr;
        if (bmp.GetHBITMAP(Gdiplus::Color(0, 0, 0, 0), &hbmp) != Gdiplus::Ok || !hbmp)
            return;

        HDC screen = GetDC(nullptr);
        HDC memDC = CreateCompatibleDC(screen);
        HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, hbmp);

        SIZE size = { tw, th };
        POINT ptSrc = { 0, 0 };
        RECT wr{};
        GetWindowRect(hwnd, &wr);
        POINT ptDst = { wr.left, wr.top };

        BLENDFUNCTION blend{};
        blend.BlendOp = AC_SRC_OVER;
        blend.SourceConstantAlpha = 255;
        blend.AlphaFormat = AC_SRC_ALPHA;

        UpdateLayeredWindow(hwnd, screen, &ptDst, &size, memDC, &ptSrc, 0, &blend, ULW_ALPHA);

        SelectObject(memDC, oldBmp);
        DeleteDC(memDC);
        ReleaseDC(nullptr, screen);
        DeleteObject(hbmp);
    }

    void RepaintDialog(HWND hwnd, DialogContext* ctx)
    {
        if (ctx->isInput)
            InvalidateRect(hwnd, nullptr, FALSE);
        else
            PresentLayeredWindow(hwnd, ctx);
    }

    void PositionCenterScreen(HWND hwnd, int width, int height)
    {
        RECT wa{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        int x = wa.left + (wa.right - wa.left - width) / 2;
        int y = wa.top + (wa.bottom - wa.top - height) / 2;
        SetWindowPos(hwnd, HWND_TOPMOST, x, y, width, height, SWP_SHOWWINDOW);
    }

    LRESULT CALLBACK EditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        bool multi = (GetWindowLongW(hwnd, GWL_STYLE) & ES_MULTILINE) != 0;

        if (msg == WM_KEYDOWN)
        {
            if (wParam == VK_RETURN && !multi)
            {
                PostMessageW(GetParent(hwnd), WM_BEAUTIFY_OK, 0, 0);
                return 0;
            }
            if (wParam == VK_ESCAPE)
            {
                PostMessageW(GetParent(hwnd), WM_BEAUTIFY_CANCEL, 0, 0);
                return 0;
            }
        }
        if (msg == WM_MOUSEWHEEL && multi)
        {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            SendMessageW(hwnd, EM_LINESCROLL, 0, -(delta / WHEEL_DELTA));
            HWND parent = GetParent(hwnd);
            RequestInputRepaint(parent, GetCtx(parent));
            return 0;
        }
        if (msg == WM_NCPAINT)
            return 0;
        if (msg == WM_CHAR && wParam == 1)
            return 0;

        LRESULT result = CallWindowProcW(g_oldEditProc, hwnd, msg, wParam, lParam);

        if (multi)
        {
            if (msg == WM_CHAR && wParam != 1)
            {
                HWND parent = GetParent(hwnd);
                RequestInputRepaint(parent, GetCtx(parent));
            }
            else if (msg == WM_KEYDOWN &&
                (wParam == VK_UP || wParam == VK_DOWN || wParam == VK_PRIOR ||
                 wParam == VK_NEXT || wParam == VK_HOME || wParam == VK_END))
            {
                HWND parent = GetParent(hwnd);
                RequestInputRepaint(parent, GetCtx(parent));
            }
        }

        return result;
    }

    void PlayTipSound(TipType type)
    {
        LPCWSTR alias = L"SystemAsterisk";
        UINT fallback = MB_OK;
        switch (type)
        {
        case TipType::Error:
        case TipType::Warning:
            alias = L"SystemExclamation";
            fallback = MB_ICONWARNING;
            break;
        case TipType::Question:
            alias = L"SystemQuestion";
            fallback = MB_ICONQUESTION;
            break;
        default:
            alias = L"SystemAsterisk";
            fallback = MB_OK;
            break;
        }

        if (!PlaySoundW(alias, nullptr, SND_ALIAS | SND_ASYNC))
            MessageBeep(fallback);
    }

    LRESULT CALLBACK BeautifyWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        DialogContext* ctx = GetCtx(hwnd);
        switch (msg)
        {
        case WM_NCCREATE:
        {
            CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
            return TRUE;
        }
        case WM_CREATE:
        {
            ctx = GetCtx(hwnd);
            if (!ctx)
                return -1;
            ctx->hwnd = hwnd;

            if (ctx->isInput)
            {
                int editX = 0, editY = 0, editW = 0, editH = 0;
                GetEditChildRect(ctx, ctx->hFont, editX, editY, editW, editH);
                DWORD style = WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL;
                if (ctx->multiLine)
                    style = WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN;

                ctx->hwndEdit = CreateWindowExW(
                    0, L"EDIT", ctx->defaultText.c_str(), style,
                    editX, editY, editW, editH,
                    hwnd, (HMENU)kEditId, GetModuleHandleW(nullptr), nullptr);
                FlattenEditBorder(ctx->hwndEdit);
                SendMessageW(ctx->hwndEdit, WM_SETFONT, (WPARAM)ctx->hFont, TRUE);
                SendMessageW(ctx->hwndEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(2, 2));
                g_oldEditProc = (WNDPROC)SetWindowLongPtrW(ctx->hwndEdit, GWLP_WNDPROC, (LONG_PTR)EditSubclassProc);
                if (ctx->multiLine)
                {
                    SendMessageW(ctx->hwndEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(4, 4));
                }
                else
                {
                    StyleSingleLineEdit(ctx->hwndEdit, ctx->hFont);
                    SetFocus(ctx->hwndEdit);
                    SendMessageW(ctx->hwndEdit, EM_SETSEL, 0, -1);
                    StyleSingleLineEdit(ctx->hwndEdit, ctx->hFont);
                }
                if (ctx->multiLine)
                {
                    SetFocus(ctx->hwndEdit);
                    SendMessageW(ctx->hwndEdit, EM_SETSEL, 0, -1);
                    UpdateScrollMetrics(ctx);
                }
            }

            if (ctx->timeoutMs > 0)
                SetTimer(hwnd, kTimerAutoClose, (UINT)ctx->timeoutMs, nullptr);

            RepaintDialog(hwnd, ctx);
            return 0;
        }
        case WM_TIMER:
            if (wParam == kTimerAutoClose)
                CancelDialog(ctx);
            return 0;
        case WM_BEAUTIFY_OK:
            ConfirmInput(ctx);
            return 0;
        case WM_BEAUTIFY_CANCEL:
            CancelDialog(ctx);
            return 0;
        case WM_LBUTTONDOWN:
        {
            if (!ctx)
                break;
            POINT pt = ClientToPanel(POINT{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) }, ctx);
            if (PtInRect(&ctx->closeBtnRect, pt))
            {
                CancelDialog(ctx);
                return 0;
            }
            for (size_t i = 0; i < ctx->buttons.size(); ++i)
            {
                if (PtInRect(&ctx->buttons[i].rect, pt))
                {
                    EndDialogWithButton(ctx, (int)i + 1);
                    return 0;
                }
            }
            if (IsInTitleDragArea(ctx, pt))
            {
                ctx->dragging = true;
                GetCursorPos(&ctx->dragStartCursor);
                GetWindowRect(hwnd, &ctx->dragStartRect);
                SetCapture(hwnd);
                return 0;
            }
            if (ctx->multiLine)
            {
                UpdateScrollMetrics(ctx);
                if (ctx->scrollVisible && PtInRect(&ctx->scrollThumbRect, pt))
                {
                    ctx->scrollDragging = true;
                    ctx->scrollDragOffsetY = pt.y - ctx->scrollThumbRect.top;
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                if (ctx->scrollVisible && PtInRect(&ctx->scrollTrackRect, pt))
                {
                    int firstLine = (int)SendMessageW(ctx->hwndEdit, EM_GETFIRSTVISIBLELINE, 0, 0);
                    int visibleLines = GetEditVisibleLineCount(ctx);
                    if (pt.y < ctx->scrollThumbRect.top)
                        ScrollEditToFirstLine(ctx, firstLine - visibleLines);
                    else
                        ScrollEditToFirstLine(ctx, firstLine + visibleLines);
                    RequestInputRepaint(hwnd, ctx);
                    return 0;
                }
            }
            break;
        }
        case WM_MOUSEMOVE:
        {
            if (!ctx)
                break;
            POINT pt = ClientToPanel(POINT{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) }, ctx);
            if (ctx->dragging && (wParam & MK_LBUTTON))
            {
                POINT cur{};
                GetCursorPos(&cur);
                SetWindowPos(hwnd, HWND_TOPMOST,
                    ctx->dragStartRect.left + (cur.x - ctx->dragStartCursor.x),
                    ctx->dragStartRect.top + (cur.y - ctx->dragStartCursor.y),
                    0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOREDRAW);
                return 0;
            }
            if (ctx->scrollDragging && (wParam & MK_LBUTTON))
            {
                UpdateScrollMetrics(ctx);
                const RECT& track = ctx->scrollTrackRect;
                int thumbH = ctx->scrollThumbRect.bottom - ctx->scrollThumbRect.top;
                int trackH = track.bottom - track.top;
                int travel = IMax(1, trackH - thumbH);
                int lineCount = (int)SendMessageW(ctx->hwndEdit, EM_GETLINECOUNT, 0, 0);
                int visibleLines = GetEditVisibleLineCount(ctx);
                int maxFirst = IMax(0, lineCount - visibleLines);
                int centerY = pt.y - ctx->scrollDragOffsetY + thumbH / 2 - track.top;
                centerY = IMax(0, IMin(travel, centerY));
                int targetFirst = maxFirst > 0 ? maxFirst * centerY / travel : 0;
                ScrollEditToFirstLine(ctx, targetFirst);
                RequestInputRepaint(hwnd, ctx);
                return 0;
            }
            bool needRedraw = false;
            bool closeHover = PtInRect(&ctx->closeBtnRect, pt);
            if (closeHover != ctx->closeHover)
            {
                ctx->closeHover = closeHover;
                needRedraw = true;
            }
            for (auto& b : ctx->buttons)
            {
                bool hover = PtInRect(&b.rect, pt);
                if (hover != b.hover)
                {
                    b.hover = hover;
                    needRedraw = true;
                }
            }
            bool scrollHoverChanged = false;
            if (ctx->multiLine)
            {
                UpdateScrollMetrics(ctx);
                bool scrollHover = ctx->scrollVisible && PtInRect(&ctx->scrollThumbRect, pt);
                if (scrollHover != ctx->scrollHover)
                {
                    ctx->scrollHover = scrollHover;
                    scrollHoverChanged = true;
                }
            }
            if (scrollHoverChanged)
                InvalidateRect(hwnd, nullptr, FALSE);
            else if (needRedraw)
                InvalidateDialogChrome(hwnd, ctx);
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            return 0;
        }
        case WM_MOUSELEAVE:
        {
            if (!ctx)
                break;
            bool needRedraw = false;
            if (ctx->closeHover)
            {
                ctx->closeHover = false;
                needRedraw = true;
            }
            for (auto& b : ctx->buttons)
            {
                if (b.hover)
                {
                    b.hover = false;
                    needRedraw = true;
                }
            }
            if (ctx->scrollHover)
            {
                ctx->scrollHover = false;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            else if (needRedraw)
                InvalidateDialogChrome(hwnd, ctx);
            return 0;
        }
        case WM_LBUTTONUP:
            if (ctx && ctx->scrollDragging)
            {
                ctx->scrollDragging = false;
                ReleaseCapture();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (ctx && ctx->dragging)
            {
                ctx->dragging = false;
                ReleaseCapture();
                return 0;
            }
            break;
        case WM_CAPTURECHANGED:
            if (ctx)
            {
                ctx->dragging = false;
                ctx->scrollDragging = false;
            }
            return 0;
        case WM_CTLCOLOREDIT:
            if (ctx && (HWND)lParam == ctx->hwndEdit)
            {
                HDC hdcEdit = (HDC)wParam;
                SetBkColor(hdcEdit, RGB(255, 255, 255));
                SetTextColor(hdcEdit, RGB(45, 55, 72));
                return (LRESULT)GetStockObject(WHITE_BRUSH);
            }
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
        {
            if (!ctx)
                break;
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            if (ctx->isInput)
                PaintDialogToHdc(hwnd, ctx, ps.hdc);
            else
                PresentLayeredWindow(hwnd, ctx);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DESTROY:
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    bool RegisterBeautifyClass()
    {
        static bool registered = false;
        if (registered)
            return true;
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = BeautifyWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"BeautifyUI_DialogWnd";
        wc.hbrBackground = nullptr;
        registered = RegisterClassExW(&wc) != 0;
        return registered;
    }

    void ForceForeground(HWND hwnd)
    {
        if (!hwnd)
            return;

        HWND fg = GetForegroundWindow();
        DWORD fgThread = 0;
        if (fg)
            fgThread = GetWindowThreadProcessId(fg, nullptr);
        DWORD curThread = GetCurrentThreadId();
        if (fgThread && fgThread != curThread)
            AttachThreadInput(fgThread, curThread, TRUE);

        ShowWindow(hwnd, SW_SHOW);
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd);
        BringWindowToTop(hwnd);

        if (fgThread && fgThread != curThread)
            AttachThreadInput(fgThread, curThread, FALSE);
    }

    int RunModalLoop(DialogContext* ctx)
    {
        HWND hDlg = ctx->hwnd;
        if (!hDlg)
            return ctx->result;

        MSG msg{};
        while (IsWindow(hDlg))
        {
            BOOL ret = GetMessageW(&msg, nullptr, 0, 0);
            if (ret == (BOOL)-1)
                break;
            if (ret == 0)
            {
                PostQuitMessage((int)msg.wParam);
                break;
            }
            if (!IsWindow(hDlg))
                break;

            TranslateMessage(&msg);
            DispatchMessageW(&msg);

            if (!ctx->hwnd || !IsWindow(hDlg))
                break;
        }
        return ctx->result;
    }

    int ShowBeautifyDialog(DialogContext* ctx)
    {
        if (!RegisterBeautifyClass())
            return 0;

        std::wstring font = ctx->fontName.empty() ? L"Microsoft YaHei" : ctx->fontName;
        ctx->fontFamily = new Gdiplus::FontFamily(font.c_str());
        if (ctx->fontFamily->GetLastStatus() != Gdiplus::Ok)
        {
            delete ctx->fontFamily;
            ctx->fontFamily = new Gdiplus::FontFamily(L"Microsoft YaHei");
        }

        ctx->hFont = CreateFontW(-ctx->fontSize, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            GB2312_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE, font.c_str());
        ctx->hFontTitle = CreateFontW(-(ctx->fontSize + 2), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
            GB2312_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE, font.c_str());

        LayoutWindow(ctx);

        int totalW = ctx->isInput ? ctx->windowWidth : ctx->windowWidth + kShadowPad * 2;
        int totalH = ctx->isInput ? ctx->windowHeight : ctx->windowHeight + kShadowPad * 2;

        DWORD exStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
        if (!ctx->isInput)
            exStyle |= WS_EX_LAYERED;

        DWORD style = WS_POPUP;
        if (ctx->isInput)
            style |= WS_CLIPCHILDREN;

        HWND owner = GetActiveWindow();

        HWND hwnd = CreateWindowExW(
            exStyle,
            L"BeautifyUI_DialogWnd",
            L"",
            style,
            0, 0, totalW, totalH,
            owner, nullptr, GetModuleHandleW(nullptr), ctx);

        if (!hwnd)
            return 0;

        if (ctx->isInput)
            ApplyRoundWindowRgn(hwnd, totalW, totalH);

        PositionCenterScreen(hwnd, totalW, totalH);
        UpdateWindow(hwnd);
        ForceForeground(hwnd);

        if (ctx->playSound)
            PlayTipSound((TipType)ctx->tipType);

        int result = RunModalLoop(ctx);

        if (ctx->hFont) DeleteObject(ctx->hFont);
        if (ctx->hFontTitle) DeleteObject(ctx->hFontTitle);
        delete ctx->fontFamily;
        ctx->fontFamily = nullptr;

        return result;
    }
}

extern "C" {

int __stdcall Beautify_MsgBox(
    const char* title,
    const char* content,
    int tipType,
    const char* buttons,
    int timeoutMs,
    EplByteSet* iconBytes,
    int /*style*/,
    BOOL /*dialogMode*/,
    BOOL centerText,
    int fontSize,
    const char* fontName,
    BOOL playSound)
{
    DialogContext ctx{};
    ctx.isInput = false;
    ctx.tipType = tipType;
    ctx.centerText = centerText != FALSE;
    ctx.playSound = playSound != FALSE;
    ctx.fontSize = fontSize > 0 ? fontSize : 10;
    ctx.fontName = GbkToWide(EplStrOrEmpty(fontName).empty() ? GbkDefault::kFontYaHei : EplStrOrEmpty(fontName));
    ctx.title = GbkToWide(EplStrOrEmpty(title).empty() ? GbkDefault::kTitleTip : EplStrOrEmpty(title));
    ctx.content = GbkToWide(EplStrOrEmpty(content));
    ctx.customIcon = ImageFromByteSet(iconBytes);

    if (timeoutMs == 0)
        ctx.timeoutMs = 15000;
    else if (timeoutMs < 0)
        ctx.timeoutMs = 0;
    else
        ctx.timeoutMs = timeoutMs;

    auto btnList = SplitButtons(buttons, GbkDefault::kBtnOk);
    for (const auto& b : btnList)
    {
        ButtonInfo bi;
        bi.text = GbkToWide(b);
        ctx.buttons.push_back(bi);
    }

    return ShowBeautifyDialog(&ctx);
}

BOOL __stdcall Beautify_InputBox(
    const char* title,
    const char* promptText,
    const char* defaultText,
    char* inputVar,
    const char* buttons,
    int timeoutMs,
    EplByteSet* iconBytes,
    BOOL multiLine,
    int /*ownerHwnd*/,
    BOOL playSound)
{
    DialogContext ctx{};
    ctx.isInput = true;
    ctx.playSound = playSound != FALSE;
    ctx.multiLine = multiLine != FALSE;
    ctx.tipType = (int)TipType::Input;
    ctx.fontSize = 10;
    ctx.fontName = L"Microsoft YaHei";
    ctx.title = GbkToWide(EplStrOrEmpty(title).empty() ? GbkDefault::kTitleInput : EplStrOrEmpty(title));
    ctx.content = GbkToWide(EplStrOrEmpty(promptText));
    ctx.defaultText = GbkToWide(EplStrOrEmpty(defaultText));
    ctx.outText = inputVar;
    ctx.customIcon = ImageFromByteSet(iconBytes);

    if (timeoutMs > 0)
        ctx.timeoutMs = timeoutMs;

    auto btnList = SplitButtons(buttons, GbkDefault::kBtnOkCancel);
    for (const auto& b : btnList)
    {
        ButtonInfo bi;
        bi.text = GbkToWide(b);
        ctx.buttons.push_back(bi);
    }

    int result = ShowBeautifyDialog(&ctx);
    return result != 0 ? TRUE : FALSE;
}

} // extern "C"
