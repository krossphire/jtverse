// strip-v2 render harness (test only). Builds the slot strip natively and grabs PNGs.
#include <QApplication>
#include <QFile>
#include <QPainter>
#include <QFont>
#include "omnijt/MultiQsoSlotStrip.hpp"
#include <iostream>
using namespace omnijt;

static QsoSlot mk (int i, const char* call, QsoStep st, int par, const char* cty, double km,
                   const char* grid, int snr, int hz, const char* sent, const char* rcvd,
                   const char* tx, int tries = 1)
{
  QsoSlot s; s.index = i; s.call = call; s.step = st; s.txParity = par; s.country = cty;
  s.distanceKm = km; s.grid = grid; s.snr = snr; s.freqHz = hz; s.txFreqHz = hz;
  s.rptSent = sent; s.rptRcvd = rcvd; s.nextTxMessage = tx; s.tries = tries;
  s.transmitted = true; s.partnerReplied = true;
  s.timeOnUtcSec = 1798637700; s.timeOffUtcSec = 1798637820; // 13:35 / 13:37 UTC
  return s;
}
static QsoSlot empty (int i) { QsoSlot s; s.index = i; return s; }

static void caption (QString const& path, QString const& text)
{
  QImage img (path);
  QImage out (img.width (), img.height () + 22, QImage::Format_ARGB32);
  out.fill (QColor ("#101820"));
  QPainter p (&out);
  p.setPen (QColor ("#e0e0e0"));
  QFont f ("DejaVu Sans"); f.setPixelSize (13); f.setBold (true); p.setFont (f);
  p.drawText (QRect (8, 0, out.width () - 16, 22), Qt::AlignVCenter | Qt::AlignLeft, text);
  p.drawImage (0, 22, img);
  p.end ();
  out.save (path);
}

