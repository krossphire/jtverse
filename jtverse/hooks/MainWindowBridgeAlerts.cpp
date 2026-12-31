// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// alpha4 MainWindow wiring: Recent row, alert area, click-to-add from the
// decode list, the automation dupe window and the fixed 24 h manual dupe rule.
// Kept out of widgets/mainwindow.cpp; that file only gets small hooks.

#include "jtverse/hooks/MainWindowBridge.hpp"
#include "ui_mainwindow.h"
#include "jtverse/src/DuplicateRules.hpp"
#include "jtverse/ui/Theme.hpp"
#include "Decoder/decodedtext.h"
#include "models/Bands.hpp"
#include "logbook/logbook.h"
#include "widgets/logqso.h"

extern QString m_hisCall0;

extern "C" {
  void azdist_ (char* MyGrid, char* HisGrid, double* utch, int* nAz, int* nEl,
               int* nDmiles, int* nDkm, int* nHotAz, int* nHotABetter,
               int, int);
}

#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDrag>
#include <QMimeData>
#include <QMouseEvent>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextEdit>
#include <QUrl>
#include <map>
#include <set>
#include <algorithm>
#include <utility>

namespace {

QString a4Plain (QString call)
{
  call = call.trimmed ().toUpper ();
  if (call.startsWith ('<') && call.endsWith ('>')) call = call.mid (1, call.size () - 2);
  return call;
}

QString a4AdifField (QString const& rec, QString const& name)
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

// Decode lines may carry their own highlight color; pick the tag color for
// the background the tag will actually sit on.
QColor a4TagColor (QTextEdit const * browser, QTextBlock const& blk, bool warning)
{
  QColor bg = browser->palette ().color (QPalette::Base);
  auto consider = [&bg] (QBrush const& brush) {
    if (brush.style () != Qt::NoBrush && brush.color ().alpha () > 0) bg = brush.color ();
  };
  consider (blk.blockFormat ().background ());
  for (auto it = blk.begin (); !it.atEnd (); ++it)
    {
      auto const fr = it.fragment ();
      if (fr.isValid () && !fr.text ().trimmed ().isEmpty ())
        {
          consider (fr.charFormat ().background ());
          break;
        }
    }
  QColor const light (warning ? "#ff9e9e" : "#c5cfd8");
  QColor const dark (warning ? "#b71c1c" : "#444444");
  QColor const chosen = omnijt::contrastRatio (light, bg) > omnijt::contrastRatio (dark, bg) ? light : dark;
  if (omnijt::contrastRatio (chosen, bg) >= 4.5) return chosen;
  return omnijt::contrastRatio (QColor ("#ffffff"), bg) > omnijt::contrastRatio (QColor ("#000000"), bg)
    ? QColor ("#ffffff") : QColor ("#000000");
}

int a4Parity (unsigned secOfDay, QString const& mode)
{
  if (mode == "FT4") return static_cast<int> ((secOfDay * 2) / 15) % 2;
  return static_cast<int> (secOfDay / 15) % 2;
}

} // namespace

QString omnijt::MainWindowBridge::jtverseBandNow () const
{
  QString b = mw->m_currentBand.isEmpty () ? mw->m_config.bands ()->find (mw->m_freqNominal) : mw->m_currentBand;
  return b.trimmed ().toUpper ();
}

void omnijt::MainWindowBridge::jtverseAlert (int level, QString const& text)
{
  if (!m_multiQsoStrip) return;
  auto lvl = level >= 2 ? omnijt::AlertLevel::Warning : (level == 1 ? omnijt::AlertLevel::Attention : omnijt::AlertLevel::Info);
  m_multiQsoStrip->postAlert (lvl, text, QDateTime::currentSecsSinceEpoch ());
}

