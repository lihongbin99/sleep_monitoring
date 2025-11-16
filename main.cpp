#include <windows.h>
#include <powrprof.h>
#include <stdio.h>

#pragma comment(lib, "User32.lib")
#pragma comment(lib, "PowrProf.lib")

// 窗口名称
static const WCHAR *windowsName = L"SleepMonitoring";
// 日志文件名
static const WCHAR *logFileName = L"log.txt";

// 盖子状态：-1=未知, 0=关, 1=开
static volatile LONG lidState = -1;
// 电源来源：-1 = 未知, 0=AC, 1=电池, 2=UPS
static volatile LONG powerSource = -1;

// 写入日志
void appendLog(const CHAR *level, const CHAR *log);

LRESULT CALLBACK Wndproc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    // 处理电源设置改变消息
    if (uMsg == WM_POWERBROADCAST && wParam == PBT_POWERSETTINGCHANGE) {
        appendLog("DEBUG", "power setting change");

        // 解析lParam
        POWERBROADCAST_SETTING* pbs = reinterpret_cast<POWERBROADCAST_SETTING*>(lParam);
        if (IsEqualGUID(pbs->PowerSetting, GUID_LIDSWITCH_STATE_CHANGE)) {
            // Data 中是一个 DWORD: 0=盖子关, 1=盖子开
            DWORD state = *reinterpret_cast<DWORD*>(pbs->Data);
            // 更新盖子状态
            InterlockedExchange(&lidState, state);

            CHAR buf[64];
            sprintf(buf, "Lid state changed: %s", state == 0 ? "Closed" : "Opened");
            appendLog("INFO", buf);
        } else if (IsEqualGUID(pbs->PowerSetting, GUID_ACDC_POWER_SOURCE)) {
            // Data 中是一个 DWORD: 0=AC, 1=电池, 2=UPS
            DWORD src = *reinterpret_cast<DWORD*>(pbs->Data);
            // 更新电源来源
            InterlockedExchange(&powerSource, src);

            CHAR buf[64];
            sprintf(buf, "Power source changed: %s", src == 0 ? "AC" : src == 1 ? "Battery" : "UPS");
            appendLog("INFO", buf);
        }

        return TRUE;
    }

    // 处理定时器消息
    if (uMsg == WM_TIMER && wParam == 1) {
        // 检查条件：盖子关闭(0) 且 电源是电池(1)
        if (lidState == 0 && powerSource == 1) {
            appendLog("INFO", "Condition met: Lid closed and on battery, entering sleep...");
            // 让系统进入睡眠
            SetSuspendState(
                FALSE,// FALSE=不休眠, TRUE=休眠
                FALSE,// FALSE=等待其他程序响应, TRUE=不等待
                TRUE// FALSE=允许系统被唤醒, TRUE=不允许系统被唤醒
            );
        }
    }

    // 所有窗口过程不处理的返回值一定要给 DefWindowProc 处理
    return DefWindowProc(hwnd, uMsg, wParam, lParam);
}

INT WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PSTR pCmdLine, int nCmdShow) {
    // 注册窗口类
    static WNDCLASSW wndClass;
    wndClass.lpfnWndProc   = Wndproc;
    wndClass.hInstance     = hInstance;
    wndClass.lpszClassName = windowsName;
    if (!RegisterClassW(&wndClass)) {
        DWORD errorCode = GetLastError();
        WCHAR buf[1024];
        swprintf(buf, sizeof(buf)/2, L"RegisterClass Error(%d)", errorCode);
        MessageBoxW(NULL, buf, L"Error", MB_OK);
        return EXIT_FAILURE;
    }

    // 创建窗口
    HWND hwnd = CreateWindowExW(
        0,
        windowsName,
        windowsName,
        WS_OVERLAPPED,
        0, 0, 0, 0,
        NULL, NULL, hInstance, NULL
    );
    if (hwnd == 0) {
        DWORD errorCode = GetLastError();
        WCHAR buf[1024];
        swprintf(buf, sizeof(buf)/2, L"CreateWindow Error(%d)", errorCode);
        MessageBoxW(NULL, buf, L"Error", MB_OK);
        return EXIT_FAILURE;
    }

    // 盖子状态
    HPOWERNOTIFY powerNotify = RegisterPowerSettingNotification(
        hwnd,
        &GUID_LIDSWITCH_STATE_CHANGE,
        DEVICE_NOTIFY_WINDOW_HANDLE);
    if (powerNotify == NULL) {
        DWORD errorCode = GetLastError();
        WCHAR buf[1024];
        swprintf(buf, sizeof(buf)/2, L"RegisterPowerSettingNotification(Lid) Error(%d)", errorCode);
        MessageBoxW(NULL, buf, L"Error", MB_OK);
        return EXIT_FAILURE;
    }

    // 电源来源
    HPOWERNOTIFY acDcNotify = RegisterPowerSettingNotification(
        hwnd,
        &GUID_ACDC_POWER_SOURCE,
        DEVICE_NOTIFY_WINDOW_HANDLE);
    if (acDcNotify == NULL) {
        DWORD errorCode = GetLastError();
        WCHAR buf[1024];
        swprintf(buf, sizeof(buf)/2, L"RegisterPowerSettingNotification(AC/DC) Error(%d)", errorCode);
        MessageBoxW(NULL, buf, L"Error", MB_OK);
        return EXIT_FAILURE;
    }

    // 创建定时器，每1000毫秒（1秒）触发一次
    UINT_PTR timerId = SetTimer(hwnd, 1, 1000, NULL);
    if (timerId == 0) {
        DWORD errorCode = GetLastError();
        WCHAR buf[1024];
        swprintf(buf, sizeof(buf)/2, L"SetTimer Error(%d)", errorCode);
        MessageBoxW(NULL, buf, L"Error", MB_OK);
        return EXIT_FAILURE;
    }

    appendLog("INFO", "start");

    // 消息循环
    MSG msg;
    while(GetMessageW(&msg, NULL, 0, 0)) {// 如果接收到 WM_QUIT消息则为0, 否则为非0
        // 检测 WM_KEYDOWN 和 WM_SYSKEYDOWM 消息并投递字符消息. 因为不同国家的键盘字符不一样, 不建议用击键消息处理字符
        TranslateMessage(&msg);
        DispatchMessage(&msg); // 将消息分发给窗口过程, 并阻塞等待窗口过程返回
    }

    // 销毁定时器
    KillTimer(hwnd, timerId);

    appendLog("INFO", "exit");
    return msg.wParam;
}

void appendLog(const CHAR *level, const CHAR *log) {
    static HANDLE hLogFile = NULL;
    if (!hLogFile) {
        // 创建日志文件
        hLogFile = CreateFileW(logFileName, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    }
 
    // 写入日志
    if (hLogFile && log) {
        DWORD bytesWritten;

        // 合成完整的日志文本
        SYSTEMTIME st;
        GetLocalTime(&st);
        char logText[512];
        sprintf_s(logText, sizeof(logText), "%04d-%02d-%02d %02d:%02d:%02d %s %s\r\n",
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                  level, log);
        
        // 一次性写入
        WriteFile(hLogFile, logText, (DWORD)strlen(logText), &bytesWritten, NULL);
    }
}
