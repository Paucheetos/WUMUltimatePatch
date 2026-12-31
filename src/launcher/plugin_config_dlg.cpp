#include "plugin_config_dlg.h"
#include "theme.h"

#include <commctrl.h>
#include <shellapi.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <string>
#include <vector>

namespace {
    constexpr wchar_t kDlgClassName[]      = L"WUM_PluginConfigDialogClass";
    constexpr wchar_t kScrollClassName[]   = L"WUM_PluginConfigScrollClass";
    constexpr int     IDC_BTN_DLG_SAVE     = 3001;
    constexpr int     IDC_BTN_DLG_CANCEL   = 3002;
    constexpr int     IDC_BTN_DLG_OPEN_INI = 3003;
    constexpr int     IDC_CTRL_BASE        = 4000;

    enum class FieldKind {
        SectionHeader,
        BoolCheck,
        Hotkey,
        ChoiceCombo,
        TextEdit
    };

    struct IniField {
        FieldKind    kind = FieldKind::TextEdit;
        size_t       lineIndex = 0;
        std::wstring section;
        std::wstring key;
        std::wstring value;
        std::wstring eqSep;
        std::wstring tooltip;
        std::vector<std::wstring> choices;

        HWND hMainCtrl = nullptr;
        HWND hBindBtn  = nullptr;
        HWND hKeyLbl   = nullptr;
        int  mainId    = 0;
        int  bindId    = 0;
    };

    struct DialogState {
        HWND         hParent = nullptr;
        HWND         hDlg    = nullptr;
        HWND         hScroll = nullptr;
        HWND         hTip    = nullptr;
        HFONT        hFont   = nullptr;
        HFONT        hBoldFont = nullptr;
        bool         isRu    = false;
        bool         saved   = false;
        bool         closed  = false;
        std::wstring pluginName;
        std::wstring configPath;
        bool         isUtf8Bom = false;
        std::vector<std::wstring> rawLines;
        std::vector<IniField>     fields;

        int  scrollY       = 0;
        int  contentHeight = 0;
        int  capturingIdx  = -1;
        RECT scrollFrame{};
    };

    bool FileExistsW(const std::wstring& path) {
        DWORD attr = GetFileAttributesW(path.c_str());
        return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
    }

