// JTverse, GPL-3, derived from WSJT-X/WSJT-Z

#include "jtverse/ui/SlotStrip.hpp"
#include "jtverse/ui/Theme.hpp"
#include "jtverse/src/DisplayRules.hpp"
#include "jtverse/src/StripCardModel.hpp"

#include <QDateTime>
#include <QEvent>
#include <QPalette>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QMimeData>
#include <QMouseEvent>
#include <QTimer>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <cmath>
#include <QPainter>
#include <QPaintEvent>
#include <QFontMetrics>

namespace omnijt {

namespace {

constexpr char const * kStepShortNames[5] = {
  "Grid", "Rpt", "R-Rpt", "RR73", "Log"
};

constexpr int kFlashMs = 5000;          // red warning flash duration
constexpr int64_t kFadeSeconds = 180;   // alert lines fade after 3 minutes
constexpr int kChipFlashMs = 4000;

QString esc (QString const& s) { return s.toHtmlEscaped (); }

} // namespace


// ---------------------------------------------------------------- strip-v2 step box
//
// One progress box: small step label on top, exchange value below, optional
// try badge in the top-right corner. Painted directly so borders (solid,
// dashed) and fills are exact in both themes.
class StepBox final : public QWidget
{
public:
  explicit StepBox (QWidget * parent) : QWidget (parent)
  {
    setFixedHeight (30);
    setSizePolicy (QSizePolicy::Expanding, QSizePolicy::Fixed);
  }

