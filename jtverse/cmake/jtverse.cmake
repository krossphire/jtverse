# JTverse, GPL-3, derived from WSJT-X/WSJT-Z
# JTverse branding, options, and source lists (included from CMakeLists.txt).

set (JTVERSE_APP_NAME "JTverse" CACHE STRING "Application name (folder, ini, exe, title)")
set (JTVERSE_VERSION "0.1.0-alpha15" CACHE STRING "JTverse version string")
set (OMNIJT_APP_NAME "${JTVERSE_APP_NAME}" CACHE STRING "Legacy alias for JTVERSE_APP_NAME" FORCE)
set (OMNIJT_VERSION "${JTVERSE_VERSION}" CACHE STRING "Legacy alias for JTVERSE_VERSION" FORCE)
option (OMNIJT_RX_ONLY "Hard-disable all TX/PTT paths for RX-only test builds" ON)
option (WSJT_ENABLE_OMNIRIG "Build OmniRig CAT support on Windows (requires OmniRig installed for dumpcpp)" OFF)

set (OMNIJT_QT_CXXSRCS
  jtverse/src/SettingsImport.cpp
  jtverse/src/SafetyOverrides.cpp
  jtverse/src/MultiQsoSequencer.cpp
  jtverse/src/LogQueue.cpp
  jtverse/src/MultiStreamTx.cpp
  jtverse/src/DummyLoadBench.cpp
  jtverse/src/Diagnostics.cpp
  jtverse/src/DuplicateRules.cpp
  jtverse/src/ManualAdd.cpp
  jtverse/ui/SlotStrip.cpp
  jtverse/ui/SettingsTab.cpp
)

set (OMNIJT_APP_CXXSRCS
  jtverse/hooks/MainWindowBridge.cpp
  jtverse/hooks/MainWindowBridgeAlerts.cpp
  jtverse/hooks/MainWindowBridgeTx.cpp
)

list (APPEND CMAKE_AUTOUIC_SEARCH_PATHS "${CMAKE_SOURCE_DIR}/widgets")
