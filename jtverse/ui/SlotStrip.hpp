// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// MultiQsoSlotStrip: compact 2- or 3-slot card strip displayed beneath the
// main window button bar when Max QSOs > 1. Matches the traditional WSJT-X look.
// alpha4: alert area in the left header column, a "Next" spot, pinned/DUPE/
// PAUSED card tags, right-click drop/pause, drag-and-drop from the decode
// list, and the Recent row (also shown when Max QSOs = 1).

#ifndef OMNIJT_MULTI_QSO_SLOT_STRIP_HPP_
#define OMNIJT_MULTI_QSO_SLOT_STRIP_HPP_

#include "jtverse/src/MultiQsoSequencer.hpp"
#include "jtverse/src/DuplicateRules.hpp"

#include <QFrame>
#include <QVector>
#include <QStringList>

class QLabel;
class QHBoxLayout;
class QTimer;
class QDragEnterEvent;
class QDragMoveEvent;
class QEvent;
class QDropEvent;
class QPushButton;
class QWidget;

namespace omnijt {

enum class AlertLevel { Info, Attention, Warning };

class MultiQsoSlotStrip final : public QFrame
{
  Q_OBJECT

public:
  explicit MultiQsoSlotStrip (QWidget * parent = nullptr);

  void setSlotCount (int maxQsos);
  int slotCount () const { return slotCount_; }
  void setUseMiles (bool miles);
  void setLogQueuePending (int pending, int totalLogged);
  void updateSlots (std::vector<QsoSlot> const& qsoSlots, std::string const& cqMessage = {});

  // alpha4 alerts. text is the message without the time, e.g. "Dupe JA1ABC: Logged 4 hours ago".
  void postAlert (AlertLevel level, QString const& text, int64_t utcSec);
  bool alertFlashing () const { return flashing_; }
  QStringList alertHistory () const { return history_; }

  // alpha4 Next spot.
  void setNext (QString const& call, bool cycleWait, int txParity);

  // alpha4 Recent row.
  void setRecentSettings (bool show, int count);
  void setRecent (RecentList const& recent);
  void flashRecentChip (QString const& call);

  // alpha6: persistent red dummy-load marker and read-only TX readout.
  void setDummyLoadTestMode (bool on);
  void setTxReadout (int streams, double perStreamRelDb, double peakDbfs, bool valid);
  void setMultiTxIndicator (int streams);
  // alpha7: bench readout (selector, effective streams, bench attenuation).
  void setBenchReadout (int selector, double benchAttenDb);
  void setTwoToneActive (bool on);
  // alpha11: "Finishing N QSO(s)..." while extra slots drain after Max QSOs is lowered.
  void setFinishingNote (QString const& note);
  void setWrapUpActive (bool active);
  bool wrapUpActive () const { return wrapUpActive_; }
  QString finishingNote () const;
  QPushButton * twoToneButton () const { return twoToneButton_; }

  // Test/screenshot helper: stop timers so a flash stays visible.
  void freezeTimersForShot ();

  // strip-v2: try limit shown in the current step box badge (default 3).
  void setMaxTries (int maxTries);

Q_SIGNALS:
  void dropSlotRequested (int slot);
  void pauseSlotRequested (int slot);
  void logAndMoveOnRequested (int slot);
  void wrapUpToggled (bool active);
  void decodeDroppedOnSlot (int slot, QString const& decodeLine);
  void recentChipActivated (QString const& call);
  void twoToneRequested (bool start);

protected:
  bool eventFilter (QObject * watched, QEvent * event) override;
  void changeEvent (QEvent * event) override;
  void dragEnterEvent (QDragEnterEvent * event) override;
  void dropEvent (QDropEvent * event) override;

private:
  struct CardWidgets {
    QFrame * frame = nullptr;
    QLabel * callLabel = nullptr;
    QLabel * parityLabel = nullptr;
    QLabel * metaLabel = nullptr;
    QWidget * stepBoxes[5] = {};   // strip-v2: painted step boxes carrying exchange data
    QLabel * txLabel = nullptr;
    QLabel * infoLabel = nullptr;   // alpha11: grid, reports, next message
  };

  void buildCard (int index);
  void applyCardState (int index, QsoSlot const& slot, std::string const& cqMessage);
  void refreshHeader ();
  void refreshAlerts ();
  void refreshRecent ();
  void refreshVisibility ();
  void showCardMenu (int slot, QPoint const& globalPos);
  void showHeaderMenu (QPoint const& globalPos);
  int slotForWidget (QObject * w) const;
  bool darkTheme () const;

  QFrame * headerBox_ = nullptr;
  QLabel * dummyLoadBanner_ = nullptr;
  QWidget * bigBannerRow_ = nullptr;
  QLabel * bigBanner_ = nullptr;
  QPushButton * twoToneButton_ = nullptr;
  int benchSelector_ = 1;
  double benchAttenDb_ = 0.0;
  bool twoToneActive_ = false;
  QLabel * headerLabel_ = nullptr;
  QLabel * multiTxLabel_ = nullptr;
  QPushButton * wrapUpButton_ = nullptr;
  bool wrapUpActive_ = false;
  QLabel * statusLabel_ = nullptr;
  QLabel * finishingLabel_ = nullptr;
  QString finishingNote_;
  QLabel * txReadoutLabel_ = nullptr;
  QVector<QLabel *> alertLabels_;
  QWidget * topRow_ = nullptr;
  QFrame * nextFrame_ = nullptr;
  QLabel * nextLabel_ = nullptr;
  QVector<CardWidgets> cards_;
  int slotCount_ = 1;
  bool useMiles_ = false;
  bool dummyLoadTestMode_ = false;
  bool txReadoutValid_ = false;
  int txReadoutStreams_ = 0;
  double txReadoutRelDb_ = 0.0;
  double txReadoutPeakDbfs_ = -120.0;
  int queuePending_ = 0;
  int totalLogged_ = 0;

  struct AlertLine { int64_t utc = 0; QString text; AlertLevel level = AlertLevel::Info; };
  std::vector<AlertLine> alerts_;     // newest first
  QStringList history_;               // newest first, whole session
  bool flashing_ = false;
  QTimer * flashTimer_ = nullptr;
  QTimer * fadeTimer_ = nullptr;

  QString nextCall_;
  bool nextCycle_ = false;
  int nextParity_ = 0;

  QWidget * recentRow_ = nullptr;
  QLabel * recentTitle_ = nullptr;
  QVector<QLabel *> chips_;
  QLabel * recentEmpty_ = nullptr;
  QString themeKey_;
  QLabel * sessionLabel_ = nullptr;
  bool recentShow_ = true;
  int recentCount_ = 6;
  RecentList recent_;
  int flashChip_ = -1;
  QTimer * chipTimer_ = nullptr;
  bool frozen_ = false;
  std::vector<QsoSlot> lastSlots_;
  std::string lastCq_;
  bool hasSlots_ = false;
  bool refreshingTheme_ = false;
  int maxTries_ = 3;
};

} // namespace omnijt

#endif // OMNIJT_MULTI_QSO_SLOT_STRIP_HPP_
