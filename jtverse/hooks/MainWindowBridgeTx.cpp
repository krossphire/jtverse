#include <QTimer>
// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// alpha11 MainWindow wiring: per-stream waterfall TX markers and mid-TX retuning.

#include "jtverse/hooks/MainWindowBridge.hpp"
#include "ui_mainwindow.h"
#include "widgets/widegraph.h"

#include <QStatusBar>
#include <QLocale>
#include <algorithm>
#include <utility>

void omnijt::MainWindowBridge::jtverseRememberPendingSlots ()
{
  m_mqPendingSlots = omnijt::markerSlotsFor (m_pendingMultiStreamTxMsgs,
                                            m_multiQsoSequencer.qsoSlots ());
}

void omnijt::MainWindowBridge::jtverseUpdateTxMarkers ()
{
  if (!mw->m_wideGraph) return;
  std::vector<omnijt::TxMarker> markers;
#if !OMNIJT_RX_ONLY
  if (!mw->m_tune && !m_twoToneActive && (mw->m_mode == "FT8" || mw->m_mode == "FT4"))
    {
      if (m_mqTx.active)
        {
          // While keyed, show exactly the waveform on the air, even if slots change.
          if (m_useMultiStreamSentinelThisPeriod)
            {
              int const limit = std::max (m_mqTx.cfg.maxQsos,
                                          m_multiQsoSequencer.effectiveMaxQsos ());
              markers = omnijt::makeTxMarkers (limit, m_mqEchoStreams, m_mqTx.slotIds);
            }
        }
      else if (multiStreamPathActive () && m_multiQsoSequencer.effectiveMaxQsos () > 1
               && !mw->m_tci_audio && (mw->m_auto || jtverseMultiOwns ()))
        {
          int const cap = std::min (m_multiQsoSequencer.effectiveMaxQsos (),
                                    omnijt::MultiStreamTx::kMaxStreams);
          std::vector<std::string> msgs;
          std::vector<int> slotIds;
          if (!m_pendingMultiStreamTxMsgs.empty ())
            {
              for (std::size_t i = 0; i < m_pendingMultiStreamTxMsgs.size (); ++i)
                {
                  if (!m_pendingMultiStreamTxMsgs[i].empty () && static_cast<int> (msgs.size ()) < cap)
                    {
                      msgs.push_back (m_pendingMultiStreamTxMsgs[i]);
                      slotIds.push_back (i < m_mqPendingSlots.size () ? m_mqPendingSlots[i] : 0);
                    }
                }
            }
          else if (jtverseMultiOwns ())
            {
              auto const& ss = m_multiQsoSequencer.qsoSlots ();
              for (std::size_t i = 0; i < ss.size (); ++i)
                {
                  if (!ss[i].nextTxMessage.empty () && static_cast<int> (msgs.size ()) < cap)
                    {
                      msgs.push_back (ss[i].nextTxMessage);
                      slotIds.push_back (static_cast<int> (i) + 1);
                    }
                }
            }
          if (msgs.size () >= 2 && m_txGate.dummyLoadTestMode)
            {
              int const keep = std::max (0, dummyLoadStreamCap (static_cast<int> (msgs.size ())));
              if (keep < static_cast<int> (msgs.size ()))
                {
                  msgs.resize (static_cast<std::size_t> (keep));
                  slotIds.resize (static_cast<std::size_t> (keep));
                }
            }
          if (msgs.size () >= 2)
            {
              int const txFreq = mw->ui->TxFreqSpinBox->value ();
              int const xit = pendingXIT (txFreq);
              omnijt::TxMode const mode = mw->m_mode == "FT4" ? omnijt::TxMode::FT4 : omnijt::TxMode::FT8;
              auto logical = omnijt::clusterForTxFreq (msgs, txFreq, xit, mode);
              for (auto& s : logical) s.freqHz += static_cast<double> (xit);
              auto const fallback = omnijt::markerSlotsFor (msgs, m_multiQsoSequencer.qsoSlots ());
              for (std::size_t i = 0; i < slotIds.size (); ++i)
                if (slotIds[i] <= 0) slotIds[i] = fallback[i];
              markers = omnijt::makeTxMarkers (cap, logical, slotIds);
            }
        }
    }
#endif
  mw->m_wideGraph->setTxMarkers (markers);
}

