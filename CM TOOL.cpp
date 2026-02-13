#include <windows.h>
#include <windowsx.h>
#include <vector>
#include <string>
#include <fstream>
#include <sstream>
#include <cmath>
#include "resource.h"
#include <filesystem>


HBRUSH g_hBlackBrush = CreateSolidBrush(RGB(0, 0, 0));
HWND g_hBackBtn = nullptr;
HWND g_hTableNameEdit = nullptr;
HWND g_hSaveTableBtn = nullptr;
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
std::string WstringToUtf8(const std::wstring& wstr)
{
    if (wstr.empty()) return "";

    int size_needed = WideCharToMultiByte(
        CP_UTF8, 0, wstr.c_str(), (int)wstr.size(),
        NULL, 0, NULL, NULL
    );

    std::string str(size_needed, 0);

    WideCharToMultiByte(
        CP_UTF8, 0, wstr.c_str(), (int)wstr.size(),
        &str[0], size_needed, NULL, NULL
    );

    return str;
}
// ================== Config ==================
const int MAIN_WIN_W = 350;
const int MAIN_WIN_H = 350;
const int TABLES_WIN_W = 350;
const int TABLES_WIN_H = 350;

const char* MAIN_CLASS_NAME = "Mouse360MainWindow";
const char* TABLES_CLASS_NAME = "Mouse360TablesWindow";

const char* TABLES_FILE = "tables.dat";

// ================== Measurement ==================

enum class MeasureState {
    Idle,
    Measuring,
    Stopped
};

struct MeasurementEngine {
    MeasureState state = MeasureState::Idle;
    long long counts = 0;
    double dpi = 0.0;

    void Start() {
        state = MeasureState::Measuring;
    }

    void Stop() {
        state = MeasureState::Stopped;
    }

    void Reset() {
        counts = 0;
        state = MeasureState::Idle;
    }

    void OnRawInput(LONG deltaX) {
        if (state == MeasureState::Measuring) {
            counts += std::llabs((long long)deltaX);
        }
    }

    double GetCM() const {
        if (dpi <= 0.0) return 0.0;
        return (double)counts / dpi * 2.54;
    }
};

MeasurementEngine g_measure;

// Hotkey state machine
void ToggleMeasureState() {
    switch (g_measure.state) {
    case MeasureState::Idle:
        g_measure.Start();
        break;
    case MeasureState::Measuring:
        g_measure.Stop();
        break;
    case MeasureState::Stopped:
        g_measure.Reset();
        break;
    }
}
// ================== Tables ==================
std::wstring GetAppDir()
{
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);

    // إزالة اسم الملف والإبقاء على المجلد فقط
    wchar_t* lastSlash = wcsrchr(path, L'\\');
    if (lastSlash)
        *lastSlash = L'\0';

    return std::wstring(path);
}
struct TableEntry {
    std::string name;
    double values[8]{};
};
struct TableManager {
    std::vector<TableEntry> tables;

    void Load() {
        tables.clear();

        std::wstring fullPath = GetAppDir() + L"\\tables.dat";

        std::ifstream in(fullPath, std::ios::binary);
        if (!in.is_open()) {
            // الملف غير موجود → اعتبره فاضي
            return;
        }

        std::string line;

        // اقرأ عدد الجداول
        if (!std::getline(in, line) || line.empty()) {
            // ملف فاضي → لا تطفّي البرنامج
            return;
        }

        int n = 0;
        try {
            n = std::stoi(line);
        }
        catch (...) {
            // ملف تالف → تجاهله
            return;
        }

        for (int i = 0; i < n; ++i) {
            TableEntry t;

            // اقرأ الاسم
            if (!std::getline(in, t.name))
                break;

            // اقرأ القيم
            if (!std::getline(in, line))
                break;

            std::stringstream ss(line);
            for (int j = 0; j < 8; ++j)
                ss >> t.values[j];

            tables.push_back(t);
        }
    }