void omnijt::MainWindowBridge::setupAlpha4 ()
{
  if (!m_multiQsoStrip) return;
  QObject::connect (m_multiQsoStrip, &omnijt::MultiQsoSlotStrip::dropSlotRequested, mw, [this] (int slot) {
    omnijt::PeriodResult released;
    if (m_multiQsoSequencer.dropAndBackfill (slot, QDateTime::currentSecsSinceEpoch (), &released))
      {
        jtverseAddReleased (released);
        jtverseSyncMultiUi (true);
        if (jtverseMultiOwns () && !m_multiQsoSequencer.hasMultiQsoWork ()
            && !mw->ui->cbAutoCQ->isChecked () && !mw->ui->cbAutoCall->isChecked ())
          {
            if (mw->m_auto) mw->auto_tx_mode (false);
            if (mw->m_transmitting || mw->m_tx_when_ready)
              {
                mw->m_tx_when_ready = false;
                mw->stopTx ();   // H4: also stop the Modulator, not just CAT PTT
              }
            m_pendingMultiStreamTxMsgs.clear ();
            m_mqSession = false;
          }
        m_multiQsoStrip->updateSlots (m_multiQsoSequencer.qsoSlots ());
        refreshAlpha4Next ();
      }
  });
  QObject::connect (m_multiQsoStrip, &omnijt::MultiQsoSlotStrip::pauseSlotRequested, mw, [this] (int slot) {
    if (m_multiQsoSequencer.togglePauseSlot (slot))
      {
        m_multiQsoStrip->updateSlots (m_multiQsoSequencer.qsoSlots ());
      }
  });
  QObject::connect (m_multiQsoStrip, &omnijt::MultiQsoSlotStrip::logAndMoveOnRequested, mw, [this] (int slot) {
    int64_t const now = QDateTime::currentSecsSinceEpoch ();
    QString const band = jtverseBandNow ();
    omnijt::CompletedQso q;
    omnijt::PeriodResult released;
    if (m_multiQsoSequencer.logAndMoveOn (slot, now, band.toStdString (), mw->m_mode.toStdString (), &q, &released))
      {
#if !OMNIJT_RX_ONLY
        q.live = q.live && !mw->m_diskData && !m_txGate.dummyLoadTestMode;
#else
        q.live = false;
#endif
        q.dialFreqHz = static_cast<int64_t> (mw->m_freqNominal);
        if (q.live) m_multiQsoLogQueue.enqueue (q);
        for (auto& rq : released.released)
          {
            rq.live = q.live;
            rq.dialFreqHz = q.dialFreqHz;
          }
        jtverseAddReleased (released);
        jtverseSyncMultiUi (true);
        if (jtverseMultiOwns () && !m_multiQsoSequencer.hasMultiQsoWork ()
            && !mw->ui->cbAutoCQ->isChecked () && !mw->ui->cbAutoCall->isChecked ())
          {
            if (mw->m_auto) mw->auto_tx_mode (false);
            if (mw->m_transmitting || mw->m_tx_when_ready)
              {
                mw->m_tx_when_ready = false;
                mw->stopTx ();   // H4: also stop the Modulator, not just CAT PTT
              }
            m_pendingMultiStreamTxMsgs.clear ();
            m_mqSession = false;
          }
        m_multiQsoStrip->setLogQueuePending (static_cast<int> (m_multiQsoLogQueue.pending ()), m_totalLiveLogged);
        m_multiQsoStrip->updateSlots (m_multiQsoSequencer.qsoSlots ());
        refreshAlpha4Next ();
        jtverseAlert (0, QStringLiteral ("Logged: %1").arg (QString::fromStdString (q.call)));
      }
  });
  QObject::connect (m_multiQsoStrip, &omnijt::MultiQsoSlotStrip::wrapUpToggled, mw, [this] (bool active) {
    jtverseSetWrapUp (active);
  });
  QObject::connect (m_multiQsoStrip, &omnijt::MultiQsoSlotStrip::decodeDroppedOnSlot, mw, [this] (int slot, QString const& line) {
    m_a4ArmPressMs = 0;
    jtverseManualPickLine (line, slot);
  });
  QObject::connect (m_multiQsoStrip, &omnijt::MultiQsoSlotStrip::recentChipActivated, mw, [] (QString const& call) {
    if (!call.isEmpty ()) QDesktopServices::openUrl (QUrl (QStringLiteral ("https://www.qrz.com/db/") + call));
  });

  m_a4DragBrowser1 = mw->ui->decodedTextBrowser;
  m_a4DragBrowser2 = mw->ui->decodedTextBrowser2;
  m_a4DragViewport1 = mw->ui->decodedTextBrowser ? mw->ui->decodedTextBrowser->viewport () : nullptr;
  m_a4DragViewport2 = mw->ui->decodedTextBrowser2 ? mw->ui->decodedTextBrowser2->viewport () : nullptr;
  for (auto * b : {mw->ui->decodedTextBrowser, mw->ui->decodedTextBrowser2})
    {
      if (!b || !b->viewport ()) continue;
      b->viewport ()->installEventFilter (mw);
      b->setAcceptDrops (false);
    }
  m_jtverseDragReady = true;
  applyAlpha4DisplaySettings ();
}

void omnijt::MainWindowBridge::applyAlpha4DisplaySettings ()
{
  if (m_multiQsoStrip) m_multiQsoStrip->setRecentSettings (m_showRecent, m_recentCount);
}

void omnijt::MainWindowBridge::refreshAlpha4Next ()
{
  if (!m_multiQsoStrip) return;
  QString next = QString::fromStdString (m_multiQsoSequencer.nextCall ());
  auto const waiting = m_multiQsoSequencer.waitingCalls ();
  if (waiting.size () > 1) next += QStringLiteral (" (+%1)").arg (static_cast<int> (waiting.size ()) - 1);
  m_multiQsoStrip->setNext (next,
                            m_multiQsoSequencer.nextWaitingForCycle (),
                            m_multiQsoSequencer.nextTxParity ());
}

// Latest worked time for call on the current band and mode, from the imported
// log (pre-indexed) and this session. -1 if never.
int64_t omnijt::MainWindowBridge::jtverseLastWorked (QString const& call)
{
  refreshMultiQsoLogIndex ();
  std::string const band = jtverseBandNow ().toStdString ();
  std::string const mode = mw->m_mode.trimmed ().toUpper ().toStdString ();
  std::string const c = call.toStdString ();
  int64_t const a = m_mqWorkedIndex.lastWorked (c, band, mode);
  int64_t const b = m_multiQsoSequencer.sessionLastWorked (c, band, mode);
  return std::max (a, b);
}

