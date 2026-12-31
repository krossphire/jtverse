// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// MainWindow bridge implementation: keeps JTverse wiring and hook logic out of
// stock widgets/mainwindow.h and widgets/mainwindow.cpp.

#include "jtverse/hooks/MainWindowBridge.hpp"
#include "ui_mainwindow.h"
#include "widgets/widegraph.h"
#include "widgets/logqso.h"
#include "Decoder/decodedtext.h"
#include "models/Bands.hpp"
#include "logbook/logbook.h"
#include "Radio.hpp"
#include "revision_utils.hpp"
#include "commons.h"
#include "Network/LotWUsers.hpp"
#include "Modulator/Modulator.hpp"
#include <QSettings>
#include <QTimer>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTextBlock>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDebug>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextEdit>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <utility>

extern "C" {
  void azdist_ (char* MyGrid, char* HisGrid, double* utch, int* nAz, int* nEl,
                int* nDmiles, int* nDkm, int* nHotAz, int* nHotABetter,
                int, int);
}

// ============================================================================
// JTverse Multi-QSO UI & Sequencer Wiring (GPL-3, derived from WSJT-X/WSJT-Z)
// ============================================================================

void omnijt::MainWindowBridge::setupMultiQsoUi ()
{
  auto * maxLabel = new QLabel (MainWindow::tr ("Max QSOs:"), mw);
  maxLabel->setToolTip (MainWindow::tr ("Simultaneous FT8/FT4 QSO slots (1 = stock WSJT-Z behavior)"));

  m_maxQsosCombo = new QComboBox (mw);
  m_maxQsosCombo->addItem (QStringLiteral ("1"), 1);
  m_maxQsosCombo->addItem (QStringLiteral ("2"), 2);
  m_maxQsosCombo->addItem (QStringLiteral ("3"), 3);
  m_maxQsosCombo->setCurrentIndex (0);
  m_maxQsosCombo->setMaximumWidth (46);
  m_maxQsosCombo->setToolTip (MainWindow::tr ("Maximum simultaneous FT8/FT4 QSOs (1 = stock)"));

  maxLabel->setContextMenuPolicy (Qt::CustomContextMenu);
  QObject::connect (maxLabel, &QWidget::customContextMenuRequested, mw, [this, maxLabel] (QPoint const& pos) {
    QMenu menu (mw);
    QAction * wrap = menu.addAction (MainWindow::tr ("Wrap Up"));
    wrap->setCheckable (true);
    wrap->setChecked (m_multiQsoSequencer.wrapUpActive ());
    if (menu.exec (maxLabel->mapToGlobal (pos)) == wrap)
      jtverseSetWrapUp (!m_multiQsoSequencer.wrapUpActive ());
  });
  mw->ui->L_Buttons->addWidget (maxLabel);
  mw->ui->L_Buttons->addWidget (m_maxQsosCombo);

  m_multiQsoStrip = new omnijt::MultiQsoSlotStrip (mw);
  QObject::connect (m_multiQsoStrip, &omnijt::MultiQsoSlotStrip::twoToneRequested, mw,
           [this] (bool start) { onTwoToneRequested (start); });
  m_multiQsoStrip->setUseMiles (mw->m_config.miles ());
  mw->ui->gridLayout_15->addWidget (m_multiQsoStrip, 2, 0);

  QObject::connect (m_maxQsosCombo, QOverload<int>::of (&QComboBox::currentIndexChanged), mw,
           [this] (int idx) {
             int n = qBound (1, idx + 1, 3);
             // G4: lowering Max QSOs mid-QSO never drops active slots or cuts TX.
             // Extra slots finish, then close.
             m_multiQsoSequencer.setMaxQsos (n);
             int const displaySlots = std::max (
               n, static_cast<int> (m_multiQsoSequencer.qsoSlots ().size ()));
             if (m_multiQsoStrip)
               {
                 m_multiQsoStrip->setSlotCount (displaySlots);
                 m_multiQsoStrip->updateSlots (m_multiQsoSequencer.qsoSlots ());
               }
             jtverseUpdateCompactLayout ();
             jtverseUpdateTxMarkers ();
             if (n == 1 && !m_multiQsoSequencer.hasActiveSlots ())
               {
                 m_pendingMultiQsoDecodes.clear ();
                 m_pendingMultiStreamTxMsgs.clear ();
                 m_useMultiStreamSentinelThisPeriod = false;
                 m_multiQsoSequencer.reset ();
                 m_mqSession = false;
                 m_mqFirstPassMs = 0;
                 if (m_multiQsoStrip) m_multiQsoStrip->setTxReadout (0, 0.0, -120.0, false);
               }
           });

  m_mqTxTimer.setInterval (10);
  QObject::connect (&m_mqTxTimer, &QTimer::timeout, mw, [this] () { jtversePollMultiTxRetune (); });
  m_multiQsoLogTimer.setInterval (250);
  QObject::connect (&m_multiQsoLogTimer, &QTimer::timeout, mw, [this] () { drainMultiQsoLogQueue (); });
  m_multiQsoLogTimer.start ();
  setupAlpha4 ();
  replayPendingLiveLogFile ();
  // alpha11: keep the compact layout, finishing note and drain state in sync.
  m_jtverseLayoutTimer.setInterval (400);
  QObject::connect (&m_jtverseLayoutTimer, &QTimer::timeout, mw, [this] () {
    jtverseCheckContextChange ();
    jtverseUpdateCompactLayout ();
  });
  m_jtverseLayoutTimer.start ();
  jtverseUpdateCompactLayout ();
  // Startup restores Tx Freq; only later changes count as the user's choice.
  QTimer::singleShot (3000, mw, [this] () { m_clearSpotWatchUser = true; m_clearSpotManualOverride = false; });
}

QString omnijt::MainWindowBridge::pendingLiveLogPath () const
{
  QString const base = QStandardPaths::writableLocation (QStandardPaths::GenericDataLocation);
  if (base.isEmpty ()) return {};
  return base + QStringLiteral ("/JTverse/pending_live_qsos.tsv");
}

void omnijt::MainWindowBridge::replayPendingLiveLogFile ()
{
  QString const pendingPath = pendingLiveLogPath ();
  if (pendingPath.isEmpty () || !QFileInfo::exists (pendingPath)) return;

  refreshMultiQsoLogIndex ();
  // alpha10 review (G10): if the log index could not be read, dedupe is impossible;
  // keep the file for a later start instead of risking duplicate log entries.
  if (!m_mqLogIndexValid) return;
  auto const loaded = omnijt::LogQueue::loadPendingLiveFile (
    pendingPath.toStdString (), m_mqWorkedIndex, 120);
  int replayed = 0;
  for (auto const& q : loaded)
    {
      if (!q.live || q.call.empty ()) continue;
      if (m_multiQsoLogQueue.enqueue (q)) ++replayed;
    }
  // Remove the pending file only after its entries are safely queued in m_multiQsoLogQueue.
  // If the app closes again before replay finishes, closeEvent will re-save any remaining items.
  // Remove the file only if every loaded QSO is queued (a duplicate key already in
  // the queue counts as queued).
  bool allQueued = true;
  for (auto const& q : loaded)
    {
      if (!q.live || q.call.empty ()) continue;
      bool present = false;
      for (auto const& p : m_multiQsoLogQueue.peekPendingLive ())
        if (p.dedupeKey () == q.dedupeKey ()) { present = true; break; }
      if (!present) allQueued = false;
    }
  if (allQueued) QFile::remove (pendingPath);
  else qWarning () << "JTverse G10: pending log file kept; not all QSOs were requeued";
  if (replayed > 0 && m_multiQsoStrip)
    {
      m_multiQsoStrip->setLogQueuePending (
        static_cast<int> (m_multiQsoLogQueue.pending ()), m_totalLiveLogged);
    }
}

namespace {

QString mqPlainCall (QString call)
{
  call = call.trimmed ().toUpper ();
  if (call.startsWith ('<') && call.endsWith ('>')) call = call.mid (1, call.size () - 2);
  return call;
}

QString mqBaseCall (QString call)
{
  call = call.trimmed ().toUpper ();
  if (call.startsWith ('<') && call.endsWith ('>')) call = call.mid (1, call.size () - 2);
  return Radio::base_callsign (call).toUpper ();
}

QString mqAdifField (QString const& rec, QString const& name)
{
  int i = rec.indexOf (QLatin1Char ('<') + name + QLatin1Char (':'), 0, Qt::CaseInsensitive);
  if (i < 0) return QString ();
  int close = rec.indexOf (QLatin1Char ('>'), i);
  if (close < 0) return QString ();
  QString const lenStr = rec.mid (i + name.size () + 2, close - (i + name.size () + 2)).section (QLatin1Char (':'), 0, 0);
  bool ok = false;
  int const len = lenStr.toInt (&ok);
  if (!ok || len < 0) return QString ();
  return rec.mid (close + 1, len).trimmed ();
}

} // namespace

void omnijt::MainWindowBridge::collectMultiQsoDecode (DecodedText const& dt, bool isFiltered)
{
  bool const manualMulti4 = m_multiQsoSequencer.multiQsoPathActive ()
      && (mw->m_mode == "FT8" || mw->m_mode == "FT4") && mw->m_specOp == omnijt::SpecOp::NONE
      && (m_mqSession || m_multiQsoSequencer.hasMultiQsoWork ());
  bool const autoActive4 = mw->ui->cbAutoCQ->isChecked () || mw->ui->cbAutoCall->isChecked () || manualMulti4;
  bool const singleAuto = jtverseSingleAuto ();
  if ((!singleAuto && !m_multiQsoSequencer.multiQsoPathActive ()) || !autoActive4)
    {
      // alpha4: still show the quiet WORKED tag when Max QSOs is 1 or the sequencer is idle.
      omnijt::DecodedInput tagIn;
      QString const mt = dt.messageWords ().join (QLatin1Char (' ')).trimmed ();
      if (!mt.isEmpty () && (mw->m_mode == "FT8" || mw->m_mode == "FT4") && omnijt::parseFt8Message (mt.toStdString (), tagIn))
        {
          jtverseTagWorkedDecode (dt, tagIn);
        }
      return;
    }

  // Extract message text after the fixed decoder columns
  QString msgText = dt.messageWords ().join (QLatin1Char (' ')).trimmed ();
  if (msgText.isEmpty ()) return;

  omnijt::DecodedInput in;
  if (!omnijt::parseFt8Message (msgText.toStdString (), in)) return;

  in.snr = dt.snr ();
  in.freqHz = dt.frequencyOffset ();
  unsigned const secOfDay = dt.timeInSeconds ();
  int const periodSec = (mw->m_mode == "FT4") ? 8 : 15;
  int const parity = (mw->m_mode == "FT4")
                       ? (static_cast<int> ((secOfDay * 2) / 15) % 2)
                       : (static_cast<int> (secOfDay / periodSec) % 2);
  in.periodParity = parity;
  m_lastMultiQsoRxParity = parity;

  QString const fromCall = QString::fromStdString (in.fromCall);
  QString const grid = QString::fromStdString (in.grid);
  QString const myCallUpperForMq = mw->m_config.my_callsign ().trimmed ().toUpper ();

  auto const looked_up = mw->m_logBook.countries ()->lookup (fromCall);
  in.country = looked_up.entity_name.toStdString ();
  in.continent = AD1CCty::continent (looked_up.continent);

  bool callB4 = false, countryB4 = false, gridB4 = false, contB4 = false, cqzB4 = false, ituzB4 = false;
  bool callB4Band = false, countryB4Band = false, gridB4Band = false, contB4Band = false, cqzB4Band = false, ituzB4Band = false;
  mw->m_logBook.match (fromCall, mw->m_mode, grid, looked_up, callB4, countryB4, gridB4, contB4, cqzB4, ituzB4);
  mw->m_logBook.match (fromCall, mw->m_mode, grid, looked_up, callB4Band, countryB4Band, gridB4Band, contB4Band, cqzB4Band, ituzB4Band, mw->m_currentBand);

  in.neededDxcc = !countryB4 && !looked_up.entity_name.isEmpty ();
  in.neededDxccOnBand = !countryB4Band && !looked_up.entity_name.isEmpty ();
  in.newCall = !callB4;
  // Dupe = same call, same band, same mode, same UTC day (imported log).
  // Session QSOs completed today are tracked in memory by the sequencer.
  refreshMultiQsoLogIndex ();
  {
    QString const bandNow = mw->m_currentBand.isEmpty () ? mw->m_config.bands ()->find (mw->m_freqNominal) : mw->m_currentBand;
    QString const today = QDateTime::currentDateTimeUtc ().toString (QStringLiteral ("yyyyMMdd"));
    QString const key = mqPlainCall (fromCall) + QLatin1Char ('|') + bandNow.trimmed ().toUpper ()
        + QLatin1Char ('|') + mw->m_mode.trimmed ().toUpper () + QLatin1Char ('|') + today;
    in.dupeOnBandMode = false;   // alpha4: the dupe window is applied to logLastWorkedUtcSec by the sequencer
    (void) key;
    in.logLastWorkedUtcSec = m_mqWorkedIndex.lastWorked (fromCall.toStdString (), bandNow.toStdString (), mw->m_mode.toStdString ());
  }
  jtverseTagWorkedDecode (dt, in);

  // alpha3 priority enrichment
  bool const knownEntity = !looked_up.entity_name.isEmpty ();
  in.neededCqZone = knownEntity && !cqzB4;
  in.neededItuZone = knownEntity && !ituzB4;
  in.neededContinent = knownEntity && !contB4;
  in.neededGrid = !grid.isEmpty () && !gridB4;
  in.prefix = looked_up.primary_prefix.toUpper ().toStdString ();
  in.addressedToMe = !myCallUpperForMq.isEmpty ()
      && QString::fromStdString (in.toCall).compare (myCallUpperForMq, Qt::CaseInsensitive) == 0;
  in.lotwUser = mw->m_config.lotw_users ().user (fromCall);
  refreshMultiQsoLogIndex ();
  if (!looked_up.primary_prefix.isEmpty ())
    {
      in.neededPrefix = !m_mqWorkedPrefixes.contains (looked_up.primary_prefix.toUpper ());
    }
  if (looked_up.entity_name == QStringLiteral ("United States"))
    {
      QString const st = jtverseStateForCall (mqBaseCall (fromCall));
      in.state = st.toStdString ();
      in.neededState = !st.isEmpty () && !m_mqWorkedStates.contains (st);
    }

  if (!grid.isEmpty () && !mw->m_config.my_grid ().isEmpty ())
    {
      double utch = 0.0;
      int nAz = 0, nEl = 0, nDmiles = 0, nDkm = 0, nHotAz = 0, nHotABetter = 0;
      QByteArray myG = (mw->m_config.my_grid () + "      ").left (6).toLatin1 ();
      QByteArray hisG = (grid + "      ").left (6).toLatin1 ();
      azdist_ (myG.data (), hisG.data (), &utch, &nAz, &nEl, &nDmiles, &nDkm, &nHotAz, &nHotABetter, 6, 6);
      if (nDkm > 0) in.distanceKm = static_cast<double> (nDkm);
    }

  if (singleAuto)
    {
      m_singleDecodeLines.push_back (dt.string ());
      m_singleDecodeFiltered.push_back (isFiltered);
    }
  m_pendingMultiQsoDecodes.push_back (std::move (in));
}