int main (int argc, char** argv)
{
  QApplication app (argc, argv);
  QString out = argc > 1 ? argv[1] : ".";
  QString tag = argc > 2 ? argv[2] : "v2";
  QFile f ("/workspace/jtverse-strip-v2/contrib/QDarkStyleSheet/qdarkstyle/style.qss");
  if (f.open (QFile::ReadOnly)) app.setStyleSheet (QString::fromLatin1 (f.readAll ()));
  else std::cerr << "no dark stylesheet\n";
  int64_t now = 1798637820;
  int const W = 1000;

  auto shoot = [&] (MultiQsoSlotStrip& s, QString const& name, QString const& cap, int h = 170) {
    s.setRecentSettings (true, 6);
    RecentList r;
    const char* calls[] = {"N5YPJ", "K5SIA", "KD6VUY", "W6KRM"};
    for (int i = 0; i < 4; ++i) { RecentEntry e; e.call = calls[i]; e.band = "80m"; e.mode = "FT8"; e.timeUtcSec = now - 900 + i * 120; e.grid = "EM12"; e.rptSent = "-07"; e.rptRcvd = "-10"; e.distanceKm = 600; r.add (e); }
    s.setRecent (r);
    s.setNext ("", false, 0);
    s.postAlert (AlertLevel::Info, "Logged: N5YPJ 80m", now - 200);
    s.freezeTimersForShot ();
    s.resize (W, h); s.show (); app.processEvents (); app.processEvents ();
    QString path = out + "/" + name + "-" + tag + ".png";
    s.grab ().save (path);
    caption (path, cap);
    std::cout << path.toStdString () << "  strip height " << s.sizeHint ().height () << "\n";
  };

  // 1. Three cards at mixed steps.
  {
    MultiQsoSlotStrip s; s.setSlotCount (3);
    auto a = mk (0, "WD9HSY", QsoStep::Grid, 0, "United States", 777, "EM69", -7, 945, "-07", "", "WD9HSY K5PO EM26");
    a.txPendingReply = true;                       // our grid sent, awaiting reply
    auto b = mk (1, "AC9HP", QsoStep::RReport, 0, "United States", 777, "EN52", 10, 1500, "+10", "-07", "AC9HP K5PO R+10");
    b.reportSent = true;                           // their report received, our R+report next
    auto c = mk (2, "KI5TUA", QsoStep::RR73, 1, "United States", 520, "EM12", -12, 1830, "-12", "-15", "KI5TUA K5PO RR73", 2);
    c.reportSent = true; c.rReportSent = true;     // R-Rpt done, RR73 going out
    s.updateSlots ({a, b, c});
    shoot (s, "1-mixed-steps", tag + ": Grid sent, awaiting reply | Rpt received, R+10 next | R-Rpt done, RR73 going out");
  }
  // 2. Logged (courtesy RR73) next to a waiting slot.
  {
    MultiQsoSlotStrip s; s.setSlotCount (3);
    auto a = mk (0, "KE8YOU", QsoStep::Logged, 0, "United States", 900, "EN80", -3, 700, "-03", "+03", "KE8YOU K5PO RR73", 2);
    a.logged = true; a.rr73Sent = true; a.reportSent = true; a.rReportSent = true;
    auto b = mk (1, "KR4OKE", QsoStep::Report, 1, "United States", 640, "", -18, 1240, "-18", "", "KR4OKE K5PO -18");
    b.txPendingReply = true; b.reportSent = true;  // report sent, waiting; they skipped grid
    s.updateSlots ({a, b, empty (2)}, "");
    shoot (s, "2-logged-and-waiting", tag + ": logged, courtesy RR73 going out | report sent, waiting | empty slot");
  }
  // 3. Timed-out / failed card (last try, no reply).
  {
    MultiQsoSlotStrip s; s.setSlotCount (3);
    auto a = mk (0, "EA5KV", QsoStep::Report, 0, "Spain", 7600, "IM98", -21, 1100, "-21", "", "EA5KV K5PO -21", 3);
    a.txPendingReply = true;
    auto b = mk (1, "KM4VNP", QsoStep::Grid, 1, "United States", 700, "EM74", -5, 1620, "-05", "", "KM4VNP K5PO EM26", 2);
    b.txPendingReply = true;
    s.updateSlots ({a, b, empty (2)}, "");
    shoot (s, "3-failed-last-try", tag + ": EA5KV on try 3/3 with no reply (last try before timeout) | KM4VNP try 2/3 waiting");
  }
  // 4. Needed DXCC card.
  {
    MultiQsoSlotStrip s; s.setSlotCount (3);
    auto a = mk (0, "IK4LZH", QsoStep::RReport, 0, "Italy", 8400, "JN54", -9, 880, "-09", "-14", "IK4LZH K5PO R-09");
    a.neededDxcc = true; a.reportSent = true;
    auto b = mk (1, "ZL1ABC", QsoStep::Report, 1, "New Zealand", 12500, "RF73", -16, 2050, "-16", "", "ZL1ABC K5PO -16");
    b.neededDxccOnBand = true; b.reportSent = true;
    s.updateSlots ({a, b, empty (2)}, "");
    shoot (s, "4-needed-dxcc", tag + ": needed DXCC (Italy) | needed DXCC on band (New Zealand) | empty slot");
  }
  // 5. FT4.
  {
    MultiQsoSlotStrip s; s.setSlotCount (3);
    auto a = mk (0, "W6KRM", QsoStep::RReport, 1, "United States", 2100, "CM87", -4, 1300, "-04", "-08", "W6KRM K5PO R-04");
    a.reportSent = true;
    auto b = mk (1, "N5YPJ", QsoStep::RR73, 1, "United States", 500, "EM35", 2, 1750, "+02", "-01", "N5YPJ K5PO RR73");
    b.reportSent = true; b.rReportSent = true; b.txPendingReply = true;
    auto c = mk (2, "K5SIA", QsoStep::Grid, 1, "United States", 450, "EM25", -11, 600, "-11", "", "K5SIA K5PO EM26");
    s.updateSlots ({a, b, c});
    shoot (s, "5-ft4", tag + ": FT4, 3 slots on one cycle | RR73 sent, waiting | grid queued for this TX");
  }
  // 6. Two-slot layout.
  {
    MultiQsoSlotStrip s; s.setSlotCount (2);
    auto a = mk (0, "WD9HSY", QsoStep::RReport, 0, "United States", 777, "EM69", 10, 945, "+10", "-07", "WD9HSY K5PO R+10");
    a.reportSent = true;
    auto b = mk (1, "AC9HP", QsoStep::RR73, 0, "United States", 777, "", -14, 1500, "-14", "-10", "AC9HP K5PO RR73");
    b.reportSent = true; b.rReportSent = true; b.txPendingReply = true;
    s.updateSlots ({a, b});
    shoot (s, "6-two-slot", tag + ": Max QSOs 2 | R-Rpt next | RR73 sent, waiting, grid skipped");
  }
  // 7. CQ on slot 1, others waiting.
  {
    MultiQsoSlotStrip s; s.setSlotCount (3);
    s.updateSlots ({empty (0), empty (1), empty (2)}, "CQ K5PO EM26");
    shoot (s, "7-cq-empty", tag + ": calling CQ, all slots waiting");
  }
  return 0;
}
