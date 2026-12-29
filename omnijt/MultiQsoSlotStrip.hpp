// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// MultiQsoSlotStrip: compact 2- or 3-slot card strip displayed beneath the
// main window button bar when Max QSOs > 1. Matches the traditional WSJT-X look.

#ifndef OMNIJT_MULTI_QSO_SLOT_STRIP_HPP_
#define OMNIJT_MULTI_QSO_SLOT_STRIP_HPP_

#include "MultiQsoSequencer.hpp"

#include <QFrame>
#include <QVector>

class QLabel;
class QHBoxLayout;

namespace omnijt {

class MultiQsoSlotStrip final : public QFrame
{
  Q_OBJECT

public:
  explicit MultiQsoSlotStrip (QWidget * parent = nullptr);

  void setSlotCount (int maxQsos);
  void setUseMiles (bool miles);
  void setSimulated (bool simulated);
  void setLogQueuePending (int pending, int totalSimLogged);
  void updateSlots (std::vector<QsoSlot> const& qsoSlots, std::string const& cqMessage = {});

private:
  struct CardWidgets {
    QFrame * frame = nullptr;
    QLabel * callLabel = nullptr;
    QLabel * parityLabel = nullptr;
    QLabel * metaLabel = nullptr;
    QLabel * stepLabels[5] = {};
    QLabel * txLabel = nullptr;
  };

  void buildCard (int index);
  void applyCardState (int index, QsoSlot const& slot, std::string const& cqMessage);
  void refreshHeader ();

  QLabel * headerLabel_ = nullptr;
  QVector<CardWidgets> cards_;
  int slotCount_ = 1;
  bool useMiles_ = false;
  bool simulated_ = true;
  int queuePending_ = 0;
  int totalSimLogged_ = 0;
};

} // namespace omnijt

#endif // OMNIJT_MULTI_QSO_SLOT_STRIP_HPP_