    void Save() {
        std::wstring fullPath = GetAppDir() + L"\\tables.dat";

        std::ofstream out(fullPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open())
            return;

        out << tables.size() << "\n";

        for (auto& t : tables) {
            out << t.name << "\n";
            for (int j = 0; j < 8; ++j) {
                out << t.values[j];
                if (j < 7) out << " ";
            }
            out << "\n";
        }
    }
};
TableManager g_tables;

// ================== Global UI State ==================

HWND g_hMainWnd = nullptr;
HWND g_hTablesWnd = nullptr;

// Main window controls
HWND g_hDpiEdit = nullptr;
HWND g_hHotkeyBtn = nullptr;
HWND g_hCmStatic = nullptr;
HWND g_hOpenTablesBtn = nullptr;

// Tables window modes
enum class TablesMode {
    List,
    View,
    Create
};

TablesMode g_tablesMode = TablesMode::List;
int g_selectedTableIndex = -1;

// Create mode state
TableEntry g_currentTable{};
int g_activeCell = -1; // 0..7
char g_tableNameBuf[128] = { 0 };

// Hotkey
UINT g_hotkeyVK = VK_F6; // default
bool g_hotkeyRegistered = false;
bool g_waitingForHotkey = false;

// Forward declarations
LRESULT CALLBACK MainWndProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK TablesWndProc(HWND, UINT, WPARAM, LPARAM);

void UpdateMainCmDisplay() {
    if (!g_hCmStatic) return;
    char buf[64];
    sprintf_s(buf, "%.3f cm", g_measure.GetCM());
    SetWindowTextA(g_hCmStatic, buf);
}

void UpdateDpiFromEdit() {
    if (!g_hDpiEdit) return;
    char buf[64];
    GetWindowTextA(g_hDpiEdit, buf, sizeof(buf));
    double dpi = atof(buf);
    if (dpi > 0.0) {
        g_measure.dpi = dpi;
    }
}
std::string GetKeyNameFromVK(UINT vk) {
    UINT scan = MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
    char name[64] = {};
    // نحط الـ scan في الـ high word حسب توثيق GetKeyNameTextA
    LONG lParam = (LONG)(scan << 16);
    if (GetKeyNameTextA(lParam, name, sizeof(name)) == 0) {
        // لو ما قدر يجيب الاسم، نرجع كود VK كـ hex
        char fallback[32];
        sprintf_s(fallback, "VK 0x%02X", vk);
        return std::string(fallback);
    }
    return std::string(name);
}
void UpdateHotkeyButtonText() {
    if (!g_hHotkeyBtn) return;

    std::string keyName = GetKeyNameFromVK(g_hotkeyVK);
    std::string text = "زر القياس: " + keyName;

    SetWindowTextA(g_hHotkeyBtn, text.c_str());
}

void RegisterHotkeyForApp(HWND hWnd) {
    if (g_hotkeyRegistered) {
        UnregisterHotKey(hWnd, 1);
        g_hotkeyRegistered = false;
    }
    RegisterHotKey(hWnd, 1, 0, g_hotkeyVK);
    g_hotkeyRegistered = true;
}

void UnregisterHotkeyForApp(HWND hWnd) {
    if (g_hotkeyRegistered) {
        UnregisterHotKey(hWnd, 1);
        g_hotkeyRegistered = false;
    }
}

// Raw Input registration
void RegisterRawInput(HWND hWnd) {
    RAWINPUTDEVICE rid;
    rid.usUsagePage = 0x01;
    rid.usUsage = 0x02; // mouse
    rid.dwFlags = RIDEV_INPUTSINK;
    rid.hwndTarget = hWnd;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));
}

// ================== Tables Window Drawing ==================

RECT g_newTableButton;
RECT g_viewButtons[128];
RECT g_deleteButtons[128];
int g_tableButtonCount = 0;
std::wstring Utf8ToWstring(const std::string& str)
{
    if (str.empty()) return L"";

    int size_needed = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), (int)str.size(), NULL, 0);
    std::wstring wstr(size_needed, 0);
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), (int)str.size(), &wstr[0], size_needed);

    return wstr;
}

