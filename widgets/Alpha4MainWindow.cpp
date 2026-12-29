// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// alpha4 MainWindow wiring: Recent row, alert area, click-to-add from the
// decode list, the automation dupe window and the fixed 24 h manual dupe rule.
// Kept out of widgets/mainwindow.cpp; that file only gets small hooks.

#include "widgets/mainwindow.h"
#include "ui_mainwindow.h"
#include "omnijt/Alpha4Common.hpp"
#include "Decoder/decodedtext.h"
#include "models/Bands.hpp"
#include "logbook/logbook.h"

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
#include <QUrl>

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

int a4Parity (unsigned secOfDay, QString const& mode)
{
  if (mode == "FT4") return static_cast<int> ((secOfDay * 2) / 15) % 2;
  return static_cast<int> (secOfDay / 15) % 2;
}

} // namespace

QString MainWindow::jtverseBandNow () const
{
  QString b = m_currentBand.isEmpty () ? m_config.bands ()->find (m_freqNominal) : m_currentBand;
  return b.trimmed ().toUpper ();
}

void MainWindow::jtverseAlert (int level, QString const& text)
{
  if (!m_multiQsoStrip) return;
  auto lvl = level >= 2 ? omnijt::AlertLevel::Warning : (level == 1 ? omnijt::AlertLevel::Attention : omnijt::AlertLevel::Info);
  m_multiQsoStrip->postAlert (lvl, text, QDateTime::currentSecsSinceEpoch ());
}

void MainWindow::setupAlpha4 ()
{
  if (!m_multiQsoStrip) return;
  connect (m_multiQsoStrip, &omnijt::MultiQsoSlotStrip::dropSlotRequested, this, [this] (int slot) {
    if (m_multiQsoSequencer.dropSlot (slot))
      {
        m_multiQsoStrip->updateSlots (m_multiQsoSequencer.qsoSlots ());
        refreshAlpha4Next ();
      }
  });
  connect (m_multiQsoStrip, &omnijt::MultiQsoSlotStrip::pauseSlotRequested, this, [this] (int slot) {
    if (m_multiQsoSequencer.togglePauseSlot (slot))
      {
        m_multiQsoStrip->updateSlots (m_multiQsoSequencer.qsoSlots ());
      }
  });
  connect (m_multiQsoStrip, &omnijt::MultiQsoSlotStrip::decodeDroppedOnSlot, this, [this] (int slot, QString const& line) {
    m_a4ArmPressMs = 0;
    jtverseManualPickLine (line, slot);
  });
  connect (m_multiQsoStrip, &omnijt::MultiQsoSlotStrip::recentChipActivated, this, [] (QString const& call) {
    if (!call.isEmpty ()) QDesktopServices::openUrl (QUrl (QStringLiteral ("https://www.qrz.com/db/") + call));
  });

  for (auto * b : {ui->decodedTextBrowser, ui->decodedTextBrowser2})
    {
      if (!b) continue;
      b->viewport ()->installEventFilter (this);
      b->setAcceptDrops (false);
    }
  applyAlpha4DisplaySettings ();
}

void MainWindow::applyAlpha4DisplaySettings ()
{
  if (m_multiQsoStrip) m_multiQsoStrip->setRecentSettings (m_showRecent, m_recentCount);
}

void MainWindow::refreshAlpha4Next ()
{
  if (!m_multiQsoStrip) return;
  m_multiQsoStrip->setNext (QString::fromStdString (m_multiQsoSequencer.nextCall ()),
                            m_multiQsoSequencer.nextWaitingForCycle (),
                            m_multiQsoSequencer.nextTxParity ());
}