void omnijt::MainWindowBridge::runMultiQsoPeriod ()
{
  jtverseCheckContextChange ();
  // alpha10 review (G4): after lowering to 1, keep running the multi-QSO path
  // while slots above the new limit are still draining.
  if (!m_multiQsoSequencer.multiQsoPathActive ())
    {
      jtverseRunSingleAuto ();
      return;
    }
  m_singleDecodeLines.clear ();
  m_singleDecodeFiltered.clear ();
  if (mw->m_mode != "FT8" && mw->m_mode != "FT4") return;

  bool const autoCq = mw->ui->cbAutoCQ->isChecked ();
  bool const autoCall = mw->ui->cbAutoCall->isChecked ();
  bool const manualMulti = !autoCq && !autoCall;
  if (manualMulti)
    {
      if (mw->m_specOp != omnijt::SpecOp::NONE || (!m_mqSession && !m_multiQsoSequencer.hasMultiQsoWork ())) return;
    }
  if (manualMulti) m_wrapUpHold = false;   // H3: operator started a manual multi-QSO session
  else if (jtverseWrapUpHoldActive ()) return;   // H3: Wrap Up finished; wait for Enable Tx
  m_mqSession = true;
  m_multiQsoSequencer.setOperatorManual (manualMulti);

  // FT8 MTD finishes an early and a final decode for the same receive period.
  // Only the first pass may release logged slots or count another attempt.
  qint64 const passMs = QDateTime::currentMSecsSinceEpoch ();
  qint64 const passWindow = (mw->m_mode == "FT4") ? 5000 : 10000;
  bool const latePass = !mw->m_diskData && m_mqFirstPassMs > 0
      && passMs >= m_mqFirstPassMs && passMs - m_mqFirstPassMs < passWindow;
  if (!latePass) m_mqFirstPassMs = passMs;

  QString const myCall = mw->m_config.my_callsign ().trimmed ();
  QString const myGrid = mw->m_config.my_grid ().trimmed ();
  auto const myCty = mw->m_logBook.countries ()->lookup (myCall);
  std::string const myCont = AD1CCty::continent (myCty.continent);
  std::string const myCountry = myCty.entity_name.isEmpty () ? "United States" : myCty.entity_name.toStdString ();
  m_multiQsoSequencer.setMyStation (myCall.toStdString (), myGrid.toStdString (), myCont, myCountry);

  bool const huntMode = autoCall && !autoCq;
  m_multiQsoSequencer.setMode (huntMode ? omnijt::SequencerMode::Hunt : omnijt::SequencerMode::Run);

  std::vector<omnijt::DecodedInput> feed = std::move (m_pendingMultiQsoDecodes);
  m_pendingMultiQsoDecodes.clear ();

  // AvoidPileups: for each CQ station, count other stations calling it this period.
  {
    std::map<std::string, std::set<std::string>> callersOf;
    for (auto const& d : feed)
      {
        if (d.kind == omnijt::MessageKind::CQ || d.toCall.empty () || d.toCall == "CQ") continue;
        if (d.fromCall.empty () || d.fromCall == d.toCall) continue;
        callersOf[d.toCall].insert (d.fromCall);
      }
    for (auto& d : feed)
      {
        auto it = callersOf.find (d.fromCall);
        if (it != callersOf.end ())
          {
            int n = static_cast<int> (it->second.size ());
            if (it->second.count (myCall.toUpper ().toStdString ())) --n;
            d.pileupCount = std::max (0, n);
          }
      }
  }

  int64_t const nowSec = QDateTime::currentSecsSinceEpoch ();
  QString const band = mw->m_currentBand.isEmpty () ? mw->m_config.bands ()->find (mw->m_freqNominal) : mw->m_currentBand;

  QElapsedTimer seqTimer;
  seqTimer.start ();
  int rxParityNow = m_lastMultiQsoRxParity;
  if (mw->m_dateTimeSeqStart.isValid () && !mw->m_diskData && feed.empty ())
    {
      // No new decodes in this pass: use the receive period being decoded.
      qint64 const msDay = ((nowSec % 86400) * 1000)
          + QDateTime::currentDateTimeUtc ().time ().msec ();
      double const per = (mw->m_mode == "FT4") ? 7500.0 : 15000.0;
      long long const ending = static_cast<long long> (std::floor ((msDay + per / 2.0) / per));
      rxParityNow = static_cast<int> ((ending + 1) % 2);
    }
  auto res = latePass
    ? m_multiQsoSequencer.processLateDecode (feed, rxParityNow, nowSec, band.toStdString (), mw->m_mode.toStdString ())
    : m_multiQsoSequencer.processPeriod (feed, rxParityNow, nowSec, band.toStdString (), mw->m_mode.toStdString ());
  {
    std::string const myCall = mw->m_config.my_callsign ().trimmed ().toUpper ().toStdString ();
    // M1: FT8 MTD can deliver the same decode on the early and the final pass.
    // Count each (period, message) once per receive cycle, otherwise the copy
    // that arrives after our next TX started looks like a repeat and falsely
    // escalates the partner to the +/-3 dB cap.
    m_reportComp.setLateBaseline (latePass && m_mqTx.active);
    std::string const rxTag = std::to_string (rxParityNow) + "|" + band.toStdString () + "|" + mw->m_mode.toStdString ();
    if (!latePass && rxTag != m_reportCompSeenTag)
      {
        m_reportCompSeen.clear ();
        m_reportCompSeenTag = rxTag;
      }
    if (!latePass && m_reportCompSeenTag.empty ()) m_reportCompSeenTag = rxTag;
    for (auto const& d : feed)
      {
        std::string const key = d.rawMessage + "|" + d.fromCall + "|" + d.toCall + "|" + d.report + "|" + std::to_string (static_cast<int> (d.kind));
        if (!m_reportCompSeen.insert (key).second) continue;
        m_reportComp.noteDecode (d, myCall);
      }
    m_reportComp.setLateBaseline (false);
    for (auto const& ce : m_reportComp.takeEvents ())
      {
        omnijt::SequencerEvent e;
        e.type = "report-comp";
        e.slot = -1;
        e.call = ce.call;
        e.maxQsos = m_multiQsoSequencer.effectiveMaxQsos ();
        e.parity = rxParityNow > 0 ? "odd" : "even";
        e.mode = mw->m_mode.toStdString ();
        e.band = band.toStdString ();
        e.reason = ce.reason;
        e.message = ce.detail;
        omnijt::Diag::event (e);
      }
  }
  double const seqMs = static_cast<double> (seqTimer.nsecsElapsed ()) * 1e-6;
  double const decodeMs = m_diagDecodeTimer.isValid () ? static_cast<double> (m_diagDecodeTimer.elapsed ()) : 0.0;

  int const maxQsos = m_multiQsoSequencer.effectiveMaxQsos ();
  double const periodSec = (mw->m_mode == "FT4") ? 7.5 : 15.0;
  omnijt::Diag::instance ().addActivePeriodTime (maxQsos, periodSec);

  jtverseEnqueueCompleted (res.completed);

  // Collect sequencer TX messages (capped to min(maxQsos, 3)) for the upcoming TX period.
  // Only queue slots whose txParity matches the upcoming TX cycle so we never QRM a partner's RX/TX cycle.
  std::vector<std::string> txMsgs;
  int const cap = std::min (maxQsos, omnijt::MultiStreamTx::kMaxStreams);
  int const upcomingTxParity = (rxParityNow == 0) ? 1 : 0;
  for (auto const& s : res.qsoSlots)
    {
      if (!s.paused && s.txParity == upcomingTxParity && !s.nextTxMessage.empty () && static_cast<int> (txMsgs.size ()) < cap)
        {
          txMsgs.push_back (s.nextTxMessage);
        }
    }
  if (txMsgs.empty () && !res.cqMessage.empty () && !m_multiQsoSequencer.hasActiveSlots ())   // M4
    {
      txMsgs.push_back (res.cqMessage);
    }
  // alpha7: dummy-load stream selector caps the streams for this period.
  if (dummyLoadPathActive ())
    {
      int const keep = dummyLoadStreamCap (static_cast<int> (txMsgs.size ()));
      if (keep < static_cast<int> (txMsgs.size ())) txMsgs.resize (static_cast<std::size_t> (std::max (0, keep)));
    }
  m_pendingMultiStreamTxMsgs = txMsgs;
  jtverseRememberPendingSlots ();
  jtverseSyncMultiUi (false);
  if (latePass && m_mqTx.active && m_useMultiStreamSentinelThisPeriod && !txMsgs.empty () && txMsgs != m_mqTx.messages)
    {
      jtverseRefreshActiveMultiTx (txMsgs);
    }
  else if (latePass && m_mqTx.active && m_useMultiStreamSentinelThisPeriod && txMsgs.empty ()
           && !m_mqTx.messages.empty ())
    {
      jtverseStopActiveMultiTxIfNothingLeft ();   // M3
    }

  bool guardTrip = false;
  int clipped = 0;
  if (!txMsgs.empty ())
    {
      bool const txAllowed = (m_txGate.evaluate (maxQsos) == omnijt::TxGateDecision::AllowMultiStream);
      if (txAllowed)
        {
          // G7: when multi-stream TX will generate the full waveform in
          // prepareMultiStreamTxWaveform(), compute the readout cheaply here
          // instead of generating the waveform twice per period.
          double const targetPeakDbfs = std::min (m_multiStreamTargetPeakDbfs, -1.0);
          double const perStreamDb = -20.0 * std::log10 (static_cast<double> (std::max (1, maxQsos)));
          if (m_multiQsoStrip)
            {
              m_multiQsoStrip->setTxReadout (
                static_cast<int> (txMsgs.size ()), perStreamDb, targetPeakDbfs, true);
            }
        }
      else
        {
          omnijt::TxMode const txMode = (mw->m_mode == "FT4") ? omnijt::TxMode::FT4 : omnijt::TxMode::FT8;
          int const txFreq = mw->ui->TxFreqSpinBox->value ();
          double const baseFreq = static_cast<double> (txFreq - pendingXIT (txFreq));
          auto const offsets = omnijt::MultiStreamTx::defaultClusterOffsets (
            baseFreq, static_cast<int> (txMsgs.size ()), txMode);
          std::vector<omnijt::StreamSpec> specs;
          specs.reserve (txMsgs.size ());
          for (std::size_t i = 0; i < txMsgs.size (); ++i)
            {
              specs.push_back ({ txMsgs[i], offsets[i] });
            }
          omnijt::MultiStreamTxConfig txcfg;
          txcfg.mode = txMode;
          txcfg.maxQsos = maxQsos;
          txcfg.targetPeakDbfs = std::min (m_multiStreamTargetPeakDbfs, -1.0);
          txcfg.txUnlockSetting = m_txGate.dummyLoadTestMode;
          auto txRes = omnijt::MultiStreamTx::generate (specs, txcfg);
          guardTrip = txRes.guardTripped;
          clipped = txRes.clippedSamples;
          omnijt::Diag::instance ().recordTxWav (txRes, mw->m_mode.toStdString (), band.toStdString (), true, false);
          if (m_multiQsoStrip && txRes.ok)
            {
              m_multiQsoStrip->setTxReadout (txRes.numStreams, txRes.perStreamPowerRelSingleDb, txRes.peakDbfs, true);
            }
        }
    }

  omnijt::HealthSample hs;
  hs.decodeMs = decodeMs;
  hs.sequenceMs = seqMs;
  hs.audioGuardTrip = guardTrip;
  hs.clippedSamples = clipped;
  hs.maxQsos = maxQsos;
  hs.activeSlots = static_cast<int> (txMsgs.size ());
  omnijt::Diag::instance ().recordHealth (hs);

  if (m_multiQsoStrip)
    {
      int const displaySlots = std::max (
        m_multiQsoSequencer.maxQsos (), static_cast<int> (res.qsoSlots.size ()));
      if (m_multiQsoStrip->slotCount () != displaySlots)
        {
          m_multiQsoStrip->setSlotCount (displaySlots);
          jtverseUpdateCompactLayout ();
        }
      m_multiQsoStrip->setUseMiles (mw->m_config.miles ());
      m_multiQsoStrip->setLogQueuePending (static_cast<int> (m_multiQsoLogQueue.pending ()), m_totalLiveLogged);
      m_multiQsoStrip->updateSlots (res.qsoSlots, res.cqMessage);
      refreshAlpha4Next ();
    }
  for (auto const& notice : res.callerBumpNotices)
    {
      jtverseAlert (2, QStringLiteral ("Caller: %1").arg (QString::fromStdString (notice)));
    }
    jtverseAddReleased (res);
  if (res.wrapUpDone)
    {
      jtverseFinishWrapUp ();
    }
  if (manualMulti && !mw->m_transmitting && txMsgs.empty () && !m_multiQsoSequencer.hasMultiQsoWork ())
    {
      // All manual multi-QSO contacts are done. Don't fall back to an old stock message.
      if (mw->m_auto) mw->auto_tx_mode (false);
      m_mqSession = false;
      m_pendingMultiQsoDecodes.clear ();
    }
}

