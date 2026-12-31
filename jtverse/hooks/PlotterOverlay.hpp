// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// Multi-stream TX waterfall overlay helpers for CPlotter.

#ifndef OMNIJT_PLOTTER_OVERLAY_HPP
#define OMNIJT_PLOTTER_OVERLAY_HPP

#include "jtverse/src/TxWaveformHandoff.hpp"
#include "jtverse/ui/Theme.hpp"

#include <QPainter>
#include <QPen>
#include <QRectF>
#include <QString>
#include <QWidget>
#include <algorithm>
#include <vector>

namespace omnijt {

struct PlotterOverlay
{
  std::vector<TxMarker> txMarkers; // display-only; empty = stock bracket

  bool active (QString const& mode, bool superFox) const
  {
    return txMarkers.size () >= 2 && (mode == "FT8" || mode == "FT4") && !superFox;
  }

  bool setMarkers (std::vector<TxMarker> const& markers)
  {
    std::vector<TxMarker> next;
    if (markers.size () >= 2)
      {
        next.assign (markers.begin (), markers.begin () + std::min<std::size_t> (markers.size (), 3));
      }
    if (next == txMarkers) return false;
    txMarkers.swap (next);
    return true;
  }

  template <typename XFromFreq>
  void paintSlotBadges (QWidget const * widget, QPainter & painter, QString const& mode,
                        double startFreq, double fSpan, XFromFreq xFromFreq) const
  {
    bool const dark = isDarkTheme (widget);
    float const bw = mode == "FT4" ? 3 * 12000.0f / 576.0f : 7 * 12000.0f / 1920.0f;
    QFont f (widget->font ());
    f.setPixelSize (12);
    f.setBold (true);
    painter.save ();
    painter.setRenderHint (QPainter::Antialiasing, true);
    painter.setFont (f);
    for (auto const& mk : txMarkers)
      {
        if (mk.freqHz + bw < startFreq || mk.freqHz > startFreq + fSpan) continue;
        int const a = xFromFreq (float (mk.freqHz));
        int const b = xFromFreq (float (mk.freqHz) + bw);
        int const lw = 16, lh = 15;
        int lx = (a + b) / 2 - lw / 2;
        lx = qBound (0, lx, qMax (0, widget->width () - lw));
        QRectF const r (lx, 32, lw, lh);
        painter.setPen (QPen (dark ? QColor (255, 170, 170) : QColor (255, 255, 255), 1));
        painter.setBrush (dark ? QColor (155, 0, 0) : QColor (183, 28, 28));
        painter.drawRoundedRect (r, 3, 3);
        painter.setPen (Qt::white);
        painter.drawText (r, Qt::AlignCenter, QString::number (mk.slotNo));
      }
    painter.restore ();
  }

  template <typename XFromFreq>
  void drawTxBars (QWidget const * widget, QPainter & overPainter, float bw,
                   double startFreq, double fSpan, int h, XFromFreq xFromFreq) const
  {
    bool const dark = isDarkTheme (widget);
    overPainter.setPen (dark ? QColor (255, 92, 92) : QColor (214, 0, 0));
    for (auto const& mk : txMarkers)
      {
        if (mk.freqHz + bw < startFreq || mk.freqHz > startFreq + fSpan) continue;
        int const a = xFromFreq (float (mk.freqHz));
        int const b = xFromFreq (float (mk.freqHz) + bw);
        overPainter.drawLine (a, 0, a, h);
        overPainter.drawLine (b, 0, b, h);
      }
  }

  template <typename XFromFreq>
  void drawGoalPosts (QWidget const * widget, QPainter & painter0, float bw,
                      double startFreq, double fSpan, int yTxTop, int yh, XFromFreq xFromFreq) const
  {
    bool const dark = isDarkTheme (widget);
    QPen const mp (dark ? QColor (176, 0, 0) : QColor (190, 0, 0), 3);
    painter0.save ();
    painter0.setBackground (Qt::white);
    painter0.setPen (QPen (Qt::white, 5));
    for (auto const& mk : txMarkers)
      {
        if (mk.freqHz + bw < startFreq || mk.freqHz > startFreq + fSpan) continue;
        int const a = xFromFreq (float (mk.freqHz));
        int const b = xFromFreq (float (mk.freqHz) + bw);
        painter0.drawLine (a, yTxTop, a, yTxTop + yh);
        painter0.drawLine (a, yTxTop, b, yTxTop);
        painter0.drawLine (b, yTxTop, b, yTxTop + yh);
      }
    painter0.setPen (mp);
    for (auto const& mk : txMarkers)
      {
        if (mk.freqHz + bw < startFreq || mk.freqHz > startFreq + fSpan) continue;
        int const a = xFromFreq (float (mk.freqHz));
        int const b = xFromFreq (float (mk.freqHz) + bw);
        painter0.drawLine (a, yTxTop, a, yTxTop + yh);
        painter0.drawLine (a, yTxTop, b, yTxTop);
        painter0.drawLine (b, yTxTop, b, yTxTop + yh);
      }
    painter0.restore ();
  }
};

} // namespace omnijt

#endif // OMNIJT_PLOTTER_OVERLAY_HPP
