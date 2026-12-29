#include "widgets/plotter.h"
#include <QDateTime>
#include "commons.h"
#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <cstdio>
#include <cstdlib>

extern "C" {
struct dec_data dec_data;
}
decltype(spectra_) spectra_;
QVector<QColor> g_ColorTbl;
bool g_single_decode=false;
extern "C" {
void flat4_(float*,int*,int*) {}
void plotsave_(float*,int*,int*,int*) {}
}
QDateTime qt_truncate_date_time_to(QDateTime dt,int){return dt;}

static int passed=0,failed=0;
static void check(bool ok,char const* s){if(ok)++passed;else ++failed;std::printf("%s %s\n",ok?"[PASS]":"[FAIL]",s);}

static CPlotter* make(bool dark){
 auto* p=new CPlotter;
 QPalette pal=p->palette();
 pal.setColor(QPalette::Window,dark?QColor("#19232d"):QColor("#f0f0f0"));
 pal.setColor(QPalette::WindowText,dark?Qt::white:Qt::black);
 p->setPalette(pal);
 p->setMode("FT8");
 p->setFlatten(false,false);
 p->setClear(false);
 p->setBars(true);
 p->setBinsPerPixel(2);
 p->setStartFreq(200);
 p->setNsps(15.0,1920);
 p->resize(1400,220);
 p->setRxFreq(600);
 p->setTxFreq(900);
 return p;
}

int main(int argc,char**argv){
 QApplication app(argc,argv);
 QString dir=argc>1?QString::fromLocal8Bit(argv[1]):QString("/tmp/alpha11/plot");
 for(int d=0;d<2;++d){
   bool dark=d;
   QString theme=dark?"dark":"light";
   for(int bars=0;bars<2;++bars){
     CPlotter* p=make(dark);
     p->setBars(bars);
     QImage base=p->grab().toImage();
     base.save(dir+QString("/stock-%1-bars%2.png").arg(theme).arg(bars));
#ifndef STOCK_PLOTTER
     p->setTxMarkers({omnijt::TxMarker(1,900)});
     check(p->grab().toImage()==base,"single marker list leaves the stock image unchanged");
     p->setTxMarkers({omnijt::TxMarker(1,900),omnijt::TxMarker(2,960)});
     QImage two=p->grab().toImage();
     check(two!=base,"two-stream markers change the image");
     p->setTxMarkers({});
     check(p->grab().toImage()==base,"clearing markers restores the stock image exactly");

     if(bars){
       for(int n=2;n<=3;++n){
         std::vector<omnijt::TxMarker> m;
         for(int i=0;i<n;++i)m.push_back(omnijt::TxMarker(i+1,900+60*i));
         p->setTxMarkers(m);
         QImage img=p->grab().toImage();
         QString name=QString("alpha11-waterfall-%1streams-%2").arg(n).arg(theme);
         img.save(dir+"/"+name+".png");

         // Check that each stream has red bracket pixels on the scale.
         int found=0;
         double const df=1500.0/2048.0*2;
         for(auto const& mk:m){
           int x1=int(p->width()*(mk.freqHz-200)/p->fSpan()+0.5);
           (void)df;
           bool red=false;
           for(int x=x1+4;x<x1+20;++x){
             QColor c=img.pixelColor(x,12);
             if(c.red()>120&&c.green()<90&&c.blue()<90)red=true;
           }
           if(red)++found;
         }
         check(found==n,"each stream has a red bracket");
       }
     }
#endif
     delete p;
   }
#ifndef STOCK_PLOTTER
   {
     CPlotter* p=make(dark);
     p->setTxMarkers({omnijt::TxMarker(2,2630),omnijt::TxMarker(3,2690)});
     QImage ordinary=p->grab().toImage();
     p->setStartFreq(1800);
     p->setTxFreq(2800);
     p->setRxFreq(2200);
     p->grab().save(dir+QString("/alpha11-waterfall-downshift-%1.png").arg(theme));
     (void)ordinary;

     int calls=0,rx=-1,tx=-1;
     QObject::connect(p,&CPlotter::setFreq1,[&](int r,int t){++calls;rx=r;tx=t;});
     int x=int(p->width()*(2690-1800)/p->fSpan()+0.5);
     QMouseEvent ev(QEvent::MouseButtonRelease,QPointF(x,35),Qt::LeftButton,Qt::NoButton,Qt::ShiftModifier);
     QApplication::sendEvent(p,&ev);
     int expected=int(1800+x*2*(1500.0/2048.0)+0.5);
     check(calls==1&&tx==expected&&rx==2200,"Shift-click on a secondary marker still sets Tx Freq as stock");
     delete p;
   }
#endif
 }
 std::printf("plotter tests: %d passed, %d failed\n",passed,failed);
 return failed?1:0;
}
