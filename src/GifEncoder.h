#pragma once

#include <QByteArray>
#include <QImage>
#include <QVector>

// Small dependency-free animated GIF writer.
// - one global palette (median cut, 255 colours) shared by all frames
// - inter-frame delta: unchanged pixels become transparent and each frame is
//   cropped to the changed area, which keeps screen recordings small
class GifEncoder
{
public:
    // All frames must have the same size. delaysMs.size() == frames.size().
    static QByteArray encode(const QVector<QImage> &frames, const QVector<int> &delaysMs,
                             int loopCount = 0 /* 0 = forever */);
};