void DrawTablesList(HWND hWnd, HDC hdc)
{
    RECT rc;
    GetClientRect(hWnd, &rc);

    // خلفية
    HBRUSH bg = CreateSolidBrush(RGB(20, 20, 20));
    FillRect(hdc, &rc, bg);
    DeleteObject(bg);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(220, 220, 220));

    // ============================
    // زر إنشاء جدول جديد
    // ============================
    g_newTableButton = { rc.right / 2 - 70, 10, rc.right / 2 + 70, 40 };
    HBRUSH nb = CreateSolidBrush(RGB(80, 140, 80));
    FillRect(hdc, &g_newTableButton, nb);
    DeleteObject(nb);

    const wchar_t* newTxt = L"إنشاء جدول جديد";
    TextOutW(hdc, g_newTableButton.left + 10, 18, newTxt, (int)wcslen(newTxt));

    int y = 60;

    const wchar_t* txt = L"الجداول المحفوظة:";
    TextOutW(hdc, 10, y, txt, (int)wcslen(txt));
    y += 30;

    g_tableButtonCount = 0;

    // ============================
    // عرض الجداول + أزرار عرض/حذف
    // ============================
    for (int i = 0; i < (int)g_tables.tables.size(); ++i)
    {
        // تحويل اسم الجدول من UTF‑8 إلى UTF‑16
        std::wstring wname = Utf8ToWstring(g_tables.tables[i].name);

        // السطر الكامل: رقم + اسم
        std::wstring wline = std::to_wstring(i + 1) + L") " + wname;

        TextOutW(hdc, 10, y, wline.c_str(), (int)wline.size());

        // زر عرض
        RECT viewBtn = { rc.right - 160, y - 2, rc.right - 90, y + 18 };
        HBRUSH vb = CreateSolidBrush(RGB(60, 60, 120));
        FillRect(hdc, &viewBtn, vb);
        DeleteObject(vb);

        const wchar_t* viewTxt = L"عرض";
        TextOutW(hdc, viewBtn.left + 20, y + 2, viewTxt, (int)wcslen(viewTxt));

        // زر حذف
        RECT delBtn = { rc.right - 80, y - 2, rc.right - 10, y + 18 };
        HBRUSH db = CreateSolidBrush(RGB(140, 60, 60));
        FillRect(hdc, &delBtn, db);
        DeleteObject(db);

        const wchar_t* delTxt = L"حذف";
        TextOutW(hdc, delBtn.left + 20, y + 2, delTxt, (int)wcslen(delTxt));

        // حفظ أماكن الأزرار
        g_viewButtons[g_tableButtonCount] = viewBtn;
        g_deleteButtons[g_tableButtonCount] = delBtn;
        g_tableButtonCount++;

        y += 30;
    }

    const wchar_t* hint = L"استخدم زر عرض أو حذف لكل جدول.";
    TextOutW(hdc, 10, rc.bottom - 30, hint, (int)wcslen(hint));
}
void DrawTableView(HWND hWnd, HDC hdc)
{
    RECT rc;
    GetClientRect(hWnd, &rc);

    // خلفية
    HBRUSH bg = CreateSolidBrush(RGB(20, 20, 20));
    FillRect(hdc, &rc, bg);
    DeleteObject(bg);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(220, 220, 220));

    // تحقق من الفهرس
    if (g_selectedTableIndex < 0 || g_selectedTableIndex >= (int)g_tables.tables.size())
    {
        const wchar_t* msg = L"لا يوجد جدول محدد.";
        TextOutW(hdc, 10, 10, msg, (int)wcslen(msg));
        return;
    }

    // الحصول على الجدول
    const auto& t = g_tables.tables[g_selectedTableIndex];

    // اسم الجدول (تحويل UTF‑8 → UTF‑16)
    std::wstring wname = Utf8ToWstring(t.name);
    std::wstring wtitle = L"اسم الجدول: " + wname;

    TextOutW(hdc, 10, 10, wtitle.c_str(), (int)wtitle.size());

    // رسم القيم
    int y = 50;
    for (int i = 0; i < 8; i++)
    {
        wchar_t buf[128];
        swprintf(buf, 128, L"الخانة %d: %.3f cm", i + 1, t.values[i]);
        TextOutW(hdc, 10, y, buf, (int)wcslen(buf));
        y += 25;
    }
}
void DrawTableCreate(HWND hWnd, HDC hdc)
{
    RECT rc;
    GetClientRect(hWnd, &rc);

    HBRUSH bg = CreateSolidBrush(RGB(20, 20, 20));
    FillRect(hdc, &rc, bg);
    DeleteObject(bg);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(220, 220, 220));

    const wchar_t* title = L"إنشاء جدول جديد:";
    TextOutW(hdc, 10, 10, title, (int)wcslen(title));

    const wchar_t* labels[8] =
    {
        L"TPP", L"FPP", L"No Scope", L"2x", L"3x", L"4x", L"6x", L"8x"
    };

    int y = 40;

    for (int i = 0; i < 8; ++i)
    {
        RECT cell = { 10, y, rc.right - 10, y + 20 };

        HBRUSH cellBrush = CreateSolidBrush(
            (i == g_activeCell) ? RGB(60, 60, 120) : RGB(40, 40, 40)
        );

        FillRect(hdc, &cell, cellBrush);
        DeleteObject(cellBrush);

        wchar_t line[128];
        swprintf(line, 128, L"%-10s : %.3f cm", labels[i], g_currentTable.values[i]);

        TextOutW(hdc, 15, y + 3, line, (int)wcslen(line));

        y += 25;
    }

    const wchar_t* hint1 = L"اختر خانة بالماوس، واستخدم زر القياس .";
    const wchar_t* hint2 = L"بعد الانتهاء، اكتب اسم الجدول في الحقل واحفظه.";

    TextOutW(hdc, 10, rc.bottom - 40, hint1, (int)wcslen(hint1));
    TextOutW(hdc, 10, rc.bottom - 20, hint2, (int)wcslen(hint2));
}
// Hit test for create mode cells
int HitTestCreateCell(HWND hWnd, int x, int y) {
    RECT rc;
    GetClientRect(hWnd, &rc);
    int top = 40;
    for (int i = 0; i < 8; ++i) {
        RECT cell = { 10, top, rc.right - 10, top + 20 };
        if (x >= cell.left && x <= cell.right && y >= cell.top && y <= cell.bottom)
            return i;
        top += 25;
    }
    return -1;
}
int HitTestList(int y) {
    int top = 35;
    for (int i = 0; i < g_tables.tables.size(); i++) {
        if (y >= top && y <= top + 20)
            return i;
        top += 20;
    }
    return -1;
}
// ================== Tables Window Proc ==================

