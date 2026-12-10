// Standalone-only hooks: window chrome, CPU/status readout, tempo source and
// control attachment. Plugin builds get host defaults or no-ops, so the core
// translation unit carries no APP_API branches.

#include "DropbearLoader.h"

#include <chrono>

#include "UiControls.h"

#if defined(APP_API)
#if defined(OS_WIN)
#include <dwmapi.h>
#include <shlobj.h>

#include "resources/resource.h" // ID_PREFERENCES
#include "win32_utf8.h"

// Older bundled SDKs may not expose the Windows 10 dark-mode attribute value.
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#endif // OS_WIN
#endif // APP_API

// ---------------------------------------------------------------------------
// Hooks called by the core translation unit. These must exist in every build.
// ---------------------------------------------------------------------------

std::chrono::steady_clock::time_point DropbearLoader::BeginCpuBlock()
{
#if defined(APP_API)
  return std::chrono::steady_clock::now();
#else
  return {};
#endif
}

void DropbearLoader::EndCpuBlock(std::chrono::steady_clock::time_point blockStart)
{
#if defined(APP_API)
  RecordCpuBlock(blockStart);
#else
  (void) blockStart;
#endif
}

void DropbearLoader::ResetCpuBlockTiming()
{
#if defined(APP_API)
  // A reset means the audio callback was restarted; old block timings would
  // produce a meaningless CPU reading until they expire.
  mCpuProcessSeconds = 0.0;
  mCpuElapsedSeconds = 0.0;
  mCpuTimingStarted = false;
  mCpuLoadPercent.store(0.0, std::memory_order_release);
#endif
}

void DropbearLoader::UpdateStandaloneChrome()
{
#if defined(APP_API)
  UpdateStatusReadout();

#if defined(OS_WIN)
  ApplyStandaloneIcon();
  ApplyStandaloneDarkMode();
  CenterStandalonePreferences();
#endif
#endif
}

double DropbearLoader::BlockTempo() const
{
#if defined(APP_API)
  return GetParam(kBpm)->Value();
#else
  const double hostBpm = GetTempo();
  return hostBpm > 0.0 ? hostBpm : 120.0;
#endif
}

bool DropbearLoader::BpmIsEditable() const
{
#if defined(APP_API)
  return true;
#else
  return false;
#endif
}

void DropbearLoader::AttachStatusControl(IGraphics* pGraphics, StatusIconsControl* pStatus)
{
#if defined(APP_API)
  pStatus->SetTooltip("The processor icon reports this plugin's share of audio-callback time. The timer icon "
                      "reports model/IR resampler delay plus the estimated device buffer round trip from "
                      "settings.ini (input + output).");
  pGraphics->AttachControl(pStatus, kCtrlStatusReadout);
#else
  pStatus->SetTooltip("CPU and latency are reported by the standalone app only.");
  pGraphics->AttachControl(pStatus);
#endif
}

void DropbearLoader::AttachStandaloneSettingsButton(IGraphics* pGraphics, const IRECT& buttonRect)
{
#if defined(APP_API) && defined(OS_WIN)
  // Standalone audio settings live at the far right of the header, using the
  // same borderless Remix glyph styling as the preset actions.
  auto* pAppSettings = new PresetIconButtonControl(buttonRect, [this](IControl*) { OpenStandaloneAudioSettings(); },
                                                   PresetIcon::Settings);
  pAppSettings->SetTooltip("Open audio settings (ASIO device, buffer size, sample rate)");
  pGraphics->AttachControl(pAppSettings, kCtrlAppSettings);
#else
  (void) pGraphics;
  (void) buttonRect;
#endif
}

bool DropbearLoader::IgnoreHostWindowResize() const
{
#if defined(APP_API)
  // Standalone: iPlug2's platform resize adjusts the plug window from inside
  // the resize callback, which feeds back on itself and the window runs away no
  // matter which scale we divide by. Until a dedicated standalone scaling path
  // exists, ignore the resize: the native window can be dragged, the content
  // stays stable and nothing explodes.
  return true;
#else
  return false;
#endif
}

void DropbearLoader::DestroyStandaloneChrome()
{
#if defined(APP_API) && defined(OS_WIN)
  if (mStandaloneIconBig != nullptr)
  {
    DestroyIcon(mStandaloneIconBig);
    mStandaloneIconBig = nullptr;
  }
  if (mStandaloneIconSmall != nullptr)
  {
    DestroyIcon(mStandaloneIconSmall);
    mStandaloneIconSmall = nullptr;
  }
#endif
}

