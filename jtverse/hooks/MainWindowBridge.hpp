// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// Bridge holding all JTverse state and logic behind a single MainWindow pointer,
// keeping stock widgets/mainwindow.h and widgets/mainwindow.cpp edits minimal.

#ifndef WIDGETS_ALPHA_MAIN_WINDOW_HPP
#define WIDGETS_ALPHA_MAIN_WINDOW_HPP

#include "widgets/mainwindow.h"

#include "jtverse/src/TxWaveformHandoff.hpp"
#include "jtverse/src/DisplayRules.hpp"
#include "jtverse/src/DuplicateRules.hpp"
#include "jtverse/src/ClearSpot.hpp"
#include "jtverse/src/Diagnostics.hpp"
#include "jtverse/src/DummyLoadBench.hpp"
#include "jtverse/ui/SettingsTab.hpp"
#include "jtverse/src/LogQueue.hpp"
#include "jtverse/src/MultiQsoSequencer.hpp"
#include "jtverse/src/Slot3Level.hpp"
#include "jtverse/src/ReportCompensation.hpp"
#include "jtverse/ui/SlotStrip.hpp"
#include "jtverse/src/MultiStreamTx.hpp"
#include "jtverse/src/SettingsImport.hpp"

#include <QByteArray>
#include <QDateTime>
#include <QElapsedTimer>
#include <QList>
#include <QPair>
#include <QPoint>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>
#include <cstddef>
#include <set>
#include <cstdint>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QEvent;
class QObject;
class QTextEdit;
class QToolButton;
class QWidget;
class DecodedText;

namespace omnijt {

using Frequency = MainWindow::Frequency;
using SpecOp = Configuration::SpecialOperatingActivity;

struct MainWindowBridge
{
  MainWindow * const mw;
  explicit MainWindowBridge (MainWindow * w) : mw (w) {}

  // --- Thin hooks called from widgets/mainwindow.cpp ---
  void onAfterSetupUi ();
  void onConstructed ();
  void onDestructing ();
  int persistableOutAttenuation (int sliderVal) const;
  void saveJtverseSettings ();
  void writeSettings ();
  QByteArray validateGeometry (QByteArray const& g, QByteArray const& fallback) const;
  bool isValidState (QByteArray const& s) const;
  void readSettings ();
  bool isValidSplitter (QByteArray const& s) const;
  bool blockRxOnlyAutoButton ();
  bool onEventFilter (QObject * object, QEvent * event);
  bool onCloseEvent ();
  void onDecodeStart ();
  void onDecodeDone ();
  void onDecodedText (DecodedText const& dt);
  bool skipLeftDisplay () const { return m_jtverseSkipLeftDisplay; }
  bool skipRightDisplay () const { return m_jtverseSkipRightDisplay; }
  void onPostDecodeCollect (DecodedText const& dt, bool isFiltered);
  bool allowStockAutoSequenceResponse (bool compositeRr73ForMe, QString const& hiscall,
                                       QStringList const& messageWords) const;
  int adjustTxMsgLength (int stockLen) const;
  bool onPrePtt ();
  void onPttAsserted ();
  bool shouldUseMultiSentinel (bool ft4Only = false) const;
  bool useMultiStreamSentinelThisPeriod () const { return m_useMultiStreamSentinelThisPeriod; }
  void overrideMsgSentIfMulti (char * msgsent, std::size_t bufSize) const;
  bool emitMultiTxEcho (bool isRestart);
  bool multiOwnsThisPeriod () const;
  void onSingleTxStarted ();
  void onGuiUpdateTick ();
  bool gateBlocksTx ();
  void onStopTx (bool fullStop);
  bool onDoubleClickPre ();
  void onDoubleClickPost ();
  void onAcceptQsoPre (QDateTime const& on, QDateTime const& off, QString const& call,
                       QString const& grid, Frequency dialFreq, QString const& mode,
                       QString const& rptSent, QString const& rptRcvd);
  void onAcceptQsoLogged (QByteArray const& adif);
  void onTxFreqSpinChanged ();
  void onBandChanged ();
  bool blockRxOnlyTuneButton ();
  bool benchPowerActive () const { return m_benchPower.active; }
  bool onEndTuningPre () const { return m_twoToneActive; }
  void onEndTuningPost (bool wasTwoTone);
  bool onSetXit (int n, Frequency base);
  bool handleBenchAttenuation (int a, qreal dBAttn);
  bool onCallsignFilteredSingleAuto ();
  void onLeftClick ();