// Latest worked time for call on the current band and mode, from the imported
// log (pre-indexed) and this session. -1 if never.
int64_t MainWindow::jtverseLastWorked (QString const& call)
{
  refreshMultiQsoLogIndex ();
  std::string const band = jtverseBandNow ().toStdString ();
  std::string const mode = m_mode.trimmed ().toUpper ().toStdString ();
  std::string const c = call.toStdString ();
  int64_t const a = m_mqWorkedIndex.lastWorked (c, band, mode);
  int64_t const b = m_multiQsoSequencer.sessionLastWorked (c, band, mode);
  return std::max (a, b);
}

bool MainWindow::jtverseManualPickLine (QString const& line, int preferredSlot)
{
  if (m_multiQsoSequencer.maxQsos () <= 1) return false;
  if (m_mode != "FT8" && m_mode != "FT4") return false;

  QString const clean = line.trimmed ().left (61).remove ("TU; ");
  DecodedText dt {clean};
  QString msgText = dt.messageWords ().join (QLatin1Char (' ')).trimmed ();
  omnijt::DecodedInput in;
  if (msgText.isEmpty () || !omnijt::parseFt8Message (msgText.toStdString (), in)) return true;

  // The station we would work: for "A B ..." the sender is B; for a CQ, the CQer.
  QString from = QString::fromStdString (in.fromCall);
  QString const myCall = m_config.my_callsign ().trimmed ().toUpper ();
  if (from.isEmpty () || a4Plain (from) == myCall)
    {
      // Clicked on our own transmission line or similar: ignore quietly.
      return true;
    }
  if (in.kind == omnijt::MessageKind::Unknown) return true;

  int64_t const now = QDateTime::currentSecsSinceEpoch ();
  int const parity = a4Parity (dt.timeInSeconds (), m_mode);
  QString const base = QString::fromStdString (omnijt::normalizeCall (from.toStdString ()));

  // Enrich like the automatic path (country, distance) for the card.
  {
    QString const grid = QString::fromStdString (in.grid);
    auto const looked_up = m_logBook.countries ()->lookup (from);
    in.country = looked_up.entity_name.toStdString ();
    in.continent = AD1CCty::continent (looked_up.continent);
    bool callB4 = false, countryB4 = false, gridB4 = false, contB4 = false, cqzB4 = false, ituzB4 = false;
    m_logBook.match (from, m_mode, grid, looked_up, callB4, countryB4, gridB4, contB4, cqzB4, ituzB4);
    in.neededDxcc = !countryB4 && !looked_up.entity_name.isEmpty ();
    in.newCall = !callB4;
    bool callB4B = false, countryB4B = false;
    m_logBook.match (from, m_mode, grid, looked_up, callB4B, countryB4B, gridB4, contB4, cqzB4, ituzB4, jtverseBandNow ());
    in.neededDxccOnBand = !countryB4B && !looked_up.entity_name.isEmpty ();
    if (!grid.isEmpty () && !m_config.my_grid ().isEmpty ())
      {
        double utch = 0.0;
        int nAz = 0, nEl = 0, nDmiles = 0, nDkm = 0, nHotAz = 0, nHotABetter = 0;
        QByteArray myG = (m_config.my_grid () + "      ").left (6).toLatin1 ();
        QByteArray hisG = (grid + "      ").left (6).toLatin1 ();
        azdist_ (myG.data (), hisG.data (), &utch, &nAz, &nEl, &nDmiles, &nDkm, &nHotAz, &nHotABetter, 6, 6);
        if (nDkm > 0) in.distanceKm = static_cast<double> (nDkm);
      }
  }

  // Manual dupe rule: fixed 24 h window, independent of the automation window.
  int64_t const last = jtverseLastWorked (from);
  bool const manualDupe = m_multiQsoSequencer.manualNeedsDupeArm (in, last, now);   // never for CQ POTA stations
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

  QString const myGrid = m_config.my_grid ().trimmed ();
  auto const myCty = m_logBook.countries ()->lookup (myCall);
  m_multiQsoSequencer.setMyStation (myCall.toStdString (), myGrid.toStdString (),
                                    AD1CCty::continent (myCty.continent),
                                    myCty.entity_name.isEmpty () ? "United States" : myCty.entity_name.toStdString ());

  auto const res = m_multiQsoSequencer.manualAdd (in, parity, now, jtverseBandNow ().toStdString (),
                                                  m_mode.toStdString (), preferredSlot, dupeConfirmed);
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
  if (m_multiQsoStrip)
    {
      m_multiQsoStrip->updateSlots (m_multiQsoSequencer.qsoSlots ());
      refreshAlpha4Next ();
    }
  return true;
}