LRESULT CALLBACK TablesWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
    {
        g_tables.Load();
        g_tablesMode = TablesMode::List;
        g_selectedTableIndex = -1;
        g_activeCell = -1;
        ZeroMemory(g_tableNameBuf, sizeof(g_tableNameBuf));

        // إنشاء EditBox بصيغة Unicode
        g_hTableNameEdit = CreateWindowExW(
            0, L"EDIT", L"",
            WS_CHILD | WS_BORDER,
            10, 260, 200, 22,
            hWnd, (HMENU)201, GetModuleHandle(nullptr), nullptr
        );

        g_hBackBtn = CreateWindowExW(
            0, L"BUTTON", L"←",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            10, 10, 40, 30,
            hWnd, (HMENU)300, GetModuleHandle(nullptr), nullptr
        );

        // زر حفظ Unicode
        g_hSaveTableBtn = CreateWindowExW(
            0, L"BUTTON", L"حفظ الجدول",
            WS_CHILD | BS_PUSHBUTTON,
            220, 260, 120, 22,
            hWnd, (HMENU)202, GetModuleHandle(nullptr), nullptr
        );

        // إخفاء العناصر عند بدء النافذة
        ShowWindow(g_hBackBtn, SW_HIDE);
        ShowWindow(g_hTableNameEdit, SW_HIDE);
        ShowWindow(g_hSaveTableBtn, SW_HIDE);
        HICON hIcon = LoadIcon(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDI_CM));
        SendMessage(hWnd, WM_SETICON, ICON_BIG, (LPARAM)hIcon);
        SendMessage(hWnd, WM_SETICON, ICON_SMALL, (LPARAM)hIcon);
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hWnd, &ps);
        if (g_tablesMode == TablesMode::List)
            DrawTablesList(hWnd, hdc);
        else if (g_tablesMode == TablesMode::View)
            DrawTableView(hWnd, hdc);
        else if (g_tablesMode == TablesMode::Create)
            DrawTableCreate(hWnd, hdc);
        EndPaint(hWnd, &ps);
        return 0;
    }



    case WM_LBUTTONDOWN:
    {
        int x = GET_X_LPARAM(lParam);
        int y = GET_Y_LPARAM(lParam);

        // ============================
        // 1) زر "إنشاء جدول جديد"
        // ============================
        if (g_tablesMode == TablesMode::List) {

            if (x >= g_newTableButton.left && x <= g_newTableButton.right &&
                y >= g_newTableButton.top && y <= g_newTableButton.bottom) {

                g_tablesMode = TablesMode::Create;
                g_currentTable = TableEntry{};
                g_activeCell = 0;
                ZeroMemory(g_tableNameBuf, sizeof(g_tableNameBuf));

                ShowWindow(g_hTableNameEdit, SW_SHOW);
                ShowWindow(g_hSaveTableBtn, SW_SHOW);
                ShowWindow(g_hBackBtn, SW_SHOW);

                InvalidateRect(hWnd, nullptr, TRUE);
                return 0;
            }
        }

        // ============================
        // 2) أزرار "عرض" و "حذف" لكل جدول
        // ============================
        if (g_tablesMode == TablesMode::List) {

            for (int i = 0; i < g_tableButtonCount; i++) {

                // زر عرض
                RECT& v = g_viewButtons[i];
                if (x >= v.left && x <= v.right &&
                    y >= v.top && y <= v.bottom) {

                    g_selectedTableIndex = i;
                    g_tablesMode = TablesMode::View;
                    ShowWindow(g_hBackBtn, SW_SHOW);
                    InvalidateRect(hWnd, nullptr, TRUE);
                    return 0;
                }

                // زر حذف
                RECT& d = g_deleteButtons[i];
                if (x >= d.left && x <= d.right &&
                    y >= d.top && y <= d.bottom) {

                    int result = MessageBoxA(
                        hWnd,
                        "هل أنت متأكد من حذف هذا الجدول؟",
                        "تأكيد الحذف",
                        MB_YESNO | MB_ICONWARNING
                    );

                    if (result == IDYES) {
                        g_tables.tables.erase(g_tables.tables.begin() + i);
                        g_tables.Save();
                        InvalidateRect(hWnd, nullptr, TRUE);
                    }

                    return 0;
                }
            }
        }

        // ============================
        // 3) اختيار خلية في وضع الإنشاء
        // ============================
        if (g_tablesMode == TablesMode::Create) {
            int cell = HitTestCreateCell(hWnd, x, y);
            if (cell >= 0 && cell < 8) {
                g_activeCell = cell;
                InvalidateRect(hWnd, nullptr, TRUE);
            }
        }

        return 0;
    }

    case WM_KEYDOWN:
    {
        // الرجوع من وضع العرض أو الإنشاء فقط
        if (g_tablesMode == TablesMode::View || g_tablesMode == TablesMode::Create)
        {
            if (wParam == VK_BACK)
            {
                g_tablesMode = TablesMode::List;

                // إخفاء عناصر الإنشاء
                ShowWindow(g_hTableNameEdit, SW_HIDE);
                ShowWindow(g_hSaveTableBtn, SW_HIDE);

                InvalidateRect(hWnd, nullptr, TRUE);
            }
        }

        return 0;
    }

    case WM_COMMAND:
    {
        // زر الرجوع ←
        if (LOWORD(wParam) == 300)
        {
            g_tablesMode = TablesMode::List;

            ShowWindow(g_hTableNameEdit, SW_HIDE);
            ShowWindow(g_hSaveTableBtn, SW_HIDE);
            ShowWindow(g_hBackBtn, SW_HIDE);

            InvalidateRect(hWnd, nullptr, TRUE);
            return 0;
        }

        // زر حفظ الجدول
        if (LOWORD(wParam) == 202)
        {
            wchar_t wbuf[256];
            GetWindowTextW(g_hTableNameEdit, wbuf, 256);

            if (wcslen(wbuf) > 0)
            {
                g_currentTable.name = WstringToUtf8(wbuf);
                g_tables.tables.push_back(g_currentTable);
                g_tables.Save();

                g_tablesMode = TablesMode::List;

                ShowWindow(g_hTableNameEdit, SW_HIDE);
                ShowWindow(g_hSaveTableBtn, SW_HIDE);
                ShowWindow(g_hBackBtn, SW_HIDE);

                InvalidateRect(hWnd, nullptr, TRUE);
            }

            return 0;
        }

        return 0;
    }

    case WM_DESTROY:
        g_hTablesWnd = nullptr;
        return 0;
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