// Returns true when this call has been fully handled here and setXIT must not
// apply the stock change itself.
bool omnijt::MainWindowBridge::jtverseRetuneMultiTx (int n, omnijt::Frequency base)
{
  if (!m_mqTx.active || !m_mqTx.retune || m_mqTx.applying) return false;
  if (!m_useMultiStreamSentinelThisPeriod || mw->m_tune) return false;

  int const xit = pendingXIT (n);
  if (m_mqTx.pending)
    {
      if (n == m_mqTx.pendingFreq && xit == m_mqTx.pendingXit)
        {
          if (base) m_mqTx.pendingBase = base;
          return true;
        }
    }
  else if (n == m_mqTx.txFreq && xit == m_mqTx.xit)
    {
      // Same frequency: allow stock updates such as Doppler/base corrections.
      m_mqTx.rejected = -1;
      return false;
    }

  if (!mw->m_config.tx_QSY_allowed ())
    {
      // Keep the current audio and rig offset until this transmission ends.
      // The next transmission prepares its waveform from the new Tx Freq.
      jtverseUpdateTxMarkers ();
      return true;
    }

  if (n == m_mqTx.rejected && !m_mqTx.pending) return true;

  auto const audio = omnijt::clusterForTxFreq (m_mqTx.messages, n, xit, m_mqTx.cfg.mode);
  auto res = omnijt::MultiStreamTx::generate (audio, m_mqTx.cfg);

  if (!m_txGate.checkBufferAndLatchClip (res))
    {
      if (m_txGate.clipFallbackActive)
        {
          // Never send a clipped replacement. Latch the 1-stream fallback and stop.
          jtverseEndMultiTx ();
          mw->stopTx ();
          m_useMultiStreamSentinelThisPeriod = false;
          m_multiQsoSequencer.reset ();
          if (m_maxQsosCombo && m_maxQsosCombo->currentIndex () != 0)
            m_maxQsosCombo->setCurrentIndex (0);
          setDummyLoadMode (false, QStringLiteral ("digital clip"));
          QString const msg = QStringLiteral (
            "TX CLIP: %1 clipped samples (peak %2 dBFS) — TX stopped, dropped to 1 stream for session")
            .arg (res.clippedSamples).arg (res.peakDbfs, 0, 'f', 1);
          jtverseAlert (2, msg);
          mw->statusBar ()->showMessage (msg, 15000);
        }
      else
        {
          m_mqTx.rejected = n;
          QString const msg = QStringLiteral (
            "TX: can't move to %1 Hz now; current streams stay until the next period").arg (n);
          jtverseAlert (1, msg);
          mw->statusBar ()->showMessage (msg, 8000);
        }
      jtverseUpdateTxMarkers ();
      return true;
    }

  m_mqTx.rejected = -1;
  m_mqTx.pending = true;
  m_mqTx.pendingFreq = n;
  m_mqTx.pendingXit = xit;
  m_mqTx.pendingBase = base;
  m_mqTx.pendingAudio = res.freqsHz;
  m_mqTx.pendingLogical = audio;
  for (auto& s : m_mqTx.pendingLogical) s.freqHz += static_cast<double> (xit);

  if (m_txGate.dummyLoadTestMode)
    saveDummyLoadWav (res.wavePcm16, res.sampleRate, res.numStreams, false);

  bool const rigChanges = xit != m_mqTx.xit;
  bool const wait = omnijt::multiTxHandoff ().publish (std::move (res.waveFloat), rigChanges);
  if (!wait)
    {
      jtverseCommitMultiTxRetune ();
    }
  else
    {
      m_mqTx.pendingClock.restart ();   // M2: monotonic, immune to wall-clock steps
      if (!m_mqTxTimer.isActive ()) m_mqTxTimer.start ();
    }
  jtverseUpdateTxMarkers ();
  return true;
}

void omnijt::MainWindowBridge::jtversePollMultiTxRetune ()
{
  if (!m_mqTx.active || !m_mqTx.pending)
    {
      m_mqTxTimer.stop ();
      return;
    }
  qint64 const elapsed = m_mqTx.pendingClock.isValid () ? m_mqTx.pendingClock.elapsed () : 0;
  if (omnijt::multiTxHandoff ().isSilentForRig () || elapsed >= 250)
    {
      m_mqTxTimer.stop ();
      jtverseCommitMultiTxRetune ();
    }
}

void omnijt::MainWindowBridge::jtverseCommitMultiTxRetune ()
{
  if (!m_mqTx.active || !m_mqTx.pending) return;
  m_mqTx.pending = false;
  m_mqTx.txFreq = m_mqTx.pendingFreq;
  m_mqTx.xit = m_mqTx.pendingXit;
  m_mqEchoStreams = m_mqTx.pendingLogical;

  m_mqTx.applying = true;
  // The stock setter refuses changes while transmitting if the user just turned
  // the option off. The replacement is already published, so keep the rig with it.
  bool const needForce = mw->m_transmitting && !mw->m_config.tx_QSY_allowed ();
  if (!needForce)
    {
      mw->setXIT (m_mqTx.txFreq, m_mqTx.pendingBase);
    }
  else
    {
      mw->m_XIT = m_mqTx.xit;
      if (mw->m_config.split_mode () && !mw->m_bSimplex && mw->m_config.is_transceiver_online ())
        {
          omnijt::Frequency base = m_mqTx.pendingBase ? m_mqTx.pendingBase : mw->m_freqNominal;
          mw->m_freqTxNominal = base + mw->m_XIT;
          mw->m_config.transceiver_tx_frequency (mw->m_freqTxNominal + mw->m_astroCorrection.tx);
        }
    }
  m_mqTx.applying = false;
  omnijt::multiTxHandoff ().releaseRigHold ();

  if (m_multiTxPendingLog && !m_mqTx.logPrefix.isNull ())
    {
      QStringList freqs;
      for (double f : m_mqTx.pendingAudio) freqs << QLocale::c ().toString (f, 'f', 1);
      m_multiTxLogLine = m_mqTx.logPrefix + freqs.join (";") + m_mqTx.logSuffix;
    }

  if (m_mqTx.initialEchoDone) m_mqTx.echoDue = true;
  jtverseUpdateTxMarkers ();
}

