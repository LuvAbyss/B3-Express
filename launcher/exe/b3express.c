/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the B3-Express contributors */
/* B3-Express.exe: starts the launcher window, launcher\python\pythonw.exe -E -s launcher\web_launcher.py, from the
   folder this program is in, and ends. No console. A package missing its Python says so instead of doing nothing.
   With arguments (--prepare, --play: RecompLauncher's setup step and Play) it runs python.exe instead, with them
   after the script, hands it this program's output, waits and exits with its code, so a caller reads both. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>

static void say(const wchar_t* text) { MessageBoxW(NULL, text, L"B3-Express", MB_OK | MB_ICONERROR); }

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR args, int show) {
    wchar_t dir[MAX_PATH], python[MAX_PATH + 64], script[MAX_PATH + 64], cmd[3 * MAX_PATH + 32768];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD n = GetModuleFileNameW(NULL, dir, MAX_PATH), code = 0;
    wchar_t* slash;
    int cli = args && *args;
    (void)inst;
    (void)prev;
    (void)show;
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    if (!n || n >= MAX_PATH || !(slash = wcsrchr(dir, L'\\'))) {
        say(L"B3-Express couldn't find its own folder. Move the package to a shorter path and try again.");
        return 1;
    }
    *slash = 0;
    swprintf(python, sizeof python / sizeof *python, L"%ls\\launcher\\python\\%ls", dir, cli ? L"python.exe" : L"pythonw.exe");
    swprintf(script, sizeof script / sizeof *script, L"%ls\\launcher\\web_launcher.py", dir);
    if (GetFileAttributesW(python) == INVALID_FILE_ATTRIBUTES || GetFileAttributesW(script) == INVALID_FILE_ATTRIBUTES) {
        say(L"The launcher's files are missing (launcher\\python or launcher\\web_launcher.py).\n\n"
            L"Unzip the whole package again, keeping its folders, and start B3-Express.exe from there.");
        return 1;
    }
    swprintf(cmd, sizeof cmd / sizeof *cmd, L"\"%ls\" -E -s \"%ls\"%ls%ls", python, script, cli ? L" " : L"",
             cli ? args : L"");
    if (cli) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
        si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    }
    if (!CreateProcessW(python, cmd, NULL, NULL, cli, cli ? CREATE_NO_WINDOW : 0, NULL, dir, &si, &pi)) {
        if (!cli) say(L"The launcher couldn't start. Unzip the whole package again, or run it from a folder you can write to.");
        return 1;
    }
    CloseHandle(pi.hThread);
    if (cli) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &code);
    }
    CloseHandle(pi.hProcess);
    return (int)code;
}