// ================== Main Window Proc ==================

LRESULT CALLBACK MainWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_GETDLGCODE)
        return DLGC_WANTALLKEYS;

    switch (msg)
    {


    case WM_CREATE: {
        // AlwaysOnTop
        SetWindowPos(hWnd, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE);

        // DPI Edit
        g_hDpiEdit = CreateWindowExA(0, "EDIT", "",
            WS_CHILD | WS_VISIBLE | WS_BORDER | ES_NUMBER,
            10, 10, 100, 25, hWnd, (HMENU)101, GetModuleHandle(nullptr), nullptr);
        CreateWindowExA(
            0, "STATIC", "DPI",
            WS_CHILD | WS_VISIBLE,
            115, 10, 40, 25,   // يمين الخانة مباشرة
            hWnd, (HMENU)0, GetModuleHandle(nullptr), nullptr);

        // Hotkey Button
        g_hHotkeyBtn = CreateWindowExA(0, "BUTTON", " تخصيص زر القياس: ",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            10, 45, 200, 25, hWnd, (HMENU)102, GetModuleHandle(nullptr), nullptr);

        // CM Static
        g_hCmStatic = CreateWindowExA(0, "STATIC", "0.000 cm",
            WS_CHILD | WS_VISIBLE,
            10, 80, 200, 25, hWnd, (HMENU)103, GetModuleHandle(nullptr), nullptr);

        // Button: Open Tables
        g_hOpenTablesBtn = CreateWindowExA(0, "BUTTON", "افتح نافذة الجداول",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            10, 115, 200, 30, hWnd, (HMENU)104, GetModuleHandle(nullptr), nullptr);


        RegisterRawInput(hWnd);
        SetTimer(hWnd, 1, 30, nullptr); // تحديث العرض
        RAWINPUTDEVICE rid[3];

        // Keyboard
        rid[0].usUsagePage = 0x01;
        rid[0].usUsage = 0x06;
        rid[0].dwFlags = RIDEV_INPUTSINK;
        rid[0].hwndTarget = hWnd;

        // Mouse
        rid[1].usUsagePage = 0x01;
        rid[1].usUsage = 0x02;
        rid[1].dwFlags = RIDEV_INPUTSINK;
        rid[1].hwndTarget = hWnd;

        // HID (أي جهاز USB فيه أزرار)
        rid[2].usUsagePage = 0x0C;
        rid[2].usUsage = 0x01;
        rid[2].dwFlags = RIDEV_INPUTSINK;
        rid[2].hwndTarget = hWnd;

        RegisterRawInputDevices(rid, 3, sizeof(RAWINPUTDEVICE));
        HICON hIcon = LoadIcon(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDI_CM));
        SendMessage(hWnd, WM_SETICON, ICON_BIG, (LPARAM)hIcon);
        SendMessage(hWnd, WM_SETICON, ICON_SMALL, (LPARAM)hIcon);
        return 0;
    }
    case WM_ERASEBKGND:
    {
        HDC hdc = (HDC)wParam;
        RECT rc;
        GetClientRect(hWnd, &rc);
        FillRect(hdc, &rc, g_hBlackBrush);
        return 1;
    }
    case WM_TIMER:
        if (wParam == 1) {
            UpdateDpiFromEdit();
            UpdateMainCmDisplay();
        }
        return 0;

    
    case WM_INPUT:
    {
        UINT size = 0;
        GetRawInputData((HRAWINPUT)lParam, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER));
        BYTE* data = new BYTE[size];

        if (GetRawInputData((HRAWINPUT)lParam, RID_INPUT, data, &size, sizeof(RAWINPUTHEADER)) == size)
        {
            RAWINPUT* raw = (RAWINPUT*)data;

            // ============================================
            // 1) وضع انتظار زر القياس (تخصيص الزر)
            // ============================================
            if (g_waitingForHotkey)
            {
                // Keyboard
                if (raw->header.dwType == RIM_TYPEKEYBOARD)
                {
                    g_hotkeyVK = raw->data.keyboard.VKey;
                    g_waitingForHotkey = false;
                    UpdateHotkeyButtonText();
                    delete[] data;
                    return 0;
                }

                // Mouse button
                if (raw->header.dwType == RIM_TYPEMOUSE &&
                    raw->data.mouse.usButtonFlags != 0)
                {
                    g_hotkeyVK = raw->data.mouse.usButtonFlags;
                    g_waitingForHotkey = false;
                    UpdateHotkeyButtonText();
                    delete[] data;
                    return 0;
                }

                // HID
                if (raw->header.dwType == RIM_TYPEHID)
                {
                    BYTE button = raw->data.hid.bRawData[0];
                    g_hotkeyVK = button;
                    g_waitingForHotkey = false;
                    UpdateHotkeyButtonText();
                    delete[] data;
                    return 0;
                }
            }

            // ============================================
            // 2) تفعيل زر القياس (مرة واحدة فقط)
            // ============================================

            // Keyboard hotkey
            if (raw->header.dwType == RIM_TYPEKEYBOARD)
            {
                USHORT flags = raw->data.keyboard.Flags;
                USHORT vkey = raw->data.keyboard.VKey;

                bool isKeyDown = !(flags & RI_KEY_BREAK);

                if (isKeyDown && vkey == g_hotkeyVK)
                {
                    bool wasMeasuring = (g_measure.state == MeasureState::Measuring);

                    ToggleMeasureState();

                    if (g_tablesMode == TablesMode::Create &&
                        wasMeasuring &&
                        g_activeCell >= 0 && g_activeCell < 8)
                    {
                        g_currentTable.values[g_activeCell] = g_measure.GetCM();
                        InvalidateRect(g_hTablesWnd, nullptr, TRUE);
                    }

                    delete[] data;
                    return 0;
                }
            }

            // Mouse hotkey
            if (raw->header.dwType == RIM_TYPEMOUSE)
            {
                USHORT btn = raw->data.mouse.usButtonFlags;

                bool isDown =
                    btn == RI_MOUSE_LEFT_BUTTON_DOWN ||
                    btn == RI_MOUSE_RIGHT_BUTTON_DOWN ||
                    btn == RI_MOUSE_MIDDLE_BUTTON_DOWN ||
                    btn == RI_MOUSE_BUTTON_4_DOWN ||
                    btn == RI_MOUSE_BUTTON_5_DOWN;

                if (isDown && btn == g_hotkeyVK)
                {
                    bool wasMeasuring = (g_measure.state == MeasureState::Measuring);

                    ToggleMeasureState();

                    if (g_tablesMode == TablesMode::Create &&
                        wasMeasuring &&
                        g_activeCell >= 0 && g_activeCell < 8)
                    {
                        g_currentTable.values[g_activeCell] = g_measure.GetCM();
                        InvalidateRect(g_hTablesWnd, nullptr, TRUE);
                    }

                    delete[] data;
                    return 0;
                }
            }

            // HID hotkey
            if (raw->header.dwType == RIM_TYPEHID)
            {
                BYTE button = raw->data.hid.bRawData[0];

                if (button == g_hotkeyVK && button != 0)
                {
                    bool wasMeasuring = (g_measure.state == MeasureState::Measuring);

                    ToggleMeasureState();

                    if (g_tablesMode == TablesMode::Create &&
                        wasMeasuring &&
                        g_activeCell >= 0 && g_activeCell < 8)
                    {
                        g_currentTable.values[g_activeCell] = g_measure.GetCM();
                        InvalidateRect(g_hTablesWnd, nullptr, TRUE);
                    }

                    delete[] data;
                    return 0;
                }
            }

            // ============================================
            // 3) حساب الحركة (كما هو)
            // ============================================
            if (raw->header.dwType == RIM_TYPEMOUSE)
            {
                LONG dx = raw->data.mouse.lLastX;
                LONG dy = raw->data.mouse.lLastY;

                if (dx != 0 && dy == 0)
                {
                    g_measure.OnRawInput(dx);
                }
            }
        }

        delete[] data;
        return 0;
    }

    case WM_COMMAND:
    {
        switch (LOWORD(wParam))
        {
        case 102: // زر تخصيص زر القياس
        {
            g_waitingForHotkey = true;
            SetWindowTextA(g_hHotkeyBtn, "اضغط أي زر الآن...");
            return 0;
        }

        case 104: // زر فتح نافذة الجداول
        {
            ShowWindow(g_hTablesWnd, SW_SHOW);
            return 0;
        }
        }
        break;
    }
    case WM_DESTROY:
        UnregisterHotkeyForApp(hWnd);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