void omnijt::MainWindowBridge::jtverseFlushMultiTxEcho ()
{
  if (!m_mqTx.echoDue) return;
  m_mqTx.echoDue = false;
  if (!m_mqTx.active || !m_useMultiStreamSentinelThisPeriod || mw->m_tune) return;
  for (auto const& stream : m_mqEchoStreams)
    {
      QString const text = QString::fromStdString (stream.message).trimmed ();
      int const freq = qRound (stream.freqHz);
      mw->write_all ("Tx", text, freq);
      if (mw->m_config.TX_messages ())
        mw->ui->decodedTextBrowser2->displayTransmittedText (text, mw->m_mode, freq,
              mw->m_bFastMode, mw->m_TRperiod, false);
    }
}

// M3: a late end-of-QSO decode freed the last slot that was transmitting, so
// nothing is left to send this period. Fade the running multi-stream audio to
// silence (10 ms raised-cosine, via a silent replacement waveform) and stop TX
// once the audio is silent, instead of keying the rig for the rest of the
// period with a stale RR73.
void omnijt::MainWindowBridge::jtverseStopActiveMultiTxIfNothingLeft ()
{
#if !OMNIJT_RX_ONLY
  if (!m_mqTx.active || m_mqTx.pending || !m_useMultiStreamSentinelThisPeriod || mw->m_tune) return;
  bool const isFt4 = (mw->m_mode == "FT4");
  double const periodSec = isFt4 ? 7.5 : 15.0;
  double const nowSec = static_cast<double> (QDateTime::currentMSecsSinceEpoch ()) / 1000.0;
  double const secInPeriod = std::fmod (nowSec, periodSec);
  if (!omnijt::canSwapLateMultiTx (mw->m_transmitting, secInPeriod, periodSec, isFt4)) return;

  std::size_t const n = (mw->m_mode == "FT4")
    ? static_cast<std::size_t> (omnijt::MultiStreamTx::kFt4Samples)
    : static_cast<std::size_t> (omnijt::MultiStreamTx::kFt8Samples);
  omnijt::multiTxHandoff ().publish (std::vector<float> (n, 0.0f), false);
  m_mqTx.messages.clear ();
  m_mqEchoStreams.clear ();
  m_multiTxStreams = 0;
  m_pendingMultiStreamTxMsgs.clear ();
  if (m_multiQsoStrip) m_multiQsoStrip->setMultiTxIndicator (0);
  jtverseUpdateTxMarkers ();

  // Stop after the fade-out (10 ms) plus margin; poll the modulator if needed.
  QTimer::singleShot (60, mw, [this] () {
    if (!m_mqTx.active) return;
    mw->m_tx_when_ready = false;
    mw->stopTx ();
  });
#endif
}

// alpha14 item 5: when a late decode pass advances a slot after PTT/waveform prep,
// rebuild the multi-stream waveform and hand it off lock-free via MultiTxHandoff.
bool omnijt::MainWindowBridge::jtverseRefreshActiveMultiTx (std::vector<std::string> const& txMsgs)
{
#if !OMNIJT_RX_ONLY
  if (!m_mqTx.active || m_mqTx.pending || !m_useMultiStreamSentinelThisPeriod || mw->m_tune)
    return false;
  if (txMsgs.empty () || txMsgs == m_mqTx.messages)
    return false;
  // tweaks: never change the per-stream level mid-period. If this period was
  // built at the 2-stream level and the late pass would add a third stream,
  // keep the current waveform; the third station goes out next period.
  if (m_mqTx.cfg.levelDivisor == 2 && m_mqTx.cfg.maxQsos == 3 && txMsgs.size () > 2)
    return false;
  // A station deferred for a weak partner stays deferred for this whole TX period.
  if (m_slot3WhenNeeded && m_mqTx.cfg.maxQsos == 3 && !m_slot3Level.deferredCall ().empty ())
    {
      for (auto const& message : txMsgs)
        {
          omnijt::DecodedInput d;
          if (omnijt::parseFt8Message (message, d) && d.kind != omnijt::MessageKind::CQ
              && omnijt::normalizeCall (d.toCall) == omnijt::normalizeCall (m_slot3Level.deferredCall ()))
            return false;
        }
    }

  bool const isFt4 = (mw->m_mode == "FT4");
  double const periodSec = isFt4 ? 7.5 : 15.0;
  double const nowSec = static_cast<double> (QDateTime::currentMSecsSinceEpoch ()) / 1000.0;
  double const secInPeriod = std::fmod (nowSec, periodSec);
  if (!omnijt::canSwapLateMultiTx (mw->m_transmitting, secInPeriod, periodSec, isFt4))
    return false;

  auto const audio = omnijt::clusterForTxFreq (txMsgs, m_mqTx.txFreq, m_mqTx.xit, m_mqTx.cfg.mode);
  auto swapCfg = m_mqTx.cfg;
  if (m_reportCompensation)
    {
      auto const slotIds = omnijt::markerSlotsFor (txMsgs, m_multiQsoSequencer.qsoSlots ());
      swapCfg.streamScales = m_reportComp.weightsForLateSwap (txMsgs, slotIds);
      m_reportComp.noteTransmitted (txMsgs, omnijt::ReportCompensation::appliedScales (
        swapCfg.streamScales, txMsgs.size ()));   // M1: record the level actually sent
    }
  else swapCfg.streamScales.clear ();
  auto res = omnijt::MultiStreamTx::generate (audio, swapCfg);
  if (!m_txGate.checkBufferAndLatchClip (res))
    return false;

  if (m_txGate.dummyLoadTestMode)
    saveDummyLoadWav (res.wavePcm16, res.sampleRate, res.numStreams, false);

  omnijt::multiTxHandoff ().publish (std::move (res.waveFloat), false);

  m_mqTx.messages = txMsgs;
  m_mqTx.slotIds = omnijt::markerSlotsFor (txMsgs, m_multiQsoSequencer.qsoSlots ());
  m_mqEchoStreams = audio;
  for (auto& s : m_mqEchoStreams) s.freqHz += static_cast<double> (m_mqTx.xit);
  m_multiTxStreams = res.numStreams;
  m_pendingMultiStreamTxMsgs.clear ();

  if (m_mqTx.initialEchoDone)
    {
      for (auto const& stream : m_mqEchoStreams)
        {
          m_multiQsoSequencer.noteMultiTransmission (stream.message, qRound (stream.freqHz));
        }
      jtverseFlushRr73SentLogs ();
      m_mqTx.echoDue = true;
      jtverseFlushMultiTxEcho ();
    }

  if (m_multiQsoStrip)
    {
      m_multiQsoStrip->setTxReadout (
        res.numStreams, res.perStreamPowerRelSingleDb, res.peakDbfs, true);
    }
  jtverseUpdateTxMarkers ();
  return true;
#else
  Q_UNUSED (txMsgs);
  return false;
#endif
}