  // --- Core JTverse implementation (AlphaMainWindow.cpp, Alpha4MainWindow.cpp, Alpha11MainWindow.cpp) ---
  int pendingXIT (int txFreqHz) const;
  void setupMultiQsoUi ();
  void collectMultiQsoDecode (DecodedText const& dt, bool isFiltered = false);
  void runMultiQsoPeriod ();
  void drainMultiQsoLogQueue ();
  void setupDiagnosticsUi ();
  void updateJtverseWindowTitle ();
  bool prepareMultiStreamTxWaveform ();
  QString pendingLiveLogPath () const;
  void replayPendingLiveLogFile ();
  void indexMultiQsoAdifRecord (QString const& rec);
  void notifyTxBlockedByGate (omnijt::TxGateDecision decision);
  void setDummyLoadMode (bool on, QString const& offReason);
  void benchCheckBandChange (QString const& band);
  void refreshBenchUi ();
  void onTwoToneRequested (bool start);
  void stopTwoTone (QString const& why);
  void writeDummyLoadLog (omnijt::DummyLoadLogRow row);
  QString saveDummyLoadWav (std::vector<int16_t> const& pcm, int sampleRate, int streams, bool twoTone);
  bool dummyLoadPathActive () const;
  bool multiStreamPathActive () const;
  void jtverseMultiTxStarted ();
  void jtverseUpdateMultiTxIndicator ();
  int dummyLoadStreamCap (int activeSlots) const;
  void setupJtverseSettingsTab ();
  void loadJtverseSettingsTab ();
  void applyJtverseSettingsTab ();
  void openJtverseSettingsTab ();
  void refreshMultiQsoLogIndex ();
  QString jtverseStateForCall (QString const& call);

  // Alpha4
  bool jtverseSingleAuto () const;
  // H2: true when JTverse automation (single or multi) is in charge, so stock
  // WSJT-Z Auto CQ / Auto Call must not pick stations or re-enable Enable Tx.
  bool jtverseAutomationOwns () const;
  bool jtverseWrapUpHoldActive ();
  void jtverseRestoreBenchPowerWhenIdle (int restore, int tries);
  void jtverseStopActiveMultiTxIfNothingLeft ();
  void jtverseRunSingleAuto ();
  void jtverseReleaseSingle ();
  void setupAlpha4 ();
  void applyAlpha4DisplaySettings ();
  void refreshAlpha4Next ();
  void jtverseAlert (int level, QString const& text);
  bool jtverseManualPickLine (QString const& line, int preferredSlot, bool fromDoubleClick = false);
  void jtverseMarkDecodeLine (QString const& baseCall, QString const& tag);
  void jtverseTagWorkedDecode (DecodedText const& dt, omnijt::DecodedInput const& in);
  void jtverseNoteStockQso (QDateTime const& on, QString const& call, QString const& grid,
                            QString const& mode, QString const& rptSent, QString const& rptRcvd);
  bool jtverseDragFilter (QObject * object, QEvent * event);
  int64_t jtverseLastWorked (QString const& call);
  QString jtverseBandNow () const;
  bool jtverseMultiOwns () const;
  void jtverseSyncMultiUi (bool rebuildTx);
  void jtverseSyncMultiUiImpl (bool rebuildTx);
  void jtverseAddReleased (omnijt::PeriodResult const& res);
  void jtverseEnqueueCompleted (std::vector<omnijt::CompletedQso> completed);
  void jtverseFlushRr73SentLogs ();
  void jtverseWriteLiveMultiLog (omnijt::CompletedQso const& q);

  // Alpha11 / Alpha12 / Alpha14
  void jtverseRememberPendingSlots ();
  void jtverseUpdateTxMarkers ();
  bool jtverseRetuneMultiTx (int n, Frequency base);
  void jtversePollMultiTxRetune ();
  void jtverseCommitMultiTxRetune ();
  void jtverseFlushMultiTxEcho ();
  void jtverseEndMultiTx ();
  bool jtverseRefreshActiveMultiTx (std::vector<std::string> const& txMsgs);
  void jtverseUpdateCompactLayout ();
  void jtverseUpdateFinishingNote ();
  bool jtverseCompactLayoutWanted () const;
  omnijt::DecodeDedupeDecision jtverseDedupeDecode (int window, DecodedText const& dt);
  bool jtverseUpdateDisplayedSnr (QTextEdit * edit, DecodedText const& dt, int oldSnr, int newSnr);
  void jtverseEnsureTabToggleButton ();
  void jtverseApplyTabCollapse ();
  void jtverseCheckContextChange ();
  void jtverseClearSlotsOnContextChange (QString const& reason, QString const& prevBand,
                                         QString const& prevMode, Frequency prevDial);
  void jtverseSetWrapUp (bool active);
  void jtverseFinishWrapUp ();
  void jtverseNoteDecodeForClearSpot (DecodedText const& dt);
  void jtverseMaybePlaceTx ();

  // --- Member state (moved out of MainWindow) ---
  bool m_skipWriteSettingsOnClose {false};
  std::set<std::string> m_reportCompSeen;   // M1: decodes already fed to report compensation this RX cycle
  std::string m_reportCompSeenTag;
  bool m_wrapUpHold {false};        // H3: Wrap Up finished; no new automatic calls until Enable Tx is re-armed
  QComboBox * m_maxQsosCombo {nullptr};
  omnijt::MultiQsoSlotStrip * m_multiQsoStrip {nullptr};
  omnijt::MultiQsoSequencer m_multiQsoSequencer {1};
  omnijt::LogQueue m_multiQsoLogQueue {2000};
  QTimer m_multiQsoLogTimer;
  std::vector<omnijt::DecodedInput> m_pendingMultiQsoDecodes;
  int m_lastMultiQsoRxParity {0};
  int m_totalLiveLogged {0};