// ================== WinMain ==================
void EnsureTablesFileExists()
{
    std::wstring dir = GetAppDir();
    std::wstring fullPath = dir + L"\\tables.dat";

    DWORD attr = GetFileAttributesW(fullPath.c_str());

    // إذا الملف غير موجود → أنشئه
    if (attr == INVALID_FILE_ATTRIBUTES)
    {
        std::ofstream create(fullPath, std::ios::binary);
        create.close();
    }
}
int APIENTRY wWinMain(
    _In_ HINSTANCE hInstance,
    _In_opt_ HINSTANCE hPrevInstance,
    _In_ LPWSTR lpCmdLine,
    _In_ int nCmdShow
)
{
    EnsureTablesFileExists();
    // ============================
    // Register main window (UNICODE)
    // ============================
    WNDCLASSW wc = {};
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = L"Mouse360MainWindow";
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);

    // ============================
    // Register tables window (UNICODE)
    // ============================
    WNDCLASSW wc2 = {};
    wc2.lpfnWndProc = TablesWndProc;
    wc2.hInstance = hInstance;
    wc2.lpszClassName = L"TablesWindowClass";
    wc2.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc2.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc2);

    // ============================
    // Create main window (UNICODE)
    // ============================
    g_hMainWnd = CreateWindowExW(
        WS_EX_TOPMOST,
        L"Mouse360MainWindow",
        L" قياس حركة الماوس",
        (WS_OVERLAPPEDWINDOW & ~(WS_MAXIMIZEBOX | WS_THICKFRAME)),
        CW_USEDEFAULT, CW_USEDEFAULT,
        MAIN_WIN_W, MAIN_WIN_H,
        nullptr, nullptr,
        hInstance, nullptr
    );

    if (!g_hMainWnd)
        return 0;

    ShowWindow(g_hMainWnd, nCmdShow);
    UpdateWindow(g_hMainWnd);

    // ============================
    // Create tables window (UNICODE)
    // ============================
    g_hTablesWnd = CreateWindowExW(
        0,
        L"TablesWindowClass",
        L"الجداول",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        450, 400,
        nullptr, nullptr,
        hInstance, nullptr
    );

    // ============================
    // Message loop
    // ============================
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    return (int)msg.wParam;
}