void omnijt::MainWindowBridge::jtverseEndMultiTx ()
{
  if (!m_mqTx.active) return;
  m_mqTx.active = false;
  m_mqTx.pending = false;
  m_mqTx.echoDue = false;
  m_mqTxTimer.stop ();
  omnijt::multiTxHandoff ().endPeriod ();
}

// ---------------------------------------------------------------------------
// alpha11: hide the stock Tx1-Tx6 block and the Call/Grid row at Max QSOs 2-3,
// show the finishing note, and collapse repeated decode-pass lines.

#include "widgets/displaytext.h"
#include "Decoder/decodedtext.h"
#include "jtverse/src/DisplayRules.hpp"
#include <QLayout>
#include <QTextBlock>
#include <QTextCursor>
#include <QToolButton>
#include <QSettings>
#include "SettingsGroup.hpp"
#include <cstdlib>

bool omnijt::MainWindowBridge::jtverseCompactLayoutWanted () const
{
  return m_multiQsoSequencer.effectiveMaxQsos () > 1
    && (mw->m_mode == "FT8" || mw->m_mode == "FT4")
    && mw->m_specOp == omnijt::SpecOp::NONE;
}

void omnijt::MainWindowBridge::jtverseEnsureTabToggleButton ()
{
  if (m_jtverseTabsToggle || !mw->ui || !mw->ui->L_Right_Controls_Middle) return;
  m_jtverseTabsToggle = new QToolButton (mw);
  m_jtverseTabsToggle->setObjectName (QStringLiteral ("jtverseTabsToggle"));
  m_jtverseTabsToggle->setAutoRaise (true);
  m_jtverseTabsToggle->setToolTip (MainWindow::tr ("Show or hide the lower-right tab panel"));
  m_jtverseTabsToggle->setFixedHeight (20);
  QObject::connect (m_jtverseTabsToggle, &QToolButton::clicked, mw, [this] () {
    m_jtverseTabsCollapsed = !m_jtverseTabsCollapsed;
    jtverseApplyTabCollapse ();
  });
  mw->ui->L_Right_Controls_Middle->addWidget (m_jtverseTabsToggle);
  m_jtverseTabsToggle->hide ();
}

void omnijt::MainWindowBridge::jtverseApplyTabCollapse ()
{
  if (!mw->ui || !mw->ui->controls_stack_widget) return;
  if (m_jtverseCompactLayout)
    {
      jtverseEnsureTabToggleButton ();
      if (m_jtverseTabsToggle)
        {
          m_jtverseTabsToggle->setText (m_jtverseTabsCollapsed ? QStringLiteral ("▸") : QStringLiteral ("▾"));
          m_jtverseTabsToggle->setToolTip (m_jtverseTabsCollapsed
            ? MainWindow::tr ("Expand lower-right tab panel")
            : MainWindow::tr ("Collapse lower-right tab panel"));
          m_jtverseTabsToggle->show ();
        }
      mw->ui->controls_stack_widget->setVisible (!m_jtverseTabsCollapsed);
    }
  else
    {
      if (m_jtverseTabsToggle) m_jtverseTabsToggle->hide ();
      mw->ui->controls_stack_widget->setVisible (!m_jtverseControlsWasHidden);
    }
  if (mw->ui->centralWidget && mw->ui->centralWidget->layout ()) mw->ui->centralWidget->layout ()->activate ();
}