bool omnijt::MainWindowBridge::jtverseManualPickLine (QString const& line, int preferredSlot, bool fromDoubleClick)
{
  if (m_multiQsoSequencer.maxQsos () <= 1) return false;
  if (mw->m_mode != "FT8" && mw->m_mode != "FT4") return false;

  QString const clean = line.trimmed ().left (61).remove ("TU; ");
  DecodedText dt {clean};
  QString msgText = dt.messageWords ().join (QLatin1Char (' ')).trimmed ();
  omnijt::DecodedInput in;
  if (msgText.isEmpty () || !omnijt::parseFt8Message (msgText.toStdString (), in)) return true;

  // The station we would work: for "A B ..." the sender is B; for a CQ, the CQer.
  QString from = QString::fromStdString (in.fromCall);
  QString const myCall = mw->m_config.my_callsign ().trimmed ().toUpper ();
  if (from.isEmpty () || a4Plain (from) == myCall)
    {
      // Clicked on our own transmission line or similar: ignore quietly.
      return true;
    }
  if (in.kind == omnijt::MessageKind::Unknown) return true;

  int64_t const now = QDateTime::currentSecsSinceEpoch ();
  int const parity = a4Parity (dt.timeInSeconds (), mw->m_mode);
  QString const base = QString::fromStdString (omnijt::normalizeCall (from.toStdString ()));

  // Send and log the actual received report, not the default -99 dB value.
  in.snr = dt.snr ();
  in.freqHz = dt.frequencyOffset ();

  // Enrich like the automatic path (country, distance) for the card.
  {
    QString const grid = QString::fromStdString (in.grid);
    auto const looked_up = mw->m_logBook.countries ()->lookup (from);
    in.country = looked_up.entity_name.toStdString ();
    in.continent = AD1CCty::continent (looked_up.continent);
    bool callB4 = false, countryB4 = false, gridB4 = false, contB4 = false, cqzB4 = false, ituzB4 = false;
    mw->m_logBook.match (from, mw->m_mode, grid, looked_up, callB4, countryB4, gridB4, contB4, cqzB4, ituzB4);
    in.neededDxcc = !countryB4 && !looked_up.entity_name.isEmpty ();
    in.newCall = !callB4;
    bool callB4B = false, countryB4B = false;
    mw->m_logBook.match (from, mw->m_mode, grid, looked_up, callB4B, countryB4B, gridB4, contB4, cqzB4, ituzB4, jtverseBandNow ());
    in.neededDxccOnBand = !countryB4B && !looked_up.entity_name.isEmpty ();
    if (!grid.isEmpty () && !mw->m_config.my_grid ().isEmpty ())
      {
        double utch = 0.0;
        int nAz = 0, nEl = 0, nDmiles = 0, nDkm = 0, nHotAz = 0, nHotABetter = 0;
        QByteArray myG = (mw->m_config.my_grid () + "      ").left (6).toLatin1 ();
        QByteArray hisG = (grid + "      ").left (6).toLatin1 ();
        azdist_ (myG.data (), hisG.data (), &utch, &nAz, &nEl, &nDmiles, &nDkm, &nHotAz, &nHotABetter, 6, 6);
        if (nDkm > 0) in.distanceKm = static_cast<double> (nDkm);
      }
  }

  // If the station is already in a slot or in Next, skip dupe arming so the
  // operator gets "Already in slot/Next" instead of a confusing DUPE warning.
  std::string const baseStd = base.toStdString ();
  bool alreadyInSequencer = false;
  for (auto const& s : m_multiQsoSequencer.qsoSlots ())
    if (!s.isEmpty () && omnijt::normalizeCall (s.call) == baseStd) { alreadyInSequencer = true; break; }
  if (!alreadyInSequencer)
    for (auto const& w : m_multiQsoSequencer.waitingCalls ())
      if (omnijt::normalizeCall (w) == baseStd) { alreadyInSequencer = true; break; }

  // Manual dupe rule: fixed 24 h window, independent of the automation window.
  int64_t const last = jtverseLastWorked (from);
  bool const manualDupe = !alreadyInSequencer && m_multiQsoSequencer.manualNeedsDupeArm (in, last, now);   // never for CQ POTA stations
  bool dupeConfirmed = false;
  if (manualDupe)
    {
      auto const r = m_dupeArm.click (base.toStdString (), now);
      QString const ago = QString::fromStdString (omnijt::relativeAgo (last, now));
      if (r == omnijt::DupeArm::Result::Armed)
        {
          jtverseAlert (2, QStringLiteral ("Dupe %1: Logged %2. Click again to work").arg (base, ago));
          jtverseMarkDecodeLine (base, QStringLiteral ("DUPE? click again"));
          if (m_multiQsoStrip) m_multiQsoStrip->flashRecentChip (base);
          return true;
        }
      dupeConfirmed = true;
    }
  else
    {
      m_dupeArm.reset ();
    }

  QString const myGrid = mw->m_config.my_grid ().trimmed ();
  auto const myCty = mw->m_logBook.countries ()->lookup (myCall);
  m_multiQsoSequencer.setMyStation (myCall.toStdString (), myGrid.toStdString (),
                                    AD1CCty::continent (myCty.continent),
                                    myCty.entity_name.isEmpty () ? "United States" : myCty.entity_name.toStdString ());

  auto const res = m_multiQsoSequencer.manualAdd (in, parity, now, jtverseBandNow ().toStdString (),
                                                  mw->m_mode.toStdString (), preferredSlot, dupeConfirmed);
  switch (res.status)
    {
    case omnijt::ManualAddStatus::Added:
      jtverseAlert (0, QStringLiteral ("Added: %1 to slot %2").arg (base).arg (res.slot + 1));
      break;
    case omnijt::ManualAddStatus::Replaced:
      jtverseAlert (1, QStringLiteral ("%1 replaced %2 (manual)").arg (base, QString::fromStdString (res.replacedCall)));
      break;
    case omnijt::ManualAddStatus::QueuedNext:
      jtverseAlert (1, QStringLiteral ("Next: %1 waiting for a free slot").arg (base));
      break;
    case omnijt::ManualAddStatus::CycleWait:
      jtverseAlert (1, QStringLiteral ("Cycle: %1 waiting for %2").arg (base, ((parity == 0) ? 1 : 0) == 0 ? QStringLiteral ("even") : QStringLiteral ("odd")));
      break;
    case omnijt::ManualAddStatus::AlreadyActive:
      jtverseAlert (0, QStringLiteral ("Already: %1 is in a slot or in Next").arg (base));
      break;
    case omnijt::ManualAddStatus::Invalid:
      break;
    }
  if (dupeConfirmed && res.status != omnijt::ManualAddStatus::Invalid && res.status != omnijt::ManualAddStatus::AlreadyActive)
    {
      jtverseAlert (2, QStringLiteral ("Dupe %1: added manually").arg (base));
    }
  if (res.status == omnijt::ManualAddStatus::Added || res.status == omnijt::ManualAddStatus::Replaced
      || res.status == omnijt::ManualAddStatus::QueuedNext || res.status == omnijt::ManualAddStatus::CycleWait)
    {
      if (mw->m_specOp == omnijt::SpecOp::NONE)
        {
          bool const autoOn = mw->ui->cbAutoCQ->isChecked () || mw->ui->cbAutoCall->isChecked ();
          m_mqSession = true;
          m_multiQsoSequencer.setOperatorManual (!autoOn);
          if (!autoOn) jtverseSyncMultiUi (true);
        }
      // alpha12 item 2: honor QuickCall ("Double-click on call sets Tx enable") in multi-QSO mode.
      if (fromDoubleClick && mw->m_config.quick_call () && !mw->m_auto)
        {
          mw->auto_tx_mode (true);
        }
    }
  if (m_multiQsoStrip)
    {
      m_multiQsoStrip->updateSlots (m_multiQsoSequencer.qsoSlots ());
      refreshAlpha4Next ();
    }
  return true;
}

