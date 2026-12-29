// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// Shared light/dark colors for JTverse widgets.
#ifndef OMNIJT_THEME_HPP_
#define OMNIJT_THEME_HPP_

#include <QColor>
#include <QPalette>
#include <QString>
#include <QWidget>
#include <cmath>

namespace omnijt {

struct Theme {
  bool dark;
  QString background;    // the bar behind the widgets
  QString chip;          // chip / card background
  QString border;
  QString text;          // call signs and main text
  QString detail;        // band and time inside chips
  QString secondary;     // labels on the bar
  QString step;          // pending step background
  QString loggedBg;
  QString pausedBg;
  QString nextBg;
  QString nextText;
  QString warning;
  QString attention;
  QString flashBg;
  QString flashBorder;
  QString dxccBadge, bandBadge, callBadge, simBadge, badgeText;
};

inline bool isDarkTheme (QWidget const * w)
{
  // WSJT-Z's dark mode is an application stylesheet. It changes each widget's
  // palette, but not necessarily QApplication::palette().
  return w->palette ().color (QPalette::Active, QPalette::Window).lightness () < 128;
}

inline QString themeMix (QColor const& a, QColor const& b, double t)
{
  auto m = [t] (int x, int y) { return static_cast<int> (std::lround (x + (y - x) * t)); };
  return QColor (m (a.red (), b.red ()), m (a.green (), b.green ()), m (a.blue (), b.blue ())).name ();
}

inline double relativeLuminance (QColor const& c)
{
  auto ch = [] (int v) {
    double const x = v / 255.0;
    return x <= 0.04045 ? x / 12.92 : std::pow ((x + 0.055) / 1.055, 2.4);
  };
  return 0.2126 * ch (c.red ()) + 0.7152 * ch (c.green ()) + 0.0722 * ch (c.blue ());
}

inline double contrastRatio (QColor const& a, QColor const& b)
{
  double const x = relativeLuminance (a), y = relativeLuminance (b);
  return (std::fmax (x, y) + 0.05) / (std::fmin (x, y) + 0.05);
}

inline Theme themeForPalette (QPalette const& p)
{
  QColor const bg = p.color (QPalette::Active, QPalette::Window);
  Theme t;
  t.dark = bg.lightness () < 128;
  t.background = bg.name ();
  t.badgeText = "#ffffff";
  t.dxccBadge = "#c62828";
  t.bandBadge = "#2f5d99";
  t.callBadge = "#2e7d32";
  t.simBadge = "#5f6368";
  if (t.dark)
    {
      t.chip = "#263442";
      // Follow other dark palettes too, as long as the result stays dark.
      if (bg.name () != "#19232d")
        {
          QString const derived = themeMix (bg, QColor ("#ffffff"), 0.07);
          if (contrastRatio (QColor ("#d0d9e1"), QColor (derived)) >= 7.0) t.chip = derived;
        }
      t.border = themeMix (QColor (t.chip), QColor ("#ffffff"), 0.20);
      t.text = "#f5f7fa";
      t.detail = "#d0d9e1";
      t.secondary = "#c5cfd8";
      if (contrastRatio (QColor (t.secondary), bg) < 4.5) t.secondary = "#ffffff";
      t.step = themeMix (QColor (t.chip), QColor ("#ffffff"), 0.06);
      t.loggedBg = "#1d3a2b";
      t.pausedBg = "#403417";
      t.nextBg = "#1c3652";
      t.nextText = "#e8f2fc";
      t.warning = "#ff9e9e";
      t.attention = "#ffcb6b";
      t.flashBg = "#7f1d1d";
      t.flashBorder = "#ff8a80";
    }
  else
    {
      t.chip = "#ffffff";
      t.border = "#b0b0b0";
      t.text = "#111111";
      t.detail = "#444444";
      t.secondary = "#444444";
      if (contrastRatio (QColor (t.secondary), bg) < 4.5) t.secondary = "#000000";
      t.step = "#e0e0e0";
      t.loggedBg = "#e8f5e9";
      t.pausedBg = "#fff8e1";
      t.nextBg = "#e3f2fd";
      t.nextText = "#0d47a1";
      t.warning = "#b71c1c";
      t.attention = "#8a4f00";
      t.flashBg = "#ffcdd2";
      t.flashBorder = "#c62828";
    }
  return t;
}

inline Theme themeOf (QWidget const * w) { return themeForPalette (w->palette ()); }

} // namespace omnijt
#endif