void omnijt::MainWindowBridge::jtverseUpdateCompactLayout ()
{
  if (!mw->ui || !mw->ui->controls_stack_widget) return;
  bool const want = jtverseCompactLayoutWanted ();
  if (want == m_jtverseCompactLayout)
    {
      if (m_jtverseCompactLayout) jtverseApplyTabCollapse ();
      jtverseUpdateFinishingNote ();
      return;
    }

  if (want)
    {
      m_jtverseStockSplitter = mw->ui->decodes_splitter->saveState ();
      m_jtverseControlsWasHidden = mw->ui->controls_stack_widget->isHidden ();
      m_jtverseCompactLayout = true;
      // Auto-collapse the lower-right panel every time Multi-QSO turns on;
      // leave its stock contents untouched so expanding it shows the stock UI.
      m_jtverseTabsCollapsed = true;
      jtverseApplyTabCollapse ();
    }
  else
    {
      m_jtverseCompactLayout = false;
      jtverseApplyTabCollapse ();
      if (!m_jtverseStockSplitter.isEmpty ()
          && omnijt::isValidQtSplitterState (
               reinterpret_cast<unsigned char const *> (m_jtverseStockSplitter.constData ()),
               static_cast<std::size_t> (m_jtverseStockSplitter.size ())))
        {
          mw->ui->decodes_splitter->restoreState (m_jtverseStockSplitter);
        }
    }
  if (mw->ui->centralWidget && mw->ui->centralWidget->layout ()) mw->ui->centralWidget->layout ()->activate ();
  jtverseUpdateFinishingNote ();
}

// ---------------------------------------------------------------------------
// alpha12 item 3 / alpha14 item 1: clear slots immediately on band or mode change;
// same-band/mode dial moves >= 100 Hz warn once after settling without clearing slots.

void omnijt::MainWindowBridge::jtverseCheckContextChange ()
{
  QString const band = jtverseBandNow ();
  QString const mode = mw->m_mode;
  omnijt::Frequency const dial = mw->m_freqNominal;

  if (m_jtverseLastMode.isEmpty () && m_jtverseLastDialFreq == 0)
    {
      m_jtverseLastBand = band;
      m_jtverseLastMode = mode;
      m_jtverseLastDialFreq = dial;
      m_jtverseDialDebouncer.reset (static_cast<int64_t> (dial));
      return;
    }

  QString reason;
  if (!mode.isEmpty () && mode != m_jtverseLastMode)
    reason = QStringLiteral ("mode %1").arg (mode);
  else if (!band.isEmpty () && !m_jtverseLastBand.isEmpty () && band != m_jtverseLastBand)
    reason = QStringLiteral ("band %1").arg (band);

  QString const prevBand = m_jtverseLastBand;
  QString const prevMode = m_jtverseLastMode;
  omnijt::Frequency const prevDial = m_jtverseLastDialFreq;

  m_jtverseLastBand = band;
  m_jtverseLastMode = mode;
  if (dial != 0) m_jtverseLastDialFreq = dial;

  if (!reason.isEmpty ())
    {
      m_multiQsoSequencer.clearAllCooldowns ();
      m_slot3Level.reset ();
      m_reportComp.clear ();
      m_jtverseDialDebouncer.reset (static_cast<int64_t> (dial));
      jtverseClearSlotsOnContextChange (reason, prevBand, prevMode, prevDial);
      return;
    }

  int64_t const movedHz = m_jtverseDialDebouncer.update (
    static_cast<int64_t> (dial), QDateTime::currentMSecsSinceEpoch ());
  if (movedHz >= 100)
    {
      bool const hadWork = m_multiQsoSequencer.hasMultiQsoWork ()
        || m_multiQsoSequencer.hasActiveSlots ()
        || !m_multiQsoSequencer.heldLoggedQsos ().empty ()
        || m_multiQsoSequencer.hasNext ()
        || !m_pendingMultiStreamTxMsgs.empty ()
        || m_mqSession
        || m_mqTx.active;
      if (hadWork)
        {
          jtverseAlert (2, QStringLiteral ("Dial moved %1 Hz, slots kept.").arg (movedHz));
        }
    }
}

