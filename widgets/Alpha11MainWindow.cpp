// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// alpha11 MainWindow wiring: per-stream waterfall TX markers and mid-TX retuning.

#include "widgets/mainwindow.h"
#include "ui_mainwindow.h"
#include "widgets/widegraph.h"

#include <QStatusBar>
#include <QLocale>
#include <algorithm>
#include <utility>

void MainWindow::jtverseRememberPendingSlots ()
{
  m_mqPendingSlots = omnijt::markerSlotsFor (m_pendingMultiStreamTxMsgs,
                                            m_multiQsoSequencer.qsoSlots ());
}

void MainWindow::jtverseUpdateTxMarkers ()
{
  if (!m_wideGraph) return;
  std::vector<omnijt::TxMarker> markers;
#if !OMNIJT_RX_ONLY
  if (!m_tune && !m_twoToneActive && (m_mode == "FT8" || m_mode == "FT4"))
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
               && !m_tci_audio && (m_auto || jtverseMultiOwns ()))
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
              int const txFreq = ui->TxFreqSpinBox->value ();
              int const xit = pendingXIT (txFreq);
              omnijt::TxMode const mode = m_mode == "FT4" ? omnijt::TxMode::FT4 : omnijt::TxMode::FT8;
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
  m_wideGraph->setTxMarkers (markers);
}

// Returns true when this call has been fully handled here and setXIT must not
// apply the stock change itself.
bool MainWindow::jtverseRetuneMultiTx (int n, Frequency base)
{
  if (!m_mqTx.active || !m_mqTx.retune || m_mqTx.applying) return false;
  if (!m_useMultiStreamSentinelThisPeriod || m_tune) return false;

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

  if (!m_config.tx_QSY_allowed ())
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
          stopTx ();
          m_useMultiStreamSentinelThisPeriod = false;
          m_multiQsoSequencer.reset ();
          if (m_maxQsosCombo && m_maxQsosCombo->currentIndex () != 0)
            m_maxQsosCombo->setCurrentIndex (0);
          setDummyLoadMode (false, QStringLiteral ("digital clip"));
          QString const msg = QStringLiteral (
            "TX CLIP: %1 clipped samples (peak %2 dBFS) — TX stopped, dropped to 1 stream for session")
            .arg (res.clippedSamples).arg (res.peakDbfs, 0, 'f', 1);
          jtverseAlert (2, msg);
          statusBar ()->showMessage (msg, 15000);
        }
      else
        {
          m_mqTx.rejected = n;
          QString const msg = QStringLiteral (
            "TX: can't move to %1 Hz now; current streams stay until the next period").arg (n);
          jtverseAlert (1, msg);
          statusBar ()->showMessage (msg, 8000);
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
      m_mqTx.pendingSince = QDateTime::currentMSecsSinceEpoch ();
      if (!m_mqTxTimer.isActive ()) m_mqTxTimer.start ();
    }
  jtverseUpdateTxMarkers ();
  return true;
}

void MainWindow::jtversePollMultiTxRetune ()
{
  if (!m_mqTx.active || !m_mqTx.pending)
    {
      m_mqTxTimer.stop ();
      return;
    }
  qint64 const elapsed = QDateTime::currentMSecsSinceEpoch () - m_mqTx.pendingSince;
  if (omnijt::multiTxHandoff ().isSilentForRig () || elapsed >= 250 || elapsed < 0)
    {
      m_mqTxTimer.stop ();
      jtverseCommitMultiTxRetune ();
    }
}

void MainWindow::jtverseCommitMultiTxRetune ()
{
  if (!m_mqTx.active || !m_mqTx.pending) return;
  m_mqTx.pending = false;
  m_mqTx.txFreq = m_mqTx.pendingFreq;
  m_mqTx.xit = m_mqTx.pendingXit;
  m_mqEchoStreams = m_mqTx.pendingLogical;

  m_mqTx.applying = true;
  // The stock setter refuses changes while transmitting if the user just turned
  // the option off. The replacement is already published, so keep the rig with it.
  bool const needForce = m_transmitting && !m_config.tx_QSY_allowed ();
  if (!needForce)
    {
      setXIT (m_mqTx.txFreq, m_mqTx.pendingBase);
    }
  else
    {
      m_XIT = m_mqTx.xit;
      if (m_config.split_mode () && !m_bSimplex && m_config.is_transceiver_online ())
        {
          Frequency base = m_mqTx.pendingBase ? m_mqTx.pendingBase : m_freqNominal;
          m_freqTxNominal = base + m_XIT;
          m_config.transceiver_tx_frequency (m_freqTxNominal + m_astroCorrection.tx);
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

void MainWindow::jtverseFlushMultiTxEcho ()
{
  if (!m_mqTx.echoDue) return;
  m_mqTx.echoDue = false;
  if (!m_mqTx.active || !m_useMultiStreamSentinelThisPeriod || m_tune) return;
  for (auto const& stream : m_mqEchoStreams)
    {
      QString const text = QString::fromStdString (stream.message).trimmed ();
      int const freq = qRound (stream.freqHz);
      write_all ("Tx", text, freq);
      if (m_config.TX_messages ())
        ui->decodedTextBrowser2->displayTransmittedText (text, m_mode, freq,
              m_bFastMode, m_TRperiod, false);
    }
}

void MainWindow::jtverseEndMultiTx ()
{
  if (!m_mqTx.active) return;
  m_mqTx.active = false;
  m_mqTx.pending = false;
  m_mqTx.echoDue = false;
  m_mqTxTimer.stop ();
  omnijt::multiTxHandoff ().endPeriod ();
}