void omnijt::MainWindowBridge::jtverseMarkDecodeLine (QString const& baseCall, QString const& tag)
{
  for (auto * b : {mw->ui->decodedTextBrowser, mw->ui->decodedTextBrowser2})
    {
      if (!b) continue;
      QTextCursor cur = b->textCursor ();
      QTextBlock blk = cur.block ();
      QString const t = blk.text ();
      if (!t.contains (baseCall, Qt::CaseInsensitive)) continue;
      if (t.contains (tag)) continue;
      QTextCursor end (blk);
      end.movePosition (QTextCursor::EndOfBlock);
      QTextCharFormat f;
      f.setForeground (a4TagColor (b, blk, true));
      f.setFontWeight (QFont::Bold);
      QString pad = t.size () < 62 ? QString (62 - t.size (), QLatin1Char (' ')) : QStringLiteral ("  ");
      end.insertText (pad + QLatin1Char ('[') + tag + QLatin1Char (']'), f);
    }
}

// Quiet grey WORKED tag for decodes inside the automation dupe window.
void omnijt::MainWindowBridge::jtverseTagWorkedDecode (DecodedText const& dt, omnijt::DecodedInput const& in)
{
  QString const from = QString::fromStdString (in.fromCall);
  if (from.isEmpty ()) return;
  m_multiQsoSequencer.noteCq (in);
  int64_t const now = QDateTime::currentSecsSinceEpoch ();
  int64_t const last = jtverseLastWorked (from);
  if (last < 0 || !m_multiQsoSequencer.autoDupe (in, last, now)) return;
  QString const tag = QStringLiteral ("WORKED ") + QString::fromStdString (omnijt::relativeAgo (last, now));
  QString const msg = dt.messageWords ().join (QLatin1Char (' ')).trimmed ();
  for (auto * b : {mw->ui->decodedTextBrowser, mw->ui->decodedTextBrowser2})
    {
      if (!b) continue;
      // Find the newest block that holds this decode.
      QTextBlock blk = b->document ()->lastBlock ();
      for (int n = 0; n < 40 && blk.isValid (); ++n, blk = blk.previous ())
        {
          QString const t = blk.text ();
          if (msg.isEmpty () || !t.contains (msg)) continue;
          if (t.contains (QStringLiteral ("WORKED "))) break;
          QTextCursor end (blk);
          end.movePosition (QTextCursor::EndOfBlock);
          QTextCharFormat f;
          f.setForeground (a4TagColor (b, blk, false));
          QString pad = t.size () < 62 ? QString (62 - t.size (), QLatin1Char (' ')) : QStringLiteral ("  ");
          end.insertText (pad + tag, f);
          break;
        }
    }
  if (m_multiQsoStrip) m_multiQsoStrip->flashRecentChip (QString::fromStdString (omnijt::normalizeCall (from.toStdString ())));
}