void omnijt::MainWindowBridge::jtverseClearSlotsOnContextChange (QString const& reason, QString const& prevBand,
                                                   QString const& prevMode, omnijt::Frequency prevDial)
{
  // Always drop stale band/frequency clear-spot history and pending dupe arm on QSY.
  m_dupeArm.reset ();
  m_clearSpotHistory.clear ();
  m_clearSpotHistoryPeriod.clear ();
  m_clearSpotSpectrumPrev.clear ();
  m_clearSpotDecodesCur.clear ();
  m_clearSpotDecodesPrev.clear ();
  m_clearSpotPeriod.clear ();
  m_clearSpotManualOverride = false;
  m_clearSpotState = omnijt::ClearSpotState {};

  bool const hadWork = m_multiQsoSequencer.hasMultiQsoWork ()
    || m_multiQsoSequencer.hasActiveSlots ()
    || !m_multiQsoSequencer.heldLoggedQsos ().empty ()
    || m_multiQsoSequencer.hasNext ()
    || !m_pendingMultiStreamTxMsgs.empty ()
    || m_mqSession
    || m_mqTx.active;
  if (!hadWork) return;

  bool const manualMulti = !mw->ui->cbAutoCQ->isChecked () && !mw->ui->cbAutoCall->isChecked ();
  // H4: stopTx2() only lowers CAT PTT; it leaves the Modulator streaming audio
  // (and VOX / audio-keyed rigs transmitting) until the period ends. stopTx()
  // also stops the Modulator.
  if (mw->m_transmitting || mw->m_tx_when_ready)
    {
      mw->m_tx_when_ready = false;
      mw->stopTx ();
    }
  else jtverseEndMultiTx ();
  if (manualMulti && mw->m_auto) mw->auto_tx_mode (false);
  m_useMultiStreamSentinelThisPeriod = false;
  m_pendingMultiStreamTxMsgs.clear ();
  m_mqPendingSlots.clear ();
  m_pendingMultiQsoDecodes.clear ();

  omnijt::PeriodResult releasedOnQsy;
  for (auto const& h : m_multiQsoSequencer.heldLoggedQsos ())
    {
      if (h.live) releasedOnQsy.released.push_back (h);
    }
  auto completedOnQsy = m_multiQsoSequencer.clearActiveForQsy (
    QDateTime::currentSecsSinceEpoch (),
    prevBand.toStdString (),
    prevMode.toStdString ());
  for (auto& q : completedOnQsy)
    {
      if (prevDial > 0) q.dialFreqHz = static_cast<int64_t> (prevDial);
    }
  jtverseEnqueueCompleted (completedOnQsy);
  for (auto const& q : completedOnQsy)
    {
#if !OMNIJT_RX_ONLY
      bool const live = q.live && !mw->m_diskData && !m_txGate.dummyLoadTestMode;
#else
      bool const live = false;
#endif
      if (live)
        {
          auto copy = q;
          copy.live = true;
          releasedOnQsy.released.push_back (copy);
        }
    }
  jtverseAddReleased (releasedOnQsy);

  m_mqSession = false;
  m_mqFirstPassMs = 0;
  m_jtverseDecodeDeduper.reset ();

  if (m_multiQsoStrip)
    {
      m_multiQsoStrip->setSlotCount (m_multiQsoSequencer.maxQsos ());
      m_multiQsoStrip->updateSlots (m_multiQsoSequencer.qsoSlots ());
      refreshAlpha4Next ();
      m_multiQsoStrip->setTxReadout (0, 0.0, -120.0, false);
      m_multiQsoStrip->setMultiTxIndicator (0);
      m_multiQsoStrip->setWrapUpActive (false);
    }
  jtverseUpdateTxMarkers ();
  jtverseUpdateCompactLayout ();
  jtverseAlert (0, QStringLiteral ("Slots cleared (%1)").arg (reason));
}

void omnijt::MainWindowBridge::jtverseUpdateFinishingNote ()
{
  if (!m_multiQsoStrip) return;
  std::string const note = omnijt::finishingNote (m_multiQsoSequencer.maxQsos (),
                                                  m_multiQsoSequencer.effectiveMaxQsos (),
                                                  m_multiQsoSequencer.qsoSlots ());
  m_multiQsoStrip->setFinishingNote (QString::fromUtf8 (note.c_str ()));
}

omnijt::DecodeDedupeDecision omnijt::MainWindowBridge::jtverseDedupeDecode (int window, DecodedText const& dt)
{
  omnijt::DecodeDedupeDecision d;
  if (mw->m_mode != "FT8" && mw->m_mode != "FT4") return d;
  QString const line = dt.string ();
  QString const period = line.left (line.indexOf (' ') > 0 ? line.indexOf (' ') : 6).trimmed ();
  QString const msg = dt.messageWords ().join (QLatin1Char (' ')).trimmed ();
  if (msg.isEmpty ()) return d;
  return m_jtverseDecodeDeduper.decide (window, period.toStdString (), msg.toStdString (),
                                        dt.frequencyOffset (), dt.snr ());
}

bool omnijt::MainWindowBridge::jtverseUpdateDisplayedSnr (QTextEdit * edit, DecodedText const& dt, int oldSnr, int newSnr)
{
  if (!edit) return false;
  QString const line = dt.string ();
  QString const period = line.left (line.indexOf (' ') > 0 ? line.indexOf (' ') : 6).trimmed ();
  QString const msg = dt.messageWords ().join (QLatin1Char (' ')).simplified ();
  QString const freq = QString::number (dt.frequencyOffset ());
  QTextDocument * doc = edit->document ();
  for (QTextBlock b = doc->lastBlock (); b.isValid (); b = b.previous ())
    {
      QString const t = b.text ();
      if (!t.startsWith (period)) continue;
      QString const flat = QString (t).simplified ();
      if (!flat.contains (msg, Qt::CaseInsensitive)) continue;
      // SNR field: three columns right after the time.
      int const sp = t.indexOf (' ');
      if (sp < 0) continue;
      int start = sp;
      while (start < t.size () && t[start] == ' ') ++start;
      int end = start;
      while (end < t.size () && t[end] != ' ') ++end;
      if (end <= start || end - start > 3) continue;
      bool ok = false;
      int const shown = t.mid (start, end - start).toInt (&ok);
      if (!ok || shown != oldSnr) continue;
      QString repl = QString::number (newSnr);
      while (repl.size () < end - start) repl.prepend (' ');
      if (repl.size () > end - start) continue;
      QTextCursor c (b);
      c.setPosition (b.position () + start);
      c.setPosition (b.position () + end, QTextCursor::KeepAnchor);
      QTextCharFormat const fmt = c.charFormat ();
      c.insertText (repl, fmt);
      return true;
    }
  return false;
}