    std::wstring TrimW(const std::wstring& s) {
        size_t a = 0;
        while (a < s.size() && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) ++a;
        size_t b = s.size();
        while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) --b;
        return s.substr(a, b - a);
    }

    std::wstring ToLowerW(const std::wstring& s) {
        std::wstring out = s;
        for (wchar_t& ch : out) ch = static_cast<wchar_t>(towlower(ch));
        return out;
    }

    bool ContainsCi(const std::wstring& hay, const wchar_t* needle) {
        return ToLowerW(hay).find(ToLowerW(needle)) != std::wstring::npos;
    }

    bool IsUnsignedInt(const std::wstring& s, int& outVal) {
        if (s.empty()) return false;
        for (wchar_t ch : s) {
            if (ch < L'0' || ch > L'9') return false;
        }
        outVal = _wtoi(s.c_str());
        return true;
    }

    std::wstring VkToReadableName(int vk, bool isRu) {
        if (vk <= 0) return isRu ? L"(выкл)" : L"(off)";
        if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
            wchar_t buf[8]{};
            swprintf_s(buf, L"(%c)", static_cast<wchar_t>(vk));
            return buf;
        }
        if (vk >= VK_F1 && vk <= VK_F24) {
            wchar_t buf[16]{};
            swprintf_s(buf, L"(F%d)", vk - VK_F1 + 1);
            return buf;
        }
        UINT scan = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
        if (scan != 0) {
            wchar_t keyName[64]{};
            if (GetKeyNameTextW(static_cast<LONG>(scan << 16), keyName, 64) > 0) {
                return std::wstring(L"(") + keyName + L")";
            }
        }
        wchar_t buf[16]{};
        swprintf_s(buf, L"(0x%02X)", vk);
        return buf;
    }

    bool LooksLikeHotkey(const std::wstring& key, const std::wstring& val, const std::wstring& tip) {
        int v = 0;
        if (!IsUnsignedInt(val, v) || v < 0 || v > 255) return false;
        if (ContainsCi(key, L"hotkey") || ContainsCi(key, L"keycode") ||
            (key.size() >= 3 && _wcsicmp(key.c_str() + key.size() - 3, L"key") == 0))
        {
            return true;
        }
        if (ContainsCi(tip, L"virtual-key") || ContainsCi(tip, L"vk_")) return true;
        return false;
    }

    bool LooksLikeBool(const std::wstring& key, const std::wstring& val, const std::wstring& tip) {
        std::wstring lv = ToLowerW(val);
        if (lv == L"true" || lv == L"false" || lv == L"yes" || lv == L"no") return true;
        if (lv != L"0" && lv != L"1") return false;
        if (LooksLikeHotkey(key, val, tip)) return false;

        if (ContainsCi(tip, L"1=on") || ContainsCi(tip, L"0=off") ||
            ContainsCi(tip, L"1 = on") || ContainsCi(tip, L"0 = off") ||
            ContainsCi(tip, L"true") || ContainsCi(tip, L"false"))
        {
            return true;
        }
        static const wchar_t* kBoolHints[] = {
            L"enable", L"disable", L"show", L"hide", L"use", L"allow", L"auto",
            L"play", L"fix", L"keep", L"log", L"debug", L"loopback", L"smooth",
            L"match", L"unlock", L"universal", L"mute", L"limit", L"borderless",
            L"onetoone", L"sync", L"crc", L"vsync", L"invert"
        };
        for (const wchar_t* hint : kBoolHints) {
            if (ContainsCi(key, hint)) return true;
        }
        return false;
    }

    bool ParseBoolValue(const std::wstring& val) {
        std::wstring lv = ToLowerW(val);
        return (lv == L"1" || lv == L"true" || lv == L"yes");
    }

    std::wstring FormatBoolValue(const std::wstring& origVal, bool checked) {
        std::wstring lv = ToLowerW(origVal);
        if (lv == L"true" || lv == L"false") return checked ? L"true" : L"false";
        if (lv == L"yes" || lv == L"no")     return checked ? L"yes" : L"no";
        return checked ? L"1" : L"0";
    }

    std::vector<std::wstring> ExtractChoiceListFromComments(const std::vector<std::wstring>& lines) {
        std::vector<std::wstring> best;
        std::vector<std::wstring> cur;
        auto flushCur = [&]() {
            if (cur.size() >= 8 && cur.size() > best.size()) {
                best = cur;
            }
            cur.clear();
        };
        for (const auto& raw : lines) {
            std::wstring t = TrimW(raw);
            if (t.empty() || (t[0] != L';' && t[0] != L'#')) {
                flushCur();
                continue;
            }
            std::wstring body = TrimW(t.substr(1));
            if (body.find(L',') == std::wstring::npos || body.find(L'=') != std::wstring::npos ||
                body.find(L':') != std::wstring::npos)
            {
                flushCur();
                continue;
            }
            std::vector<std::wstring> lineTokens;
            bool ok = true;
            size_t pos = 0;
            while (pos < body.size()) {
                size_t comma = body.find(L',', pos);
                std::wstring tok = TrimW(comma == std::wstring::npos ? body.substr(pos) : body.substr(pos, comma - pos));
                if (!tok.empty()) {
                    bool validId = true;
                    for (wchar_t ch : tok) {
                        if (!(iswalnum(ch) || ch == L'_' || ch == L'-' || ch == L'.')) {
                            validId = false;
                            break;
                        }
                    }
                    if (!validId) { ok = false; break; }
                    lineTokens.push_back(tok);
                }
                if (comma == std::wstring::npos) break;
                pos = comma + 1;
            }
            if (ok && lineTokens.size() >= 3) {
                for (auto& tok : lineTokens) cur.push_back(std::move(tok));
            } else {
                flushCur();
            }
        }
        flushCur();
        return best;
    }

    bool LoadIniFile(DialogState& st) {
        HANDLE h = CreateFileW(st.configPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD sz = GetFileSize(h, nullptr);
        if (sz == INVALID_FILE_SIZE || sz > 2 * 1024 * 1024) {
            CloseHandle(h);
            return false;
        }
        std::string bytes(sz, '\0');
        DWORD readBytes = 0;
        BOOL ok = (sz == 0) ? TRUE : ReadFile(h, &bytes[0], sz, &readBytes, nullptr);
        CloseHandle(h);
        if (!ok) return false;
        bytes.resize(readBytes);

        size_t offset = 0;
        if (bytes.size() >= 3 &&
            static_cast<unsigned char>(bytes[0]) == 0xEF &&
            static_cast<unsigned char>(bytes[1]) == 0xBB &&
            static_cast<unsigned char>(bytes[2]) == 0xBF)
        {
            st.isUtf8Bom = true;
            offset = 3;
        }
        const char* src = bytes.data() + offset;
        int srcLen = static_cast<int>(bytes.size() - offset);
        std::wstring text;
        if (srcLen > 0) {
            int wlen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, src, srcLen, nullptr, 0);
            UINT cp = CP_UTF8;
            if (wlen <= 0) {
                cp = CP_ACP;
                wlen = MultiByteToWideChar(CP_ACP, 0, src, srcLen, nullptr, 0);
            }
            if (wlen > 0) {
                text.resize(static_cast<size_t>(wlen));
                MultiByteToWideChar(cp, 0, src, srcLen, &text[0], wlen);
            }
        }

        st.rawLines.clear();
        size_t p = 0;
        while (p <= text.size()) {
            size_t nl = text.find(L'\n', p);
            std::wstring line = (nl == std::wstring::npos) ? text.substr(p) : text.substr(p, nl - p);
            if (!line.empty() && line.back() == L'\r') line.pop_back();
            st.rawLines.push_back(std::move(line));
            if (nl == std::wstring::npos) break;
            p = nl + 1;
        }

        std::vector<std::wstring> globalChoices = ExtractChoiceListFromComments(st.rawLines);

        st.fields.clear();
        std::wstring curSection;
        std::wstring pendingTip;

        for (size_t i = 0; i < st.rawLines.size(); ++i) {
            std::wstring trimmed = TrimW(st.rawLines[i]);
            if (trimmed.empty()) {
                pendingTip.clear();
                continue;
            }
            if (trimmed[0] == L';' || trimmed[0] == L'#') {
                std::wstring c = TrimW(trimmed.substr(1));
                if (!c.empty()) {
                    if (!pendingTip.empty()) pendingTip += L"\r\n";
                    pendingTip += c;
                }
                continue;
            }
            if (trimmed.front() == L'[' && trimmed.back() == L']') {
                curSection = TrimW(trimmed.substr(1, trimmed.size() - 2));
                IniField sec{};
                sec.kind = FieldKind::SectionHeader;
                sec.lineIndex = i;
                sec.section = curSection;
                sec.tooltip = pendingTip;
                st.fields.push_back(std::move(sec));
                pendingTip.clear();
                continue;
            }
            size_t eq = st.rawLines[i].find(L'=');
            if (eq != std::wstring::npos) {
                std::wstring rawLeft  = st.rawLines[i].substr(0, eq);
                std::wstring rawRight = st.rawLines[i].substr(eq + 1);
                std::wstring key = TrimW(rawLeft);
                std::wstring val = TrimW(rawRight);
                if (!key.empty()) {
                    bool spaceBefore = (!rawLeft.empty() && (rawLeft.back() == L' ' || rawLeft.back() == L'\t'));
                    bool spaceAfter  = (!rawRight.empty() && (rawRight.front() == L' ' || rawRight.front() == L'\t'));
                    std::wstring eqSep;
                    if (spaceBefore) eqSep += L' ';
                    eqSep += L'=';
                    if (spaceAfter) eqSep += L' ';

                    IniField fld{};
                    fld.lineIndex = i;
                    fld.section   = curSection;
                    fld.key       = key;
                    fld.value     = val;
                    fld.eqSep     = eqSep;
                    fld.tooltip   = pendingTip;

                    if (LooksLikeBool(key, val, pendingTip)) {
                        fld.kind = FieldKind::BoolCheck;
                    } else if (LooksLikeHotkey(key, val, pendingTip)) {
                        fld.kind = FieldKind::Hotkey;
                    } else if (!globalChoices.empty() &&
                               std::find(globalChoices.begin(), globalChoices.end(), val) != globalChoices.end())
                    {
                        fld.kind = FieldKind::ChoiceCombo;
                        fld.choices = globalChoices;
                    } else {
                        fld.kind = FieldKind::TextEdit;
                    }
                    st.fields.push_back(std::move(fld));
                }
                pendingTip.clear();
            }
        }
        return true;
    }

    bool SaveIniFile(DialogState& st) {
        for (auto& fld : st.fields) {
            if (fld.kind == FieldKind::SectionHeader || !fld.hMainCtrl) continue;
            std::wstring newVal = fld.value;
            if (fld.kind == FieldKind::BoolCheck) {
                bool checked = (SendMessageW(fld.hMainCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                newVal = FormatBoolValue(fld.value, checked);
            } else if (fld.kind == FieldKind::ChoiceCombo) {
                LRESULT sel = SendMessageW(fld.hMainCtrl, CB_GETCURSEL, 0, 0);
                if (sel != CB_ERR) {
                    LRESULT len = SendMessageW(fld.hMainCtrl, CB_GETLBTEXTLEN, static_cast<WPARAM>(sel), 0);
                    if (len > 0 && len < 512) {
                        std::wstring tmp(static_cast<size_t>(len) + 1, L'\0');
                        SendMessageW(fld.hMainCtrl, CB_GETLBTEXT, static_cast<WPARAM>(sel),
                                     reinterpret_cast<LPARAM>(tmp.data()));
                        newVal = TrimW(tmp.c_str());
                    }
                } else {
                    wchar_t buf[512]{};
                    GetWindowTextW(fld.hMainCtrl, buf, 512);
                    newVal = TrimW(buf);
                }
            } else {
                wchar_t buf[512]{};
                GetWindowTextW(fld.hMainCtrl, buf, 512);
                newVal = TrimW(buf);
            }
            fld.value = newVal;
            if (fld.lineIndex < st.rawLines.size()) {
                st.rawLines[fld.lineIndex] = fld.key + fld.eqSep + newVal;
            }
        }

        std::wstring outW;
        for (size_t i = 0; i < st.rawLines.size(); ++i) {
            outW += st.rawLines[i];
            if (i + 1 < st.rawLines.size()) outW += L"\r\n";
        }

        int utf8Len = WideCharToMultiByte(CP_UTF8, 0, outW.c_str(), static_cast<int>(outW.size()),
                                          nullptr, 0, nullptr, nullptr);
        std::string outBytes;
        if (st.isUtf8Bom) {
            outBytes.push_back(static_cast<char>(0xEF));
            outBytes.push_back(static_cast<char>(0xBB));
            outBytes.push_back(static_cast<char>(0xBF));
        }
        if (utf8Len > 0) {
            size_t base = outBytes.size();
            outBytes.resize(base + static_cast<size_t>(utf8Len));
            WideCharToMultiByte(CP_UTF8, 0, outW.c_str(), static_cast<int>(outW.size()),
                                &outBytes[base], utf8Len, nullptr, nullptr);
        }

        HANDLE h = CreateFileW(st.configPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                               nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        BOOL ok = outBytes.empty() ? TRUE : WriteFile(h, outBytes.data(), static_cast<DWORD>(outBytes.size()), &written, nullptr);
        CloseHandle(h);
        return ok && written == static_cast<DWORD>(outBytes.size());
    }

    void AddTip(HWND hTip, HWND hOwner, HWND hCtrl, const std::wstring& text) {
        if (!hTip || !hCtrl || text.empty()) return;
        TOOLINFOW ti{};
        ti.cbSize   = sizeof(ti);
        ti.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
        ti.hwnd     = hOwner;
        ti.uId      = reinterpret_cast<UINT_PTR>(hCtrl);
        ti.lpszText = const_cast<wchar_t*>(text.c_str());
        SendMessageW(hTip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
    }

    void StopHotkeyCapture(DialogState* st) {
        if (!st || st->capturingIdx < 0) return;
        if (st->capturingIdx < static_cast<int>(st->fields.size())) {
            auto& fld = st->fields[static_cast<size_t>(st->capturingIdx)];
            if (fld.hBindBtn) {
                SetWindowTextW(fld.hBindBtn, st->isRu ? L"Задать" : L"Bind");
                InvalidateRect(fld.hBindBtn, nullptr, FALSE);
            }
        }
        st->capturingIdx = -1;
    }

    void ScrollTo(DialogState* st, int newY) {
        if (!st || !st->hScroll) return;
        RECT rc{};
        GetClientRect(st->hScroll, &rc);
        int viewH = rc.bottom - rc.top;
        int maxScroll = std::max(0, st->contentHeight - viewH);
        if (newY < 0) newY = 0;
        if (newY > maxScroll) newY = maxScroll;
        int dy = st->scrollY - newY;
        if (dy == 0) return;
        st->scrollY = newY;
        ScrollWindowEx(st->hScroll, 0, dy, nullptr, nullptr, nullptr, nullptr,
                       SW_SCROLLCHILDREN | SW_INVALIDATE | SW_ERASE);
        SCROLLINFO si{};
        si.cbSize = sizeof(si);
        si.fMask  = SIF_POS;
        si.nPos   = st->scrollY;
        SetScrollInfo(st->hScroll, SB_VERT, &si, TRUE);
    }

    LRESULT CALLBACK ScrollPaneProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        auto* st = reinterpret_cast<DialogState*>(GetWindowLongPtrW(hWnd, GWLP_USERDATA));
        const auto& th = Theme::Get();
        switch (msg) {
        case WM_ERASEBKGND: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            RECT rc{};
            GetClientRect(hWnd, &rc);
            FillRect(hdc, &rc, th.brCard);
            return 1;
        }
        case WM_VSCROLL: {
            if (!st) break;
            SCROLLINFO si{};
            si.cbSize = sizeof(si);
            si.fMask  = SIF_ALL;
            GetScrollInfo(hWnd, SB_VERT, &si);
            int y = si.nPos;
            switch (LOWORD(wParam)) {
            case SB_LINEUP:        y -= th.S(24); break;
            case SB_LINEDOWN:      y += th.S(24); break;
            case SB_PAGEUP:        y -= static_cast<int>(si.nPage); break;
            case SB_PAGEDOWN:      y += static_cast<int>(si.nPage); break;
            case SB_THUMBTRACK:    y = si.nTrackPos; break;
            case SB_THUMBPOSITION: y = si.nTrackPos; break;
            case SB_TOP:           y = 0; break;
            case SB_BOTTOM:        y = si.nMax; break;
            }
            ScrollTo(st, y);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (!st) break;
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            ScrollTo(st, st->scrollY - (delta / WHEEL_DELTA) * th.S(48));
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            int id   = LOWORD(wParam);
            int code = HIWORD(wParam);
            for (size_t i = 0; i < st->fields.size(); ++i) {
                auto& fld = st->fields[i];
                if (fld.kind == FieldKind::Hotkey) {
                    if (id == fld.bindId && code == BN_CLICKED) {
                        if (st->capturingIdx == static_cast<int>(i)) {
                            StopHotkeyCapture(st);
                        } else {
                            StopHotkeyCapture(st);
                            st->capturingIdx = static_cast<int>(i);
                            SetWindowTextW(fld.hBindBtn, st->isRu ? L"Клавиша..." : L"Press key...");
                            InvalidateRect(fld.hBindBtn, nullptr, FALSE);
                            SetFocus(st->hDlg);
                        }
                        return 0;
                    }
                    if (id == fld.mainId && code == EN_CHANGE && fld.hKeyLbl) {
                        wchar_t buf[32]{};
                        GetWindowTextW(fld.hMainCtrl, buf, 32);
                        int vk = 0;
                        if (IsUnsignedInt(TrimW(buf), vk)) {
                            SetWindowTextW(fld.hKeyLbl, VkToReadableName(vk, st->isRu).c_str());
                        } else {
                            SetWindowTextW(fld.hKeyLbl, L"");
                        }
                        return 0;
                    }
                }
            }
            break;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetBkColor(hdc, th.pal.cardBg);
            SetTextColor(hdc, th.pal.text);
            return reinterpret_cast<LRESULT>(th.brCard);
        }
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetBkColor(hdc, th.pal.controlBg);
            SetTextColor(hdc, th.pal.text);
            return reinterpret_cast<LRESULT>(th.brControl);
        }
        }
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }

    LRESULT CALLBACK DlgWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        auto* st = reinterpret_cast<DialogState*>(GetWindowLongPtrW(hWnd, GWLP_USERDATA));
        const auto& th = Theme::Get();
        switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hWnd, &ps);
            RECT rc{};
            GetClientRect(hWnd, &rc);
            FillRect(hdc, &rc, th.brWindow);
            if (st) {
                RECT fr = st->scrollFrame;
                InflateRect(&fr, 1, 1);
                Theme::FillRoundRect(hdc, fr, th.S(6), th.pal.cardBg, th.pal.border, 1);
            }
            EndPaint(hWnd, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetBkColor(hdc, th.pal.windowBg);
            SetTextColor(hdc, th.pal.textMuted);
            return reinterpret_cast<LRESULT>(th.brWindow);
        }
        case WM_MOUSEWHEEL: {
            if (st && st->hScroll) {
                return SendMessageW(st->hScroll, msg, wParam, lParam);
            }
            break;
        }
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            if (st && st->capturingIdx >= 0) {
                UINT vk = static_cast<UINT>(wParam);
                if (vk == VK_ESCAPE) {
                    StopHotkeyCapture(st);
                    return 0;
                }
                int newVk = (vk == VK_BACK || vk == VK_DELETE) ? 0 : static_cast<int>(vk);
                auto& fld = st->fields[static_cast<size_t>(st->capturingIdx)];
                wchar_t numBuf[16]{};
                swprintf_s(numBuf, L"%d", newVk);
                if (fld.hMainCtrl) SetWindowTextW(fld.hMainCtrl, numBuf);
                if (fld.hKeyLbl)   SetWindowTextW(fld.hKeyLbl, VkToReadableName(newVk, st->isRu).c_str());
                StopHotkeyCapture(st);
                return 0;
            }
            if (wParam == VK_ESCAPE && st) {
                st->closed = true;
                DestroyWindow(hWnd);
                return 0;
            }
            break;
        }
        case WM_COMMAND: {
            if (!st) break;
            int id = LOWORD(wParam);
            if (id == IDC_BTN_DLG_SAVE) {
                StopHotkeyCapture(st);
                if (SaveIniFile(*st)) {
                    st->saved = true;
                }
                st->closed = true;
                DestroyWindow(hWnd);
                return 0;
            } else if (id == IDC_BTN_DLG_CANCEL) {
                StopHotkeyCapture(st);
                st->closed = true;
                DestroyWindow(hWnd);
                return 0;
            } else if (id == IDC_BTN_DLG_OPEN_INI) {
                ShellExecuteW(hWnd, L"open", st->configPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            if (st) {
                StopHotkeyCapture(st);
                st->closed = true;
            }
            DestroyWindow(hWnd);
            return 0;
        }
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }

    void EnsureClassesRegistered(HINSTANCE hInst) {
        static bool reg = false;
        if (reg) return;
        WNDCLASSEXW wc{};
        wc.cbSize        = sizeof(wc);
        wc.lpfnWndProc   = DlgWndProc;
        wc.hInstance     = hInst;
        wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kDlgClassName;
        RegisterClassExW(&wc);

        WNDCLASSEXW sc{};
        sc.cbSize        = sizeof(sc);
        sc.lpfnWndProc   = ScrollPaneProc;
        sc.hInstance     = hInst;
        sc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
        sc.lpszClassName = kScrollClassName;
        RegisterClassExW(&sc);
        reg = true;
    }

    void PopulateScrollControls(DialogState& st, int paneW) {
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        const auto& th = Theme::Get();
        auto S = [&](int px) { return th.S(px); };

        int padX   = S(12);
        int curY   = S(10);
        int availW = paneW - padX * 2 - GetSystemMetrics(SM_CXVSCROLL) - S(6);
        if (availW < S(260)) availW = S(260);
        int lblW   = availW * 52 / 100;
        int valX   = padX + lblW + S(8);
        int valW   = availW - lblW - S(8);
        int nextId = IDC_CTRL_BASE;

        for (auto& fld : st.fields) {
            if (fld.kind == FieldKind::SectionHeader) {
                if (curY > S(14)) curY += S(8);
                std::wstring hdr = L"[" + fld.section + L"]";
                HWND hSec = CreateWindowExW(
                    0, L"STATIC", hdr.c_str(),
                    WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE,
                    padX, curY, availW, S(20), st.hScroll, nullptr, hInst, nullptr);
                if (hSec) {
                    SendMessageW(hSec, WM_SETFONT, reinterpret_cast<WPARAM>(st.hBoldFont ? st.hBoldFont : st.hFont), TRUE);
                    AddTip(st.hTip, st.hScroll, hSec, fld.tooltip);
                }
                curY += S(26);
                continue;
            }

            if (fld.kind == FieldKind::BoolCheck) {
                fld.mainId = nextId++;
                HWND hChk = CreateWindowExW(
                    0, L"BUTTON", fld.key.c_str(),
                    WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
                    padX + S(2), curY, availW - S(2), S(22),
                    st.hScroll, reinterpret_cast<HMENU>(static_cast<INT_PTR>(fld.mainId)), hInst, nullptr);
                if (hChk) {
                    SendMessageW(hChk, WM_SETFONT, reinterpret_cast<WPARAM>(st.hFont), TRUE);
                    SendMessageW(hChk, BM_SETCHECK, ParseBoolValue(fld.value) ? BST_CHECKED : BST_UNCHECKED, 0);
                    Theme::SubclassCheckbox(hChk, true);
                    AddTip(st.hTip, st.hScroll, hChk, fld.tooltip);
                }
                fld.hMainCtrl = hChk;
                curY += S(27);
                continue;
            }

            HWND hLbl = CreateWindowExW(
                0, L"STATIC", (fld.key + L":").c_str(),
                WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS,
                padX + S(2), curY, lblW - S(2), S(24), st.hScroll, nullptr, hInst, nullptr);
            if (hLbl) {
                SendMessageW(hLbl, WM_SETFONT, reinterpret_cast<WPARAM>(st.hFont), TRUE);
                AddTip(st.hTip, st.hScroll, hLbl, fld.tooltip);
            }

            if (fld.kind == FieldKind::Hotkey) {
                fld.mainId = nextId++;
                fld.bindId = nextId++;
                int edtW = S(48);
                int btnW = S(76);
                int keyW = std::max(S(44), valW - edtW - btnW - S(10));

                HWND hEdt = CreateWindowExW(
                    0, L"EDIT", fld.value.c_str(),
                    WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL | ES_CENTER | WS_TABSTOP,
                    valX, curY, edtW, S(24),
                    st.hScroll, reinterpret_cast<HMENU>(static_cast<INT_PTR>(fld.mainId)), hInst, nullptr);
                if (hEdt) {
                    SendMessageW(hEdt, WM_SETFONT, reinterpret_cast<WPARAM>(st.hFont), TRUE);
                    Theme::ApplyEditTheme(hEdt, th.pal.dark);
                    AddTip(st.hTip, st.hScroll, hEdt, fld.tooltip);
                }

                int vk = _wtoi(fld.value.c_str());
                HWND hKey = CreateWindowExW(
                    0, L"STATIC", VkToReadableName(vk, st.isRu).c_str(),
                    WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS,
                    valX + edtW + S(5), curY, keyW, S(24), st.hScroll, nullptr, hInst, nullptr);
                if (hKey) {
                    SendMessageW(hKey, WM_SETFONT, reinterpret_cast<WPARAM>(st.hFont), TRUE);
                    AddTip(st.hTip, st.hScroll, hKey, fld.tooltip);
                }

                HWND hBtn = CreateWindowExW(
                    0, L"BUTTON", st.isRu ? L"Задать" : L"Bind",
                    WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
                    valX + edtW + keyW + S(10), curY, btnW, S(24),
                    st.hScroll, reinterpret_cast<HMENU>(static_cast<INT_PTR>(fld.bindId)), hInst, nullptr);
                if (hBtn) {
                    SendMessageW(hBtn, WM_SETFONT, reinterpret_cast<WPARAM>(st.hFont), TRUE);
                    Theme::SubclassButton(hBtn, false, true);
                    AddTip(st.hTip, st.hScroll, hBtn,
                           st.isRu ? L"Нажмите, затем нажмите нужную клавишу (Backspace = отключить, Esc = отмена)."
                                   : L"Click, then press desired key (Backspace = disable, Esc = cancel).");
                }
                fld.hMainCtrl = hEdt;
                fld.hKeyLbl   = hKey;
                fld.hBindBtn  = hBtn;
                curY += S(30);
            } else if (fld.kind == FieldKind::ChoiceCombo) {
                fld.mainId = nextId++;
                HWND hCmb = CreateWindowExW(
                    0, L"COMBOBOX", L"",
                    WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                    valX, curY, valW, S(220),
                    st.hScroll, reinterpret_cast<HMENU>(static_cast<INT_PTR>(fld.mainId)), hInst, nullptr);
                if (hCmb) {
                    SendMessageW(hCmb, WM_SETFONT, reinterpret_cast<WPARAM>(st.hFont), TRUE);
                    int selIdx = -1;
                    for (int ci = 0; ci < static_cast<int>(fld.choices.size()); ++ci) {
                        LRESULT added = SendMessageW(hCmb, CB_ADDSTRING, 0,
                            reinterpret_cast<LPARAM>(fld.choices[static_cast<size_t>(ci)].c_str()));
                        if (_wcsicmp(fld.choices[static_cast<size_t>(ci)].c_str(), fld.value.c_str()) == 0) {
                            selIdx = static_cast<int>(added);
                        }
                    }
                    if (selIdx < 0) {
                        LRESULT added = SendMessageW(hCmb, CB_ADDSTRING, 0,
                            reinterpret_cast<LPARAM>(fld.value.c_str()));
                        selIdx = static_cast<int>(added);
                    }
                    if (selIdx >= 0) SendMessageW(hCmb, CB_SETCURSEL, static_cast<WPARAM>(selIdx), 0);
                    Theme::ApplyComboTheme(hCmb, th.pal.dark);
                    AddTip(st.hTip, st.hScroll, hCmb, fld.tooltip);
                }
                fld.hMainCtrl = hCmb;
                curY += S(30);
            } else {
                fld.mainId = nextId++;
                HWND hEdt = CreateWindowExW(
                    0, L"EDIT", fld.value.c_str(),
                    WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP,
                    valX, curY, valW, S(24),
                    st.hScroll, reinterpret_cast<HMENU>(static_cast<INT_PTR>(fld.mainId)), hInst, nullptr);
                if (hEdt) {
                    SendMessageW(hEdt, WM_SETFONT, reinterpret_cast<WPARAM>(st.hFont), TRUE);
                    Theme::ApplyEditTheme(hEdt, th.pal.dark);
                    AddTip(st.hTip, st.hScroll, hEdt, fld.tooltip);
                }
                fld.hMainCtrl = hEdt;
                curY += S(30);
            }
        }

        st.contentHeight = curY + S(10);
        RECT rc{};
        GetClientRect(st.hScroll, &rc);
        int viewH = rc.bottom - rc.top;
        SCROLLINFO si{};
        si.cbSize = sizeof(si);
        si.fMask  = SIF_RANGE | SIF_PAGE | SIF_POS;
        si.nMin   = 0;
        si.nMax   = std::max(0, st.contentHeight - 1);
        si.nPage  = static_cast<UINT>(std::max(1, viewH));
        si.nPos   = 0;
        SetScrollInfo(st.hScroll, SB_VERT, &si, TRUE);
    }
}

