// JTverse, GPL-3, derived from WSJT-X/WSJT-Z

#include "MultiQsoSlotStrip.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>
#include <cmath>

namespace omnijt {

namespace {

constexpr char const * kStepShortNames[5] = {
  "Grid", "Rpt", "R-Rpt", "RR73", "Log"
};

} // namespace

MultiQsoSlotStrip::MultiQsoSlotStrip (QWidget * parent)
  : QFrame (parent)
{
  setFrameShape (QFrame::StyledPanel);
  setFrameShadow (QFrame::Sunken);
  setSizePolicy (QSizePolicy::Expanding, QSizePolicy::Fixed);

  auto * root = new QHBoxLayout (this);
  root->setContentsMargins (6, 4, 6, 4);
  root->setSpacing (6);

  headerLabel_ = new QLabel (this);
  headerLabel_->setAlignment (Qt::AlignVCenter | Qt::AlignLeft);
  headerLabel_->setMinimumWidth (92);
  headerLabel_->setStyleSheet (QStringLiteral (
    "QLabel { font-size: 10px; font-weight: bold; color: palette(windowText); }"));
  root->addWidget (headerLabel_);

  cards_.resize (3);
  for (int i = 0; i < 3; ++i)
    {
      buildCard (i);
      root->addWidget (cards_[i].frame, 1);
    }

  refreshHeader ();
  setSlotCount (1);
}

void MultiQsoSlotStrip::buildCard (int index)
{
  CardWidgets c;
  c.frame = new QFrame (this);
  c.frame->setFrameShape (QFrame::Box);
  c.frame->setFrameShadow (QFrame::Plain);
  c.frame->setSizePolicy (QSizePolicy::Expanding, QSizePolicy::Fixed);

  auto * vbox = new QVBoxLayout (c.frame);
  vbox->setContentsMargins (6, 3, 6, 3);
  vbox->setSpacing (2);

  // Top row: call + even/odd marker + country / distance
  auto * topRow = new QHBoxLayout ();
  topRow->setContentsMargins (0, 0, 0, 0);
  topRow->setSpacing (5);

  c.callLabel = new QLabel (QStringLiteral ("Slot %1: Waiting").arg (index + 1), c.frame);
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

  // Middle row: 5-step progress bar (Grid > Report > R-Report > RR73 > Logged)
  auto * stepRow = new QHBoxLayout ();
  stepRow->setContentsMargins (0, 0, 0, 0);
  stepRow->setSpacing (2);
  for (int s = 0; s < 5; ++s)
    {
      auto * lbl = new QLabel (QString::fromLatin1 (kStepShortNames[s]), c.frame);
      lbl->setAlignment (Qt::AlignCenter);
      lbl->setFixedHeight (14);
      lbl->setStyleSheet (QStringLiteral (
        "QLabel { font-size: 9px; border-radius: 2px; background-color: #d8d8d8; color: #777777; }"));
      stepRow->addWidget (lbl, 1);
      c.stepLabels[s] = lbl;
    }
  vbox->addLayout (stepRow);

  // Bottom row: would-be TX message
  c.txLabel = new QLabel (QStringLiteral ("TX: (waiting)"), c.frame);
  c.txLabel->setStyleSheet (QStringLiteral (
    "QLabel { font-family: monospace; font-size: 10px; color: #666666; }"));
  vbox->addWidget (c.txLabel);

  cards_[index] = c;
}

void MultiQsoSlotStrip::setSlotCount (int maxQsos)
{
  slotCount_ = std::max (1, std::min (3, maxQsos));
  bool show = (slotCount_ > 1);
  setVisible (show);
  for (int i = 0; i < 3; ++i)
    {
      cards_[i].frame->setVisible (i < slotCount_);
    }
  refreshHeader ();
}

void MultiQsoSlotStrip::setUseMiles (bool miles)
{
  useMiles_ = miles;
}

void MultiQsoSlotStrip::setSimulated (bool simulated)
{
  simulated_ = simulated;
  refreshHeader ();
}

void MultiQsoSlotStrip::setLogQueuePending (int pending, int totalSimLogged)
{
  queuePending_ = pending;
  totalSimLogged_ = totalSimLogged;
  refreshHeader ();
}

void MultiQsoSlotStrip::refreshHeader ()
{
  QString text = QStringLiteral ("Multi-QSO (%1)").arg (slotCount_);
  if (simulated_)
    {
      text += QStringLiteral ("\nRX-only SIM");
    }
  if (queuePending_ > 0 || totalSimLogged_ > 0)
    {
      text += QStringLiteral ("\nLogQ:%1 Sim:%2").arg (queuePending_).arg (totalSimLogged_);
    }
  headerLabel_->setText (text);
}

void MultiQsoSlotStrip::updateSlots (std::vector<QsoSlot> const& qsoSlots, std::string const& cqMessage)
{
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

  if (slot.isEmpty ())
    {
      c.frame->setStyleSheet (QStringLiteral (
        "QFrame { background-color: #ececec; border: 1px solid #c0c0c0; border-radius: 3px; }"));
      c.callLabel->setText (QStringLiteral ("Slot %1: Waiting").arg (index + 1));
      c.callLabel->setStyleSheet (QStringLiteral ("QLabel { font-weight: bold; font-size: 11px; color: #777777; border: none; background: transparent; }"));
      c.parityLabel->setText (QStringLiteral ("--"));
      c.parityLabel->setStyleSheet (QStringLiteral (
        "QLabel { font-size: 9px; font-weight: bold; border-radius: 2px; padding: 1px 2px; "
        "background-color: #d4d4d4; color: #777777; border: none; }"));
      c.metaLabel->setText (QString {});
      c.metaLabel->setStyleSheet (QStringLiteral ("QLabel { font-size: 10px; color: #777777; border: none; background: transparent; }"));
      for (int s = 0; s < 5; ++s)
        {
          c.stepLabels[s]->setStyleSheet (QStringLiteral (
            "QLabel { font-size: 9px; border-radius: 2px; background-color: #d8d8d8; color: #888888; border: none; }"));
        }
      if (index == 0 && !cqMessage.empty ())
        {
          c.txLabel->setText (QStringLiteral ("Would TX: %1").arg (QString::fromStdString (cqMessage)));
        }
      else
        {
          c.txLabel->setText (QStringLiteral ("Waiting for caller..."));
        }
      c.txLabel->setStyleSheet (QStringLiteral (
        "QLabel { font-family: monospace; font-size: 10px; color: #777777; border: none; background: transparent; }"));
      return;
    }

  bool const isLogged = (slot.step == QsoStep::Logged);
  QString borderCol = isLogged ? QStringLiteral ("#2e7d32")
                    : (slot.neededDxcc ? QStringLiteral ("#c62828") : QStringLiteral ("#4a6fa5"));
  QString bgCol = isLogged ? QStringLiteral ("#e8f5e9") : QStringLiteral ("#ffffff");

  c.frame->setStyleSheet (QStringLiteral (
    "QFrame { background-color: %1; border: 1px solid %2; border-radius: 3px; }").arg (bgCol, borderCol));

  QString callText = QString::fromStdString (slot.call);
  if (slot.neededDxcc) callText += QStringLiteral (" [DXCC]");
  else if (slot.neededDxccOnBand) callText += QStringLiteral (" [Bnd]");
  c.callLabel->setText (callText);
  c.callLabel->setStyleSheet (QStringLiteral (
    "QLabel { font-weight: bold; font-size: 11px; color: #111111; border: none; background: transparent; }"));

  bool const isEven = (slot.txParity == 0);
  c.parityLabel->setText (isEven ? QStringLiteral ("EVEN") : QStringLiteral ("ODD"));
  c.parityLabel->setStyleSheet (isEven
    ? QStringLiteral ("QLabel { font-size: 9px; font-weight: bold; border-radius: 2px; padding: 1px 2px; background-color: #1976d2; color: #ffffff; border: none; }")
    : QStringLiteral ("QLabel { font-size: 9px; font-weight: bold; border-radius: 2px; padding: 1px 2px; background-color: #ef6c00; color: #ffffff; border: none; }"));

  QString meta = QString::fromStdString (slot.country);
  if (slot.distanceKm > 0.5)
    {
      int d = useMiles_
        ? static_cast<int> (std::lround (slot.distanceKm * 0.621371))
        : static_cast<int> (std::lround (slot.distanceKm));
      if (!meta.isEmpty ()) meta += QStringLiteral (" · ");
      meta += QStringLiteral ("%1%2").arg (d).arg (useMiles_ ? QStringLiteral ("mi") : QStringLiteral ("km"));
    }
  c.metaLabel->setText (meta);
  c.metaLabel->setStyleSheet (QStringLiteral (
    "QLabel { font-size: 10px; color: #333333; border: none; background: transparent; }"));

  int const stepNum = static_cast<int> (slot.step); // 1..5
  for (int s = 0; s < 5; ++s)
    {
      int const idx1 = s + 1;
      if (idx1 < stepNum)
        {
          c.stepLabels[s]->setStyleSheet (QStringLiteral (
            "QLabel { font-size: 9px; border-radius: 2px; background-color: #81c784; color: #1b5e20; border: none; }"));
        }
      else if (idx1 == stepNum)
        {
          c.stepLabels[s]->setStyleSheet (QStringLiteral (
            "QLabel { font-size: 9px; font-weight: bold; border-radius: 2px; background-color: #2e7d32; color: #ffffff; border: none; }"));
        }
      else
        {
          c.stepLabels[s]->setStyleSheet (QStringLiteral (
            "QLabel { font-size: 9px; border-radius: 2px; background-color: #e0e0e0; color: #888888; border: none; }"));
        }
    }

  QString txText;
  if (!slot.nextTxMessage.empty ())
    {
      txText = QStringLiteral ("Would TX: %1  (try %2/3)")
                 .arg (QString::fromStdString (slot.nextTxMessage))
                 .arg (slot.tries);
    }
  else if (isLogged)
    {
      txText = QStringLiteral ("Logged (%1 / %2)")
                 .arg (QString::fromStdString (slot.rptSent), QString::fromStdString (slot.rptRcvd));
    }
  else
    {
      txText = QStringLiteral ("(idle)");
    }
  c.txLabel->setText (txText);
  c.txLabel->setStyleSheet (QStringLiteral (
    "QLabel { font-family: monospace; font-size: 10px; color: #111111; border: none; background: transparent; }"));
}

} // namespace omnijt