  void set (StepBoxView const& v, Theme const& th)
  {
    view_ = v;
    theme_ = th;
    update ();
  }

protected:
  void paintEvent (QPaintEvent *) override
  {
    QPainter p (this);
    p.setRenderHint (QPainter::Antialiasing, true);
    QRectF const r = QRectF (rect ()).adjusted (0.75, 0.75, -0.75, -0.75);
    bool const dark = theme_.dark;

    QColor fill (Qt::transparent), border, labelCol, valueCol;
    Qt::PenStyle pen = Qt::SolidLine;
    double bw = 1.0;
    bool bold = false;
    switch (view_.state)
      {
      case BoxState::Done:
        fill = dark ? QColor ("#2e6b3a") : QColor ("#a5d6a7");
        border = fill;
        labelCol = dark ? QColor ("#cfe8d3") : QColor ("#1b4d22");
        valueCol = dark ? QColor ("#ffffff") : QColor ("#0d2f12");
        break;
      case BoxState::Current:
        fill = dark ? QColor ("#1d3147") : QColor ("#e3f0fb");
        border = dark ? QColor ("#6cb6ff") : QColor ("#1565c0");
        bw = 1.6;
        bold = true;
        labelCol = border;
        valueCol = dark ? QColor ("#ffffff") : QColor ("#0d2f4f");
        break;
      case BoxState::Waiting:
        fill = dark ? QColor ("#2b2f33") : QColor ("#f3f3f3");
        border = dark ? QColor ("#d9b25a") : QColor ("#a8741a");
        pen = Qt::DashLine;
        labelCol = border;
        valueCol = dark ? QColor ("#f0e2bf") : QColor ("#4a3508");
        break;
      case BoxState::Failed:
        fill = dark ? QColor ("#4a1f1f") : QColor ("#fde0e0");
        border = dark ? QColor ("#ef5350") : QColor ("#c62828");
        bw = 1.6;
        bold = true;
        labelCol = dark ? QColor ("#ffb4b0") : QColor ("#8e1b1b");
        valueCol = dark ? QColor ("#ffffff") : QColor ("#6d1010");
        break;
      case BoxState::Pending:
      default:
        fill = QColor (theme_.step);
        border = fill;
        labelCol = dark ? QColor ("#8d9aa6") : QColor ("#8a8a8a");
        valueCol = labelCol;
        break;
      }

    QPen bp (border, bw, pen);
    p.setPen (bp);
    p.setBrush (fill);
    p.drawRoundedRect (r, 2.5, 2.5);

    QFont lf = font ();
    lf.setPixelSize (8);
    lf.setBold (false);
    QFont vf = font ();
    vf.setPixelSize (12);
    vf.setBold (bold || view_.state == BoxState::Done);

    QRectF const top (r.left (), r.top () + 1, r.width (), 10);
    QRectF const bot (r.left (), r.top () + 10, r.width (), r.height () - 11);
    p.setFont (lf);
    p.setPen (labelCol);
    p.drawText (top.adjusted (4, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, QString::fromStdString (view_.label));
    if (!view_.value.empty ())
      {
        p.setFont (vf);
        p.setPen (valueCol);
        QString const val = QString::fromStdString (view_.value);
        QFontMetrics fm (vf);
        while (fm.horizontalAdvance (val) > r.width () - 4 && vf.pixelSize () > 8)
          {
            vf.setPixelSize (vf.pixelSize () - 1);
            p.setFont (vf);
            fm = QFontMetrics (vf);
          }
        p.drawText (bot, Qt::AlignHCenter | Qt::AlignVCenter, val);
      }

    if (!view_.badge.empty ())
      {
        QFont bf = font ();
        bf.setPixelSize (7);
        bf.setBold (true);
        QFontMetrics const bm (bf);
        QString const b = QString::fromStdString (view_.badge);
        double const w = bm.horizontalAdvance (b) + 4;
        QRectF const br (r.right () - w - 1, r.top () + 1, w, 9);
        p.setPen (Qt::NoPen);
        p.setBrush (view_.state == BoxState::Failed ? QColor ("#c62828")
                    : (dark ? QColor ("#0f1c2b") : QColor ("#ffffff")));
        p.drawRoundedRect (br, 2, 2);
        p.setFont (bf);
        p.setPen (view_.state == BoxState::Failed ? QColor ("#ffffff") : border);
        p.drawText (br, Qt::AlignCenter, b);
      }
  }

private:
  StepBoxView view_;
  Theme theme_;
};

MultiQsoSlotStrip::MultiQsoSlotStrip (QWidget * parent)
  : QFrame (parent)
{
  setFrameShape (QFrame::StyledPanel);
  setFrameShadow (QFrame::Sunken);
  setSizePolicy (QSizePolicy::Expanding, QSizePolicy::Fixed);
  setAcceptDrops (true);

  auto * outer = new QVBoxLayout (this);
  outer->setContentsMargins (6, 4, 6, 4);
  outer->setSpacing (3);

  topRow_ = new QWidget (this);
  auto * root = new QHBoxLayout (topRow_);
  root->setContentsMargins (0, 0, 0, 0);
  root->setSpacing (6);

  // Left header column: title, compact log queue line, 4 alert lines.
  headerBox_ = new QFrame (topRow_);
  headerBox_->setFixedWidth (250);
  headerBox_->setFrameShape (QFrame::NoFrame);
  auto * hb = new QVBoxLayout (headerBox_);
  hb->setContentsMargins (4, 2, 4, 2);
  hb->setSpacing (0);
  dummyLoadBanner_ = new QLabel (QStringLiteral ("DUMMY LOAD TEST MODE"), headerBox_);
  dummyLoadBanner_->setAlignment (Qt::AlignCenter);
  dummyLoadBanner_->setStyleSheet (QStringLiteral (
    "QLabel { background-color: #c62828; color: #ffffff; font-weight: bold; "
    "font-size: 10px; padding: 2px 5px; border-radius: 2px; }"));
  dummyLoadBanner_->setVisible (false);
  hb->addWidget (dummyLoadBanner_);

  headerLabel_ = new QLabel (headerBox_);
  headerLabel_->setAlignment (Qt::AlignLeft | Qt::AlignVCenter);
  auto * titleRow = new QHBoxLayout ();
  titleRow->setContentsMargins (0, 0, 0, 0);
  titleRow->setSpacing (6);
  titleRow->addWidget (headerLabel_);
  multiTxLabel_ = new QLabel (headerBox_);
  multiTxLabel_->setObjectName (QStringLiteral ("jtMultiTxIndicator"));
  multiTxLabel_->setTextFormat (Qt::PlainText);
  multiTxLabel_->setAlignment (Qt::AlignCenter);
  multiTxLabel_->setStyleSheet (QStringLiteral (
    "#jtMultiTxIndicator { background-color: #8e241f; color: #ffffff; font-weight: bold; "
    "font-size: 10px; padding: 0px 4px; border: 1px solid #ffffff; border-radius: 2px; }"));
  multiTxLabel_->hide ();
  titleRow->addWidget (multiTxLabel_);
  titleRow->addStretch (1);
  wrapUpButton_ = new QPushButton (tr ("Wrap Up"), headerBox_);
  wrapUpButton_->setObjectName (QStringLiteral ("jtWrapUpButton"));
  wrapUpButton_->setCheckable (true);
  wrapUpButton_->setFixedHeight (18);
  wrapUpButton_->setCursor (Qt::PointingHandCursor);
  wrapUpButton_->setToolTip (tr (
    "Stop taking new QSOs, drop unanswered calls, finish QSOs already in progress, then disable TX. Click again to cancel."));
  connect (wrapUpButton_, &QPushButton::clicked, this, [this] (bool checked) {
    Q_EMIT wrapUpToggled (checked);
  });
  titleRow->addWidget (wrapUpButton_);
  hb->addLayout (titleRow);
  headerBox_->installEventFilter (this);
  headerLabel_->installEventFilter (this);
  statusLabel_ = new QLabel (headerBox_);
  hb->addWidget (statusLabel_);
  finishingLabel_ = new QLabel (headerBox_);
  finishingLabel_->setObjectName (QStringLiteral ("jtFinishingNote"));
  finishingLabel_->setTextFormat (Qt::PlainText);
  finishingLabel_->setVisible (false);
  hb->addWidget (finishingLabel_);

  txReadoutLabel_ = new QLabel (headerBox_);
  txReadoutLabel_->setTextFormat (Qt::PlainText);
  txReadoutLabel_->setStyleSheet (QStringLiteral (
    "QLabel { font-family: monospace; font-size: 9px; background: transparent; color: #333333; }"));
  txReadoutLabel_->setVisible (false);
  hb->addWidget (txReadoutLabel_);
  for (int i = 0; i < 4; ++i)
    {
      auto * l = new QLabel (headerBox_);
      l->setTextFormat (Qt::PlainText);
      hb->addWidget (l);
      alertLabels_.push_back (l);
    }
  hb->addStretch (1);
  root->addWidget (headerBox_);

  cards_.resize (3);
  for (int i = 0; i < 3; ++i)
    {
      buildCard (i);
      root->addWidget (cards_[i].frame, 1);
    }

  // Next spot at the end of the strip.
  nextFrame_ = new QFrame (topRow_);
  nextFrame_->setFixedWidth (120);
  nextFrame_->setFrameShape (QFrame::Box);
  auto * nl = new QVBoxLayout (nextFrame_);
  nl->setContentsMargins (4, 3, 4, 3);
  nextLabel_ = new QLabel (nextFrame_);
  nextLabel_->setAlignment (Qt::AlignCenter);
  nextLabel_->setWordWrap (true);
  nl->addWidget (nextLabel_);
  root->addWidget (nextFrame_);

  // alpha7: big DUMMY-LOAD MODE banner across the top of the strip.
  bigBannerRow_ = new QWidget (this);
  auto * br = new QHBoxLayout (bigBannerRow_);
  br->setContentsMargins (0, 0, 0, 0);
  br->setSpacing (6);
  bigBanner_ = new QLabel (QStringLiteral ("DUMMY-LOAD MODE  \u2014  bench test only, not for on-air use"), bigBannerRow_);
  bigBanner_->setAlignment (Qt::AlignCenter);
  bigBanner_->setStyleSheet (QStringLiteral (
    "QLabel { background-color: #b71c1c; color: #ffffff; font-weight: bold; "
    "font-size: 16px; padding: 5px 8px; border: 2px solid #7f0000; border-radius: 3px; }"));
  bigBanner_->setToolTip (tr ("Dummy-load test mode is on. Transmit only into a dummy load. "
                              "Turns off by itself on a band change, on restart, or after a digital clip."));
  br->addWidget (bigBanner_, 1);
  twoToneButton_ = new QPushButton (QStringLiteral ("Two-tone (bench)"), bigBannerRow_);
  twoToneButton_->setCheckable (true);
  twoToneButton_->setToolTip (tr ("Sends two equal tones at 1500 and 1560 Hz at the same peak level as the "
                                  "multi-stream sum, through the Tune path. Click to start, click again or press "
                                  "Halt Tx to stop. Only available in dummy-load mode."));
  twoToneButton_->setStyleSheet (QStringLiteral (
    "QPushButton { font-weight: bold; padding: 4px 10px; } "
    "QPushButton:checked { background-color: #b71c1c; color: white; }"));
  connect (twoToneButton_, &QPushButton::clicked, this, [this] (bool checked) { Q_EMIT twoToneRequested (checked); });
  br->addWidget (twoToneButton_);
  bigBannerRow_->setVisible (false);
  outer->addWidget (bigBannerRow_);

  outer->addWidget (topRow_);

  // Recent row.
  recentRow_ = new QWidget (this);
  auto * rr = new QHBoxLayout (recentRow_);
  rr->setContentsMargins (0, 0, 0, 0);
  rr->setSpacing (4);
  recentTitle_ = new QLabel (QStringLiteral ("Recent:"), recentRow_);
  recentTitle_->setObjectName (QStringLiteral ("jtRecentTitle"));
  recentTitle_->installEventFilter (this);
  rr->addWidget (recentTitle_);
  recentEmpty_ = new QLabel (tr ("No QSOs yet this session"), recentRow_);
  recentEmpty_->setObjectName (QStringLiteral ("jtRecentEmpty"));
  rr->addWidget (recentEmpty_);
  for (int i = 0; i < 6; ++i)
    {
      auto * chip = new QLabel (recentRow_);
      chip->setObjectName (QStringLiteral ("jtRecentChip%1").arg (i));
      chip->setTextFormat (Qt::RichText);
      chip->setFixedHeight (20);
      chip->setCursor (Qt::PointingHandCursor);
      chip->installEventFilter (this);
      rr->addWidget (chip);
      chips_.push_back (chip);
    }
  rr->addStretch (1);
  sessionLabel_ = new QLabel (recentRow_);
  sessionLabel_->setObjectName (QStringLiteral ("jtSessionLabel"));
  rr->addWidget (sessionLabel_);
  outer->addWidget (recentRow_);

  flashTimer_ = new QTimer (this);
  flashTimer_->setSingleShot (true);
  connect (flashTimer_, &QTimer::timeout, this, [this] () { flashing_ = false; refreshAlerts (); });
  fadeTimer_ = new QTimer (this);
  fadeTimer_->setInterval (20000);
  connect (fadeTimer_, &QTimer::timeout, this, [this] () { refreshAlerts (); });
  fadeTimer_->start ();
  chipTimer_ = new QTimer (this);
  chipTimer_->setSingleShot (true);
  connect (chipTimer_, &QTimer::timeout, this, [this] () { flashChip_ = -1; refreshRecent (); });

  setNext (QString {}, false, 0);
  refreshHeader ();
  refreshAlerts ();
  refreshRecent ();
  for (int i = 0; i < 3; ++i)
    {
      QsoSlot empty;
      empty.index = i;
      applyCardState (i, empty, {});
    }
  themeKey_ = themeOf (this).background;
  setSlotCount (1);
}

void MultiQsoSlotStrip::buildCard (int index)
{
  CardWidgets c;
  c.frame = new QFrame (this);
  c.frame->setFrameShape (QFrame::Box);
  c.frame->setFrameShadow (QFrame::Plain);
  c.frame->setSizePolicy (QSizePolicy::Expanding, QSizePolicy::Fixed);
  c.frame->setAcceptDrops (true);
  c.frame->installEventFilter (this);
  c.frame->setToolTip (tr ("Right-click to drop or pause this QSO. Drag a decode here to put that station in this slot."));

  auto * vbox = new QVBoxLayout (c.frame);
  vbox->setContentsMargins (6, 3, 6, 3);
  vbox->setSpacing (2);

  // Top row: call + even/odd marker + country / distance
  auto * topRow = new QHBoxLayout ();
  topRow->setContentsMargins (0, 0, 0, 0);
  topRow->setSpacing (5);

  c.callLabel = new QLabel (QStringLiteral ("Slot %1: Waiting").arg (index + 1), c.frame);
  c.callLabel->setTextFormat (Qt::RichText);
  c.callLabel->setStyleSheet (QStringLiteral ("QLabel { font-weight: bold; font-size: 11px; }"));
  topRow->addWidget (c.callLabel);

  c.parityLabel = new QLabel (QStringLiteral ("--"), c.frame);
  c.parityLabel->setAlignment (Qt::AlignCenter);
  c.parityLabel->setFixedWidth (36);
  c.parityLabel->setStyleSheet (QStringLiteral (
    "QLabel { font-size: 9px; font-weight: bold; border-radius: 2px; padding: 1px 2px; "
    "background-color: #d0d0d0; color: #555555; }"));
  topRow->addWidget (c.parityLabel);

  c.metaLabel = new QLabel (QString {}, c.frame);
  c.metaLabel->setAlignment (Qt::AlignRight | Qt::AlignVCenter);
  c.metaLabel->setStyleSheet (QStringLiteral ("QLabel { font-size: 10px; color: #555555; }"));
  topRow->addWidget (c.metaLabel, 1);

  vbox->addLayout (topRow);

  // Middle row: 5 step boxes (Grid > Rpt > R-Rpt > RR73 > Log), each carrying its exchange value.
  auto * stepRow = new QHBoxLayout ();
  stepRow->setContentsMargins (0, 0, 0, 0);
  stepRow->setSpacing (2);
  for (int s = 0; s < 5; ++s)
    {
      auto * box = new StepBox (c.frame);
      box->setObjectName (QStringLiteral ("jtStepBox%1_%2").arg (index).arg (s));
      stepRow->addWidget (box, 1);
      c.stepBoxes[s] = box;
    }
  vbox->addLayout (stepRow);

  // Bottom row: would-be TX message
  c.txLabel = new QLabel (QStringLiteral ("TX: (waiting)"), c.frame);
  c.txLabel->setStyleSheet (QStringLiteral (
    "QLabel { font-family: monospace; font-size: 10px; color: #666666; }"));
  vbox->addWidget (c.txLabel);

  for (auto * child : c.frame->findChildren<QLabel *> ())
    {
      child->setAcceptDrops (false);
      child->installEventFilter (this);
      child->setAttribute (Qt::WA_TransparentForMouseEvents, false);
    }

  cards_[index] = c;
}

void MultiQsoSlotStrip::setSlotCount (int maxQsos)
{
  slotCount_ = std::max (1, std::min (3, maxQsos));
  for (int i = 0; i < 3; ++i)
    {
      cards_[i].frame->setVisible (i < slotCount_);
    }
  refreshHeader ();
  refreshVisibility ();
}

void MultiQsoSlotStrip::refreshVisibility ()
{
  bool const multi = slotCount_ > 1 || dummyLoadTestMode_;
  topRow_->setVisible (multi);
  if (bigBannerRow_) bigBannerRow_->setVisible (dummyLoadTestMode_);
  recentRow_->setVisible (recentShow_);
  setVisible (multi || recentShow_);
}

void MultiQsoSlotStrip::setDummyLoadTestMode (bool on)
{
  dummyLoadTestMode_ = on;
  if (dummyLoadBanner_) dummyLoadBanner_->setVisible (on);
  refreshHeader ();
  refreshVisibility ();
}

void MultiQsoSlotStrip::setBenchReadout (int selector, double benchAttenDb)
{
  benchSelector_ = selector;
  benchAttenDb_ = benchAttenDb;
  refreshHeader ();
}

void MultiQsoSlotStrip::setFinishingNote (QString const& note)
{
  if (note == finishingNote_) return;
  finishingNote_ = note;
  refreshHeader ();
}

QString MultiQsoSlotStrip::finishingNote () const
{
  return finishingNote_;
}

void MultiQsoSlotStrip::setTwoToneActive (bool on)
{
  twoToneActive_ = on;
  if (twoToneButton_)
    {
      QSignalBlocker b (twoToneButton_);
      twoToneButton_->setChecked (on);
    }
  refreshHeader ();
}

void MultiQsoSlotStrip::setTxReadout (int streams, double perStreamRelDb, double peakDbfs, bool valid)
{
  txReadoutStreams_ = streams;
  txReadoutRelDb_ = perStreamRelDb;
  txReadoutPeakDbfs_ = peakDbfs;
  txReadoutValid_ = valid;
  refreshHeader ();
}

void MultiQsoSlotStrip::setMultiTxIndicator (int streams)
{
  if (!multiTxLabel_) return;
  if (streams > 1)
    {
      QString const text = QStringLiteral ("MULTI-TX %1").arg (streams);
      if (multiTxLabel_->text () != text) multiTxLabel_->setText (text);
      if (multiTxLabel_->isHidden ()) multiTxLabel_->show ();
    }
  else if (!multiTxLabel_->isHidden ())
    {
      multiTxLabel_->hide ();
    }
}

void MultiQsoSlotStrip::setUseMiles (bool miles)
{
  useMiles_ = miles;
}

void MultiQsoSlotStrip::setLogQueuePending (int pending, int totalLogged)
{
  queuePending_ = pending;
  totalLogged_ = totalLogged;
  refreshHeader ();
}

void MultiQsoSlotStrip::refreshHeader ()
{
  headerLabel_->setText (QStringLiteral ("Multi-QSO (%1)").arg (slotCount_));
  headerLabel_->adjustSize ();
  headerLabel_->update ();
  if (headerBox_) headerBox_->update ();
  if (dummyLoadBanner_) dummyLoadBanner_->setVisible (dummyLoadTestMode_);
  if (wrapUpButton_)
    {
      wrapUpButton_->setVisible (slotCount_ > 1);
      QSignalBlocker b (wrapUpButton_);
      wrapUpButton_->setChecked (wrapUpActive_);
      if (wrapUpActive_)
        {
          wrapUpButton_->setStyleSheet (QStringLiteral (
            "#jtWrapUpButton { background-color: #d97706; color: #ffffff; font-weight: bold; "
            "font-size: 9px; padding: 1px 6px; border: 1px solid #f59e0b; border-radius: 2px; }"));
        }
      else
        {
          Theme const th = themeOf (this);
          wrapUpButton_->setStyleSheet (QStringLiteral (
            "#jtWrapUpButton { background-color: %1; color: %2; font-size: 9px; "
            "padding: 1px 6px; border: 1px solid %3; border-radius: 2px; }")
            .arg (th.chip, th.text, th.border));
        }
    }
  QString st;
  if (queuePending_ > 0 || totalLogged_ > 0)
    {
      st += QStringLiteral ("LogQ:%1 Logged:%2").arg (queuePending_).arg (totalLogged_);
    }
  statusLabel_->setText (st);
  statusLabel_->setVisible (!st.isEmpty ());
  if (txReadoutLabel_)
    {
      if (txReadoutValid_)
        {
          txReadoutLabel_->setText (QStringLiteral ("TX: %1 str | %2 dB/str | Peak %3 dBFS")
            .arg (txReadoutStreams_)
            .arg (txReadoutRelDb_, 0, 'f', 2)
            .arg (txReadoutPeakDbfs_, 0, 'f', 1));
          txReadoutLabel_->setVisible (true);
        }
      else
        {
          txReadoutLabel_->setVisible (false);
        }
      if (dummyLoadTestMode_)
        {
          QString t = txReadoutValid_
            ? QStringLiteral ("TX: %1 str | %2 dB/str | Peak %3 dBFS")
                .arg (txReadoutStreams_).arg (txReadoutRelDb_, 0, 'f', 2).arg (txReadoutPeakDbfs_, 0, 'f', 1)
            : QStringLiteral ("TX: --");
          t += QStringLiteral ("\nSel %1 | Bench -%2 dB").arg (benchSelector_).arg (benchAttenDb_, 0, 'f', 1);
          if (twoToneActive_) t += QStringLiteral ("\nTWO-TONE");
          txReadoutLabel_->setText (t);
          txReadoutLabel_->setVisible (true);
        }
    }
  if (txReadoutLabel_)
    {
      Theme const th = themeOf (this);
      txReadoutLabel_->setStyleSheet (QStringLiteral (
        "QLabel { font-family: monospace; font-size: 9px; background: transparent; color: %1; }")
        .arg (flashing_ ? QStringLiteral ("#ffffff") : th.text));
    }
  refreshAlerts ();
}

// ---------------------------------------------------------------- alerts

void MultiQsoSlotStrip::postAlert (AlertLevel level, QString const& text, int64_t utcSec)
{
  AlertLine a;
  a.utc = utcSec;
  a.text = text;
  a.level = level;
  alerts_.insert (alerts_.begin (), a);
  if (alerts_.size () > 50) alerts_.resize (50);
  history_.prepend (QString::fromStdString (utcHhMm (utcSec)) + QLatin1Char (' ') + text);
  if (history_.size () > 500) history_.removeLast ();
  if (level == AlertLevel::Warning)
    {
      flashing_ = true;
      if (!frozen_) flashTimer_->start (kFlashMs);
    }
  refreshAlerts ();
}

void MultiQsoSlotStrip::refreshAlerts ()
{
  Theme const th = themeOf (this);
  int64_t const now = QDateTime::currentSecsSinceEpoch ();
  QString const titleStyle = flashing_
    ? QStringLiteral ("QLabel { font-size: 10px; font-weight: bold; color: #ffffff; background: transparent; }")
    : QStringLiteral ("QLabel { font-size: 10px; font-weight: bold; color: %1; background: transparent; }").arg (th.text);
  headerLabel_->setStyleSheet (titleStyle);
  if (finishingLabel_)
    {
      finishingLabel_->setText (finishingNote_);
      finishingLabel_->setVisible (!finishingNote_.isEmpty ());
      finishingLabel_->setStyleSheet (flashing_
        ? QStringLiteral ("QLabel { font-size: 9px; font-weight: bold; color: #ffffff; background: transparent; }")
        : QStringLiteral ("QLabel { font-size: 9px; font-weight: bold; color: %1; background: transparent; }")
            .arg (th.dark ? QStringLiteral ("#ffcc80") : QStringLiteral ("#8a4f00")));
    }
  statusLabel_->setStyleSheet (flashing_
    ? QStringLiteral ("QLabel { font-size: 9px; color: #ffffff; background: transparent; }")
    : QStringLiteral ("QLabel { font-size: 9px; color: %1; background: transparent; }").arg (th.secondary));
  headerBox_->setStyleSheet (flashing_
    ? QStringLiteral ("QFrame { background-color: #b71c1c; border-radius: 3px; }")
    : QStringLiteral ("QFrame { background-color: transparent; }"));

  int shown = 0;
  for (auto const& a : alerts_)
    {
      if (shown >= alertLabels_.size ()) break;
      if (!frozen_ && now - a.utc > kFadeSeconds) continue;
      QString color = QStringLiteral ("#777777");
      if (a.level == AlertLevel::Attention) color = QStringLiteral ("#b26a00");
      if (a.level == AlertLevel::Warning) color = QStringLiteral ("#b71c1c");
      if (flashing_) color = QStringLiteral ("#ffffff");
      auto * l = alertLabels_[shown++];
      l->setText (QString::fromStdString (utcHhMm (a.utc)) + QLatin1Char (' ') + a.text);
      l->setStyleSheet (QStringLiteral ("QLabel { font-size: 9px; color: %1; background: transparent; %2 }")
                          .arg (color, a.level == AlertLevel::Warning ? QStringLiteral ("font-weight: bold;") : QString {}));
      l->setVisible (true);
    }
  for (int i = shown; i < alertLabels_.size (); ++i)
    {
      alertLabels_[i]->clear ();
      alertLabels_[i]->setVisible (false);
    }

  if (txReadoutLabel_)
    {
      QString const style = QStringLiteral (
        "QLabel { font-family: monospace; font-size: 9px; background: transparent; border: none; color: %1; }")
        .arg (flashing_ ? QStringLiteral ("#ffffff") : th.text);
      if (txReadoutLabel_->styleSheet () != style) txReadoutLabel_->setStyleSheet (style);
    }

  QString tip = tr ("Session alerts (newest first)");
  int n = 0;
  for (auto const& h : history_)
    {
      if (n++ >= 60) break;
      tip += QLatin1Char ('\n') + h;
    }
  if (history_.isEmpty ()) tip += QStringLiteral ("\n(none yet)");
  headerBox_->setToolTip (tip);
}

void MultiQsoSlotStrip::freezeTimersForShot ()
{
  frozen_ = true;
  flashTimer_->stop ();
  fadeTimer_->stop ();
  chipTimer_->stop ();
}

// ---------------------------------------------------------------- Next

void MultiQsoSlotStrip::setNext (QString const& call, bool cycleWait, int txParity)
{
  nextCall_ = call;
  nextCycle_ = cycleWait;
  nextParity_ = txParity;
  Theme const th = themeOf (this);
  if (call.isEmpty ())
    {
      nextLabel_->setText (QStringLiteral ("Next: -"));
      nextFrame_->setStyleSheet (QStringLiteral (
        "QFrame { background-color: %1; border: 1px dashed %2; border-radius: 3px; }"
        "QLabel { border: none; background: transparent; font-size: 10px; color: %3; }")
        .arg (th.dark ? th.chip : QStringLiteral ("#f4f4f4"),
              th.dark ? th.border : QStringLiteral ("#c0c0c0"), th.detail));
    }
  else
    {
      QString t = QStringLiteral ("Next: %1").arg (call);
      if (cycleWait) t += QStringLiteral ("\nwaiting for %1").arg (txParity == 0 ? QStringLiteral ("even") : QStringLiteral ("odd"));
      nextLabel_->setText (t);
      QString const bg = cycleWait ? th.pausedBg : th.nextBg;
      QString const fg = cycleWait ? th.attention : th.nextText;
      QString const border = cycleWait ? (th.dark ? QStringLiteral ("#c99a3b") : QStringLiteral ("#b26a00"))
                                       : QStringLiteral ("#1976d2");
      nextFrame_->setStyleSheet (QStringLiteral (
        "QFrame { background-color: %1; border: 1px solid %2; border-radius: 3px; }"
        "QLabel { border: none; background: transparent; font-size: 10px; font-weight: bold; color: %3; }")
        .arg (bg, border, fg));
    }
}

// ---------------------------------------------------------------- Recent

void MultiQsoSlotStrip::setRecentSettings (bool show, int count)
{
  recentShow_ = show;
  recentCount_ = std::max (3, std::min (6, count));
  refreshRecent ();
  refreshVisibility ();
}

void MultiQsoSlotStrip::setRecent (RecentList const& recent)
{
  recent_ = recent;
  refreshRecent ();
}

void MultiQsoSlotStrip::flashRecentChip (QString const& call)
{
  int const idx = recent_.findChip (call.toStdString (), recentCount_);
  if (idx < 0) return;
  flashChip_ = idx;
  refreshRecent ();
  if (!frozen_) chipTimer_->start (kChipFlashMs);
}

void MultiQsoSlotStrip::refreshRecent ()
{
  Theme const th = themeOf (this);
  recentTitle_->setStyleSheet (QStringLiteral (
    "QLabel { font-size: 10px; font-weight: bold; background: transparent; border: none; color: %1; }").arg (th.secondary));
  QString const secondary = QStringLiteral (
    "QLabel { font-size: 10px; background: transparent; border: none; color: %1; }").arg (th.secondary);
  sessionLabel_->setStyleSheet (secondary);
  recentEmpty_->setStyleSheet (secondary);

  auto const chips = recent_.chips (recentCount_);
  recentEmpty_->setVisible (chips.empty ());
  for (int i = 0; i < 6; ++i)
    {
      auto * chip = chips_[i];
      if (i >= recentCount_ || static_cast<size_t> (i) >= chips.size ())
        {
          chip->clear ();
          chip->setToolTip (QString {});
          chip->setProperty ("call", QString {});
          chip->setVisible (false);
          continue;
        }
      chip->setVisible (true);
      auto const& e = chips[static_cast<size_t> (i)];
      bool const flash = (i == flashChip_);
      QString t = QStringLiteral ("<b style='color:%1'>%2</b> <span style='color:%3'>%4 %5</span>")
                    .arg (th.text, esc (QString::fromStdString (e.call)), th.detail,
                          esc (QString::fromStdString (e.band)),
                          QString::fromStdString (utcHhMm (e.timeUtcSec)));
      auto badge = [&th] (char const * text, QString const& bg) {
        return QStringLiteral (" <span style='background-color:%1; color:%2;'>&nbsp;%3&nbsp;</span>")
                 .arg (bg, th.badgeText, QLatin1String (text));
      };
      // Same colors as the slot cards: needed DXCC red border (#c62828), band blue.
      if (e.newDxcc) t += badge ("NEW DXCC", th.dxccBadge);
      else if (e.newBand) t += badge ("NEW BAND", th.bandBadge);
      if (e.newCall) t += badge ("NEW CALL", th.callBadge);
      chip->setText (t);
      QString const style = QStringLiteral (
        "QLabel { font-size: 10px; border: %1px solid %2; border-radius: 3px; padding: %3; "
        "background-color: %4; color: %5; }")
        .arg (flash ? 2 : 1)
        .arg (flash ? th.flashBorder : th.border,
              flash ? QStringLiteral ("0px 4px") : QStringLiteral ("1px 5px"),
              flash ? th.flashBg : th.chip, th.text);
      if (chip->styleSheet () != style) chip->setStyleSheet (style);
      QString tip = QString::fromStdString (e.call);
      if (!e.country.empty ()) tip += QStringLiteral ("  ") + QString::fromStdString (e.country);
      if (!e.grid.empty ()) tip += QStringLiteral ("\nGrid: ") + QString::fromStdString (e.grid);
      if (e.distanceKm > 0.5)
        {
          int d = useMiles_ ? static_cast<int> (std::lround (e.distanceKm * 0.621371)) : static_cast<int> (std::lround (e.distanceKm));
          tip += QStringLiteral ("\nDistance: %1 %2").arg (d).arg (useMiles_ ? QStringLiteral ("mi") : QStringLiteral ("km"));
        }
      tip += QStringLiteral ("\nReports: sent %1, rcvd %2").arg (QString::fromStdString (e.rptSent), QString::fromStdString (e.rptRcvd));
      tip += QStringLiteral ("\n%1 %2  %3 UTC").arg (QString::fromStdString (e.band), QString::fromStdString (e.mode),
                                                    QString::fromStdString (utcHhMm (e.timeUtcSec)));
      tip += tr ("\nDouble-click to open QRZ");
      chip->setToolTip (tip);
      chip->setProperty ("call", QString::fromStdString (qrzBaseCall (e.call)));
    }
  sessionLabel_->setText (QStringLiteral ("Session: %1 QSO%2, %3 new DXCC")
                            .arg (recent_.sessionQsos ())
                            .arg (recent_.sessionQsos () == 1 ? QString {} : QStringLiteral ("s"))
                            .arg (recent_.sessionNewDxcc ()));
}

// ---------------------------------------------------------------- events

int MultiQsoSlotStrip::slotForWidget (QObject * w) const
{
  if (cards_.size () < 3) return -1;   // strip-v2: children built before the cards exist
  for (int i = 0; i < 3; ++i)
    {
      if (w == cards_[i].frame) return i;
      if (auto * lbl = qobject_cast<QWidget *> (w))
        {
          if (cards_[i].frame && cards_[i].frame->isAncestorOf (lbl)) return i;
        }
    }
  return -1;
}

void MultiQsoSlotStrip::setWrapUpActive (bool active)
{
  if (wrapUpActive_ == active) return;
  wrapUpActive_ = active;
  refreshHeader ();
}

void MultiQsoSlotStrip::showHeaderMenu (QPoint const& globalPos)
{
  QMenu menu (this);
  QAction * wrap = menu.addAction (tr ("Wrap Up"));
  wrap->setCheckable (true);
  wrap->setChecked (wrapUpActive_);
  QAction * chosen = menu.exec (globalPos);
  if (chosen == wrap) Q_EMIT wrapUpToggled (!wrapUpActive_);
}

void MultiQsoSlotStrip::showCardMenu (int slot, QPoint const& globalPos)
{
  if (slot < 0 || slot >= slotCount_) return;
  QMenu menu (this);
  QAction * pause = menu.addAction (cards_[slot].frame->property ("paused").toBool () ? tr ("Resume this QSO") : tr ("Pause this QSO"));
  QAction * drop = menu.addAction (tr ("Drop this QSO"));
  QAction * logMove = menu.addAction (tr ("Log and Move On"));
  bool const canLog = hasSlots_
    && static_cast<size_t> (slot) < lastSlots_.size ()
    && MultiQsoSequencer::canLogAndMoveOn (lastSlots_[static_cast<size_t> (slot)]);
  logMove->setEnabled (canLog);
  QAction * chosen = menu.exec (globalPos);
  if (chosen == drop) Q_EMIT dropSlotRequested (slot);
  else if (chosen == pause) Q_EMIT pauseSlotRequested (slot);
  else if (chosen == logMove && canLog) Q_EMIT logAndMoveOnRequested (slot);
}

bool MultiQsoSlotStrip::eventFilter (QObject * watched, QEvent * event)
{
  if (event->type () == QEvent::MouseButtonRelease
      && (watched == headerBox_ || watched == headerLabel_ || watched == recentTitle_))
    {
      auto * me = static_cast<QMouseEvent *> (event);
      if (me->button () == Qt::RightButton)
        {
          showHeaderMenu (me->globalPos ());
          return true;
        }
    }
  if (event->type () == QEvent::MouseButtonDblClick)
    {
      for (auto * chip : chips_)
        {
          if (watched == chip)
            {
              QString const call = chip->property ("call").toString ();
              if (!call.isEmpty ()) Q_EMIT recentChipActivated (call);
              return true;
            }
        }
    }
  int const slot = slotForWidget (watched);
  if (slot >= 0)
    {
      if (event->type () == QEvent::MouseButtonRelease)
        {
          auto * me = static_cast<QMouseEvent *> (event);
          if (me->button () == Qt::RightButton)
            {
              showCardMenu (slot, me->globalPos ());
              return true;
            }
        }
      if (event->type () == QEvent::DragEnter || event->type () == QEvent::DragMove)
        {
          auto * de = static_cast<QDragMoveEvent *> (event);
          if (de->mimeData ()->hasText ()) { de->acceptProposedAction (); return true; }
        }
      if (event->type () == QEvent::Drop)
        {
          auto * de = static_cast<QDropEvent *> (event);
          if (de->mimeData ()->hasText ())
            {
              de->acceptProposedAction ();
              Q_EMIT decodeDroppedOnSlot (slot, de->mimeData ()->text ());
              return true;
            }
        }
    }
  return QFrame::eventFilter (watched, event);
}

void MultiQsoSlotStrip::dragEnterEvent (QDragEnterEvent * event)
{
  if (event->mimeData ()->hasText ()) event->acceptProposedAction ();
}

void MultiQsoSlotStrip::dropEvent (QDropEvent * event)
{
  if (event->mimeData ()->hasText ())
    {
      event->acceptProposedAction ();
      Q_EMIT decodeDroppedOnSlot (-1, event->mimeData ()->text ());
    }
}

// ---------------------------------------------------------------- slots

bool MultiQsoSlotStrip::darkTheme () const
{
  // Follows both a dark palette and the WSJT-Z dark-mode stylesheet.
  return isDarkTheme (this);
}

void MultiQsoSlotStrip::changeEvent (QEvent * event)
{
  QFrame::changeEvent (event);
  if (!refreshingTheme_
      && (event->type () == QEvent::PaletteChange || event->type () == QEvent::StyleChange
          || event->type () == QEvent::ApplicationPaletteChange))
    {
      QString const key = themeOf (this).background;
      if (themeKey_ != key)
        {
          refreshingTheme_ = true;
          themeKey_ = key;
          if (hasSlots_)
            {
              auto const saved = lastSlots_;
              auto const cq = lastCq_;
              updateSlots (saved, cq);
            }
          else
            {
              for (int i = 0; i < 3; ++i)
                {
                  QsoSlot empty;
                  empty.index = i;
                  applyCardState (i, empty, {});
                }
            }
          setNext (nextCall_, nextCycle_, nextParity_);
          refreshHeader ();
          refreshRecent ();
          refreshingTheme_ = false;
        }
    }
}

void MultiQsoSlotStrip::updateSlots (std::vector<QsoSlot> const& qsoSlots, std::string const& cqMessage)
{
  lastSlots_ = qsoSlots;
  lastCq_ = cqMessage;
  hasSlots_ = true;
  for (int i = 0; i < slotCount_ && i < 3; ++i)
    {
      if (static_cast<size_t> (i) < qsoSlots.size ())
        {
          applyCardState (i, qsoSlots[static_cast<size_t> (i)], cqMessage);
        }
      else
        {
          QsoSlot empty;
          empty.index = i;
          applyCardState (i, empty, cqMessage);
        }
    }
}

void MultiQsoSlotStrip::applyCardState (int index, QsoSlot const& slot, std::string const& cqMessage)
{
  auto& c = cards_[index];
  Theme const th = themeOf (this);
  c.frame->setProperty ("paused", slot.paused);
  bool const manual = !slot.isEmpty () && slot.pinned;
  bool const darkManual = manual && darkTheme ();
  QString tip = tr ("Right-click to drop or pause this QSO. Drag a decode here to put that station in this slot.");
  if (manual) tip.prepend (tr ("Manual pick, won't be bumped") + QStringLiteral ("\n"));
  c.frame->setToolTip (tip);
  for (auto * child : c.frame->findChildren<QLabel *> ())
    {
      child->setToolTip (manual ? tip : QString {});
    }

  auto setBoxes = [&] (SlotCardView const& v, bool visible) {
    for (int k = 0; k < 5; ++k)
      {
        auto * box = static_cast<StepBox *> (c.stepBoxes[k]);
        if (!box) continue;
        box->setVisible (visible);
        if (visible) box->set (v.boxes[k], th);
      }
  };

  if (slot.isEmpty ())
    {
      c.frame->setStyleSheet (QStringLiteral (
        "QFrame { background-color: %1; border: 1px solid %2; border-radius: 3px; }")
        .arg (th.dark ? th.background : QStringLiteral ("#ececec"),
              th.dark ? th.border : QStringLiteral ("#c0c0c0")));
      c.callLabel->setText (QStringLiteral ("Slot %1").arg (index + 1));
      c.callLabel->setStyleSheet (QStringLiteral (
        "QLabel { font-weight: bold; font-size: 11px; color: %1; border: none; background: transparent; }").arg (th.secondary));
      c.parityLabel->setVisible (false);
      c.metaLabel->setText (QString {});
      c.metaLabel->setStyleSheet (QStringLiteral (
        "QLabel { font-size: 10px; color: %1; border: none; background: transparent; }").arg (th.secondary));
      SlotCardView const v = slotCardView (slot, cqMessage, index, maxTries_);
      setBoxes (v, false);
      if (!v.txLine.empty ())
        c.txLabel->setText (esc (QString::fromStdString (v.txLine)));
      else
        c.txLabel->setText (tr ("Waiting for caller"));
      c.txLabel->setStyleSheet (QStringLiteral (
        "QLabel { font-family: monospace; font-size: 10px; color: %1; border: none; background: transparent; }")
        .arg (th.secondary));
      return;
    }

  c.parityLabel->setVisible (true);
  bool const isLogged = (slot.step == QsoStep::Logged);
  QString borderCol = isLogged ? QStringLiteral ("#2e7d32")
                    : (slot.neededDxcc ? QStringLiteral ("#c62828") : QStringLiteral ("#4a6fa5"));
  QString bgCol = isLogged ? th.loggedBg : th.chip;
  if (slot.paused) bgCol = th.pausedBg;
  if (th.dark)
    {
      borderCol = isLogged ? QStringLiteral ("#66bb6a")
                : (slot.neededDxcc ? QStringLiteral ("#ef5350") : QStringLiteral ("#5c8dcc"));
    }

  QString frameStyle;
  if (manual)
    {
      // Manual pick: soft blue card with a solid 3 px blue bar on the left edge.
      // Logged/DXCC borders and the DUPE and PAUSED tags stay as they are.
      bgCol = darkManual ? QStringLiteral ("#1c3652") : QStringLiteral ("#dcebfa");
      frameStyle = QStringLiteral (
        "QFrame { background-color: %1; border: 1px solid %2; border-left: 3px solid %3; border-radius: 3px; }")
        .arg (bgCol, borderCol, darkManual ? QStringLiteral ("#4da6ff") : QStringLiteral ("#1565c0"));
    }
  else
    {
      frameStyle = QStringLiteral (
        "QFrame { background-color: %1; border: 1px solid %2; border-radius: 3px; }").arg (bgCol, borderCol);
    }
  if (c.frame->styleSheet () != frameStyle) c.frame->setStyleSheet (frameStyle);

  QString callText = esc (QString::fromStdString (slot.call));
  if (isLogged) callText = QStringLiteral ("&#10004; ") + callText;
  if (slot.neededDxcc) callText += QStringLiteral (" <span style='background-color:#c62828; color:#ffffff;'>&nbsp;DXCC&nbsp;</span>");
  else if (slot.neededDxccOnBand) callText += QStringLiteral (" <span style='background-color:#2f5d99; color:#ffffff;'>&nbsp;BND&nbsp;</span>");
  if (slot.manualDupe) callText += QStringLiteral (" <span style='background-color:#c62828; color:#ffffff;'>&nbsp;DUPE&nbsp;</span>");
  if (slot.paused) callText += QStringLiteral (" <span style='background-color:#8a4f00; color:#ffffff;'>&nbsp;PAUSED&nbsp;</span>");
  c.callLabel->setText (callText);
  c.callLabel->setStyleSheet (QStringLiteral (
    "QLabel { font-weight: bold; font-size: 11px; color: %1; border: none; background: transparent; }")
    .arg (th.text));

  bool const isEven = (slot.txParity == 0);
  c.parityLabel->setText (isEven ? QStringLiteral ("EVEN") : QStringLiteral ("ODD"));
  c.parityLabel->setStyleSheet (isEven
    ? QStringLiteral ("QLabel { font-size: 9px; font-weight: bold; border-radius: 2px; padding: 1px 2px; background-color: #1565c0; color: #ffffff; border: none; }")
    : QStringLiteral ("QLabel { font-size: 9px; font-weight: bold; border-radius: 2px; padding: 1px 2px; background-color: #a34700; color: #ffffff; border: none; }"));

  QString meta = esc (QString::fromStdString (slot.country));
  auto addBit = [&meta] (QString const& bit) {
    if (!meta.isEmpty ()) meta += QStringLiteral (" \u00b7 ");
    meta += bit;
  };
  if (slot.distanceKm > 0.5)
    {
      int d = useMiles_
        ? static_cast<int> (std::lround (slot.distanceKm * 0.621371))
        : static_cast<int> (std::lround (slot.distanceKm));
      addBit (QStringLiteral ("%1%2").arg (d).arg (useMiles_ ? QStringLiteral ("mi") : QStringLiteral ("km")));
    }
  if (slot.snr > -60)
    {
      addBit (esc (QString::fromStdString (stripMinus (formatSnrReport (slot.snr)))));
    }
  int const hz = slot.txFreqHz > 0 ? slot.txFreqHz : slot.freqHz;
  if (hz > 0) addBit (QStringLiteral ("%1 Hz").arg (hz));
  c.metaLabel->setText (meta);
  c.metaLabel->setStyleSheet (QStringLiteral (
    "QLabel { font-size: 10px; color: %1; border: none; background: transparent; }")
    .arg (th.detail));

  SlotCardView const v = slotCardView (slot, cqMessage, index, maxTries_);
  setBoxes (v, true);
  for (int k = 0; k < 5; ++k)
    {
      QString tip;
      switch (k)
        {
        case 0: tip = tr ("Their grid"); break;
        case 1: tip = tr ("Report we sent"); break;
        case 2: tip = tr ("Report we received"); break;
        case 3: tip = tr ("RR73 / RRR / 73"); break;
        default: tip = tr ("Logged (UTC)"); break;
        }
      c.stepBoxes[k]->setToolTip (tip);
    }

  c.txLabel->setText (esc (QString::fromStdString (v.txLine)));
  c.txLabel->setStyleSheet (QStringLiteral (
    "QLabel { font-family: monospace; font-size: 10px; color: %1; border: none; background: transparent; }")
    .arg (slot.paused ? th.attention : th.text));
}

void MultiQsoSlotStrip::setMaxTries (int maxTries)
{
  maxTries_ = std::max (1, maxTries);
  if (hasSlots_) updateSlots (lastSlots_, lastCq_);
}

} // namespace omnijt