void omnijt::MainWindowBridge::setupDiagnosticsUi ()
{
  if (!mw->ui->menuFile) return;
  // alpha3: all diagnostics settings live on Settings > JTverse. This menu is
  // only a shortcut to that tab plus the folder and prune actions.
  auto * diagMenu = new QMenu (MainWindow::tr ("Diagnostics"), mw);
  mw->ui->menuFile->insertMenu (mw->ui->actionExit, diagMenu);

  auto * actSettings = diagMenu->addAction (MainWindow::tr ("JTverse settings (diagnostics)..."));
  actSettings->setToolTip (MainWindow::tr ("Open Settings on the JTverse tab, where the diagnostics options are."));
  QObject::connect (actSettings, &QAction::triggered, mw, [this] () { openJtverseSettingsTab (); });

  diagMenu->addSeparator ();
  auto * actOpen = diagMenu->addAction (MainWindow::tr ("Open diagnostics folder..."));
  QObject::connect (actOpen, &QAction::triggered, mw, [] () {
    QString const dir = QString::fromStdString (omnijt::Diag::instance ().baseDir ());
    if (!dir.isEmpty ())
      {
        QDir ().mkpath (dir);
        QDesktopServices::openUrl (QUrl::fromLocalFile (dir));
      }
  });

  auto * actPrune = diagMenu->addAction (MainWindow::tr ("Prune old diagnostics now"));
  QObject::connect (actPrune, &QAction::triggered, mw, [] () {
    omnijt::Diag::instance ().prune ();
  });
}

void omnijt::MainWindowBridge::drainMultiQsoLogQueue ()
{
  jtverseUpdateMultiTxIndicator ();
  if (m_multiQsoLogQueue.pending () == 0) return;
  int64_t const nowMs = QDateTime::currentMSecsSinceEpoch ();
  omnijt::CompletedQso q;
  auto const* waitingLog = m_multiQsoLogQueue.front ();
  // Keep the entry queued while another logging dialog is open.
  if (waitingLog && waitingLog->live && (!mw->m_logDlg || !mw->m_logDlg->isHidden ())) return;
  if (!m_multiQsoLogQueue.pollReady (nowMs, q)) return;
  if (q.live)
    {
      jtverseWriteLiveMultiLog (q);
      ++m_totalLiveLogged;
    }
  if (m_multiQsoStrip)
    m_multiQsoStrip->setLogQueuePending (static_cast<int> (m_multiQsoLogQueue.pending ()), m_totalLiveLogged);
}

// ============================================================================
// JTverse settings tab (alpha3) (GPL-3, derived from WSJT-X/WSJT-Z)
// ============================================================================


QString omnijt::MainWindowBridge::jtverseStateForCall (QString const& call)
{
  // Same named connection as stateLookup (), so the default SQLite connection
  // used by the contest log is left alone.
  static QString const kConnName = QStringLiteral ("usstate");
  QSqlDatabase db;
  if (QSqlDatabase::contains (kConnName))
    {
      db = QSqlDatabase::database (kConnName);
    }
  else
    {
      QString const path = mw->m_config.data_dir ().absoluteFilePath (QStringLiteral ("USState.db"));
      if (!QFileInfo::exists (path))
        {
          m_mqStateDbAvailable = false;
          return QString ();
        }
      db = QSqlDatabase::addDatabase (QStringLiteral ("QSQLITE"), kConnName);
      db.setDatabaseName (path);
      if (!db.open ())
        {
          m_mqStateDbAvailable = false;
          return QString ();
        }
    }
  if (!db.isOpen ())
    {
      m_mqStateDbAvailable = false;
      return QString ();
    }
  m_mqStateDbAvailable = true;
  QSqlQuery q (db);
  q.prepare (QStringLiteral ("SELECT state FROM USState WHERE call = (:call)"));
  q.bindValue (QStringLiteral (":call"), call);
  if (q.exec () && q.next ()) return q.value (0).toString ().trimmed ().toUpper ();
  return QString ();
}

void omnijt::MainWindowBridge::indexMultiQsoAdifRecord (QString const& rec)
{
  QString const call = mqAdifField (rec, QStringLiteral ("call")).toUpper ();
  if (call.isEmpty ()) return;
  auto const cty = mw->m_logBook.countries ()->lookup (call);
  if (!cty.primary_prefix.isEmpty ()) m_mqWorkedPrefixes.insert (cty.primary_prefix.toUpper ());
  QString state = mqAdifField (rec, QStringLiteral ("state")).toUpper ();
  if (cty.entity_name == QStringLiteral ("United States"))
    {
      if (state.isEmpty ()) state = jtverseStateForCall (mqBaseCall (call));
      if (!state.isEmpty ()) m_mqWorkedStates.insert (state);
    }
  {
    // alpha4: latest worked time per base call, band and mode (qso_date + time_off/time_on).
    QString const dOn = mqAdifField (rec, QStringLiteral ("qso_date"));
    QString const tOn = mqAdifField (rec, QStringLiteral ("time_on"));
    QString t = mqAdifField (rec, QStringLiteral ("time_off"));
    QString dOff = mqAdifField (rec, QStringLiteral ("qso_date_off"));
    if (t.isEmpty ()) { t = tOn; dOff = dOn; }
    else if (dOff.isEmpty ())
      {
        dOff = dOn;
        // time_off before time_on means the QSO ran past 0000 UTC.
        if (!tOn.isEmpty () && t.left (4) < tOn.left (4))
          {
            QDate const dd = QDate::fromString (dOn, QStringLiteral ("yyyyMMdd"));
            if (dd.isValid ()) dOff = dd.addDays (1).toString (QStringLiteral ("yyyyMMdd"));
          }
      }
    int64_t const when = omnijt::adifUtc (dOff.toStdString (), t.toStdString ());
    if (when >= 0)
      {
        // FT4 (and other MFSK modes) are written as MODE=MFSK, SUBMODE=FT4.
        QString loggedMode = mqAdifField (rec, QStringLiteral ("mode"));
        if (loggedMode.compare (QStringLiteral ("MFSK"), Qt::CaseInsensitive) == 0)
          {
            QString const sub = mqAdifField (rec, QStringLiteral ("submode"));
            if (!sub.isEmpty ()) loggedMode = sub;
          }
        m_mqWorkedIndex.note (call.toStdString (), mqAdifField (rec, QStringLiteral ("band")).toStdString (),
                              loggedMode.toStdString (), when);
      }
  }
  QString const day = mqAdifField (rec, QStringLiteral ("qso_date"));
  QString const band = mqAdifField (rec, QStringLiteral ("band")).toUpper ();
  QString const mode = mqAdifField (rec, QStringLiteral ("mode")).toUpper ();
  if (day.size () == 8)
    {
      m_mqWorkedToday.insert (mqPlainCall (call) + QLatin1Char ('|') + band.trimmed ()
                              + QLatin1Char ('|') + mode.trimmed () + QLatin1Char ('|') + day);
    }
}

void omnijt::MainWindowBridge::refreshMultiQsoLogIndex ()
{
  QFileInfo const fi (mw->m_logBook.path ());
  QDateTime const stamp = fi.exists () ? fi.lastModified () : QDateTime ();
  if (m_mqLogIndexValid && stamp == m_mqLogIndexStamp) return;
  m_mqWorkedPrefixes.clear ();
  m_mqWorkedStates.clear ();
  m_mqWorkedToday.clear ();
  m_mqWorkedIndex.clear ();
  QFile f (mw->m_logBook.path ());
  if (f.open (QIODevice::ReadOnly | QIODevice::Text))
    {
      QString const all = QString::fromLatin1 (f.readAll ());
      QStringList const recs = all.split (QStringLiteral ("<eor>"), Qt::SkipEmptyParts, Qt::CaseInsensitive);
      for (auto const& rec : recs)
        {
          indexMultiQsoAdifRecord (rec);
        }
    }
  m_mqLogIndexStamp = stamp;
  // alpha10 review (G10): an existing log that cannot be read leaves the index unusable for dedupe.
  m_mqLogIndexValid = f.isOpen () || !fi.exists ();
}

void omnijt::MainWindowBridge::setupJtverseSettingsTab ()
{
  auto * dlg = qobject_cast<QDialog *> (mw->m_config.dialog_widget ());
  if (!dlg || m_jtverseTab) return;
  auto * tabs = dlg->findChild<QTabWidget *> (QStringLiteral ("configuration_tabs"));
  if (!tabs) return;

  m_jtverseTab = new omnijt::JtverseSettingsTab (tabs);
  int const idx = tabs->addTab (m_jtverseTab, MainWindow::tr ("JTverse"));
  tabs->setTabToolTip (idx, MainWindow::tr ("Settings that exist only in JTverse: multi-QSO, priorities, log handoff and diagnostics."));

  QObject::connect (m_jtverseTab, &omnijt::JtverseSettingsTab::openDiagnosticsFolderRequested, mw, [] () {
    QString const dir = QString::fromStdString (omnijt::Diag::instance ().baseDir ());
    if (!dir.isEmpty ())
      {
        QDir ().mkpath (dir);
        QDesktopServices::openUrl (QUrl::fromLocalFile (dir));
      }
  });

  QObject::connect (dlg, &QDialog::accepted, mw, [this] () { applyJtverseSettingsTab (); });
  dlg->installEventFilter (mw);

  // Sequencer decisions -> diagnostics event log (callback keeps the sequencer Qt-free).
  m_multiQsoSequencer.setEventCallback ([this] (omnijt::SequencerEventInfo const& ev) {
    omnijt::SequencerEvent e;
    e.type = ev.type;
    e.slot = ev.slot;
    e.maxQsos = m_multiQsoSequencer.maxQsos ();
    e.parity = ev.txParity ? "odd" : "even";
    e.mode = mw->m_mode.toStdString ();
    e.band = mw->m_currentBand.toStdString ();
    e.call = ev.call;
    e.score = ev.score;
    e.reason = ev.reason;
    e.message = ev.message;
    e.retries = ev.retries;
    omnijt::Diag::event (e);

    // Single-QSO automation is diagnostics-only: no new UI.
    if (m_multiQsoSequencer.maxQsos () <= 1 && ev.reason.find ("single QSO: ") == 0) return;

    // alpha4: alert area
    QString const call = QString::fromStdString (ev.call);
    QString const other = QString::fromStdString (ev.other);
    if (ev.type == "bump") jtverseAlert (1, QStringLiteral ("%1 bumped %2").arg (call, other));
    else if (ev.type == "complete") jtverseAlert (0, QStringLiteral ("Logged: %1").arg (call));
    else if (ev.type == "abandon") jtverseAlert (1, QStringLiteral ("Dropped: %1, %2").arg (call, QString::fromStdString (ev.reason)));
    else if (ev.type == "pick") jtverseAlert (0, QStringLiteral ("Picked: %1").arg (call));
    else if (ev.type == "promoted") jtverseAlert (0, QStringLiteral ("Next: %1 moved into slot %2").arg (call).arg (ev.slot + 1));
    else if (ev.type == "drop") jtverseAlert (0, QStringLiteral ("Dropped: %1 by operator").arg (call));
    else if (ev.type == "pause") jtverseAlert (0, QStringLiteral ("Paused: %1").arg (call));
    else if (ev.type == "resume") jtverseAlert (0, QStringLiteral ("Resumed: %1").arg (call));
  });

  loadJtverseSettingsTab ();
}

