// JTverse, GPL-3, derived from WSJT-X/WSJT-Z

#include "jtverse/ui/SettingsTab.hpp"
#ifdef __has_include
#  if __has_include("wsjtx_config.h")
#    include "wsjtx_config.h"
#  endif
#endif
#include "jtverse/src/DuplicateRules.hpp"
#include "jtverse/ui/Theme.hpp"
#include <QEvent>
#include <QBrush>
#include <QColor>

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

namespace omnijt
{
  namespace
  {
    int const kRuleRole = Qt::UserRole;
    int const kAlwaysOnRole = Qt::UserRole + 1;

    QString ruleTooltip (PriorityRule r)
    {
      switch (r)
        {
        case PriorityRule::NeededDxcc: return QObject::tr ("Prefer stations from a DXCC entity you have never worked.");
        case PriorityRule::NeededDxccOnBand: return QObject::tr ("Prefer stations from a DXCC entity you have not worked on this band.");
        case PriorityRule::NewCall: return QObject::tr ("Prefer callsigns that are not in your log.");
        case PriorityRule::Distance: return QObject::tr ("Prefer the station furthest from you (needs a grid square in the decode).");
        case PriorityRule::Snr: return QObject::tr ("Prefer the strongest signal.");
        case PriorityRule::NeededCqZone: return QObject::tr ("Prefer stations in a CQ zone you have never worked.");
        case PriorityRule::NeededItuZone: return QObject::tr ("Prefer stations in an ITU zone you have never worked.");
        case PriorityRule::NeededGrid: return QObject::tr ("Prefer stations in a grid square you have never worked.");
        case PriorityRule::NeededPrefix: return QObject::tr ("Prefer stations whose DXCC prefix (from cty.dat) is not in your log.");
        case PriorityRule::NeededContinent: return QObject::tr ("Prefer stations on a continent you have never worked.");
        case PriorityRule::NeededState: return QObject::tr ("Prefer US stations in a state you have not worked. States come from the USState.db callsign database.");
        case PriorityRule::LotwUser: return QObject::tr ("Prefer stations that upload to LoTW, using WSJT-X's LoTW users list.");
        case PriorityRule::SteadySnr: return QObject::tr ("Prefer stations whose signal stayed within 3 dB since the previous period.");
        case PriorityRule::PreferCallersToMe: return QObject::tr ("Prefer stations that are calling you over stations calling CQ.");
        case PriorityRule::AvoidPileups: return QObject::tr ("Prefer CQ stations that fewer other stations are calling.");
        case PriorityRule::PotaSota: return QObject::tr ("Prefer stations calling CQ POTA, CQ SOTA or another special-event CQ.");
        case PriorityRule::Favorites: return QObject::tr ("Prefer callsigns on your favorites list below.");
        case PriorityRule::FirstComeTiebreak: return QObject::tr ("Apply decode order at this position: the station decoded first in the period wins. When unticked, decode order is still the final tiebreak at the bottom.");
        }
      return QString ();
    }

    QString callsToText (std::unordered_set<std::string> const& s)
    {
      QStringList list;
      for (auto const& c : s) list << QString::fromStdString (c);
      list.sort ();
      return list.join (QLatin1Char ('\n'));
    }

    std::unordered_set<std::string> textToCalls (QString const& t)
    {
      return deserializeCallList (t.toStdString ());
    }
  }