// ---------------------------------------------------------------------------
// Standalone DSP load and latency readout.
// ---------------------------------------------------------------------------

#if defined(APP_API)
void DropbearLoader::RecordCpuBlock(std::chrono::steady_clock::time_point blockStart)
{
  const auto blockEnd = std::chrono::steady_clock::now();

  // The wall time between block starts is the audio callback period, so the
  // ratio is the share of callback time spent in this plugin's DSP. Publish a
  // smoothed value about four times a second to keep the display readable.
  // Host pauses can produce enormous gaps; ignore those instead of diluting the
  // reading with time in which the audio thread did no work.
  const double gapSeconds = std::chrono::duration<double>(blockStart - mCpuLastBlockStart).count();
  const double processSeconds = std::chrono::duration<double>(blockEnd - blockStart).count();

  if (mCpuTimingStarted && gapSeconds > 0.0 && gapSeconds < 1.0)
  {
    mCpuElapsedSeconds += gapSeconds;
    mCpuProcessSeconds += std::clamp(processSeconds, 0.0, gapSeconds);
  }
  else if (gapSeconds >= 1.0)
  {
    mCpuProcessSeconds = 0.0;
    mCpuElapsedSeconds = 0.0;
  }

  mCpuLastBlockStart = blockStart;
  mCpuTimingStarted = true;

  if (mCpuElapsedSeconds >= 0.25)
  {
    mCpuLoadPercent.store(std::clamp(100.0 * mCpuProcessSeconds / mCpuElapsedSeconds, 0.0, 100.0),
                          std::memory_order_release);
    mCpuProcessSeconds = 0.0;
    mCpuElapsedSeconds = 0.0;
  }
}

double DropbearLoader::GetDeviceLatencyMs()
{
#if defined(OS_WIN)
  // iPlug2 keeps the ASIO/device buffer size in settings.ini but does not
  // expose the RtAudio stream to plug-in code, so RtAudio::getStreamLatency()
  // is unreachable without patching iPlug2. Read the same file instead: ASIO
  // reports roughly one buffer for the input and one for the output, which is
  // what getStreamLatency() sums, so the round trip is about two buffers.
  static const std::string iniPath = []
  {
    char folder[512] = {};
    SHGetSpecialFolderPathUTF8(nullptr, folder, static_cast<int>(sizeof(folder)), CSIDL_LOCAL_APPDATA, FALSE);

    std::string path(folder);
    path += "\\";
    path += BUNDLE_NAME;
    path += "\\settings.ini";
    return path;
  }();

  const auto now = std::chrono::steady_clock::now();
  if (now - mDeviceBufferReadTime > std::chrono::seconds(2))
  {
    mDeviceBufferReadTime = now;
    mCachedDeviceBuffer = GetPrivateProfileIntA("audio", "buffer", 0, iniPath.c_str());
  }

  const UINT buffer = mCachedDeviceBuffer;
  const double sampleRate = CurrentSampleRate();

  if (buffer == 0 || sampleRate <= 0.0)
    return 0.0;

  return 2000.0 * static_cast<double>(buffer) / sampleRate;
#else
  return 0.0;
#endif
}

void DropbearLoader::UpdateStatusReadout()
{
  auto* pUI = GetUI();

  if (pUI == nullptr)
    return;

  const auto now = std::chrono::steady_clock::now();

  if (now - mLastStatusUpdate < std::chrono::milliseconds(250))
    return;

  mLastStatusUpdate = now;

  // Each active model can resample to the device rate, and the shared/final IRs
  // add their own resampler delay. Report the maximum active delay; blocks are
  // not delayed to match each other.
  int bandLatency = 0;
  int irLatency = 0;
  GetActiveDspLatencySamples(bandLatency, irLatency);

  const double sampleRate = CurrentSampleRate();
  const double dspLatencyMs = sampleRate > 0.0 ? 1000.0 * (bandLatency + irLatency) / sampleRate : 0.0;
  const double latencyMs = dspLatencyMs + GetDeviceLatencyMs();

  if (auto* pControl = dynamic_cast<StatusIconsControl*>(pUI->GetControlWithTag(kCtrlStatusReadout)))
    pControl->SetStatus(mCpuLoadPercent.load(std::memory_order_acquire), latencyMs);
}
#endif // APP_API

// ---------------------------------------------------------------------------
// Standalone window chrome.
// ---------------------------------------------------------------------------

#if defined(APP_API) && defined(OS_WIN)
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
#endif // APP_API && OS_WIN