void omnijt::MainWindowBridge::loadJtverseSettingsTab ()
{
  if (!m_jtverseTab) return;
  omnijt::JtverseSettingsValues v;
  v.maxQsos = m_multiQsoSequencer.maxQsos ();
  v.priority = m_multiQsoSequencer.priorityConfig ();
  v.diag = m_diagConfig;
  v.dupeWindowDays = m_multiQsoSequencer.dupeWindowDays ();
  v.abandonCooldownMin = m_multiQsoSequencer.abandonCooldownMinutes ();
  v.slot3WhenNeeded = m_slot3WhenNeeded;
  v.reportCompensation = m_reportCompensation;
  v.showRecent = m_showRecent;
  v.clearSpot = m_clearSpotEnabled;
  v.recentCount = m_recentCount;
  v.dummyLoadTestMode = m_txGate.dummyLoadTestMode;
  v.clipFallbackActive = m_txGate.clipFallbackActive;
  v.benchStreamSelector = m_benchStreamSelector;

  // Probe state data availability before building the rule list.
  jtverseStateForCall (QStringLiteral ("K5PO"));
  m_jtverseTab->setStateDataAvailable (m_mqStateDbAvailable);
  m_jtverseTab->setValues (v);
  m_jtverseTab->setDiagnosticsFolder (QString::fromStdString (omnijt::Diag::instance ().baseDir ()));

  QFileInfo const fi (mw->m_logBook.path ());
  if (fi.exists () && fi.size () > 0)
    {
      QFile f (fi.absoluteFilePath ());
      int n = 0;
      if (f.open (QIODevice::ReadOnly | QIODevice::Text))
        {
          n = QString::fromLatin1 (f.readAll ()).count (QStringLiteral ("<eor>"), Qt::CaseInsensitive);
        }
      m_jtverseTab->setLogStatus (MainWindow::tr ("Log: %1 QSOs in %2, last updated %3")
                                  .arg (n)
                                  .arg (QDir::toNativeSeparators (fi.absoluteFilePath ()))
                                  .arg (fi.lastModified ().toString (QStringLiteral ("yyyy-MM-dd HH:mm"))));
    }
  else
    {
      m_jtverseTab->setLogStatus (MainWindow::tr ("Log: no worked-before log found yet (%1). Import your log before relying on priorities.")
                                  .arg (QDir::toNativeSeparators (fi.absoluteFilePath ())));
    }
}

void omnijt::MainWindowBridge::applyJtverseSettingsTab ()
{
  if (!m_jtverseTab) return;
  auto const v = m_jtverseTab->values ();

  m_multiQsoSequencer.setPriorityConfig (v.priority);
  m_multiQsoSequencer.setDupeWindowDays (v.dupeWindowDays);
  m_multiQsoSequencer.setAbandonCooldownMinutes (v.abandonCooldownMin);
  m_slot3WhenNeeded = v.slot3WhenNeeded;
  m_reportCompensation = v.reportCompensation;
  m_reportComp.setEnabled (m_reportCompensation);
  m_showRecent = v.showRecent;
  m_clearSpotEnabled = v.clearSpot;
  m_recentCount = qBound (3, v.recentCount, 6);
  applyAlpha4DisplaySettings ();

  m_benchStreamSelector = omnijt::clampStreamSelector (v.benchStreamSelector);
  bool const wantDummy = v.dummyLoadTestMode && !m_txGate.clipFallbackActive;
  if (wantDummy != m_txGate.dummyLoadTestMode)
    {
      setDummyLoadMode (wantDummy, QStringLiteral ("switched off in Settings"));
    }
  else
    {
      refreshBenchUi ();
    }

  int const n = qBound (1, v.maxQsos, 3);
  if (m_maxQsosCombo && m_maxQsosCombo->currentIndex () != n - 1)
    {
      m_maxQsosCombo->setCurrentIndex (n - 1);   // combo handler updates sequencer and strip
    }
  else
    {
      m_multiQsoSequencer.setMaxQsos (n);
      int const displaySlots = std::max (
        n, static_cast<int> (m_multiQsoSequencer.qsoSlots ().size ()));
      if (m_multiQsoStrip) m_multiQsoStrip->setSlotCount (displaySlots);
      jtverseUpdateCompactLayout ();
    }

  // Review fix: RX WAV recording follows Diagnostics enabled AND Save RX WAV.
  bool const hadSaveRxWav = m_diagConfig.enabled && m_diagConfig.saveRxWav;
  bool const wantSaveRxWav = v.diag.enabled && v.diag.saveRxWav;
  m_diagConfig = v.diag;
  omnijt::Diag::instance ().setConfig (m_diagConfig);
  if (hadSaveRxWav != wantSaveRxWav)
    {
      if (wantSaveRxWav && mw->ui->actionSave_all) mw->ui->actionSave_all->trigger ();
      else if (!wantSaveRxWav && mw->ui->actionNone) mw->ui->actionNone->trigger ();
    }

  if (mw->m_settings)
    {
      saveJtverseSettings ();
      mw->m_settings->sync ();
    }
}

void omnijt::MainWindowBridge::openJtverseSettingsTab ()
{
  auto * dlg = qobject_cast<QDialog *> (mw->m_config.dialog_widget ());
  auto * tabs = dlg ? dlg->findChild<QTabWidget *> (QStringLiteral ("configuration_tabs")) : nullptr;
  if (tabs && m_jtverseTab)
    {
      int const idx = tabs->indexOf (m_jtverseTab);
      if (idx >= 0) tabs->setCurrentIndex (idx);
    }
  mw->on_actionSettings_triggered ();
}

void omnijt::MainWindowBridge::updateJtverseWindowTitle ()
{
  QString omniTitle = QStringLiteral (OMNIJT_APP_NAME) + " v" + QStringLiteral (OMNIJT_VERSION)
                    + " (WSJT-Z " + QStringLiteral (VERSION_Z) + ")";
#if OMNIJT_RX_ONLY
  omniTitle += " [RX-only test build]";
#else
  omniTitle += " [TX test build]";
  if (m_txGate.dummyLoadTestMode)
    {
      omniTitle += " [DUMMY LOAD TEST MODE]";
    }
#endif
  mw->setWindowTitle (omniTitle);
}

void omnijt::MainWindowBridge::notifyTxBlockedByGate (omnijt::TxGateDecision decision)
{
  qint64 const nowSec = QDateTime::currentSecsSinceEpoch ();
  qint64 const periodSec = (mw->m_mode == "FT4") ? 7 : 15;
  qint64 const bucket = nowSec / std::max<qint64> (1, periodSec);
  if (bucket == m_lastTxBlockedAlertBucket) return;
  m_lastTxBlockedAlertBucket = bucket;

  QString const msg = (decision == omnijt::TxGateDecision::BlockedClipFallback)
    ? QStringLiteral ("TX: clip fallback active. Set Max QSOs to 1 to operate.")
    : QStringLiteral ("TX: multi-stream unavailable (RX-only build, TCI audio, or more than 3 streams). Set Max QSOs to 1 to operate.");
  jtverseAlert (2, msg);
  mw->statusBar ()->showMessage (msg, 8000);
}