  double m_multiStreamTargetPeakDbfs {-1.0};
  omnijt::TxGateState m_txGate;
  omnijt::BenchPowerState m_benchPower;
  int m_benchStreamSelector {1};
  QString m_benchLastBand;
  bool m_benchBandSeen {false};
  bool m_twoToneActive {false};
  bool m_benchApplyingSlider {false};
  int m_multiTxStreams {0};
  bool m_multiTxPendingLog {false};
  QString m_multiTxLogLine;
  std::vector<std::string> m_pendingMultiStreamTxMsgs;
  bool m_useMultiStreamSentinelThisPeriod {false};
  qint64 m_lastTxBlockedAlertBucket {-1};
  qint64 m_lastTxPrepareFailBucket {-1};
  omnijt::DiagConfig m_diagConfig;
  QElapsedTimer m_diagDecodeTimer;

  omnijt::JtverseSettingsTab * m_jtverseTab {nullptr};
  QSet<QString> m_mqWorkedPrefixes;
  QSet<QString> m_mqWorkedStates;
  QSet<QString> m_mqWorkedToday;
  QDateTime m_mqLogIndexStamp;
  bool m_mqLogIndexValid {false};
  bool m_mqStateDbAvailable {false};

  QVector<QString> m_singleDecodeLines;
  QVector<bool> m_singleDecodeFiltered;
  bool m_singleApplying {false};
  QString m_singleAutoCall;
  bool m_singleLogged {false};

  bool m_jtverseDragReady {false};
  QPointer<QWidget> m_a4DragViewport1;
  QPointer<QWidget> m_a4DragViewport2;
  QPointer<QTextEdit> m_a4DragBrowser1;
  QPointer<QTextEdit> m_a4DragBrowser2;
  omnijt::RecentList m_recent;
  omnijt::DupeArm m_dupeArm;
  omnijt::WorkedIndex m_mqWorkedIndex;
  bool m_mqSession {false};
  bool m_mqWritingLiveLog {false};
  qint64 m_mqFirstPassMs {0};
  std::vector<omnijt::StreamSpec> m_mqEchoStreams;
  std::vector<int> m_mqPendingSlots;

  bool m_jtverseCompactLayout {false};
  QByteArray m_jtverseStockSplitter;
  omnijt::DecodePassDeduper m_jtverseDecodeDeduper;
  bool m_jtverseSkipLeftDisplay {false};
  bool m_jtverseSkipRightDisplay {false};
  QTimer m_jtverseLayoutTimer;

  QToolButton * m_jtverseTabsToggle {nullptr};
  bool m_jtverseTabsCollapsed {true};
  bool m_jtverseControlsWasHidden {false};
  QString m_jtverseLastBand;
  QString m_jtverseLastMode;
  Frequency m_jtverseLastDialFreq {0};
  omnijt::DialMoveDebouncer m_jtverseDialDebouncer;

  bool m_clearSpotEnabled {true};
  bool m_clearSpotManualOverride {false};
  bool m_clearSpotApplying {false};
  bool m_clearSpotWatchUser {false};
  bool m_clearSpotWasBusy {false};
  std::vector<float> m_clearSpotSpectrumPrev;
  std::vector<omnijt::SpotDecode> m_clearSpotDecodesCur;
  std::vector<omnijt::SpotDecode> m_clearSpotDecodesPrev;
  QString m_clearSpotPeriod;
  std::vector<omnijt::SpotPeriod> m_clearSpotHistory;
  QString m_clearSpotHistoryPeriod;
  omnijt::ClearSpotState m_clearSpotState;
  bool m_clearSpotQsoEnded {false};
  QTimer m_mqTxTimer;

  struct JtverseTxState
  {
    bool active {false};
    bool retune {false};
    bool applying {false};
    int txFreq {0};
    int xit {0};
    int rejected {-1};
    std::vector<int> slotIds;
    std::vector<std::string> messages;
    omnijt::MultiStreamTxConfig cfg;
    bool initialEchoDone {false};
    bool echoDue {false};
    bool pending {false};
    int pendingFreq {0};
    int pendingXit {0};
    Frequency pendingBase {0};
    std::vector<omnijt::StreamSpec> pendingLogical;
    std::vector<double> pendingAudio;
    QElapsedTimer pendingClock;   // M2: monotonic
    QString logPrefix;
    QString logSuffix;
  };
  JtverseTxState m_mqTx;

  bool m_showRecent {true};
  bool m_slot3WhenNeeded {false};   // tweaks: MultiQSO/Slot3WhenNeeded
  omnijt::Slot3LevelSchedule m_slot3Level;   // tweaks: level schedule for that option
  bool m_reportCompensation {true};          // MultiQSO/ReportCompensation
  omnijt::ReportCompensation m_reportComp;
  int m_recentCount {6};
  QPoint m_a4DragStart;
  QString m_a4DragLine;
  qint64 m_a4ArmPressMs {0};
};

} // namespace omnijt

#endif // WIDGETS_ALPHA_MAIN_WINDOW_HPP