void omnijt::MainWindowBridge::jtverseNoteStockQso (QDateTime const& on, QString const& call, QString const& grid,
                                      QString const& mode, QString const& rptSent, QString const& rptRcvd)
{
  // Multi-QSO completions normally come from the sequencer. A stock-logged
  // contact is still real and belongs in Recent.
  if (m_multiQsoSequencer.maxQsos () > 1)
    {
      for (auto const& s : m_multiQsoSequencer.qsoSlots ())
        if (!s.isEmpty () && s.step == omnijt::QsoStep::Logged
            && omnijt::normalizeCall (s.call) == omnijt::normalizeCall (call.toStdString ()))
          {
            // The sequencer completed this slot. If it was not an on-air completion,
            // the contact the operator now logs still belongs in Recent.
            for (auto const& h : m_multiQsoSequencer.heldLoggedQsos ())
              if (h.live && omnijt::normalizeCall (h.call) == omnijt::normalizeCall (call.toStdString ()))
                return;
          }
    }
  omnijt::RecentEntry e;
  e.call = call.toUpper ().toStdString ();
  e.grid = grid.toStdString ();
  e.mode = mode.toStdString ();
  e.band = jtverseBandNow ().toStdString ();
  e.rptSent = rptSent.toStdString ();
  e.rptRcvd = rptRcvd.toStdString ();
  e.timeUtcSec = on.isValid () ? on.toSecsSinceEpoch () : QDateTime::currentSecsSinceEpoch ();
  auto const cty = mw->m_logBook.countries ()->lookup (call);
  e.country = cty.entity_name.toStdString ();
  m_recent.add (e);
  if (m_multiQsoStrip) m_multiQsoStrip->setRecent (m_recent);
}

// Drag a decode line from either decode window onto a slot card.
bool omnijt::MainWindowBridge::jtverseDragFilter (QObject * object, QEvent * event)
{
  // alpha12 item 6: never touch ui->decodedTextBrowser* before setupAlpha4() has run
  // (or during teardown). Using cached QPointers avoids calling viewport() in eventFilter.
  if (!m_jtverseDragReady || !object) return false;
  QWidget * vp = nullptr;
  QTextEdit * browser = nullptr;
  if (m_a4DragViewport1 && object == m_a4DragViewport1)
    {
      vp = m_a4DragViewport1;
      browser = m_a4DragBrowser1;
    }
  else if (m_a4DragViewport2 && object == m_a4DragViewport2)
    {
      vp = m_a4DragViewport2;
      browser = m_a4DragBrowser2;
    }
  if (!vp || !browser) return false;
  if (m_multiQsoSequencer.maxQsos () <= 1) return false;

  if (event->type () == QEvent::MouseButtonPress)
    {
      auto * me = static_cast<QMouseEvent *> (event);
      if (me->button () == Qt::LeftButton)
        {
          m_a4DragStart = me->pos ();
          m_a4DragLine = browser->cursorForPosition (me->pos ()).block ().text ();
        }
    }
  else if (event->type () == QEvent::MouseMove)
    {
      auto * me = static_cast<QMouseEvent *> (event);
      if ((me->buttons () & Qt::LeftButton) && !m_a4DragLine.isEmpty ()
          && (me->pos () - m_a4DragStart).manhattanLength () >= QApplication::startDragDistance () * 2)
        {
          QDrag drag (browser);
          auto * mime = new QMimeData;
          mime->setText (m_a4DragLine);
          drag.setMimeData (mime);
          m_a4DragLine.clear ();
          drag.exec (Qt::CopyAction);
          return true;
        }
    }
  return false;
}

// ---------------------------------------------------------------------------
// alpha8: Auto CQ / Auto Call station selection at Max QSOs = 1.
// The sequencer only selects, bumps or drops a station. Stock WSJT-Z generates
// Tx1-Tx5 and transmits through its single-stream path.
// ---------------------------------------------------------------------------

bool omnijt::MainWindowBridge::jtverseSingleAuto () const
{
  return !m_multiQsoSequencer.multiQsoPathActive ()
    && (mw->m_mode == "FT8" || mw->m_mode == "FT4")
    && (mw->ui->cbAutoCQ->isChecked () || mw->ui->cbAutoCall->isChecked ())
    && !mw->ui->cb_autoCallNext->isChecked ()   // stock Pounce locks onto the operator's call
    && mw->m_specOp == Configuration::SpecialOperatingActivity::NONE;
}

// H3: after Wrap Up finishes, Enable Tx is off and stays off. Auto Call would
// otherwise pick the next CQ and call auto_tx_mode(true). The hold ends when
// Enable Tx is seen on again before this decode pass (operator re-armed it),
// or when a manual multi-QSO session starts.
bool omnijt::MainWindowBridge::jtverseWrapUpHoldActive ()
{
  if (!m_wrapUpHold) return false;
  if (mw->m_auto)
    {
      m_wrapUpHold = false;
      return false;
    }
  return true;
}

void omnijt::MainWindowBridge::jtverseReleaseSingle ()
{
  mw->clearDX ();
  mw->m_nextCall.clear ();
  mw->m_priorityCall.clear ();
  m_singleAutoCall.clear ();
  m_singleLogged = false;
  mw->m_bAutoReply = false;
  mw->m_ntx = 6;
  mw->ui->txrb6->setChecked (true);
  mw->m_QSOProgress = MainWindow::CALLING;
  mw->m_bCallingCQ = mw->ui->cbAutoCQ->isChecked () && mw->m_auto;
  if (!mw->ui->cbAutoCQ->isChecked () && mw->m_auto) mw->auto_tx_mode (false);
}