bool omnijt::MainWindowBridge::prepareMultiStreamTxWaveform ()
{
  jtverseCheckContextChange ();
  qint64 const nowSec = QDateTime::currentSecsSinceEpoch ();
  qint64 const periodSec = (mw->m_mode == "FT4") ? 7 : 15;
  qint64 const bucket = nowSec / std::max<qint64> (1, periodSec);
  if (bucket == m_lastTxPrepareFailBucket) return false;

  int const maxQsos = std::min (m_multiQsoSequencer.effectiveMaxQsos (), omnijt::MultiStreamTx::kMaxStreams);
  // alpha7: in dummy-load mode the multi-stream path is used for any Max QSOs,
  // so selector = 1 gives the single-stream baseline through the same path.
  if (m_twoToneActive || mw->m_tune || !multiStreamPathActive ()
      || (maxQsos > 1 && m_txGate.evaluate (maxQsos) != omnijt::TxGateDecision::AllowMultiStream))
    {
      m_lastTxPrepareFailBucket = bucket;
      return false;
    }

  std::vector<std::string> txMsgs;
  std::vector<int> txSlots;
  for (std::size_t pi = 0; pi < m_pendingMultiStreamTxMsgs.size (); ++pi)
    {
      auto const& m = m_pendingMultiStreamTxMsgs[pi];
      if (!m.empty () && static_cast<int> (txMsgs.size ()) < maxQsos)
        {
          txMsgs.push_back (m);
          txSlots.push_back (pi < m_mqPendingSlots.size () ? m_mqPendingSlots[pi] : 0);
        }
    }
  if (txMsgs.empty () && !jtverseMultiOwns ())
    {
      QString fallback;
      if (mw->m_ntx == 1) fallback = mw->ui->tx1->text ();
      else if (mw->m_ntx == 2) fallback = mw->ui->tx2->text ();
      else if (mw->m_ntx == 3) fallback = mw->ui->tx3->text ();
      else if (mw->m_ntx == 4) fallback = mw->ui->tx4->text ();
      else if (mw->m_ntx == 5) fallback = mw->ui->tx5->currentText ();
      else fallback = mw->ui->tx6->text ();
      fallback = fallback.trimmed ();
      if (!fallback.isEmpty ()) txMsgs.push_back (fallback.toStdString ());
    }
  if (txMsgs.empty ())
    {
      return false;
    }
  // alpha7: stream-count selector. Keep the first min(selector, Max QSOs, active) messages.
  if (m_txGate.dummyLoadTestMode)
  {
    int const keep = dummyLoadStreamCap (static_cast<int> (txMsgs.size ()));
    if (keep < static_cast<int> (txMsgs.size ())) txMsgs.resize (static_cast<std::size_t> (std::max (0, keep)));
    if (txMsgs.empty ()) return false;
  }

  // tweaks: slot 3 only when needed. Decided here, once per our TX period,
  // from the QSOs actually selected for this waveform.
  int slot3Divisor = 0;
  {
    int const removed = m_slot3Level.prepare (
      m_slot3WhenNeeded, maxQsos, txMsgs, m_multiQsoSequencer.qsoSlots (),
      m_multiQsoSequencer.maxTries (), !m_txGate.dummyLoadTestMode);
    if (removed >= 0 && removed < static_cast<int> (txSlots.size ()))
      txSlots.erase (txSlots.begin () + removed);
    slot3Divisor = m_slot3Level.divisor ();
  }

  omnijt::TxMode const txMode = (mw->m_mode == "FT4") ? omnijt::TxMode::FT4 : omnijt::TxMode::FT8;
  int const txFreq = mw->ui->TxFreqSpinBox->value ();
  double const baseFreq = static_cast<double> (txFreq - pendingXIT (txFreq));
  auto const offsets = omnijt::MultiStreamTx::defaultClusterOffsets (
    baseFreq, static_cast<int> (txMsgs.size ()), txMode);

  std::vector<omnijt::StreamSpec> specs;
  specs.reserve (txMsgs.size ());
  for (std::size_t i = 0; i < txMsgs.size (); ++i)
    {
      specs.push_back ({ txMsgs[i], offsets[i] });
    }

  omnijt::MultiStreamTxConfig txcfg;
  txcfg.mode = txMode;
  txcfg.maxQsos = maxQsos;
  txcfg.targetPeakDbfs = std::min (m_multiStreamTargetPeakDbfs, -1.0);
  txcfg.txUnlockSetting = m_txGate.dummyLoadTestMode
    || m_txGate.evaluate (maxQsos) == omnijt::TxGateDecision::AllowMultiStream;
  // Stored in m_mqTx.cfg so late swaps reuse the same level.
  {
    txcfg.levelDivisor = slot3Divisor;
    if (m_slot3WhenNeeded && maxQsos == 3 && m_multiQsoStrip)
      {
        m_multiQsoStrip->setTxReadout (static_cast<int> (txMsgs.size ()),
          -20.0 * std::log10 (static_cast<double> (txcfg.levelDivisor)),
          std::min (m_multiStreamTargetPeakDbfs, -1.0), true);
      }
  }

  {
    auto const comp = m_reportComp.decide (m_reportCompensation, txMsgs, txSlots);
    txcfg.streamScales = comp.scale;
    m_reportComp.beginTxPeriod ();   // M1
    m_reportComp.noteTransmitted (txMsgs, comp.scale);
  }
  auto const txRes = omnijt::MultiStreamTx::generate (specs, txcfg);
  QString const band = mw->m_currentBand.isEmpty () ? mw->m_config.bands ()->find (mw->m_freqNominal) : mw->m_currentBand;

  // alpha7: dummy-load WAV with tagged name (UTC, stream count, bench attenuation).
  bool const benchTx = m_txGate.dummyLoadTestMode;
  if (benchTx) saveDummyLoadWav (txRes.wavePcm16, txRes.sampleRate, txRes.numStreams, false);
  bool const bufOk = m_txGate.checkBufferAndLatchClip (txRes);
  if (benchTx)
  {
    omnijt::DummyLoadLogRow row;
    row.utcSec = QDateTime::currentSecsSinceEpoch ();
    row.band = band.toStdString ();
    row.dialHz = static_cast<int64_t> (mw->m_freqNominal);
    row.offsetsHz = txRes.freqsHz;
    row.streams = txRes.numStreams;
    row.kind = "fsk";
    row.peakDbfs = txRes.peakDbfs;
    row.perStreamDb = txRes.perStreamPowerRelSingleDb;
    row.benchAttenDb = m_benchPower.benchAttenDb ();
    row.clipResult = (txRes.clippedSamples > 0 || txRes.guardTripped) ? "clip" : (bufOk ? "ok" : "rejected");
    writeDummyLoadLog (row);
  }

  if (!bufOk)
    {
      // Clip or guard failure: latch 1-stream fallback for the rest of this session.
      m_useMultiStreamSentinelThisPeriod = false;
      m_multiQsoSequencer.reset ();
      if (m_maxQsosCombo && m_maxQsosCombo->currentIndex () != 0)
        {
          m_maxQsosCombo->setCurrentIndex (0);
        }
      // alpha7: clip fallback turns dummy-load mode off and restores normal Pwr.
      if (m_txGate.clipFallbackActive)
        {
          setDummyLoadMode (false, QStringLiteral ("digital clip"));
        }
      if (m_multiQsoStrip) m_multiQsoStrip->setTxReadout (0, 0.0, -120.0, false);
      QString const clipMsg = QStringLiteral (
        "TX CLIP: %1 clipped samples (peak %2 dBFS) — dropped to 1 stream for session")
        .arg (txRes.clippedSamples)
        .arg (txRes.peakDbfs, 0, 'f', 1);
      jtverseAlert (2, clipMsg);
      mw->statusBar ()->showMessage (clipMsg, 15000);
      return false;
    }

  if (mw->m_modulator && mw->m_modulator->isActive ())
    {
      // M2: never overwrite foxcom_.wave while the audio thread is reading it.
      m_useMultiStreamSentinelThisPeriod = false;
      mw->statusBar ()->showMessage (
        QStringLiteral ("TX: modulator still active; skipping multi-stream TX this period"), 5000);
      return false;
    }

  omnijt::MultiStreamTx::copyToFoxcomWave (
    txRes, foxcom_.wave, sizeof (foxcom_.wave) / sizeof (foxcom_.wave[0]));
  itone[0] = 0; // Ensure Modulator::readData takes the foxcom_.wave sentinel path before PTT
  // Keep the actual generated streams for the display. Display frequencies
  // are relative to the nominal dial, as in the stock window (Fake It split).
  m_mqEchoStreams.clear ();
  for (size_t i = 0; i < txMsgs.size () && i < specs.size (); ++i)
    {
      // alpha10 review (G12): show where the stream really is (audio + the XIT
      // setXIT applies), so a cluster shifted down under Split None is shown shifted.
      double const logical = specs[i].freqHz + static_cast<double> (pendingXIT (mw->ui->TxFreqSpinBox->value ()));
      m_mqEchoStreams.emplace_back (txMsgs[i], logical);
    }
  {
    auto const fallbackSlots = omnijt::markerSlotsFor (txMsgs, m_multiQsoSequencer.qsoSlots ());
    txSlots.resize (txMsgs.size (), 0);
    for (std::size_t i = 0; i < txSlots.size (); ++i)
      if (txSlots[i] <= 0) txSlots[i] = fallbackSlots[i];
    m_mqTx.slotIds = txSlots;
    m_mqTx.messages = txMsgs;
    m_mqTx.cfg = txcfg;
    m_mqTx.txFreq = txFreq;
    m_mqTx.xit = pendingXIT (txFreq);
    m_mqTx.retune = maxQsos > 1;
    m_mqTx.rejected = -1;
    m_mqTx.pending = false;
    m_mqTx.initialEchoDone = false;
    m_mqTx.echoDue = false;
    m_mqTx.logPrefix = QString ();
    m_mqTx.logSuffix = QString ();
  }
  m_pendingMultiStreamTxMsgs.clear ();
  m_multiTxStreams = txRes.numStreams;
  std::string const levelReason = (m_slot3WhenNeeded && maxQsos == 3) ? m_slot3Level.reason () : std::string ();
  if (!levelReason.empty ())
    {
      omnijt::SequencerEvent e;
      e.type = "slot3-level";
      e.slot = m_slot3Level.eventSlot ();
      e.maxQsos = maxQsos;
      int const lockedParity = m_multiQsoSequencer.lockedTxParity ();
      if (lockedParity >= 0)
        e.parity = lockedParity ? "odd" : "even";
      else
        {
          qint64 const txPeriodMs = (mw->m_mode == "FT4") ? 7500 : 15000;
          e.parity = ((QDateTime::currentMSecsSinceEpoch () + 1000) / txPeriodMs) % 2 ? "odd" : "even";
        }
      e.mode = mw->m_mode.toStdString ();
      e.band = band.toStdString ();
      e.call = m_slot3Level.eventCall ();
      e.reason = levelReason;
      e.message = m_slot3Level.detail () + " | per-stream divisor " + QString::number (txcfg.levelDivisor).toStdString ()
                + ", streams " + QString::number (txRes.numStreams).toStdString ();
      omnijt::Diag::event (e);
    }
  if (m_reportCompensation && txMsgs.size () >= 2)
    {
      omnijt::SequencerEvent e;
      e.type = "report-comp";
      e.slot = -1;
      e.maxQsos = maxQsos;
      int const lockedParity = m_multiQsoSequencer.lockedTxParity ();
      e.parity = lockedParity > 0 ? "odd" : "even";
      e.mode = mw->m_mode.toStdString ();
      e.band = band.toStdString ();
      e.reason = m_reportComp.decisionReason (m_reportComp.lastDecision ());
      e.message = m_reportComp.logText (m_reportComp.lastDecision ());
      omnijt::Diag::event (e);
    }
  m_multiTxPendingLog = txRes.numStreams > 1 || !levelReason.empty ();
  if (m_multiTxPendingLog)
    {
      QLocale const c = QLocale::c ();
      QStringList freqs;
      for (double f : txRes.freqsHz) freqs << c.toString (f, 'f', 1);
      QString csvBand = band;
      csvBand.replace ('"', QString ());
      if (csvBand.contains (',')) csvBand = '"' + csvBand + '"';
      m_mqTx.logPrefix = csvBand + "," + mw->m_mode + "," + QString::number (static_cast<qint64> (mw->m_freqNominal)) + ",";
      m_mqTx.logSuffix = "," + QString::number (txRes.numStreams)
        + "," + c.toString (txRes.peakDbfs, 'f', 2)
        + "," + c.toString (txRes.perStreamPowerRelSingleDb, 'f', 2)
        + "," + QStringLiteral ("%1").arg (benchTx ? "dummy-load" : "normal");
      if (!levelReason.empty ())
        m_mqTx.logSuffix += QStringLiteral ("; ") + QString::fromStdString (levelReason);
      m_multiTxLogLine = m_mqTx.logPrefix + freqs.join (";") + m_mqTx.logSuffix;
    }

  if (m_multiQsoStrip)
    {
      m_multiQsoStrip->setTxReadout (txRes.numStreams, txRes.perStreamPowerRelSingleDb, txRes.peakDbfs, true);
      refreshBenchUi ();
    }
  return true;
}


// ---------------------------------------------------------------------------
// alpha7: dummy-load bench extras
// ---------------------------------------------------------------------------

bool omnijt::MainWindowBridge::multiStreamPathActive () const
{
#if OMNIJT_RX_ONLY
  return false;
#else
  if (dummyLoadPathActive ()) return true;
  return m_txGate.evaluate (m_multiQsoSequencer.effectiveMaxQsos ()) == omnijt::TxGateDecision::AllowMultiStream;
#endif
}