// ---------------------------------------------------------------------------
// alpha11 item 5: clear-spot TX placement.

#include "jtverse/src/ClearSpot.hpp"
#include "jtverse/src/Diagnostics.hpp"
#include <QRandomGenerator>
#include <QDateTime>
extern dec_data_t dec_data;

void omnijt::MainWindowBridge::jtverseNoteDecodeForClearSpot (DecodedText const& dt)
{
  if (mw->m_mode != "FT8" && mw->m_mode != "FT4") return;
  QString const line = dt.string ();
  QString const period = line.section (' ', 0, 0).trimmed ();
  if (!period.isEmpty () && period != m_clearSpotPeriod)
    {
      m_clearSpotDecodesPrev = m_clearSpotDecodesCur;
      m_clearSpotDecodesCur.clear ();
      m_clearSpotPeriod = period;
    }
  omnijt::SpotDecode d;
  d.freqHz = dt.frequencyOffset ();
  d.snr = dt.snr ();
  m_clearSpotDecodesCur.push_back (d);
}

void omnijt::MainWindowBridge::jtverseMaybePlaceTx ()
{
  if (mw->m_mode != "FT8" && mw->m_mode != "FT4") return;

  bool busy = false;
  if (m_multiQsoSequencer.multiQsoPathActive ())
    busy = m_multiQsoSequencer.hasActiveSlots ();
  else
    busy = mw->m_QSOProgress != MainWindow::CALLING;
  // A QSO just ended: the user's manual Tx Freq choice applied to that QSO only.
  if (m_clearSpotWasBusy && !busy) { m_clearSpotManualOverride = false; m_clearSpotQsoEnded = true; }
  m_clearSpotWasBusy = busy;

  omnijt::ClearSpotGuard g;
  g.enabled = m_clearSpotEnabled;
  g.holdTxFreq = mw->ui->cbHoldTxFreq->isChecked ();
  g.manualOverride = m_clearSpotManualOverride;
  g.qsoInProgress = busy;
  g.transmitting = mw->m_transmitting || mw->m_tune || m_twoToneActive;
  g.ft8orFt4 = true;
  if (mw->m_specOp != omnijt::SpecOp::NONE) return;
  if (!omnijt::clearSpotAllowed (g)) return;

  // Spectrum: average of this period and the previous one.
  constexpr int kBins = 6827;
  std::vector<float> spectrumNow (dec_data.savg, dec_data.savg + kBins);
  omnijt::ClearSpotInput in;
  in.binHz = 1500.0 / 2048.0;
  if (m_clearSpotSpectrumPrev.size () == spectrumNow.size ())
    {
      in.spectrumDb.resize (spectrumNow.size ());
      for (size_t i = 0; i < spectrumNow.size (); ++i)
        in.spectrumDb[i] = 0.5f * (spectrumNow[i] + m_clearSpotSpectrumPrev[i]);
    }
  else
    in.spectrumDb = spectrumNow;
  m_clearSpotSpectrumPrev = spectrumNow;

  in.decodes = m_clearSpotDecodesPrev;
  in.decodes.insert (in.decodes.end (), m_clearSpotDecodesCur.begin (), m_clearSpotDecodesCur.end ());

  int streams = 1;
  if (m_multiQsoSequencer.multiQsoPathActive ())
    streams = std::min (3, std::max (1, m_multiQsoSequencer.effectiveMaxQsos ()));
  in.streams = streams;
  in.spacingHz = (mw->m_mode == "FT4") ? 100.0 : 60.0;
  in.rxHz = mw->ui->RxFreqSpinBox->value ();
  int const txFreq = mw->ui->TxFreqSpinBox->value ();
  int const xit = pendingXIT (txFreq);
  in.fakeIt = xit != 0 || (pendingXIT (1600) != 0);
  in.currentHz = txFreq;
  in.fakeItAudioHz = txFreq - xit;
  if (in.fakeIt && xit == 0)
    {
      // Split active but this TX freq happens to give XIT 0: audio = tx - ((tx/500)*500 - 1500).
      int const x = (txFreq / 500) * 500 - 1500;
      in.fakeItAudioHz = txFreq - x;
    }

  // Period history (latest last, up to 3). decodeDone can run twice per period
  // (early and final pass): replace the entry for the same period.
  omnijt::SpotPeriod per;
  per.spectrumDb = spectrumNow;
  per.decodes = m_clearSpotDecodesCur;
  if (!m_clearSpotHistoryPeriod.isEmpty () && m_clearSpotHistoryPeriod == m_clearSpotPeriod && !m_clearSpotHistory.empty ())
    m_clearSpotHistory.back () = per;
  else
    {
      m_clearSpotHistory.push_back (per);
      m_clearSpotHistoryPeriod = m_clearSpotPeriod;
    }
  while (m_clearSpotHistory.size () > 4) m_clearSpotHistory.erase (m_clearSpotHistory.begin ());
  bool const qsoEnded = m_clearSpotQsoEnded;
  m_clearSpotQsoEnded = false;
  auto const res = omnijt::chooseClearSpot (in, m_clearSpotHistory, m_clearSpotState,
      QDateTime::currentSecsSinceEpoch (), qsoEnded, [] () {
        return QRandomGenerator::global ()->generateDouble ();
      });
  if (!res.valid || !res.moved) return;
  int const target = static_cast<int> (std::lround (res.chosenHz));
  if (target == txFreq) return;
  m_clearSpotApplying = true;
  mw->ui->TxFreqSpinBox->setValue (target);
  m_clearSpotApplying = false;
  jtverseUpdateTxMarkers ();
  jtverseAlert (0, QStringLiteral ("TX moved to %1 Hz (clear)").arg (target));
  {
    omnijt::SequencerEvent e;
    e.type = "tx_move";
    e.maxQsos = m_multiQsoSequencer.maxQsos ();
    e.mode = mw->m_mode.toStdString ();
    e.band = mw->m_currentBand.toStdString ();
    e.score = res.candidates;
    e.reason = res.reason;
    e.message = "TX " + std::to_string (txFreq) + " -> " + std::to_string (target) + " Hz";
    omnijt::Diag::event (e);
  }
}