void omnijt::MainWindowBridge::jtverseRunSingleAuto ()
{
  std::vector<omnijt::DecodedInput> pending;
  pending.swap (m_pendingMultiQsoDecodes);
  QVector<QString> lines;
  QVector<bool> filteredLines;
  std::swap (lines, m_singleDecodeLines);
  std::swap (filteredLines, m_singleDecodeFiltered);

  if (!jtverseSingleAuto ()) return;

#if OMNIJT_RX_ONLY
  bool const rxOnly = true;
#else
  bool const rxOnly = false;
#endif
  if (rxOnly || mw->m_diskData || mw->m_transmitting || mw->m_tune) return;

  bool const autoCq = mw->ui->cbAutoCQ->isChecked ();
  // Do not restart Auto CQ after the operator has disabled Enable Tx.
  if (autoCq && !mw->m_auto) return;
  if (jtverseWrapUpHoldActive ()) return;   // H3: Wrap Up finished; wait for Enable Tx
  if (mw->logQSOTimer.isActive ()) return;

  QString current = mw->ui->dxCallEntry->text ().trimmed ();
  if (current.isEmpty ()) current = mw->m_hisCall.trimmed ();

  if (m_multiQsoSequencer.wrapUpActive ())
    {
      bool const coldOrDone = current.isEmpty ()
        || (m_singleLogged && !(mw->m_auto && (mw->m_ntx == 4 || mw->m_ntx == 5) && mw->m_QSOProgress >= MainWindow::ROGERS))
        || (!m_singleLogged && (mw->m_ntx == 1 || mw->m_ntx == 6 || mw->m_QSOProgress == MainWindow::CALLING));
      if (coldOrDone)
        {
          if (!current.isEmpty () && !m_singleLogged && mw->m_ntx == 1) jtverseReleaseSingle ();
          jtverseFinishWrapUp ();
          return;
        }
    }

    if (!current.isEmpty ())
    {
      if (m_singleLogged)
        {
          // Let stock sequencing finish a final RR73 or 73 before moving on.
          if (mw->m_auto && (mw->m_ntx == 4 || mw->m_ntx == 5) && mw->m_QSOProgress >= MainWindow::ROGERS) return;
          current.clear ();
        }
      else if (mw->m_ntx == 6 || mw->m_QSOProgress == MainWindow::CALLING)
        {
          current.clear ();
        }
      else if (mw->m_ntx == 5)
        {
          return;   // final 73 is pending
        }
    }

  QString const myCall = mw->m_config.my_callsign ().trimmed ();
  QString const myGrid = mw->m_config.my_grid ().trimmed ();
  auto const myCty = mw->m_logBook.countries ()->lookup (myCall);
  m_multiQsoSequencer.setMyStation (
    myCall.toStdString (), myGrid.toStdString (), AD1CCty::continent (myCty.continent),
    myCty.entity_name.isEmpty () ? "United States" : myCty.entity_name.toStdString ());
  m_multiQsoSequencer.setMode (autoCq ? omnijt::SequencerMode::Run : omnijt::SequencerMode::Hunt);

  int const rxParity = m_lastMultiQsoRxParity;
  if (!mw->m_filterCacheValid) mw->rebuildFilterCache ();

  std::vector<omnijt::DecodedInput> feed;
  std::vector<int> source;
  std::map<std::string, std::set<std::string>> callersOf;
  for (auto const& d : pending)
    {
      if (d.kind != omnijt::MessageKind::CQ && !d.toCall.empty () && !d.fromCall.empty ())
        callersOf[d.toCall].insert (d.fromCall);
    }
  std::string const my = omnijt::normalizeCall (myCall.toStdString ());
  for (size_t i = 0; i < pending.size (); ++i)
    {
      auto d = pending[i];
      bool const isCurrent = !current.isEmpty ()
        && omnijt::normalizeCall (d.fromCall) == omnijt::normalizeCall (current.toStdString ());
      QString const from = QString::fromStdString (d.fromCall);
      bool excluded = static_cast<int> (i) >= filteredLines.size () || filteredLines[static_cast<int> (i)];
      if (mw->m_ignoredStationsCache.contains (from)
          || mw->m_ignoredStationsCache.contains (Radio::base_callsign (from))) excluded = true;
      if (d.periodParity != rxParity) excluded = true;
      if (!autoCq && mw->m_TxFirstLock && mw->ui->txFirstCheckBox->isChecked () != (d.periodParity != 0)) excluded = true;

      if (excluded && !isCurrent) continue;
      auto it = callersOf.find (d.fromCall);
      if (it != callersOf.end ())
        {
          int n = static_cast<int> (it->second.size ());
          if (it->second.count (my)) --n;
          d.pileupCount = std::max (0, n);
        }
      feed.push_back (d);
      source.push_back (static_cast<int> (i));
    }

  omnijt::SingleQsoState state;
  state.call = current.toStdString ();
  if (!current.isEmpty ())
    {
      state.manual = m_singleAutoCall.isEmpty ()
        || omnijt::normalizeCall (m_singleAutoCall.toStdString ()) != omnijt::normalizeCall (current.toStdString ());
      switch (mw->m_ntx)
        {
        case 1: state.step = omnijt::QsoStep::Grid; break;
        case 2: state.step = omnijt::QsoStep::Report; break;
        case 3: state.step = omnijt::QsoStep::RReport; break;
        case 4:
        case 5: state.step = omnijt::QsoStep::RR73; break;
        default: break;
        }
    }

  auto const decision = m_multiQsoSequencer.processSingle (
    feed, state, rxParity, QDateTime::currentSecsSinceEpoch (),
    jtverseBandNow ().toStdString (), mw->m_mode.toStdString ());

  if (decision.action == omnijt::SingleAction::None) return;
  if (decision.action == omnijt::SingleAction::Drop)
    {
      jtverseReleaseSingle ();
      return;
    }
  if (decision.decodeIndex < 0 || static_cast<size_t> (decision.decodeIndex) >= source.size ())
    {
      m_multiQsoSequencer.clearSingle ();
      return;
    }
  int const idx = source[static_cast<size_t> (decision.decodeIndex)];
  if (idx < 0 || idx >= lines.size ())
    {
      m_multiQsoSequencer.clearSingle ();
      return;
    }

  // Reset stock QSO fields, keeping Tx enabled only if we immediately replace it.
  bool const wasAuto = mw->m_auto;
  mw->clearDX ();
  mw->m_nextCall.clear ();
  mw->m_priorityCall.clear ();
  m_singleLogged = false;
  mw->set_dateTimeQSO (-1);

  DecodedText chosen {lines[idx]};
  mw->m_bDoubleClicked = true;
  ::m_hisCall0 = mw->m_hisCall;
  mw->m_bAutoReply = autoCq;
  mw->processMessage (chosen, Qt::NoModifier);
  mw->m_bDoubleClicked = false;

  QString const selected = mw->ui->dxCallEntry->text ().trimmed ();
  if (selected.isEmpty ()
      || omnijt::normalizeCall (selected.toStdString ()) != omnijt::normalizeCall (decision.call))
    {
      m_multiQsoSequencer.clearSingle ();
      jtverseReleaseSingle ();
      return;
    }
  m_singleAutoCall = selected;
  mw->tx_watchdog (false);
  if (!mw->m_auto || !wasAuto) mw->auto_tx_mode (true);
}