void omnijt::MainWindowBridge::jtverseMultiTxStarted ()
{
  if (!m_multiTxPendingLog || !m_useMultiStreamSentinelThisPeriod || mw->m_tune) return;
  m_multiTxPendingLog = false;
  std::string const base = omnijt::Diag::instance ().baseDir ();
  if (!base.empty ())
    {
      QDir ().mkpath (QString::fromStdString (base));
      QString const path = QString::fromStdString (base) + QStringLiteral ("/multitx_log.csv");
      bool const isNew = !QFileInfo::exists (path) || QFileInfo (path).size () == 0;
      QFile f (path);
      if (f.open (QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        {
          if (isNew) f.write ("utc,band,mode,dial_hz,audio_offsets_hz,streams,peak_dbfs,per_stream_db,operation\n");
          QString line = QDateTime::currentDateTimeUtc ().toString (Qt::ISODate) + "," + m_multiTxLogLine + "\n";
          f.write (line.toUtf8 ());
        }
    }
  if (m_multiQsoStrip && m_multiTxStreams >= 2) m_multiQsoStrip->setMultiTxIndicator (m_multiTxStreams);
}

void omnijt::MainWindowBridge::jtverseUpdateMultiTxIndicator ()
{
  if (!m_multiQsoStrip) return;
  bool const keyed = mw->m_transmitting && m_useMultiStreamSentinelThisPeriod && !m_multiTxPendingLog
                     && m_multiTxStreams > 1 && !mw->m_tune;
  m_multiQsoStrip->setMultiTxIndicator (keyed ? m_multiTxStreams : 0);
}

bool omnijt::MainWindowBridge::dummyLoadPathActive () const
{
#if OMNIJT_RX_ONLY
  return false;
#else
  return m_txGate.dummyLoadTestMode && !m_txGate.clipFallbackActive;
#endif
}

int omnijt::MainWindowBridge::dummyLoadStreamCap (int activeSlots) const
{
  return omnijt::effectiveStreamCount (m_benchStreamSelector, m_multiQsoSequencer.maxQsos (), activeSlots);
}

void omnijt::MainWindowBridge::refreshBenchUi ()
{
  if (!m_multiQsoStrip) return;
  m_multiQsoStrip->setDummyLoadTestMode (m_txGate.dummyLoadTestMode);
  m_multiQsoStrip->setBenchReadout (m_benchStreamSelector, m_benchPower.benchAttenDb ());
  m_multiQsoStrip->setTwoToneActive (m_twoToneActive);
}

void omnijt::MainWindowBridge::setDummyLoadMode (bool on, QString const& offReason)
{
#if OMNIJT_RX_ONLY
  Q_UNUSED (on);
  Q_UNUSED (offReason);
  return;
#else
  if (on && m_txGate.clipFallbackActive) on = false;
  bool const was = m_txGate.dummyLoadTestMode;
  if (on == was && (on || !m_benchPower.active)) { refreshBenchUi (); return; }

  // Stop any Tune (normal or two-tone) first, so the slider holds the normal TX
  // power and the Tune/TX power memories are settled before bench power moves.
  if (mw->m_tune || m_twoToneActive)
    {
      if (m_twoToneActive) stopTwoTone (QStringLiteral ("dummy-load mode changed"));
      if (mw->m_tune) mw->stop_tuning ();
    }

  if (on)
    {
      m_txGate.dummyLoadTestMode = true;
      int const target = m_benchPower.activate (mw->ui->outAttenuation->value ());
      m_benchApplyingSlider = true;
      mw->ui->outAttenuation->setValue (target);
      m_benchApplyingSlider = false;
      m_benchLastBand = mw->m_currentBand.isEmpty () ? mw->m_config.bands ()->find (mw->m_freqNominal) : mw->m_currentBand;
      m_benchBandSeen = true;
      QString msg = QStringLiteral ("Dummy-load: ON, bench Pwr -%1 dB (normal -%2 dB)")
        .arg (m_benchPower.benchAttenDb (), 0, 'f', 1)
        .arg (m_benchPower.normalUnits / 10.0, 0, 'f', 1);
      if (target - m_benchPower.normalUnits < omnijt::kBenchExtraAttenDb * omnijt::kSliderUnitsPerDb)
        {
          msg += QStringLiteral (". Pwr slider is at its minimum output; lower the radio power instead");
        }
      jtverseAlert (1, msg);
      mw->statusBar ()->showMessage (msg, 10000);
    }
  else
    {
      bool const txWasActive = mw->m_tx_when_ready || mw->m_transmitting;
      if (txWasActive)
        {
          mw->m_tx_when_ready = false;
          mw->m_btxok = false;
          m_useMultiStreamSentinelThisPeriod = false;
          mw->stopTx ();   // H4: stop the Modulator too, not just CAT PTT
        }
      m_txGate.dummyLoadTestMode = false;
      if (m_benchPower.active)
        {
          int const restore = m_benchPower.deactivate ();
          if (txWasActive)
            {
              // H4: endTransmitMessage reaches the audio thread asynchronously.
              // Restoring normal power now would raise the still-playing bench
              // audio by the bench attenuation. Restore once audio has stopped.
              jtverseRestoreBenchPowerWhenIdle (restore, 0);
            }
          else
            {
              m_benchApplyingSlider = true;
              mw->ui->outAttenuation->setValue (restore);
              m_benchApplyingSlider = false;
            }
        }
      m_useMultiStreamSentinelThisPeriod = false;
      QString const msg = QStringLiteral ("Dummy-load: OFF (%1), normal Pwr restored").arg (offReason);
      jtverseAlert (offReason == QStringLiteral ("digital clip") ? 2 : 1, msg);
      mw->statusBar ()->showMessage (msg, 10000);
    }
  updateJtverseWindowTitle ();
  refreshBenchUi ();
#endif
}

// H4: restore the normal TX attenuation only after the Modulator has stopped,
// so bench audio is never raised to normal power while it is still playing.
void omnijt::MainWindowBridge::jtverseRestoreBenchPowerWhenIdle (int restore, int tries)
{
  bool const busy = mw->m_transmitting || mw->m_tx_when_ready
    || (mw->m_modulator && mw->m_modulator->isActive ());
  if (busy && tries < 30)   // up to ~3 s
    {
      QTimer::singleShot (100, mw, [this, restore, tries] () {
        jtverseRestoreBenchPowerWhenIdle (restore, tries + 1);
      });
      return;
    }
  if (m_txGate.dummyLoadTestMode) return;   // bench mode was turned on again
  m_benchApplyingSlider = true;
  mw->ui->outAttenuation->setValue (restore);
  m_benchApplyingSlider = false;
}

void omnijt::MainWindowBridge::benchCheckBandChange (QString const& band)
{
  if (!m_benchBandSeen)
    {
      m_benchLastBand = band;
      m_benchBandSeen = !band.isEmpty ();
      return;
    }
  if (band.isEmpty () || band == m_benchLastBand) return;
  QString const prev = m_benchLastBand;
  m_benchLastBand = band;
  if (m_txGate.dummyLoadTestMode && !prev.isEmpty ())
    {
      setDummyLoadMode (false, QStringLiteral ("band change"));
    }
}

QString omnijt::MainWindowBridge::saveDummyLoadWav (std::vector<int16_t> const& pcm, int sampleRate, int streams, bool twoTone)
{
  std::string const base = omnijt::Diag::instance ().baseDir ();
  if (base.empty () || pcm.empty ()) return {};
  QString const dir = QString::fromStdString (base) + QStringLiteral ("/tx");
  QDir ().mkpath (dir);
  std::string const name = omnijt::dummyLoadWavName (
    QDateTime::currentSecsSinceEpoch (), streams, m_benchPower.benchAttenDb (), twoTone);
  QString path = dir + QStringLiteral ("/") + QString::fromStdString (name);
  if (QFileInfo::exists (path))
    {
      path = dir + QStringLiteral ("/") + QString::fromStdString (name.substr (0, name.size () - 4))
        + QStringLiteral ("_%1.wav").arg (QDateTime::currentMSecsSinceEpoch () % 1000);
    }
  if (!omnijt::MultiStreamTx::writeWav16 (path.toStdString (), pcm, sampleRate)) return {};
  return path;
}

void omnijt::MainWindowBridge::writeDummyLoadLog (omnijt::DummyLoadLogRow row)
{
  std::string const base = omnijt::Diag::instance ().baseDir ();
  if (base.empty ()) return;
  QDir ().mkpath (QString::fromStdString (base));
  QString const path = QString::fromStdString (base) + QStringLiteral ("/dummyload_log.csv");
  bool const isNew = !QFileInfo::exists (path) || QFileInfo (path).size () == 0;
  QFile f (path);
  if (!f.open (QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) return;
  if (isNew) f.write ((omnijt::dummyLoadCsvHeader () + "\n").c_str ());
  f.write ((omnijt::dummyLoadCsvLine (row) + "\n").c_str ());
  f.close ();
}

void omnijt::MainWindowBridge::onTwoToneRequested (bool start)
{
#if OMNIJT_RX_ONLY
  Q_UNUSED (start);
  return;
#else
  if (!start)
    {
      if (m_twoToneActive) stopTwoTone (QStringLiteral ("stopped"));
      refreshBenchUi ();
      return;
    }
  if (!dummyLoadPathActive ())
    {
      jtverseAlert (1, QStringLiteral ("Two-tone: only in dummy-load mode"));
      refreshBenchUi ();
      return;
    }
  if (mw->m_tci_audio)
    {
      jtverseAlert (1, QStringLiteral ("Two-tone: not available with TCI audio"));
      refreshBenchUi ();
      return;
    }
  if (mw->m_transmitting || mw->m_tune || mw->m_tx_when_ready || mw->m_btxok || mw->ui->tuneButton->isChecked ())
    {
      jtverseAlert (1, QStringLiteral ("Two-tone: turn off Enable Tx and stop any transmission first"));
      refreshBenchUi ();
      return;
    }

  // Loop length: 0.5 s = 30 beat cycles of 60 Hz, phase-continuous at the seam.
  auto tt = omnijt::generateTwoTone (1500.0, 1560.0, 0.5, std::min (m_multiStreamTargetPeakDbfs, -1.0), false);
  bool const clip = !m_txGate.checkBufferAndLatchClip (tt);
  saveDummyLoadWav (tt.wavePcm16, tt.sampleRate, 2, true);
  omnijt::DummyLoadLogRow row;
  row.utcSec = QDateTime::currentSecsSinceEpoch ();
  row.band = (mw->m_currentBand.isEmpty () ? mw->m_config.bands ()->find (mw->m_freqNominal) : mw->m_currentBand).toStdString ();
  row.dialHz = static_cast<int64_t> (mw->m_freqNominal);
  row.offsetsHz = {1500.0, 1560.0};
  row.streams = 2;
  row.kind = "2tone";
  row.peakDbfs = tt.peakDbfs;
  row.perStreamDb = tt.perStreamPowerRelSingleDb;
  row.benchAttenDb = m_benchPower.benchAttenDb ();
  row.clipResult = clip ? "clip" : "ok";
  writeDummyLoadLog (row);
  if (clip)
    {
      setDummyLoadMode (false, QStringLiteral ("digital clip"));
      jtverseAlert (2, QStringLiteral ("TX CLIP: two-tone clipped; dummy-load mode off"));
      return;
    }
  if (mw->m_modulator && mw->m_modulator->isActive ())
    {
      jtverseAlert (1, QStringLiteral ("Two-tone: modulator still active; wait for stop"));
      refreshBenchUi ();
      return;
    }
  int const waveLen = static_cast<int> (sizeof (foxcom_.wave) / sizeof (foxcom_.wave[0]));
  omnijt::MultiStreamTx::copyToFoxcomWave (tt, foxcom_.wave, waveLen);
  int const loopLen = std::min (static_cast<int> (tt.waveFloat.size ()), waveLen);
  omnijt::setTwoTonePlayback (true, loopLen);
  m_twoToneActive = true;
  m_useMultiStreamSentinelThisPeriod = false;
  mw->ui->tuneButton->setChecked (true);
  mw->on_tuneButton_clicked (true);
  if (!mw->m_tune)
    {
      // Tune did not start: roll back so the next Tune is a normal single tone.
      m_twoToneActive = false;
      omnijt::setTwoTonePlayback (false, 0);
      mw->ui->tuneButton->setChecked (false);
      jtverseAlert (1, QStringLiteral ("Two-tone: Tune did not start"));
    }
  jtverseAlert (0, QStringLiteral ("Two-tone: 1500+1560 Hz, peak %1 dBFS").arg (tt.peakDbfs, 0, 'f', 2));
  refreshBenchUi ();
#endif
}

void omnijt::MainWindowBridge::stopTwoTone (QString const& why)
{
  if (!m_twoToneActive) return;
  if (mw->m_tune)
    {
      mw->stop_tuning ();   // end_tuning clears the two-tone state after the modulator stops
    }
  if (m_twoToneActive)
    {
      m_twoToneActive = false;
      omnijt::setTwoTonePlayback (false, 0);
    }
  jtverseAlert (0, QStringLiteral ("Two-tone: %1").arg (why));
  refreshBenchUi ();
}


// ============================================================================
// Thin hooks called from widgets/mainwindow.cpp
// ============================================================================

void omnijt::MainWindowBridge::onAfterSetupUi ()
{
  // Omni-JT: File -> Re-import settings from WSJT-X/WSJT-Z (read-only on source, backs up current ini).
  {
    auto * reimportAction = new QAction (MainWindow::tr ("Re-import settings from WSJT-X/WSJT-Z..."), mw);
    mw->ui->menuFile->insertAction (mw->ui->actionExit, reimportAction);
    mw->ui->menuFile->insertSeparator (mw->ui->actionExit);
    QObject::connect (reimportAction, &QAction::triggered, mw, [this] () {
      // M6: write pending JTverse and QSettings changes first so the merge sees
      // them, and so nothing unsaved is lost.
      saveJtverseSettings ();
      if (mw->m_settings) mw->m_settings->sync ();
      if (omnijt::reimportSettingsInteractive (mw))
        {
          // The live QSettings objects still hold the pre-import values. Skip
          // the write on close, and tell the operator to restart (status bar,
          // no pop-up) so later syncs do not put the old values back.
          m_skipWriteSettingsOnClose = true;
          QString const msg = QStringLiteral ("Settings re-imported. Restart JTverse to load them.");
          jtverseAlert (1, msg);
          mw->statusBar ()->showMessage (msg, 30000);
        }
    });
  }

#if OMNIJT_RX_ONLY
  mw->ui->autoButton->setChecked (false);
  mw->ui->autoButton->setEnabled (false);
  mw->ui->autoButton->setText (MainWindow::tr ("Enable TX (RX-only)"));
  mw->ui->autoButton->setToolTip (MainWindow::tr ("TX and PTT are hard-disabled in this RX-only test build."));
  mw->ui->tuneButton->setChecked (false);
  mw->ui->tuneButton->setEnabled (false);
  mw->ui->tuneButton->setText (MainWindow::tr ("Tune (RX-only)"));
  mw->ui->tuneButton->setToolTip (MainWindow::tr ("TX and PTT are hard-disabled in this RX-only test build."));
#endif
  setupMultiQsoUi ();
  setupDiagnosticsUi ();
  setupJtverseSettingsTab ();
}

void omnijt::MainWindowBridge::onConstructed ()
{
  updateJtverseWindowTitle ();
  QString const importStatus = omnijt::startupImportStatusMessage ();
  if (!importStatus.isEmpty ())
    {
      jtverseAlert (0, importStatus);
      mw->statusBar ()->showMessage (importStatus, 15000);
    }
}

void omnijt::MainWindowBridge::onDestructing ()
{
  m_jtverseDragReady = false;
}

int omnijt::MainWindowBridge::persistableOutAttenuation (int sliderVal) const
{
  return m_benchPower.persistableUnits (sliderVal);
}

namespace {
// Always address [JTverse] at INI root, saving and restoring any active QSettings group stack.
struct RootJtverseGroup
{
  QSettings * s;
  QStringList savedGroups;
  explicit RootJtverseGroup (QSettings * settings) : s {settings}
  {
    if (!s) return;
    QString const grp = s->group ();
    if (!grp.isEmpty ())
      {
        savedGroups = grp.split ('/', QString::SkipEmptyParts);
        for (int i = 0; i < savedGroups.size (); ++i) s->endGroup ();
      }
    s->beginGroup (QStringLiteral ("JTverse"));
  }
  ~RootJtverseGroup ()
  {
    if (!s) return;
    s->endGroup ();
    for (QString const& g : savedGroups) s->beginGroup (g);
  }
};
} // namespace

void omnijt::MainWindowBridge::saveJtverseSettings ()
{
  if (!mw->m_settings) return;
  RootJtverseGroup g {mw->m_settings};
  mw->m_settings->setValue (QStringLiteral ("SchemaVersion"), 1);
  mw->m_settings->setValue (QStringLiteral ("MaxQSOs"), m_multiQsoSequencer.maxQsos ());
  mw->m_settings->setValue (QStringLiteral ("DupeWindowDays"), m_multiQsoSequencer.dupeWindowDays ());
  mw->m_settings->setValue (QStringLiteral ("AbandonCooldownMin"), m_multiQsoSequencer.abandonCooldownMinutes ());
  mw->m_settings->setValue (QStringLiteral ("Slot3WhenNeeded"), m_slot3WhenNeeded);
  mw->m_settings->setValue (QStringLiteral ("ReportCompensation"), m_reportCompensation);
  mw->m_settings->setValue (QStringLiteral ("ShowRecent"), m_showRecent);
  mw->m_settings->setValue (QStringLiteral ("ClearSpot"), m_clearSpotEnabled);
  mw->m_settings->setValue (QStringLiteral ("RecentCount"), m_recentCount);
  mw->m_settings->setValue (QStringLiteral ("AlwaysPrioritizeNeededDXCC"), m_multiQsoSequencer.priorityConfig ().alwaysPrioritizeNeededDxcc);
  mw->m_settings->setValue (QStringLiteral ("PrioritizeCallers"), m_multiQsoSequencer.priorityConfig ().prioritizeCallers);
  mw->m_settings->setValue (QStringLiteral ("PriorityRules"), QString::fromStdString (m_multiQsoSequencer.priorityConfig ().serialize ()));
  mw->m_settings->setValue (QStringLiteral ("Favorites"), QString::fromStdString (omnijt::serializeCallList (m_multiQsoSequencer.priorityConfig ().favorites)));
  mw->m_settings->setValue (QStringLiteral ("Blocklist"), QString::fromStdString (omnijt::serializeCallList (m_multiQsoSequencer.priorityConfig ().blocklist)));
  mw->m_settings->setValue (QStringLiteral ("TargetPeakDbfs"), m_multiStreamTargetPeakDbfs);
  mw->m_settings->setValue (QStringLiteral ("DiagnosticsEnabled"), m_diagConfig.enabled);
  mw->m_settings->setValue (QStringLiteral ("DiagnosticsSaveTxWav"), m_diagConfig.saveTxWav);
  mw->m_settings->setValue (QStringLiteral ("DiagnosticsSaveRxWav"), m_diagConfig.saveRxWav);
  mw->m_settings->setValue (QStringLiteral ("DiagnosticsEventLog"), m_diagConfig.eventLog);
  mw->m_settings->setValue (QStringLiteral ("DiagnosticsRateStats"), m_diagConfig.rateStats);
  mw->m_settings->setValue (QStringLiteral ("DiagnosticsHealthLog"), m_diagConfig.healthLog);
  mw->m_settings->setValue (QStringLiteral ("DiagnosticsMaxAgeDays"), m_diagConfig.maxAgeDays);
  mw->m_settings->setValue (QStringLiteral ("DiagnosticsMaxSizeMB"), m_diagConfig.maxSizeMb);
}

void omnijt::MainWindowBridge::writeSettings ()
{
  saveJtverseSettings ();
  omnijt::Diag::instance ().writeSessionStats ();
}

QByteArray omnijt::MainWindowBridge::validateGeometry (QByteArray const& g, QByteArray const& fallback) const
{
  return omnijt::isValidQtGeometry (reinterpret_cast<unsigned char const *> (g.constData ()),
                                    static_cast<std::size_t> (g.size ())) ? g : fallback;
}

bool omnijt::MainWindowBridge::isValidState (QByteArray const& s) const
{
  return omnijt::isValidQtMainWindowState (reinterpret_cast<unsigned char const *> (s.constData ()),
                                           static_cast<std::size_t> (s.size ()));
}

bool omnijt::MainWindowBridge::isValidSplitter (QByteArray const& s) const
{
  return omnijt::isValidQtSplitterState (reinterpret_cast<unsigned char const *> (s.constData ()),
                                         static_cast<std::size_t> (s.size ()));
}

void omnijt::MainWindowBridge::readSettings ()
{
  auto jtvVal = [&] (char const* jtvKey, char const* legacyKey, QVariant const& def) -> QVariant {
    {
      RootJtverseGroup g {mw->m_settings};
      if (mw->m_settings->contains (QString::fromLatin1 (jtvKey)))
        return mw->m_settings->value (QString::fromLatin1 (jtvKey), def);
    }
    if (legacyKey && mw->m_settings->contains (QString::fromLatin1 (legacyKey)))
      return mw->m_settings->value (QString::fromLatin1 (legacyKey), def);
    return def;
  };

  int maxQ = qBound (1, jtvVal ("MaxQSOs", "MultiQSO/MaxQSOs", 1).toInt (), 3);
  m_multiQsoSequencer.setDupeWindowDays (jtvVal ("DupeWindowDays", "MultiQSO/DupeWindowDays", 30).toInt ());
  m_multiQsoSequencer.setAbandonCooldownMinutes (jtvVal ("AbandonCooldownMin", "MultiQSO/AbandonCooldownMin", 10).toInt ());
  m_slot3WhenNeeded = jtvVal ("Slot3WhenNeeded", "MultiQSO/Slot3WhenNeeded", false).toBool ();
  m_reportCompensation = jtvVal ("ReportCompensation", "MultiQSO/ReportCompensation", true).toBool ();
  m_reportComp.setEnabled (m_reportCompensation);
  m_showRecent = jtvVal ("ShowRecent", "MultiQSO/ShowRecent", true).toBool ();
  m_clearSpotEnabled = jtvVal ("ClearSpot", "MultiQSO/ClearSpot", true).toBool ();
  m_recentCount = qBound (3, jtvVal ("RecentCount", "MultiQSO/RecentCount", 6).toInt (), 6);
  applyAlpha4DisplaySettings ();
  {
    QString const currentGroup = mw->m_settings->group ();
    QStringList const saved = currentGroup.split ('/', QString::SkipEmptyParts);
    for (int i = 0; i < saved.size (); ++i) mw->m_settings->endGroup ();
    for (QString const& key : mw->m_settings->allKeys ())
      {
        QString const low = key.toLower ();
        if (low == "multiqso/simulate" || low == "multiqso/simsendudplog"
            || low.endsWith ("/multiqso/simulate") || low.endsWith ("/multiqso/simsendudplog"))
          mw->m_settings->remove (key);
      }
    for (QString const& g : saved) mw->m_settings->beginGroup (g);
    mw->m_settings->sync ();
  }
  auto pcfg = omnijt::PriorityConfig::deserialize (jtvVal ("PriorityRules", "MultiQSO/PriorityRules", QString {}).toString ().toStdString ());
  pcfg.alwaysPrioritizeNeededDxcc = jtvVal ("AlwaysPrioritizeNeededDXCC", "MultiQSO/AlwaysPrioritizeNeededDXCC", true).toBool ();
  pcfg.prioritizeCallers = jtvVal ("PrioritizeCallers", "MultiQSO/PrioritizeCallers", true).toBool ();
  pcfg.favorites = omnijt::deserializeCallList (jtvVal ("Favorites", "MultiQSO/Favorites", QString {}).toString ().toStdString ());
  pcfg.blocklist = omnijt::deserializeCallList (jtvVal ("Blocklist", "MultiQSO/Blocklist", QString {}).toString ().toStdString ());
  m_multiQsoSequencer.setPriorityConfig (pcfg);
  if (m_maxQsosCombo) m_maxQsosCombo->setCurrentIndex (maxQ - 1);
  m_multiQsoSequencer.setMaxQsos (maxQ);
  if (m_multiQsoStrip) m_multiQsoStrip->setSlotCount (maxQ);
  m_multiStreamTargetPeakDbfs = qBound (-12.0, jtvVal ("TargetPeakDbfs", "MultiQSO/TargetPeakDbfs", -1.0).toDouble (), -1.0);
  m_txGate.dummyLoadTestMode = false;
  m_useMultiStreamSentinelThisPeriod = false;
  updateJtverseWindowTitle ();
  if (m_multiQsoStrip) m_multiQsoStrip->setDummyLoadTestMode (false);
  m_diagConfig.enabled = jtvVal ("DiagnosticsEnabled", "Diagnostics/Enabled", true).toBool ();
  m_diagConfig.saveTxWav = jtvVal ("DiagnosticsSaveTxWav", "Diagnostics/SaveTxWav", true).toBool ();
  m_diagConfig.saveRxWav = jtvVal ("DiagnosticsSaveRxWav", "Diagnostics/SaveRxWav", false).toBool ();
  m_diagConfig.eventLog = jtvVal ("DiagnosticsEventLog", "Diagnostics/EventLog", true).toBool ();
  m_diagConfig.rateStats = jtvVal ("DiagnosticsRateStats", "Diagnostics/RateStats", true).toBool ();
  m_diagConfig.healthLog = jtvVal ("DiagnosticsHealthLog", "Diagnostics/HealthLog", true).toBool ();
  m_diagConfig.maxAgeDays = qMax (1, jtvVal ("DiagnosticsMaxAgeDays", "Diagnostics/MaxAgeDays", 14).toInt ());
  m_diagConfig.maxSizeMb = qMax (10, jtvVal ("DiagnosticsMaxSizeMB", "Diagnostics/MaxSizeMB", 2048).toInt ());
  QString const diagDir = QStandardPaths::writableLocation (QStandardPaths::AppLocalDataLocation) + QStringLiteral ("/diag");
  omnijt::Diag::instance ().setBaseDir (diagDir.toStdString ());
  omnijt::Diag::instance ().setConfig (m_diagConfig);
  omnijt::Diag::instance ().prune ();
  if (m_diagConfig.saveRxWav && mw->ui->actionSave_all) mw->ui->actionSave_all->setChecked (true);
}

bool omnijt::MainWindowBridge::blockRxOnlyAutoButton ()
{
#if OMNIJT_RX_ONLY
  mw->ui->autoButton->setChecked (false);
  mw->m_auto = false;
  return true;
#else
  return false;
#endif
}

bool omnijt::MainWindowBridge::onEventFilter (QObject * object, QEvent * event)
{
  if (jtverseDragFilter (object, event)) return true;
  if (m_jtverseTab && event->type () == QEvent::Show && object == mw->m_config.dialog_widget ())
    {
      loadJtverseSettingsTab ();
    }
  return false;
}

bool omnijt::MainWindowBridge::onCloseEvent ()
{
  m_multiQsoLogTimer.stop ();
  jtverseFlushRr73SentLogs ();
  auto const pendingLive = m_multiQsoLogQueue.peekPendingLive ();
  QString const pendingPath = pendingLiveLogPath ();
  if (!pendingPath.isEmpty ())
    {
      QDir ().mkpath (QFileInfo (pendingPath).absolutePath ());
      if (omnijt::LogQueue::savePendingLiveFile (pendingPath.toStdString (), pendingLive))
        {
          m_multiQsoLogQueue.drainPendingLive ();
        }
      else if (!pendingLive.empty ())
        {
          qWarning () << "JTverse G10: failed to save" << pendingLive.size ()
                      << "pending live QSO(s) to" << pendingPath;
        }
    }
  else if (!pendingLive.empty ())
    {
      qWarning () << "JTverse G10: no writable data location to save"
                  << pendingLive.size () << "pending live QSO(s)";
    }
  return m_skipWriteSettingsOnClose;
}

void omnijt::MainWindowBridge::onDecodeStart ()
{
  m_diagDecodeTimer.start ();
}

void omnijt::MainWindowBridge::onDecodeDone ()
{
  runMultiQsoPeriod ();
  jtverseMaybePlaceTx ();
}

void omnijt::MainWindowBridge::onDecodedText (DecodedText const& dt)
{
  jtverseNoteDecodeForClearSpot (dt);
  m_jtverseSkipLeftDisplay = false;
  m_jtverseSkipRightDisplay = false;
  auto const dl = jtverseDedupeDecode (0, dt);
  if (dl.action != omnijt::DecodeShow::Show) m_jtverseSkipLeftDisplay = true;
  if (dl.action == omnijt::DecodeShow::UpdateSnr)
    jtverseUpdateDisplayedSnr (mw->ui->decodedTextBrowser, dt, dl.previousSnr, dl.bestSnr);
  auto const dr = jtverseDedupeDecode (1, dt);
  if (dr.action != omnijt::DecodeShow::Show) m_jtverseSkipRightDisplay = true;
  if (dr.action == omnijt::DecodeShow::UpdateSnr)
    jtverseUpdateDisplayedSnr (mw->ui->decodedTextBrowser2, dt, dr.previousSnr, dr.bestSnr);
}

void omnijt::MainWindowBridge::onPostDecodeCollect (DecodedText const& dt, bool isFiltered)
{
  if (mw->m_mode == "FT8" || mw->m_mode == "FT4")
    {
      collectMultiQsoDecode (dt, isFiltered);
    }
}

bool omnijt::MainWindowBridge::allowStockAutoSequenceResponse (bool compositeRr73ForMe,
                                                               QString const& hiscall,
                                                               QStringList const& messageWords) const
{
  if (!jtverseSingleAuto () || compositeRr73ForMe) return true;
  QString const active = mw->ui->dxCallEntry->text ().trimmed ();
  return !active.isEmpty () && mw->m_ntx != 6
    && (Radio::base_callsign (active) == Radio::base_callsign (hiscall)
        || (messageWords.at (2) == "DE"));
}

int omnijt::MainWindowBridge::adjustTxMsgLength (int stockLen) const
{
  if (jtverseMultiOwns () && !m_pendingMultiStreamTxMsgs.empty ())
    return static_cast<int> (m_pendingMultiStreamTxMsgs.front ().size ());
  return stockLen;
}

bool omnijt::MainWindowBridge::onPrePtt ()
{
#if OMNIJT_RX_ONLY
  mw->setXIT (mw->ui->TxFreqSpinBox->value ());
  return false;
#else
  bool allowPtt = true;
  jtverseEndMultiTx ();
  omnijt::multiTxHandoff ().beginPeriod ();
  m_useMultiStreamSentinelThisPeriod = false;
  m_multiTxPendingLog = false;
  if (!mw->m_tune)
    {
      int const effectiveMaxQsos = m_multiQsoSequencer.effectiveMaxQsos ();
      auto const gate = m_txGate.evaluate (effectiveMaxQsos);
      if (gate == omnijt::TxGateDecision::BlockedMultiStreamLock
          || gate == omnijt::TxGateDecision::BlockedClipFallback)
        {
          notifyTxBlockedByGate (gate);
          mw->m_btxok = false;
          allowPtt = false;
        }
      else if ((gate == omnijt::TxGateDecision::AllowMultiStream
                || (dummyLoadPathActive () && gate == omnijt::TxGateDecision::StockSingleStream))
               && (mw->m_mode == "FT8" || mw->m_mode == "FT4"))
        {
          if (mw->m_tci_audio)
            {
              notifyTxBlockedByGate (omnijt::TxGateDecision::BlockedMultiStreamLock);
              mw->m_btxok = false;
              allowPtt = false;
            }
          else if (prepareMultiStreamTxWaveform ())
            {
              m_useMultiStreamSentinelThisPeriod = true;
            }
          else
            {
              mw->m_btxok = false;
              allowPtt = false;
            }
        }
      else if (gate == omnijt::TxGateDecision::AllowMultiStream && !dummyLoadPathActive ())
        {
          QString const msg = QStringLiteral ("TX: multi-stream requires FT8 or FT4. Set Max QSOs to 1 for other modes.");
          mw->statusBar ()->showMessage (msg, 8000);
          mw->m_btxok = false;
          allowPtt = false;
        }
    }
  return allowPtt;
#endif
}

void omnijt::MainWindowBridge::onPttAsserted ()
{
  m_mqTx.active = m_useMultiStreamSentinelThisPeriod && !mw->m_tune;
}

bool omnijt::MainWindowBridge::shouldUseMultiSentinel (bool ft4Only) const
{
  if (ft4Only && mw->m_mode != "FT4") return false;
  if (mw->m_tune || !m_useMultiStreamSentinelThisPeriod || !multiStreamPathActive ()) return false;
  auto const gate = m_txGate.evaluate (m_multiQsoSequencer.effectiveMaxQsos ());
  return gate == omnijt::TxGateDecision::AllowMultiStream
      || gate == omnijt::TxGateDecision::StockSingleStream;
}

void omnijt::MainWindowBridge::overrideMsgSentIfMulti (char * msgsent, std::size_t bufSize) const
{
  if (m_useMultiStreamSentinelThisPeriod && !mw->m_tune && !m_mqEchoStreams.empty ())
    {
      QString const first = QString::fromStdString (m_mqEchoStreams.front ().message);
      QByteArray bytes = first.toLatin1 ().left (static_cast<int> (bufSize));
      std::memset (msgsent, 0, bufSize);
      std::memcpy (msgsent, bytes.constData (), static_cast<std::size_t> (bytes.size ()));
    }
}

bool omnijt::MainWindowBridge::emitMultiTxEcho (bool isRestart)
{
  if (!(!mw->m_tune && m_useMultiStreamSentinelThisPeriod && !m_mqEchoStreams.empty ()))
    return false;
  bool const liveTx = !mw->m_diskData && !m_txGate.dummyLoadTestMode;
  for (auto const& stream : m_mqEchoStreams)
    {
      QString const text = QString::fromStdString (stream.message).trimmed ();
      int const freq = qRound (stream.freqHz);
      mw->write_all ("Tx", text, freq);
      if (mw->m_config.TX_messages ())
        mw->ui->decodedTextBrowser2->displayTransmittedText (text, mw->m_mode, freq,
              mw->m_bFastMode, mw->m_TRperiod, false);
      if (liveTx) m_multiQsoSequencer.noteMultiTransmission (stream.message, freq);
    }
  if (liveTx) jtverseFlushRr73SentLogs ();
  if (isRestart) m_mqTx.echoDue = false;
  else m_mqTx.initialEchoDone = true;
  return true;
}

bool omnijt::MainWindowBridge::multiOwnsThisPeriod () const
{
  return jtverseMultiOwns () && m_useMultiStreamSentinelThisPeriod;
}

void omnijt::MainWindowBridge::onSingleTxStarted ()
{
  if (!mw->m_tune && mw->m_ntx >= 1 && mw->m_ntx <= 5 && m_multiQsoSequencer.maxQsos () <= 1)
    {
      m_multiQsoSequencer.noteSingleTransmission (mw->ui->dxCallEntry->text ().toStdString ());
    }
}

void omnijt::MainWindowBridge::onGuiUpdateTick ()
{
  jtverseFlushMultiTxEcho ();
  jtverseUpdateTxMarkers ();
}

bool omnijt::MainWindowBridge::gateBlocksTx ()
{
#if OMNIJT_RX_ONLY
  return true;
#else
  if (mw->m_tune) return false;
  auto const gate = m_txGate.evaluate (m_multiQsoSequencer.effectiveMaxQsos ());
  if (gate == omnijt::TxGateDecision::BlockedMultiStreamLock
      || gate == omnijt::TxGateDecision::BlockedClipFallback
      || (gate == omnijt::TxGateDecision::AllowMultiStream && !dummyLoadPathActive ()
          && (!m_useMultiStreamSentinelThisPeriod || mw->m_tci_audio
              || (mw->m_mode != "FT8" && mw->m_mode != "FT4"))))
    {
      notifyTxBlockedByGate (gate);
      mw->m_tx_when_ready = false;
      mw->m_btxok = false;
      m_useMultiStreamSentinelThisPeriod = false;
      mw->m_config.transceiver_ptt (false);
      return true;
    }
  return false;
#endif
}

void omnijt::MainWindowBridge::onStopTx (bool fullStop)
{
  jtverseEndMultiTx ();
  if (fullStop) m_useMultiStreamSentinelThisPeriod = false;
  m_multiTxPendingLog = false;
  m_multiTxStreams = 0;
  if (m_multiQsoStrip) m_multiQsoStrip->setMultiTxIndicator (0);
}

bool omnijt::MainWindowBridge::onDoubleClickPre ()
{
  if (m_multiQsoSequencer.maxQsos () > 1 && (mw->m_mode == "FT8" || mw->m_mode == "FT4"))
    {
      QTextCursor c4 = mw->m_decodedText2 ? mw->ui->decodedTextBrowser->textCursor ()
                                          : mw->ui->decodedTextBrowser2->textCursor ();
      m_a4ArmPressMs = 0;
      if (jtverseManualPickLine (c4.block ().text (), -1, true)) return true;
    }
  else
    {
      m_dupeArm.reset ();
    }
  return false;
}

void omnijt::MainWindowBridge::onDoubleClickPost ()
{
  if (m_multiQsoSequencer.maxQsos () <= 1)
    {
      m_singleAutoCall.clear ();
      m_singleLogged = false;
      m_multiQsoSequencer.pinSingle (mw->ui->dxCallEntry->text ().toStdString ());
    }
}

void omnijt::MainWindowBridge::onAcceptQsoPre (QDateTime const& on, QDateTime const& off,
                                               QString const& call, QString const& grid,
                                               omnijt::Frequency dialFreq, QString const& mode,
                                               QString const& rptSent, QString const& rptRcvd)
{
  if (!m_mqWritingLiveLog) jtverseNoteStockQso (on, call, grid, mode, rptSent, rptRcvd);
  QString loggedBand = mw->m_config.bands ()->find (dialFreq);
  if (loggedBand.isEmpty ()) loggedBand = jtverseBandNow ();
  QDateTime const when = off.isValid () ? off : on;
  if (m_multiQsoSequencer.maxQsos () <= 1)
    {
      m_multiQsoSequencer.noteSessionWorked (call.toStdString (), loggedBand.toStdString (),
        mode.toStdString (),
        when.isValid () ? when.toSecsSinceEpoch () : QDateTime::currentSecsSinceEpoch ());
    }
  if (!m_mqWritingLiveLog && m_multiQsoSequencer.multiQsoPathActive ())
    {
      omnijt::PeriodResult released;
      bool const changed = m_multiQsoSequencer.noteExternalLog (
        call.toStdString (), loggedBand.toStdString (), mode.toStdString (),
        when.isValid () ? when.toSecsSinceEpoch () : QDateTime::currentSecsSinceEpoch (), &released);
      jtverseAddReleased (released);
      if (changed)
        {
          jtverseSyncMultiUi (true);
          if (m_multiQsoStrip) m_multiQsoStrip->updateSlots (m_multiQsoSequencer.qsoSlots ());
          refreshAlpha4Next ();
        }
    }
  if (m_multiQsoSequencer.maxQsos () <= 1) m_singleLogged = true;
}

void omnijt::MainWindowBridge::onAcceptQsoLogged (QByteArray const& adif)
{
  if (m_mqLogIndexValid)
    {
      indexMultiQsoAdifRecord (adif);
      QFileInfo const fi (mw->m_logBook.path ());
      m_mqLogIndexStamp = fi.exists () ? fi.lastModified () : QDateTime ();
    }
}

void omnijt::MainWindowBridge::onTxFreqSpinChanged ()
{
  if (!m_clearSpotApplying && m_clearSpotWatchUser)
    {
      m_clearSpotManualOverride = true;
      m_clearSpotState.placedUtc = QDateTime::currentSecsSinceEpoch ();
      m_clearSpotState.placedByUs = true;
    }
}

void omnijt::MainWindowBridge::onBandChanged ()
{
  if (m_txGate.dummyLoadTestMode)
    {
      setDummyLoadMode (false, QStringLiteral ("band change"));
    }
}

bool omnijt::MainWindowBridge::blockRxOnlyTuneButton ()
{
#if OMNIJT_RX_ONLY
  mw->ui->tuneButton->setChecked (false);
  mw->m_tune = false;
  return true;
#else
  return false;
#endif
}

void omnijt::MainWindowBridge::onEndTuningPost (bool wasTwoTone)
{
  if (wasTwoTone)
    {
      m_twoToneActive = false;
      omnijt::setTwoTonePlayback (false, 0);
      jtverseAlert (0, QStringLiteral ("Two-tone: stopped"));
      refreshBenchUi ();
    }
}

bool omnijt::MainWindowBridge::onSetXit (int n, omnijt::Frequency base)
{
  if (m_mqTx.active && m_mqTx.retune && !m_mqTx.applying)
    {
      if (jtverseRetuneMultiTx (n, base)) return true;
    }
  return false;
}

bool omnijt::MainWindowBridge::handleBenchAttenuation (int a, qreal dBAttn)
{
  if (m_benchPower.active)
    {
      m_benchPower.noteSliderChanged (a);
      refreshBenchUi ();
      if (mw->m_tci_audio) Q_EMIT mw->m_config.transceiver_txvolume (dBAttn);
      else Q_EMIT mw->outAttenuationChanged (dBAttn);
      return true;
    }
  m_benchPower.noteSliderChanged (a);
  if (m_benchApplyingSlider)
    {
      if (mw->m_tci_audio) Q_EMIT mw->m_config.transceiver_txvolume (dBAttn);
      else Q_EMIT mw->outAttenuationChanged (dBAttn);
      return true;
    }
  return false;
}

bool omnijt::MainWindowBridge::onCallsignFilteredSingleAuto ()
{
  if (!jtverseAutomationOwns ()) return false;   // H2: also at Max QSOs 2-3
  mw->m_priorityCall.clear ();
  return true;
}

void omnijt::MainWindowBridge::onLeftClick ()
{
  qint64 const pressedAt = QDateTime::currentMSecsSinceEpoch ();
  m_a4ArmPressMs = pressedAt;
  QTimer::singleShot (QApplication::doubleClickInterval () + 100, mw, [this, pressedAt] () {
    if (m_a4ArmPressMs == pressedAt) m_dupeArm.reset ();
  });
}

int omnijt::MainWindowBridge::pendingXIT (int txFreqHz) const
{
  return omnijt::MultiStreamTx::computePendingXit (
    txFreqHz,
    mw->m_config.split_mode (),
    mw->m_bSimplex,
    (omnijt::SpecOp::FOX == mw->m_specOp && mw->m_config.superFox ()),
    mw->m_config.enable_VHF_features (),
    mw->m_mode.toStdString ());
}