// ---------------------------------------------------------------------------
// alpha14 item 3: Wrap Up mode.

void omnijt::MainWindowBridge::jtverseFinishWrapUp ()
{
  m_multiQsoSequencer.cancelWrapUp ();
  // H3: auto_tx_mode(false) is a no-op while Auto CQ is checked (stock WSJT-Z),
  // so disarm Enable Tx the way Halt Tx does.
  if (mw->m_auto) mw->auto_tx_mode (false);
  if (mw->ui->autoButton->isChecked () || mw->m_auto)
    {
      mw->ui->autoButton->setChecked (false);
      mw->on_autoButton_clicked (false);
    }
  // H3: hold new automatic calls until the operator turns Enable Tx back on.
  // Auto Call would otherwise re-arm Enable Tx on the next decoded CQ.
  m_wrapUpHold = true;
#if !OMNIJT_RX_ONLY
  // A late 73 can free the last slot after PTT is already up.
  if (mw->m_transmitting || mw->m_tx_when_ready)
    {
      mw->m_tx_when_ready = false;
      mw->stopTx ();
    }
#endif
  m_pendingMultiStreamTxMsgs.clear ();
  m_mqPendingSlots.clear ();
  if (m_multiQsoStrip)
    {
      m_multiQsoStrip->setWrapUpActive (false);
      m_multiQsoStrip->updateSlots (m_multiQsoSequencer.qsoSlots ());
      refreshAlpha4Next ();
    }
  jtverseUpdateTxMarkers ();
  jtverseAlert (1, QStringLiteral ("Wrap-up done"));
  mw->statusBar ()->showMessage (QStringLiteral ("JTverse: Wrap-up done"), 8000);
}

void omnijt::MainWindowBridge::jtverseSetWrapUp (bool active)
{
  if (!active)
    {
      m_multiQsoSequencer.cancelWrapUp ();
      if (m_multiQsoStrip) m_multiQsoStrip->setWrapUpActive (false);
      jtverseAlert (0, QStringLiteral ("Wrap Up cancelled"));
      return;
    }

  if (m_multiQsoSequencer.multiQsoPathActive ())
    {
      bool const doneNow = m_multiQsoSequencer.activateWrapUp (false);
      if (m_multiQsoStrip)
        {
          m_multiQsoStrip->updateSlots (m_multiQsoSequencer.qsoSlots ());
          refreshAlpha4Next ();
        }
      jtverseSyncMultiUi (true);
      if (doneNow)
        {
          jtverseFinishWrapUp ();
        }
      else
        {
          if (m_multiQsoStrip) m_multiQsoStrip->setWrapUpActive (true);
          jtverseAlert (1, QStringLiteral ("Wrap Up: finishing active QSOs"));
        }
      return;
    }

  // Max QSOs 1 (single-QSO mode)
  QString current = mw->ui->dxCallEntry->text ().trimmed ();
  if (current.isEmpty ()) current = mw->m_hisCall.trimmed ();
  bool const noActiveReply = current.isEmpty () || mw->m_ntx == 1 || mw->m_ntx == 6 || mw->m_QSOProgress == MainWindow::CALLING;
  if (noActiveReply)
    {
      if (!current.isEmpty ()) jtverseReleaseSingle ();
      jtverseFinishWrapUp ();
      return;
    }
  m_multiQsoSequencer.activateWrapUp (true);
  if (m_multiQsoStrip) m_multiQsoStrip->setWrapUpActive (true);
  jtverseAlert (1, QStringLiteral ("Wrap Up: finishing %1").arg (current));
}