// H2: at Max QSOs 2-3 jtverseSingleAuto() is false, so the stock WSJT-Z hooks
// that only tested it let ZProcess() / auto_sequence() / callsignFiltered()
// run their own Auto Call logic and call auto_tx_mode(true), e.g. after Halt Tx
// or in the first period after startup or a band change (before m_mqSession).
bool omnijt::MainWindowBridge::jtverseAutomationOwns () const
{
  if (jtverseSingleAuto ()) return true;
  if (!m_multiQsoSequencer.multiQsoPathActive ()) return false;
  if (mw->m_mode != "FT8" && mw->m_mode != "FT4") return false;
  if (mw->m_specOp != omnijt::SpecOp::NONE) return false;
  if (mw->ui->cb_autoCallNext->isChecked ()) return false;   // stock Pounce keeps its own handling
  return mw->ui->cbAutoCQ->isChecked () || mw->ui->cbAutoCall->isChecked ()
    || m_mqSession || m_multiQsoSequencer.hasMultiQsoWork ();
}

// ---------------------------------------------------------------------------
// alpha9 helpers

bool omnijt::MainWindowBridge::jtverseMultiOwns () const
{
  return m_multiQsoSequencer.multiQsoPathActive ()
    && (mw->m_mode == "FT8" || mw->m_mode == "FT4")
    && mw->m_specOp == omnijt::SpecOp::NONE
    && (m_mqSession || m_multiQsoSequencer.hasMultiQsoWork ())
    && !m_twoToneActive && !mw->m_tune;
}

void omnijt::MainWindowBridge::jtverseSyncMultiUi (bool rebuildTx)
{
  if (!jtverseMultiOwns ()) return;
  jtverseSyncMultiUiImpl (rebuildTx);
  jtverseUpdateTxMarkers ();
}

void omnijt::MainWindowBridge::jtverseSyncMultiUiImpl (bool rebuildTx)
{
  int const maxQsos = std::min (m_multiQsoSequencer.effectiveMaxQsos (), omnijt::MultiStreamTx::kMaxStreams);
  if (rebuildTx)
    {
      std::vector<std::string> tx;
      for (auto const& s : m_multiQsoSequencer.qsoSlots ())
        {
          if (!s.nextTxMessage.empty () && static_cast<int> (tx.size ()) < maxQsos)
            tx.push_back (s.nextTxMessage);
        }
      if (dummyLoadPathActive ())
        {
          int const keep = dummyLoadStreamCap (static_cast<int> (tx.size ()));
          tx.resize (static_cast<std::size_t> (std::max (0, keep)));
        }
      m_pendingMultiStreamTxMsgs = tx;
      jtverseRememberPendingSlots ();
      if (!tx.empty ()) m_lastTxPrepareFailBucket = -1;
    }

  int txParity = m_multiQsoSequencer.lockedTxParity ();
  if (txParity < 0)
    for (auto const& s : m_multiQsoSequencer.qsoSlots ())
      if (!s.nextTxMessage.empty ()) { txParity = s.txParity; break; }
  // Keep Tx even/1st aligned with active slots' locked TX parity (unless operator locked TxFirst).
  if (txParity >= 0 && !mw->m_transmitting && !mw->m_TxFirstLock)
    {
      bool const first = txParity == 0;
      if (mw->ui->txFirstCheckBox->isChecked () != first) mw->ui->txFirstCheckBox->setChecked (first);
      mw->m_txFirst = first;
    }
}

