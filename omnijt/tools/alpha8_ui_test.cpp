// JTverse 0.1.0-alpha8 offscreen UI and contrast test.
#include <QApplication>
#include <QFile>
#include <QLabel>
#include <QImage>
#include <QVBoxLayout>
#include <QStyleFactory>
#include <QTextDocument>
#include <QTextBlock>
#include <QTextFragment>
#include <QRegularExpression>
#include <QDateTime>
#include <iostream>
#include "omnijt/MultiQsoSlotStrip.hpp"
#include "omnijt/Theme.hpp"
using namespace omnijt;

static int passed = 0, failed = 0;
static void check (bool c, QString const& d)
{
  std::cout << (c ? "  [PASS] " : "  [FAIL] ") << d.toStdString () << "\n";
  c ? ++passed : ++failed;
}
static QColor styleValue (QString const& style, QString const& property)
{
  QRegularExpression re ("(?:^|[;{])\\s*" + property + "\\s*:\\s*(#[0-9a-fA-F]{6})");
  auto m = re.match (style);
  return m.hasMatch () ? QColor (m.captured (1)) : QColor ();
}
static void contrast (QString const& name, QColor const& fg, QColor const& bg, double min)
{
  double const c = fg.isValid () && bg.isValid () ? contrastRatio (fg, bg) : 0.0;
  check (c >= min, QString ("%1: %2 on %3 = %4:1 (minimum %5:1)")
         .arg (name, fg.name (), bg.name (), QString::number (c, 'f', 2), QString::number (min, 'f', 1)));
}
static QColor background (QWidget * root, QWidget * w, QPoint p)
{
  QImage im = root->grab ().toImage ();
  return im.pixelColor (w->mapTo (root, p));
}