namespace PluginConfigDlg {
    std::wstring FindConfigFile(const wchar_t* exeDir, const wchar_t* pluginRelPath) {
        if (!exeDir || !pluginRelPath || !pluginRelPath[0]) return std::wstring();
        std::wstring base(exeDir);
        std::wstring rel(pluginRelPath);

        size_t slash = rel.find_last_of(L"\\/");
        std::wstring subDir = (slash == std::wstring::npos) ? std::wstring() : rel.substr(0, slash + 1);
        std::wstring fileName = (slash == std::wstring::npos) ? rel : rel.substr(slash + 1);
        size_t dot = fileName.find_last_of(L'.');
        std::wstring stem = (dot == std::wstring::npos) ? fileName : fileName.substr(0, dot);
        if (stem.empty()) return std::wstring();

        const std::wstring candidates[] = {
            base + stem + L".ini",
            base + subDir + stem + L".ini",
            base + stem + L".cfg",
            base + subDir + stem + L".cfg",
        };
        for (const auto& cand : candidates) {
            if (FileExistsW(cand)) return cand;
        }
        return std::wstring();
    }

    bool ShowModal(
        HWND hParent,
        HFONT hFont,
        const wchar_t* pluginDisplayName,
        const wchar_t* configPath,
        bool isRussian)
    {
        if (!configPath || !configPath[0]) return false;

        DialogState st{};
        st.hParent    = hParent;
        st.hFont      = hFont;
        st.isRu       = isRussian;
        st.pluginName = pluginDisplayName ? pluginDisplayName : L"Plugin";
        st.configPath = configPath;

        if (!LoadIniFile(st)) return false;

        HINSTANCE hInst = GetModuleHandleW(nullptr);
        EnsureClassesRegistered(hInst);

        const auto& th = Theme::Get();
        auto S = [&](int px) { return th.S(px); };

        if (hFont) {
            LOGFONTW lf{};
            if (GetObjectW(hFont, sizeof(lf), &lf) > 0) {
                lf.lfWeight = FW_SEMIBOLD;
                st.hBoldFont = CreateFontIndirectW(&lf);
            }
        }

        int desiredClientW = S(490);
        int estH = S(98) + static_cast<int>(st.fields.size()) * S(30);
        int desiredClientH = std::max(S(230), std::min(S(540), estH));

        RECT wr = { 0, 0, desiredClientW, desiredClientH };
        DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
        AdjustWindowRectEx(&wr, style, FALSE, 0);
        int winW = wr.right - wr.left;
        int winH = wr.bottom - wr.top;

        RECT pr{};
        int posX = CW_USEDEFAULT, posY = CW_USEDEFAULT;
        if (hParent && GetWindowRect(hParent, &pr)) {
            posX = pr.left + ((pr.right - pr.left) - winW) / 2;
            posY = pr.top  + ((pr.bottom - pr.top) - winH) / 2;
        }

        std::wstring title = (isRussian ? L"Настройки плагина — " : L"Plugin settings — ") + st.pluginName;
        HWND hDlg = CreateWindowExW(
            0, kDlgClassName, title.c_str(), style,
            posX, posY, winW, winH, hParent, nullptr, hInst, nullptr);
        if (!hDlg) {
            if (st.hBoldFont) DeleteObject(st.hBoldFont);
            return false;
        }
        st.hDlg = hDlg;
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&st));
        if (hParent) {
            LRESULT ico = SendMessageW(hParent, WM_GETICON, ICON_SMALL, 0);
            if (ico) SendMessageW(hDlg, WM_SETICON, ICON_SMALL, ico);
        }
        Theme::ApplyWindowFrameTheme(hDlg, th.pal.dark);

        const wchar_t* iniBase = wcsrchr(configPath, L'\\');
        iniBase = iniBase ? (iniBase + 1) : configPath;
        std::wstring headerText = std::wstring(iniBase) +
            (isRussian ? L"   (наведите на параметр для описания)" : L"   (hover a setting for details)");
        HWND hHdr = CreateWindowExW(
            0, L"STATIC", headerText.c_str(),
            WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS,
            S(14), S(10), desiredClientW - S(28), S(18), hDlg, nullptr, hInst, nullptr);
        if (hHdr && hFont) SendMessageW(hHdr, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE);

        int scrollTop = S(34);
        int scrollH   = desiredClientH - scrollTop - S(52);
        st.scrollFrame = { S(14), scrollTop, desiredClientW - S(14), scrollTop + scrollH };

        HWND hScroll = CreateWindowExW(
            0, kScrollClassName, L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN,
            st.scrollFrame.left, st.scrollFrame.top,
            st.scrollFrame.right - st.scrollFrame.left,
            st.scrollFrame.bottom - st.scrollFrame.top,
            hDlg, nullptr, hInst, nullptr);
        st.hScroll = hScroll;
        SetWindowLongPtrW(hScroll, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&st));
        Theme::ApplyScrollTheme(hScroll, th.pal.dark);

        st.hTip = CreateWindowExW(
            WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
            WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
            CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
            hScroll, nullptr, hInst, nullptr);
        if (st.hTip) {
            SetWindowPos(st.hTip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            SendMessageW(st.hTip, TTM_SETMAXTIPWIDTH, 0, S(360));
            Theme::ApplyTooltipTheme(st.hTip, th.pal.dark);
        }

        PopulateScrollControls(st, st.scrollFrame.right - st.scrollFrame.left);

        int btnY = desiredClientH - S(40);
        int btnH = S(28);
        HWND hBtnIni = CreateWindowExW(
            0, L"BUTTON", isRussian ? L"Открыть .ini" : L"Open .ini",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
            S(14), btnY, S(112), btnH, hDlg,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_DLG_OPEN_INI)), hInst, nullptr);
        HWND hBtnSave = CreateWindowExW(
            0, L"BUTTON", isRussian ? L"Сохранить" : L"Save",
            WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON | WS_TABSTOP,
            desiredClientW - S(204), btnY, S(92), btnH, hDlg,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_DLG_SAVE)), hInst, nullptr);
        HWND hBtnCancel = CreateWindowExW(
            0, L"BUTTON", isRussian ? L"Отмена" : L"Cancel",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
            desiredClientW - S(104), btnY, S(90), btnH, hDlg,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_DLG_CANCEL)), hInst, nullptr);
        if (hFont) {
            if (hBtnIni)    { SendMessageW(hBtnIni,    WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE); Theme::SubclassButton(hBtnIni, false, false); }
            if (hBtnSave)   { SendMessageW(hBtnSave,   WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE); Theme::SubclassButton(hBtnSave, true, false); }
            if (hBtnCancel) { SendMessageW(hBtnCancel, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE); Theme::SubclassButton(hBtnCancel, false, false); }
        }

        if (hParent) EnableWindow(hParent, FALSE);
        ShowWindow(hDlg, SW_SHOW);
        RedrawWindow(hDlg, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        SetForegroundWindow(hDlg);
        MSG msg{};
        while (!st.closed && GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (st.capturingIdx >= 0 && (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN)) {
                SendMessageW(hDlg, msg.message, msg.wParam, msg.lParam);
                continue;
            }
            if (!IsDialogMessageW(hDlg, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        if (hParent) {
            EnableWindow(hParent, TRUE);
            SetForegroundWindow(hParent);
            SetActiveWindow(hParent);
        }
        if (st.hBoldFont) DeleteObject(st.hBoldFont);
        return st.saved;
    }
}
