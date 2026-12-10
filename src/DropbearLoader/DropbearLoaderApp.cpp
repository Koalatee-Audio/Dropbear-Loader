// Standalone-only window chrome: preferences dialog, taskbar icon, dark title bar and dialog centring.

#include "DropbearLoader.h"

#if defined(APP_API)
#if defined(OS_WIN)

#include <chrono>
#include <dwmapi.h>
#include <shlobj.h>

#include "resources/resource.h" // ID_PREFERENCES
#include "win32_utf8.h"

// Older bundled SDKs may not expose the Windows 10 dark-mode attribute value.
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

void DropbearLoader::OpenStandaloneAudioSettings()
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr)
    return;

  HWND plugWnd = reinterpret_cast<HWND>(pGraphics->GetWindow());

  if (plugWnd == nullptr)
    return;

  HWND root = GetAncestor(plugWnd, GA_ROOT);

  // Post instead of Send so the modal Preferences dialog cannot block the UI
  // thread that is handling this click.
  if (root != nullptr)
    PostMessageW(root, WM_COMMAND, MAKEWPARAM(ID_PREFERENCES, 0), 0);
}

void DropbearLoader::ApplyStandaloneIcon()
{
  if (mStandaloneIconApplied)
    return;

  IGraphics* pGraphics = GetUI();
  if (pGraphics == nullptr)
    return;

  HWND plugWnd = reinterpret_cast<HWND>(pGraphics->GetWindow());
  if (plugWnd == nullptr)
    return;

  HWND root = GetAncestor(plugWnd, GA_ROOT);
  if (root == nullptr)
    return;

  const int bigW = GetSystemMetrics(SM_CXICON);
  const int bigH = GetSystemMetrics(SM_CYICON);
  const int smallW = GetSystemMetrics(SM_CXSMICON);
  const int smallH = GetSystemMetrics(SM_CYSMICON);

  mStandaloneIconBig = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_ICON1), IMAGE_ICON,
                                                     bigW > 0 ? bigW : 32, bigH > 0 ? bigH : 32, LR_DEFAULTCOLOR));
  mStandaloneIconSmall = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_ICON1), IMAGE_ICON,
                                                       smallW > 0 ? smallW : 16, smallH > 0 ? smallH : 16, LR_DEFAULTCOLOR));

  if (mStandaloneIconBig != nullptr)
    SendMessageW(root, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(mStandaloneIconBig));
  if (mStandaloneIconSmall != nullptr)
    SendMessageW(root, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(mStandaloneIconSmall));

  mStandaloneIconApplied = (mStandaloneIconBig != nullptr) || (mStandaloneIconSmall != nullptr);
}

void DropbearLoader::ApplyStandaloneDarkMode()
{
  if (mStandaloneDarkModeApplied)
    return;

  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr)
    return;

  HWND plugWnd = reinterpret_cast<HWND>(pGraphics->GetWindow());

  if (plugWnd == nullptr)
    return;

  HWND root = GetAncestor(plugWnd, GA_ROOT);

  if (root == nullptr)
    return;

  BOOL dark = TRUE;
  DwmSetWindowAttribute(root, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
  // One attempt per window. If the OS or SDK cannot honour the attribute, the
  // native chrome simply stays in its default theme.
  mStandaloneDarkModeApplied = true;
}

void DropbearLoader::CenterStandalonePreferences()
{
  // Called from OnIdle; poll the dialog at most four times a second instead of
  // running FindWindowW every frame.
  const auto now = std::chrono::steady_clock::now();
  if (now - mLastPreferencesPoll < std::chrono::milliseconds(250))
    return;
  mLastPreferencesPoll = now;

  HWND dlg = FindWindowW(nullptr, L"Preferences");

  if (dlg == nullptr)
  {
    // Ready for the next time the dialog is opened.
    mPreferencesCentered = false;
    return;
  }

  if (mPreferencesCentered)
    return;

  DWORD dlgPid = 0;
  GetWindowThreadProcessId(dlg, &dlgPid);

  if (dlgPid != GetCurrentProcessId())
    return;

  HWND owner = GetWindow(dlg, GW_OWNER);

  if (owner == nullptr)
    return;

  RECT ownerRect;
  RECT dlgRect;

  if (!GetWindowRect(owner, &ownerRect) || !GetWindowRect(dlg, &dlgRect))
    return;

  // DS_CENTER centres on the monitor, not on the app window. Reposition once
  // so the iPlug2-owned dialog sits over the window that opened it.
  const int x = ownerRect.left + ((ownerRect.right - ownerRect.left) - (dlgRect.right - dlgRect.left)) / 2;
  const int y = ownerRect.top + ((ownerRect.bottom - ownerRect.top) - (dlgRect.bottom - dlgRect.top)) / 2;
  SetWindowPos(dlg, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  mPreferencesCentered = true;
}
#endif // OS_WIN
#endif // APP_API