int main (int argc, char ** argv)
{
  QApplication app (argc, argv);
  app.setStyle (QStyleFactory::create ("Fusion"));
  QString const out = argc > 1 ? argv[1] : "/workspace/multi-qso-forge";
  QString const darkPath = argc > 2 ? argv[2] : "/workspace/jtverse-alpha8/contrib/QDarkStyleSheet/qdarkstyle/style.qss";
  QFile f (darkPath);
  if (!f.open (QFile::ReadOnly)) return 2;
  QString const darkSheet = QString::fromLatin1 (f.readAll ());

  // Pure light/dark palette checks.
  for (int d = 0; d < 2; ++d)
    {
      QPalette p;
      p.setColor (QPalette::Window, QColor (d ? "#19232d" : "#efefef"));
      Theme t = themeForPalette (p);
      QString n = d ? "dark palette" : "light palette";
      contrast (n + " chip call", QColor (t.text), QColor (t.chip), 7.0);
      contrast (n + " chip band/time", QColor (t.detail), QColor (t.chip), 4.5);
      contrast (n + " Recent label", QColor (t.secondary), QColor (t.background), 4.5);
      contrast (n + " Session label", QColor (t.secondary), QColor (t.background), 4.5);
      contrast (n + " dupe flash call", QColor (t.text), QColor (t.flashBg), 7.0);
      contrast (n + " dupe flash band/time", QColor (t.detail), QColor (t.flashBg), 4.5);
      for (auto const& b : {t.dxccBadge, t.bandBadge, t.callBadge, t.simBadge})
        contrast (n + " badge", QColor (t.badgeText), QColor (b), 4.5);
    }

  auto settle = [&] () { for (int k = 0; k < 8; ++k) app.processEvents (); };
  const char * calls[] = {"W3TRO", "JA1ABC", "DL2XYZ", "PY4ZZ", "VK3AAA", "LU4AA"};
  for (int theme = 0; theme < 2; ++theme)
    {
      app.setStyleSheet (theme ? darkSheet : QString ());
      QString tn = theme ? "dark" : "light";
      for (int count : {0, 1, 6})
        {
          QWidget win;
          win.setObjectName ("testWin");
          win.setAutoFillBackground (true);
          auto * lay = new QVBoxLayout (&win);
          auto * s = new MultiQsoSlotStrip (&win);
          lay->addWidget (s);
          s->setSlotCount (3);
          s->setRecentSettings (true, 6);
          s->freezeTimersForShot ();
          RecentList r;
          for (int i = count - 1; i >= 0; --i)
            {
              RecentEntry e;
              e.call = calls[i]; e.band = "20m"; e.mode = "FT8";
              e.timeUtcSec = 1798576320 - i * 60;
              e.newDxcc = i == 1;
              e.newBand = i == 2;
              e.newCall = i == 3;
              e.simulated = i == 4;
              r.add (e);
            }
          s->setRecent (r);
          std::vector<QsoSlot> qslots (3);
          for (int i = 0; i < 3; ++i)
            {
              qslots[i].index = i;
              if (count == 0) break;
              qslots[i].call = calls[i + 1];
              qslots[i].step = i == 0 ? QsoStep::Report : i == 1 ? QsoStep::Grid : QsoStep::RReport;
              qslots[i].pinned = i == 0;
              qslots[i].paused = i == 2;
              qslots[i].country = "Japan";
              qslots[i].txParity = 1;
              qslots[i].nextTxMessage = std::string (calls[i + 1]) + " K5PO -08";
            }
          s->updateSlots (qslots, "CQ K5PO EM26");
          s->setTxReadout (3, -9.54, -4.2, true);
          s->setNext ("G3XYZ", false, 1);
          if (count > 0) s->postAlert (AlertLevel::Info, "Example status message", QDateTime::currentSecsSinceEpoch ());
          s->setMultiTxIndicator (count == 6 ? 3 : 0);
          win.resize (count == 6 ? 1250 : 1000, 190);
          win.show ();
          settle ();

          QString n = tn + " " + QString::number (count) + " QSO";
          int visible = 0;
          for (int i = 0; i < 6; ++i)
            if (s->findChild<QLabel *> (QString ("jtRecentChip%1").arg (i))->isVisible ()) ++visible;
          check (visible == count, n + ": visible Recent chips = " + QString::number (visible));
          auto * empty = s->findChild<QLabel *> ("jtRecentEmpty");
          check (empty->isVisible () == (count == 0) &&
                 (count != 0 || empty->text () == "No QSOs yet this session"), n + ": empty-session message");
          auto * title = s->findChild<QLabel *> ("jtRecentTitle");
          auto * session = s->findChild<QLabel *> ("jtSessionLabel");
          QString wantSession = QString ("Session: %1 %2, %3 new DXCC").arg (count).arg (count == 1 ? "QSO" : "QSOs").arg (count == 6 ? 1 : 0);
          check (session->text () == wantSession, n + ": " + session->text ());
          if (count == 1 || count == 6)
            {
              QString path = out + QString ("/alpha8-recent-%1-%2.png").arg (tn).arg (count);
              check (win.grab ().save (path), n + ": saved " + path);
            }
          QColor titleBg = background (&win, title, QPoint (0, 0));
          QColor sessionBg = background (&win, session, QPoint (0, 0));
          contrast (n + " rendered Recent label", styleValue (title->styleSheet (), "color"), titleBg, 4.5);
          contrast (n + " rendered Session label", styleValue (session->styleSheet (), "color"), sessionBg, 4.5);

          if (count > 0)
            {
              auto * chip = s->findChild<QLabel *> ("jtRecentChip0");
              for (int flash = 0; flash < 2; ++flash)
                {
                  if (flash) { s->flashRecentChip ("W3TRO"); settle (); }
                  QColor bg = background (&win, chip, QPoint (2, chip->height () / 2));
                  // Use the middle area's top inner edge avoids the border.
                  bg = background (&win, chip, QPoint (chip->width () / 2, 3));
                  QTextDocument doc;
                  doc.setHtml (chip->text ());
                  for (auto it = doc.begin ().begin (); !it.atEnd (); ++it)
                    {
                      QTextFragment fr = it.fragment ();
                      if (!fr.isValid () || fr.text ().trimmed ().isEmpty ()) continue;
                      auto fmt = fr.charFormat ();
                      QString text = fr.text ().trimmed ();
                      bool call = text == "W3TRO";
                      contrast (n + (flash ? " flash " : " chip ") + text, fmt.foreground ().color (), bg, call ? 7.0 : 4.5);
                    }
                }
            }
          auto * ind = s->findChild<QLabel *> ("jtMultiTxIndicator");
          check (ind && ind->isVisible () == (count == 6), n + ": MULTI-TX visibility");
          if (count == 6)
            {
              check (ind->text () == "MULTI-TX 3", n + ": indicator text " + ind->text ());
              s->setMultiTxIndicator (1);
              check (!ind->isVisible (), n + ": indicator hidden for one stream");
              s->setMultiTxIndicator (0);
              check (!ind->isVisible (), n + ": indicator hidden after TX");
            }
          win.close ();
        }
    }
  app.setStyleSheet (QString ());
  {
    QWidget win;
    auto * lay = new QVBoxLayout (&win);
    auto * s = new MultiQsoSlotStrip (&win);
    lay->addWidget (s);
    s->setSlotCount (2);
    RecentList r;
    RecentEntry e; e.call = "W3TRO"; e.band = "20m";
    r.add (e);
    s->setRecent (r);
    win.resize (1000, 190); win.show (); settle ();
    auto * chip = s->findChild<QLabel *> ("jtRecentChip0");
    app.setStyleSheet (darkSheet); settle ();
    check (chip->text ().contains ("#f5f7fa"), "live switch to dark updates Recent chip");
    app.setStyleSheet (QString ()); settle ();
    check (chip->text ().contains ("#111111"), "live switch to light updates Recent chip");
    s->setSlotCount (1); settle ();
    check (chip->isVisible (), "Recent row remains visible at Max QSOs = 1");
  }
  std::cout << passed << " passed, " << failed << " failed\n";
  return failed ? 1 : 0;
}