void MainWindow::jtverseMarkDecodeLine (QString const& baseCall, QString const& tag)
{
  for (auto * b : {ui->decodedTextBrowser, ui->decodedTextBrowser2})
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
      f.setForeground (QColor ("#b71c1c"));
      f.setFontWeight (QFont::Bold);
      QString pad = t.size () < 62 ? QString (62 - t.size (), QLatin1Char (' ')) : QStringLiteral ("  ");
      end.insertText (pad + QLatin1Char ('[') + tag + QLatin1Char (']'), f);
    }
}

// Quiet grey WORKED tag for decodes inside the automation dupe window.
void MainWindow::jtverseTagWorkedDecode (DecodedText const& dt, omnijt::DecodedInput const& in)
{
  QString const from = QString::fromStdString (in.fromCall);
  if (from.isEmpty ()) return;
  m_multiQsoSequencer.noteCq (in);
  int64_t const now = QDateTime::currentSecsSinceEpoch ();
  int64_t const last = jtverseLastWorked (from);
  if (last < 0 || !m_multiQsoSequencer.autoDupe (in, last, now)) return;
  QString const tag = QStringLiteral ("WORKED ") + QString::fromStdString (omnijt::relativeAgo (last, now));
  QString const msg = dt.messageWords ().join (QLatin1Char (' ')).trimmed ();
  for (auto * b : {ui->decodedTextBrowser, ui->decodedTextBrowser2})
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
          f.setForeground (QColor ("#888888"));
          QString pad = t.size () < 62 ? QString (62 - t.size (), QLatin1Char (' ')) : QStringLiteral ("  ");
          end.insertText (pad + tag, f);
          break;
        }
    }
  if (m_multiQsoStrip) m_multiQsoStrip->flashRecentChip (QString::fromStdString (omnijt::normalizeCall (from.toStdString ())));
}

void MainWindow::jtverseNoteStockQso (QDateTime const& on, QString const& call, QString const& grid,
                                      QString const& mode, QString const& rptSent, QString const& rptRcvd)
{
  if (m_multiQsoSequencer.maxQsos () > 1) return;   // multi-QSO completions come from the sequencer
  omnijt::RecentEntry e;
  e.call = call.toUpper ().toStdString ();
  e.grid = grid.toStdString ();
  e.mode = mode.toStdString ();
  e.band = jtverseBandNow ().toStdString ();
  e.rptSent = rptSent.toStdString ();
  e.rptRcvd = rptRcvd.toStdString ();
  e.timeUtcSec = on.isValid () ? on.toSecsSinceEpoch () : QDateTime::currentSecsSinceEpoch ();
  e.simulated = false;
  auto const cty = m_logBook.countries ()->lookup (call);
  e.country = cty.entity_name.toStdString ();
  m_recent.add (e);
  if (m_multiQsoStrip) m_multiQsoStrip->setRecent (m_recent);
}

// Drag a decode line from either decode window onto a slot card.
bool MainWindow::jtverseDragFilter (QObject * object, QEvent * event)
{
  QWidget * vp = nullptr;
  QTextEdit * browser = nullptr;
  for (auto * b : {ui->decodedTextBrowser, ui->decodedTextBrowser2})
    {
      if (b && object == b->viewport ()) { vp = b->viewport (); browser = b; }
    }
  if (!vp) return false;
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
