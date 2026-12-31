// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// JtverseSettingsTab: the dedicated "JTverse" tab in Settings.
// Holds every JTverse-specific setting: multi-QSO, priorities, log handoff,
// diagnostics, and the (disabled) TX note. The tab edits a copy; the owner
// (MainWindow) loads it before the dialog opens and applies it on OK.

#ifndef OMNIJT_JTVERSE_SETTINGS_TAB_HPP_
#define OMNIJT_JTVERSE_SETTINGS_TAB_HPP_

#include <QWidget>
#include <QString>

#include "jtverse/src/MultiQsoSequencer.hpp"
#include "jtverse/src/Diagnostics.hpp"

class QComboBox;
class QCheckBox;
class QListWidget;
class QListWidgetItem;
class QPlainTextEdit;
class QSpinBox;
class QLabel;
class QEvent;
class QPushButton;

namespace omnijt
{
  struct JtverseSettingsValues
  {
    int maxQsos {1};
    PriorityConfig priority {PriorityConfig::defaults ()};
    DiagConfig diag;
    // alpha4
    int dupeWindowDays {30};   // automation only; MultiQSO/DupeWindowDays
    // tweaks
    int abandonCooldownMin {10};   // MultiQSO/AbandonCooldownMin; 0 = Off
    bool slot3WhenNeeded {false};  // MultiQSO/Slot3WhenNeeded; opt-in, default off
    bool reportCompensation {true}; // MultiQSO/ReportCompensation; default on
    bool showRecent {true};
    int recentCount {6};
    // alpha6: NOT persisted; always OFF at launch
    bool dummyLoadTestMode {false};
    bool clipFallbackActive {false};
    // alpha7: NOT persisted; bench stream-count selector 1..3
    int benchStreamSelector {1};
    // alpha11: auto-place TX in the clearest spot
    bool clearSpot {true};
  };

  class JtverseSettingsTab final
    : public QWidget
  {
    Q_OBJECT

  public:
    explicit JtverseSettingsTab (QWidget * parent = nullptr);

    void setValues (JtverseSettingsValues const& v);
    JtverseSettingsValues values () const;

    // Log reminder status line, e.g. "Log: 17,696 QSOs, last updated ...".
    void setLogStatus (QString const& text);
    // NeededState needs USState.db; when missing the row is disabled.
    void setStateDataAvailable (bool available);
    void setDiagnosticsFolder (QString const& dir);
    void updateBenchControls ();

    Q_SIGNAL void openDiagnosticsFolderRequested ();

  protected:
    void changeEvent (QEvent * event) override;

  private:
    QString noteStyle (bool warning) const;
    void refreshTheme ();
    QLabel * m_spacingNote {nullptr};
    QString m_themeKey;
    bool m_refreshingTheme {false};
    void buildRuleList (PriorityConfig const& cfg);
    void moveSelectedRule (int delta);
    void updateRuleButtons ();
    QListWidgetItem * addRuleItem (PriorityRuleEntry const& e);

    QComboBox * m_maxQsos {nullptr};

    QListWidget * m_dupeSkip {nullptr};
    QComboBox * m_dupeWindow {nullptr};
    QComboBox * m_cooldown {nullptr};
    QCheckBox * m_slot3WhenNeeded {nullptr};
    QCheckBox * m_reportCompensation {nullptr};
    QCheckBox * m_showRecent {nullptr};
    QCheckBox * m_clearSpot {nullptr};
    QSpinBox * m_recentCount {nullptr};
    QCheckBox * m_alwaysDxcc {nullptr};
    QCheckBox * m_prioritizeCallers {nullptr};
    QListWidget * m_rules {nullptr};
    QPushButton * m_up {nullptr};
    QPushButton * m_down {nullptr};
    QPushButton * m_defaults {nullptr};
    QPlainTextEdit * m_favorites {nullptr};
    QPlainTextEdit * m_blocklist {nullptr};
    bool m_stateDataAvailable {true};

    QLabel * m_logStatus {nullptr};

    QCheckBox * m_diagEnabled {nullptr};
    QCheckBox * m_diagTxWav {nullptr};
    QCheckBox * m_diagRxWav {nullptr};
    QCheckBox * m_diagEvents {nullptr};
    QCheckBox * m_diagRates {nullptr};
    QCheckBox * m_diagHealth {nullptr};
    QSpinBox * m_diagMaxAge {nullptr};
    QSpinBox * m_diagMaxSize {nullptr};
    QLabel * m_diagFolder {nullptr};

    QCheckBox * m_dummyLoadTx {nullptr};
    QLabel * m_txStatusNote {nullptr};
    QSpinBox * m_benchStreams {nullptr};
    QLabel * m_benchNote {nullptr};
    bool m_clipFallbackActive {false};
  };
}

#endif
