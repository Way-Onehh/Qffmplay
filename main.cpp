#include "qffmplay.h"

#include <QApplication>
#include <qurl.h>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    Qffmplay w;
    w.setSource(QUrl("rtsp://127.0.0.1:8554/live/abcd"));
    w.show();
    w.play();
    return a.exec();
}