  JtverseSettingsTab::JtverseSettingsTab (QWidget * parent)
    : QWidget (parent)
  {
    auto * outer = new QVBoxLayout (this);
    outer->setContentsMargins (0, 0, 0, 0);
    auto * scroll = new QScrollArea (this);
    scroll->setWidgetResizable (true);
    scroll->setFrameShape (QFrame::NoFrame);
    outer->addWidget (scroll);
    auto * body = new QWidget (scroll);
    scroll->setWidget (body);
    auto * col = new QVBoxLayout (body);

    auto * intro = new QLabel (tr ("Settings that exist only in JTverse. Everything on the other tabs works as in WSJT-Z."), body);
    intro->setWordWrap (true);
    col->addWidget (intro);

    // ---- Multi-QSO ----
    auto * mq = new QGroupBox (tr ("Multi-QSO"), body);
    auto * mqForm = new QFormLayout (mq);
    m_maxQsos = new QComboBox (mq);
    m_maxQsos->addItem (QStringLiteral ("1"), 1);
    m_maxQsos->addItem (QStringLiteral ("2"), 2);
    m_maxQsos->addItem (QStringLiteral ("3"), 3);
    m_maxQsos->setMaximumWidth (70);
    m_maxQsos->setToolTip (tr ("How many FT8/FT4 QSOs to run at the same time. 1 is normal WSJT-Z behavior. This is the same setting as the Max QSOs box on the main window."));
    mqForm->addRow (tr ("Max simultaneous QSOs:"), m_maxQsos);

    m_showRecent = new QCheckBox (tr ("Show the Recent row (last completed QSOs)"), mq);
    m_showRecent->setToolTip (tr ("A tidy running list of your last completed QSOs under the slot strip, newest on the left. Also shown when Max QSOs is 1."));
    mqForm->addRow (QString (), m_showRecent);
    m_clearSpot = new QCheckBox (tr ("Auto-place TX in clearest spot"), mq);
    m_clearSpot->setChecked (true);
    m_clearSpot->setToolTip (tr ("Before the first transmission and between QSOs, move Tx Freq to the clearest spot in the passband. Never moves during a QSO, while Hold Tx Freq is on, or after you set Tx Freq yourself."));
    mqForm->addRow (QString (), m_clearSpot);
    m_recentCount = new QSpinBox (mq);
    m_recentCount->setRange (3, 6);
    m_recentCount->setMaximumWidth (60);
    mqForm->addRow (tr ("Recent QSOs to show:"), m_recentCount);
    col->addWidget (mq);

    // ---- Priorities ----
    auto * pr = new QGroupBox (tr ("Priorities (apply to all QSOs, Auto CQ and Auto Call)"), body);
    auto * prLay = new QVBoxLayout (pr);
    m_dupeSkip = new QListWidget (pr);
    m_dupeSkip->setFocusPolicy (Qt::NoFocus);
    m_dupeSkip->setSelectionMode (QAbstractItemView::NoSelection);
    m_dupeSkip->setVerticalScrollBarPolicy (Qt::ScrollBarAlwaysOff);
    m_dupeSkip->setHorizontalScrollBarPolicy (Qt::ScrollBarAlwaysOff);
    m_dupeSkip->setFixedHeight (28);
    {
      auto * item = new QListWidgetItem (tr ("Skip stations worked within the dupe window on this band and mode (always on)"), m_dupeSkip);
      item->setFlags (Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
      item->setCheckState (Qt::Checked);
      item->setToolTip (tr ("Always on: automation never picks a station worked within the dupe window on this band and mode.\nCQ POTA stations are exempt (they move parks); automation still waits 2 h before reworking the same activator"));
    }
    m_dupeSkip->setEnabled (false);   // greyed, cannot be unticked
    m_dupeSkip->setToolTip (tr ("Always on: automation never picks or bumps in a station worked within the dupe window on this band and mode, whether it is in your imported log or was worked earlier in this session.\nCQ POTA stations are exempt (they move parks); automation still waits 2 h before reworking the same activator"));
    prLay->addWidget (m_dupeSkip);
    {
      // alpha4: automation dupe window. Manual double-clicks always use a fixed 24 hours.
      auto * dwRow = new QHBoxLayout ();
      auto * dwLabel = new QLabel (tr ("Automation: don't rework the same station on this band and mode for:"), pr);
      m_dupeWindow = new QComboBox (pr);
      for (int d : dupeWindowChoices ())
        {
          m_dupeWindow->addItem (QString::fromStdString (dupeWindowLabel (d)), d);
        }
      m_dupeWindow->setToolTip (tr ("Applies to Auto CQ and Auto Call picks only. Default 30 days. Never (anytime in log) means any past QSO on that band and mode counts. A manual double-click always uses 24 hours: within 24 hours it warns once and adds on a second double-click; older than 24 hours it is added straight away.\nCQ POTA stations are exempt (they move parks); automation still waits 2 h before reworking the same activator"));
      dwRow->addWidget (dwLabel);
      dwRow->addWidget (m_dupeWindow);
      dwRow->addStretch (1);
      prLay->addLayout (dwRow);
    }
    {
      // tweaks: cool-down for stations automation abandoned after 3 tries.
      auto * cdRow = new QHBoxLayout ();
      auto * cdLabel = new QLabel (tr ("Automation: after giving up on a station, don't call it again on this band and mode for:"), pr);
      m_cooldown = new QComboBox (pr);
      for (int m : cooldownChoices ())
        {
          m_cooldown->addItem (m == 0 ? tr ("Off") : tr ("%1 min").arg (m), m);
        }
      QString const cdTip = tr ("Applies to Auto CQ, Auto Call and stations calling you. Default 10 min. A station automation dropped after its tries ran out with no answer is skipped until the cool-down ends, even a needed new DXCC. A manual double-click always works the station and clears its cool-down. A band or mode change clears all cool-downs.");
      m_cooldown->setToolTip (cdTip);
      cdLabel->setToolTip (cdTip);
      cdRow->addWidget (cdLabel);
      cdRow->addWidget (m_cooldown);
      cdRow->addStretch (1);
      prLay->addLayout (cdRow);
    }
    m_slot3WhenNeeded = new QCheckBox (tr ("Open slot 3 only when needed (Max QSOs 3: use the 2-stream level until a third station takes slot 3)"), pr);
    m_slot3WhenNeeded->setToolTip (tr ("Off by default. When on and Max QSOs is 3, every stream is sent at the Max QSOs 2 level (-6.0 dB) while at most 2 slots are in use. When a third station takes slot 3, all streams drop to the 3-stream level (-9.5 dB). The level only changes when a new TX period starts, never mid-transmission. After slot 3 frees, the 3-stream level is kept for at least 2 more TX periods to avoid switching back and forth."));
    prLay->addWidget (m_slot3WhenNeeded);
    m_reportCompensation = new QCheckBox (tr ("Balance power by signal reports"), pr);
    m_reportCompensation->setToolTip (tr ("On by default. When a partner reports us weaker than the others, gently shift audio share toward that stream within +/-1.5 dB of the even split. After a repeated message from a weak partner, that QSO can escalate up to +/-3 dB if other streams have margin above -17 dB. Total amplitude stays the same. Off keeps exact parity."));
    m_reportCompensation->setChecked (true);
    prLay->addWidget (m_reportCompensation);
    m_alwaysDxcc = new QCheckBox (tr ("Always prioritize needed DXCC (may bump a QSO in progress before the report stage)"), pr);
    m_alwaysDxcc->setToolTip (tr ("A station from a DXCC you have never worked goes ahead of every rule below. If all slots are busy, it may replace the least advanced QSO, but never one that has reached the report stage."));
    prLay->addWidget (m_alwaysDxcc);
    m_prioritizeCallers = new QCheckBox (tr ("Answer stations calling me (prioritize callers over unanswered slots)"), pr);
    m_prioritizeCallers->setToolTip (tr (
      "When on, a station calling you directly takes the next free slot ahead of queued picks, "
      "or replaces a slot that has had at least one try with no reply (never a slot whose partner has replied). "
      "It never outranks a needed new DXCC. Callers follow your normal dupe window (with the POTA exemption), "
      "and WSJT-Z's worked-before filters still hide callers when Filtering is on."));
    prLay->addWidget (m_prioritizeCallers);

    auto * hint = new QLabel (tr ("Rules are tried from top to bottom. Tick a rule to use it; drag a row or use Up/Down to change its order."), pr);
    hint->setWordWrap (true);
    prLay->addWidget (hint);

    auto * ruleRow = new QHBoxLayout ();
    m_rules = new QListWidget (pr);
    m_rules->setDragDropMode (QAbstractItemView::InternalMove);
    m_rules->setDefaultDropAction (Qt::MoveAction);
    m_rules->setSelectionMode (QAbstractItemView::SingleSelection);
    m_rules->setMinimumHeight (400);
    m_rules->setToolTip (tr ("Priority rules, highest first. Tick to enable, drag or use Up/Down to reorder."));
    ruleRow->addWidget (m_rules, 1);
    auto * btnCol = new QVBoxLayout ();
    m_up = new QPushButton (tr ("Up"), pr);
    m_up->setToolTip (tr ("Move the selected rule up (higher priority)."));
    m_down = new QPushButton (tr ("Down"), pr);
    m_down->setToolTip (tr ("Move the selected rule down (lower priority)."));
    m_defaults = new QPushButton (tr ("Defaults"), pr);
    m_defaults->setToolTip (tr ("Restore the default rule order and enabled rules."));
    btnCol->addWidget (m_up);
    btnCol->addWidget (m_down);
    btnCol->addSpacing (12);
    btnCol->addWidget (m_defaults);
    btnCol->addStretch (1);
    ruleRow->addLayout (btnCol);
    prLay->addLayout (ruleRow);

    auto * lists = new QHBoxLayout ();
    auto * favBox = new QVBoxLayout ();
    auto * favLabel = new QLabel (tr ("Favorites (one callsign per line):"), pr);
    m_favorites = new QPlainTextEdit (pr);
    m_favorites->setToolTip (tr ("Callsigns the Favorites rule prefers. One per line, or separated by commas or spaces."));
    m_favorites->setMaximumHeight (80);
    favLabel->setBuddy (m_favorites);
    favBox->addWidget (favLabel);
    favBox->addWidget (m_favorites);
    auto * blkBox = new QVBoxLayout ();
    auto * blkLabel = new QLabel (tr ("Blocklist (never picked):"), pr);
    m_blocklist = new QPlainTextEdit (pr);
    m_blocklist->setToolTip (tr ("Callsigns the multi-QSO sequencer never picks as a new QSO. One per line, or separated by commas or spaces."));
    m_blocklist->setMaximumHeight (80);
    blkLabel->setBuddy (m_blocklist);
    blkBox->addWidget (blkLabel);
    blkBox->addWidget (m_blocklist);
    lists->addLayout (favBox);
    lists->addLayout (blkBox);
    prLay->addLayout (lists);
    col->addWidget (pr);

    connect (m_up, &QPushButton::clicked, this, [this] () { moveSelectedRule (-1); });
    connect (m_down, &QPushButton::clicked, this, [this] () { moveSelectedRule (1); });
    connect (m_defaults, &QPushButton::clicked, this, [this] () {
      buildRuleList (PriorityConfig::defaults ());
      m_dupeWindow->setCurrentIndex (m_dupeWindow->findData (30));
      m_cooldown->setCurrentIndex (m_cooldown->findData (10));
      m_slot3WhenNeeded->setChecked (false);
      m_reportCompensation->setChecked (true);
    });
    connect (m_rules, &QListWidget::currentRowChanged, this, [this] (int) { updateRuleButtons (); });
    connect (m_rules->model (), &QAbstractItemModel::rowsMoved, this, [this] () {
      // Keep the two "always on" rows at the bottom after a drag.
      QSignalBlocker block (m_rules->model ());
      QList<QListWidgetItem *> pinned;
      for (int i = m_rules->count () - 1; i >= 0; --i)
        {
          if (m_rules->item (i)->data (kAlwaysOnRole).toBool ()) pinned.prepend (m_rules->takeItem (i));
        }
      for (auto * it : pinned) m_rules->addItem (it);
      updateRuleButtons ();
    });

    // ---- Log ----
    auto * lg = new QGroupBox (tr ("Log"), body);
    auto * lgLay = new QVBoxLayout (lg);
    auto * reminder = new QLabel (tr ("Import your latest log so priorities know what you've worked."), lg);
    reminder->setToolTip (tr ("Needed DXCC, new call, zones, grids and the other log-based rules are only as good as the log JTverse can see (wsjtx_log.adi in the JTverse data folder)."));
    QFont bf = reminder->font ();
    bf.setBold (true);
    reminder->setFont (bf);
    lgLay->addWidget (reminder);
    m_logStatus = new QLabel (lg);
    m_logStatus->setToolTip (tr ("The worked-before log JTverse reads for priority decisions."));
    m_logStatus->setTextInteractionFlags (Qt::TextSelectableByMouse);
    lgLay->addWidget (m_logStatus);
    auto * spacing = new QLabel (tr ("UDP log messages for QSOs that finish together are sent %1 seconds apart.").arg (2), lg);
    spacing->setToolTip (tr ("Fixed at 2 seconds so several QSOs ending in the same period do not flood your logger."));
    m_spacingNote = spacing;   // informational text, styled as readable secondary text
    lgLay->addWidget (spacing);
    col->addWidget (lg);

    // ---- Diagnostics ----
    auto * dg = new QGroupBox (tr ("Diagnostics (local files only, nothing is uploaded)"), body);
    auto * dgLay = new QVBoxLayout (dg);
    m_diagEnabled = new QCheckBox (tr ("Enable local diagnostics"), dg);
    m_diagEnabled->setToolTip (tr ("Master switch for the diagnostics files in the JTverse diag folder."));
    m_diagTxWav = new QCheckBox (tr ("Save TX WAV buffers"), dg);
    m_diagTxWav->setToolTip (tr ("Save the audio that would be transmitted each period as a WAV file, for checking the multi-stream signal."));
    m_diagRxWav = new QCheckBox (tr ("Save RX period WAVs (same as Save > All)"), dg);
    m_diagRxWav->setToolTip (tr ("Keep the received audio of every period as WAV files, like the Save > All menu option."));
    m_diagEvents = new QCheckBox (tr ("Sequencer event log (pick, retry, bump, complete, abandon)"), dg);
    m_diagEvents->setToolTip (tr ("Write one line per multi-QSO sequencer decision to events_YYYYMMDD.jsonl."));
    m_diagRates = new QCheckBox (tr ("QSO rate statistics per Max QSOs setting"), dg);
    m_diagRates->setToolTip (tr ("Track QSOs per hour, completions and abandons separately for 1, 2 and 3 slots."));
    m_diagHealth = new QCheckBox (tr ("Timing and audio health log"), dg);
    m_diagHealth->setToolTip (tr ("Log decode time, sequencing time, and any audio guard or clipping events each period."));
    for (auto * cb : {m_diagEnabled, m_diagTxWav, m_diagRxWav, m_diagEvents, m_diagRates, m_diagHealth})
      {
        dgLay->addWidget (cb);
      }
    auto * dgForm = new QFormLayout ();
    m_diagMaxAge = new QSpinBox (dg);
    m_diagMaxAge->setRange (1, 365);
    m_diagMaxAge->setSuffix (tr (" days"));
    m_diagMaxAge->setToolTip (tr ("Delete diagnostics files older than this. Default 14 days."));
    dgForm->addRow (tr ("Keep files for at most:"), m_diagMaxAge);
    m_diagMaxSize = new QSpinBox (dg);
    m_diagMaxSize->setRange (10, 102400);
    m_diagMaxSize->setSuffix (tr (" MB"));
    m_diagMaxSize->setToolTip (tr ("Delete the oldest diagnostics files when the folder grows past this. Default 2048 MB."));
    dgForm->addRow (tr ("Folder size limit:"), m_diagMaxSize);
    dgLay->addLayout (dgForm);
    auto * folderRow = new QHBoxLayout ();
    m_diagFolder = new QLabel (dg);
    m_diagFolder->setTextInteractionFlags (Qt::TextSelectableByMouse);
    auto * openBtn = new QPushButton (tr ("Open diagnostics folder"), dg);
    openBtn->setToolTip (tr ("Open the folder where diagnostics files are saved."));
    connect (openBtn, &QPushButton::clicked, this, [this] () { Q_EMIT openDiagnosticsFolderRequested (); });
    folderRow->addWidget (m_diagFolder, 1);
    folderRow->addWidget (openBtn);
    dgLay->addLayout (folderRow);
    col->addWidget (dg);

    // ---- TX ----
    auto * tx = new QGroupBox (tr ("TX"), body);
    auto * txLay = new QVBoxLayout (tx);
#if defined(OMNIJT_RX_ONLY) && OMNIJT_RX_ONLY
    auto * txNote = new QLabel (tr ("This is an RX-only test build. Multi-stream transmit and TX unlock are not available."), tx);
    txNote->setWordWrap (true);
    txLay->addWidget (txNote);
    tx->setEnabled (false);
#else
    m_dummyLoadTx = new QCheckBox (tr ("Dummy-load test mode: capture WAVs and use bench tools (bench only)"), tx);
    m_dummyLoadTx->setChecked (false);
    m_dummyLoadTx->setToolTip (tr (
      "Bench-only dummy-load test mode. Uses 1 to 3 simultaneous TX streams (60 Hz FT8 / 100 Hz FT4 "
      "tight cluster, constant per-stream level, -1 dBFS headroom, forced TX WAV capture to diag\\, "
      "and automatic clip fallback to 1 stream for the rest of the session). Never saved; resets OFF at every launch.\n\n"
      "The 8600 has no ALC meter for DAX TX. At the bench, watch the SmartSDR TX Level meter (never pegging), "
      "PROC off, TX EQ flat/off, and PGXL drive/protection.\n\n"
      "Turns off by itself on a band change, on restart, or if a digital clip is detected."));
    txLay->addWidget (m_dummyLoadTx);

    // alpha7 bench extras (only meaningful while dummy-load mode is on).
    auto * benchRow = new QHBoxLayout ();
    auto * benchLbl = new QLabel (tr ("Bench streams:"), tx);
    m_benchStreams = new QSpinBox (tx);
    m_benchStreams->setRange (1, 3);
    m_benchStreams->setValue (1);
    QString const benchTip = tr (
      "How many streams the dummy-load test may send at once: 1, 2 or 3. "
      "The actual count is the smallest of this, Max QSOs, and the slots that have something to send. "
      "Set 1 for the single-stream baseline; it goes through the same multi-stream path. "
      "Only used while dummy-load test mode is on. Not saved.");
    benchLbl->setToolTip (benchTip);
    m_benchStreams->setToolTip (benchTip);
    benchRow->addWidget (benchLbl);
    benchRow->addWidget (m_benchStreams);
    benchRow->addStretch (1);
    txLay->addLayout (benchRow);
    m_benchNote = new QLabel (tr (
      "Bench power: when dummy-load mode turns on, the Pwr slider drops 6 dB below your normal setting. "
      "Move the Pwr slider to change bench power. Your normal setting comes back when the mode turns off, "
      "and the bench value is never saved. The \"Two-tone (bench)\" button is on the slot strip."), tx);
    m_benchNote->setWordWrap (true);
    m_benchNote->setStyleSheet (noteStyle (false));
    txLay->addWidget (m_benchNote);
    connect (m_dummyLoadTx, &QCheckBox::toggled, this, [this] (bool) { updateBenchControls (); });

    m_txStatusNote = new QLabel (tr (
      "Not saved — resets to OFF at every launch. With Max QSOs = 1, single-stream TX operates like stock WSJT-Z. "
      "With Max QSOs = 2\u20133 and this box off, combined FT8/FT4 streams transmit on air in normal mode."), tx);
    m_txStatusNote->setWordWrap (true);
    m_txStatusNote->setStyleSheet (noteStyle (false));
    txLay->addWidget (m_txStatusNote);
#endif
    col->addWidget (tx);

    if (m_spacingNote)
      {
        m_spacingNote->setStyleSheet (noteStyle (false));
      }
    col->addStretch (1);
    setValues (JtverseSettingsValues {});
    refreshTheme ();
  }

  QString JtverseSettingsTab::noteStyle (bool warning) const
  {
    Theme const th = themeOf (this);
    return QStringLiteral ("QLabel { color: %1; font-size: 11px; background: transparent; %2 }")
      .arg (warning ? th.warning : th.secondary,
            warning ? QStringLiteral ("font-weight: bold;") : QString {});
  }

  void JtverseSettingsTab::refreshTheme ()
  {
    if (!m_rules || !m_dupeSkip) return;
    Theme const th = themeOf (this);
    m_themeKey = th.background;
    auto put = [] (QWidget * w, QString const& style) {
      if (w && w->styleSheet () != style) w->setStyleSheet (style);
    };
    put (m_benchNote, noteStyle (false));
    put (m_txStatusNote, noteStyle (m_clipFallbackActive));
    put (m_spacingNote, noteStyle (false));

    // These rows are deliberately locked, but their text should still be readable.
    put (m_dupeSkip, QStringLiteral (
      "QListWidget:disabled { color: %1; background-color: %2; }")
      .arg (th.secondary, th.dark ? th.background : th.chip));
    for (int i = 0; i < m_dupeSkip->count (); ++i)
      m_dupeSkip->item (i)->setForeground (QBrush (QColor (th.secondary)));
    for (int i = 0; i < m_rules->count (); ++i)
      {
        auto * item = m_rules->item (i);
        if (item->data (kAlwaysOnRole).toBool ())
          item->setForeground (QBrush (QColor (th.secondary)));
      }
  }

  void JtverseSettingsTab::changeEvent (QEvent * event)
  {
    QWidget::changeEvent (event);
    if (!m_refreshingTheme
        && (event->type () == QEvent::PaletteChange || event->type () == QEvent::StyleChange
            || event->type () == QEvent::ApplicationPaletteChange))
      {
        if (m_themeKey != themeOf (this).background)
          {
            m_refreshingTheme = true;
            refreshTheme ();
            m_refreshingTheme = false;
          }
      }
  }

  QListWidgetItem * JtverseSettingsTab::addRuleItem (PriorityRuleEntry const& e)
  {
    auto * item = new QListWidgetItem (QString::fromStdString (priorityRuleLabel (e.rule)), m_rules);
    item->setData (kRuleRole, static_cast<int> (e.rule));
    item->setData (kAlwaysOnRole, false);
    item->setFlags ((item->flags () | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled) & ~Qt::ItemIsDropEnabled);
    bool checked = e.enabled;
    QString tip = ruleTooltip (e.rule);
    if (e.rule == PriorityRule::NeededState && !m_stateDataAvailable)
      {
        checked = false;
        tip = tr ("Needs data: USState.db was not found, so US states cannot be looked up.");
        item->setFlags (item->flags () & ~(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable));
        item->setText (item->text () + tr (" (needs data)"));
      }
    item->setCheckState (checked ? Qt::Checked : Qt::Unchecked);
    item->setToolTip (tip);
    return item;
  }

  void JtverseSettingsTab::buildRuleList (PriorityConfig const& cfg)
  {
    m_rules->clear ();
    auto full = cfg;
    // Make sure every known rule is listed even if the config is partial.
    for (auto r : allPriorityRules ())
      {
        bool present = false;
        for (auto const& e : full.rules) if (e.rule == r) { present = true; break; }
        if (!present) full.rules.push_back ({r, false});
      }
    for (auto const& e : full.rules) addRuleItem (e);

    auto addAlwaysOn = [this] (QString const& text, QString const& tip) {
      auto * item = new QListWidgetItem (text, m_rules);
      item->setData (kAlwaysOnRole, true);
      item->setFlags (Qt::ItemIsUserCheckable);
      item->setCheckState (Qt::Checked);
      item->setToolTip (tip);
    };
    addAlwaysOn (tr ("Honor directed CQs (always on)"),
                 tr ("Always on: a directed CQ such as CQ EU or CQ DX is only answered when it is meant for you."));
    for (int i = 0; i < m_rules->count (); ++i)
      {
        auto * item = m_rules->item (i);
        if (item->data (kAlwaysOnRole).toBool ())
          item->setForeground (QBrush (QColor (themeOf (this).secondary)));
      }
    updateRuleButtons ();
  }

  void JtverseSettingsTab::moveSelectedRule (int delta)
  {
    int const row = m_rules->currentRow ();
    int const target = row + delta;
    if (row < 0 || target < 0) return;
    auto * item = m_rules->item (row);
    if (!item || item->data (kAlwaysOnRole).toBool ()) return;
    if (target >= m_rules->count () || m_rules->item (target)->data (kAlwaysOnRole).toBool ()) return;
    m_rules->takeItem (row);
    m_rules->insertItem (target, item);
    m_rules->setCurrentRow (target);
    updateRuleButtons ();
  }

  void JtverseSettingsTab::updateRuleButtons ()
  {
    int const row = m_rules->currentRow ();
    bool const movable = row >= 0 && !m_rules->item (row)->data (kAlwaysOnRole).toBool ();
    m_up->setEnabled (movable && row > 0);
    bool downOk = movable && row + 1 < m_rules->count () && !m_rules->item (row + 1)->data (kAlwaysOnRole).toBool ();
    m_down->setEnabled (downOk);
  }

  void JtverseSettingsTab::setValues (JtverseSettingsValues const& v)
  {
    m_maxQsos->setCurrentIndex (qBound (1, v.maxQsos, 3) - 1);
    m_alwaysDxcc->setChecked (v.priority.alwaysPrioritizeNeededDxcc);
    m_prioritizeCallers->setChecked (v.priority.prioritizeCallers);
    {
      int const di = m_dupeWindow->findData (sanitizeDupeWindowDays (v.dupeWindowDays));
      m_dupeWindow->setCurrentIndex (di >= 0 ? di : m_dupeWindow->findData (30));
    }
    {
      int const ci = m_cooldown->findData (sanitizeCooldownMinutes (v.abandonCooldownMin));
      m_cooldown->setCurrentIndex (ci >= 0 ? ci : m_cooldown->findData (10));
    }
    m_slot3WhenNeeded->setChecked (v.slot3WhenNeeded);
    m_reportCompensation->setChecked (v.reportCompensation);
    m_showRecent->setChecked (v.showRecent);
    m_clearSpot->setChecked (v.clearSpot);
    m_recentCount->setValue (qBound (3, v.recentCount, 6));
    buildRuleList (v.priority);
    m_favorites->setPlainText (callsToText (v.priority.favorites));
    m_blocklist->setPlainText (callsToText (v.priority.blocklist));
    m_diagEnabled->setChecked (v.diag.enabled);
    m_diagTxWav->setChecked (v.diag.saveTxWav);
    m_diagRxWav->setChecked (v.diag.saveRxWav);
    m_diagEvents->setChecked (v.diag.eventLog);
    m_diagRates->setChecked (v.diag.rateStats);
    m_diagHealth->setChecked (v.diag.healthLog);
    m_diagMaxAge->setValue (qBound (1, v.diag.maxAgeDays, 365));
    m_diagMaxSize->setValue (qBound (10, v.diag.maxSizeMb, 102400));
    m_clipFallbackActive = v.clipFallbackActive;
    if (m_benchStreams) m_benchStreams->setValue (qBound (1, v.benchStreamSelector, 3));
    if (m_dummyLoadTx)
      {
        if (m_clipFallbackActive)
          {
            m_dummyLoadTx->setChecked (false);
            m_dummyLoadTx->setEnabled (false);
            if (m_txStatusNote)
              {
                m_txStatusNote->setText (tr (
                  "CLIP FALLBACK ACTIVE: a digital clip occurred earlier in this session. "
                  "Multi-stream TX is locked to 1 stream until JTverse is restarted."));
                m_txStatusNote->setStyleSheet (noteStyle (true));
              }
          }
        else
          {
            m_dummyLoadTx->setEnabled (true);
            m_dummyLoadTx->setChecked (v.dummyLoadTestMode);
            if (m_txStatusNote)
              {
                m_txStatusNote->setText (tr (
                  "Not saved \u2014 resets to OFF at every launch. With Max QSOs = 1, single-stream TX operates like stock WSJT-Z. "
                  "With Max QSOs = 2\u20133 and this box off, combined FT8/FT4 streams transmit on air in normal mode."));
                m_txStatusNote->setStyleSheet (noteStyle (false));
              }
          }
      }
    updateBenchControls ();
  }

  JtverseSettingsValues JtverseSettingsTab::values () const
  {
    JtverseSettingsValues v;
    v.maxQsos = m_maxQsos->currentIndex () + 1;
    v.priority.alwaysPrioritizeNeededDxcc = m_alwaysDxcc->isChecked ();
    v.priority.prioritizeCallers = m_prioritizeCallers->isChecked ();
    v.dupeWindowDays = m_dupeWindow->currentData ().toInt ();
    v.abandonCooldownMin = m_cooldown->currentData ().toInt ();
    v.slot3WhenNeeded = m_slot3WhenNeeded->isChecked ();
    v.reportCompensation = m_reportCompensation->isChecked ();
    v.showRecent = m_showRecent->isChecked ();
    v.clearSpot = m_clearSpot->isChecked ();
    v.recentCount = m_recentCount->value ();
    v.priority.rules.clear ();
    for (int i = 0; i < m_rules->count (); ++i)
      {
        auto * item = m_rules->item (i);
        if (item->data (kAlwaysOnRole).toBool ()) continue;
        auto rule = static_cast<PriorityRule> (item->data (kRuleRole).toInt ());
        v.priority.rules.push_back ({rule, item->checkState () == Qt::Checked});
      }
    v.priority.favorites = textToCalls (m_favorites->toPlainText ());
    v.priority.blocklist = textToCalls (m_blocklist->toPlainText ());
    v.diag.enabled = m_diagEnabled->isChecked ();
    v.diag.saveTxWav = m_diagTxWav->isChecked ();
    v.diag.saveRxWav = m_diagRxWav->isChecked ();
    v.diag.eventLog = m_diagEvents->isChecked ();
    v.diag.rateStats = m_diagRates->isChecked ();
    v.diag.healthLog = m_diagHealth->isChecked ();
    v.diag.maxAgeDays = m_diagMaxAge->value ();
    v.diag.maxSizeMb = m_diagMaxSize->value ();
    v.clipFallbackActive = m_clipFallbackActive;
    v.dummyLoadTestMode = (m_dummyLoadTx && !m_clipFallbackActive) ? m_dummyLoadTx->isChecked () : false;
    v.benchStreamSelector = m_benchStreams ? m_benchStreams->value () : 1;
    return v;
  }

  void JtverseSettingsTab::updateBenchControls ()
  {
    if (!m_benchStreams) return;
    bool const on = m_dummyLoadTx && m_dummyLoadTx->isChecked () && m_dummyLoadTx->isEnabled ();
    m_benchStreams->setEnabled (on);
  }

  void JtverseSettingsTab::setLogStatus (QString const& text)
  {
    m_logStatus->setText (text);
  }

  void JtverseSettingsTab::setStateDataAvailable (bool available)
  {
    m_stateDataAvailable = available;
  }

  void JtverseSettingsTab::setDiagnosticsFolder (QString const& dir)
  {
    m_diagFolder->setText (tr ("Folder: %1").arg (QDir::toNativeSeparators (dir)));
  }
}
