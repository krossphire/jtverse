# JTverse, GPL-3, derived from WSJT-X/WSJT-Z
# JTverse branding, options, and source lists (included from CMakeLists.txt).

set (OMNIJT_APP_NAME "JTverse" CACHE STRING "Application name (folder, ini, exe, title)")
set (OMNIJT_VERSION "0.1.0-alpha15-pre" CACHE STRING "JTverse version string")
option (OMNIJT_RX_ONLY "Hard-disable all TX/PTT paths for RX-only test builds" ON)
option (WSJT_ENABLE_OMNIRIG "Build OmniRig CAT support on Windows (requires OmniRig installed for dumpcpp)" OFF)

set (OMNIJT_QT_CXXSRCS
  omnijt/SettingsImport.cpp
  omnijt/SafetyOverrides.cpp
  omnijt/MultiQsoSequencer.cpp
  omnijt/LogQueue.cpp
  omnijt/MultiQsoSlotStrip.cpp
  omnijt/MultiStreamTx.cpp
  omnijt/DummyLoadBench.cpp
  omnijt/Diag.cpp
  omnijt/JtverseSettingsTab.cpp
  omnijt/Alpha4Common.cpp
  omnijt/ManualAdd.cpp
)

set (OMNIJT_APP_CXXSRCS
  widgets/AlphaMainWindow.cpp
  widgets/Alpha4MainWindow.cpp
  widgets/Alpha11MainWindow.cpp
)