void omnijt::MainWindowBridge::jtverseAddReleased (omnijt::PeriodResult const& res)
{
  for (auto const& q : res.released)
    {
      if (!q.live) continue; // Recent lists only actual logged or on-air contacts.
      omnijt::RecentEntry e;
      e.call = q.call; e.grid = q.grid; e.country = q.country; e.band = q.band; e.mode = q.mode;
      e.rptSent = q.rptSent; e.rptRcvd = q.rptRcvd; e.distanceKm = q.distanceKm;
      e.timeUtcSec = q.timeOffUtcSec > 0 ? q.timeOffUtcSec : q.timeOnUtcSec;
      e.newDxcc = q.newDxcc; e.newBand = q.newBand && !q.newDxcc; e.newCall = q.newCall && !q.newDxcc && !q.newBand;
      m_recent.add (e);
    }
  if (!res.released.empty () && m_multiQsoStrip) m_multiQsoStrip->setRecent (m_recent);
}

void omnijt::MainWindowBridge::jtverseEnqueueCompleted (std::vector<omnijt::CompletedQso> completed)
{
  int const maxQsos = m_multiQsoSequencer.effectiveMaxQsos ();
  for (auto q : completed)
    {
#if !OMNIJT_RX_ONLY
      q.live = q.live && !mw->m_diskData && !m_txGate.dummyLoadTestMode;
#else
      q.live = false;
#endif
      if (q.dialFreqHz <= 0) q.dialFreqHz = static_cast<int64_t> (mw->m_freqNominal);
      m_multiQsoSequencer.markReleasedOrigin (q.call, q.live, q.dialFreqHz);
      if (q.live) m_multiQsoLogQueue.enqueue (q);
      omnijt::Diag::instance ().recordQsoOutcome (maxQsos, true, 4);
    }
  if (m_multiQsoStrip)
    {
      m_multiQsoStrip->setLogQueuePending (static_cast<int> (m_multiQsoLogQueue.pending ()), m_totalLiveLogged);
    }
}

void omnijt::MainWindowBridge::jtverseFlushRr73SentLogs ()
{
  auto completed = m_multiQsoSequencer.flushCompletedRr73Sent (
    QDateTime::currentSecsSinceEpoch (),
    jtverseBandNow ().toStdString (),
    mw->m_mode.toStdString ());
  if (completed.empty ()) return;
  jtverseEnqueueCompleted (std::move (completed));
  if (m_multiQsoStrip) m_multiQsoStrip->updateSlots (m_multiQsoSequencer.qsoSlots ());
}

void omnijt::MainWindowBridge::jtverseWriteLiveMultiLog (omnijt::CompletedQso const& q)
{
  // Use the stock logger so the contact reaches wsjtx.log, wsjtx_log.adi and
  // the external logger. Preserve the stock controls used by other streams.
  auto const his = mw->m_hisCall;
  auto const hisGrid = mw->m_hisGrid;
  auto const dxCall = mw->ui->dxCallEntry->text ();
  auto const dxGrid = mw->ui->dxGridEntry->text ();
  auto const sent = mw->m_rptSent;
  auto const rcvd = mw->m_rptRcvd;
  auto const progress = mw->m_QSOProgress;
  auto const ntx = mw->m_ntx;
  auto const dateOn = mw->m_dateTimeQSOOn;
  QStringList const tx = {mw->ui->tx1->text (), mw->ui->tx2->text (), mw->ui->tx3->text (), mw->ui->tx4->text ()};
  auto const tx5 = mw->ui->tx5->currentText ();
  auto const tx6 = mw->ui->tx6->text ();

  QDateTime const on = QDateTime::fromSecsSinceEpoch (q.timeOnUtcSec, Qt::UTC);
  QDateTime const off = QDateTime::fromSecsSinceEpoch (
      q.timeOffUtcSec > 0 ? q.timeOffUtcSec : q.timeOnUtcSec, Qt::UTC);
  qint64 const dial = q.dialFreqHz > 0 ? q.dialFreqHz : static_cast<qint64> (mw->m_freqNominal);
  qint64 const txOffset = q.txFreqHz > 0 ? static_cast<qint64> (q.txFreqHz)
                                         : static_cast<qint64> (mw->ui->TxFreqSpinBox->value ());
  QString received = QString::fromStdString (q.rptRcvd);
  if (received.startsWith ('R')) received.remove (0, 1);

  m_mqWritingLiveLog = true;
  mw->m_logDlg->initLogQSO (QString::fromStdString (q.call), QString::fromStdString (q.grid),
                       QString::fromStdString (q.mode), QString::fromStdString (q.rptSent), received,
                       on, off, dial + txOffset, false, QString {}, QString {}, true);
  m_mqWritingLiveLog = false;

  mw->m_hisCall = his; mw->m_hisGrid = hisGrid;
  mw->ui->dxCallEntry->setText (dxCall);
  mw->ui->dxGridEntry->setText (dxGrid);
  mw->m_rptSent = sent; mw->m_rptRcvd = rcvd;
  mw->m_QSOProgress = progress;
  mw->m_dateTimeQSOOn = dateOn;
  mw->ui->tx1->setText (tx[0]); mw->ui->tx2->setText (tx[1]);
  mw->ui->tx3->setText (tx[2]); mw->ui->tx4->setText (tx[3]);
  mw->ui->tx5->setCurrentText (tx5);
  mw->ui->tx6->setText (tx6);
  mw->m_ntx = ntx;
  switch (ntx)
    {
    case 1: mw->ui->txrb1->setChecked (true); break;
    case 2: mw->ui->txrb2->setChecked (true); break;
    case 3: mw->ui->txrb3->setChecked (true); break;
    case 4: mw->ui->txrb4->setChecked (true); break;
    case 5: mw->ui->txrb5->setChecked (true); break;
    case 6: mw->ui->txrb6->setChecked (true); break;
    default: break;
    }
}
