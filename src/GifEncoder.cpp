#include "GifEncoder.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace {

constexpr int kTransparent = 255;  // palette index reserved for "unchanged" pixels
constexpr int kMaxColors = 255;

inline int bin15(QRgb c)
{
    return ((qRed(c) >> 3) << 10) | ((qGreen(c) >> 3) << 5) | (qBlue(c) >> 3);
}

struct BinEntry
{
    int bin;
    quint32 count;
    quint64 r, g, b;  // sums of the real 8-bit components
};

struct Box
{
    int begin, end;  // range in the entry vector
    quint64 weight;
    int widestChannel;
    int range;
};

int channelOf(const BinEntry &e, int ch)
{
    return (e.bin >> (10 - 5 * ch)) & 31;
}

void analyse(Box &box, const std::vector<BinEntry> &e)
{
    int mn[3] = {31, 31, 31}, mx[3] = {0, 0, 0};
    box.weight = 0;
    for (int i = box.begin; i < box.end; ++i) {
        for (int ch = 0; ch < 3; ++ch) {
            const int v = channelOf(e[i], ch);
            mn[ch] = std::min(mn[ch], v);
            mx[ch] = std::max(mx[ch], v);
        }
        box.weight += e[i].count;
    }
    box.widestChannel = 0;
    box.range = -1;
    for (int ch = 0; ch < 3; ++ch) {
        if (mx[ch] - mn[ch] > box.range) {
            box.range = mx[ch] - mn[ch];
            box.widestChannel = ch;
        }
    }
}

// Median cut on a 15-bit histogram. Returns palette (<= 255 colours) and a
// 32768-entry lookup table bin -> palette index.
void buildPalette(const QVector<QImage> &frames, std::vector<QRgb> &palette, std::vector<quint8> &lut)
{
    std::vector<BinEntry> hist(32768);
    for (int i = 0; i < 32768; ++i)
        hist[i] = {i, 0, 0, 0, 0};

    for (const QImage &img : frames) {
        // Sample every pixel of the first frame, every 2nd pixel of the others (speed).
        const int step = (&img == &frames.first()) ? 1 : 2;
        for (int y = 0; y < img.height(); y += step) {
            const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            for (int x = 0; x < img.width(); x += step) {
                const QRgb c = line[x];
                BinEntry &b = hist[bin15(c)];
                ++b.count;
                b.r += qRed(c);
                b.g += qGreen(c);
                b.b += qBlue(c);
            }
        }
    }

    std::vector<BinEntry> used;
    for (const BinEntry &b : hist)
        if (b.count)
            used.push_back(b);

    std::vector<Box> boxes;
    if (!used.empty()) {
        Box first{0, int(used.size()), 0, 0, 0};
        analyse(first, used);
        boxes.push_back(first);
    }

    while (int(boxes.size()) < kMaxColors) {
        // Split the box with the largest weight * range that can still be split.
        int best = -1;
        double bestScore = 0;
        for (int i = 0; i < int(boxes.size()); ++i) {
            const Box &b = boxes[i];
            if (b.end - b.begin < 2 || b.range <= 0)
                continue;
            const double score = double(b.weight) * b.range;
            if (score > bestScore) {
                bestScore = score;
                best = i;
            }
        }
        if (best < 0)
            break;

        Box box = boxes[best];
        const int ch = box.widestChannel;
        std::sort(used.begin() + box.begin, used.begin() + box.end,
                  [ch](const BinEntry &a, const BinEntry &b) { return channelOf(a, ch) < channelOf(b, ch); });

        quint64 acc = 0;
        int split = box.begin + 1;
        for (int i = box.begin; i < box.end - 1; ++i) {
            acc += used[i].count;
            split = i + 1;
            if (acc * 2 >= box.weight)
                break;
        }
        Box a{box.begin, split, 0, 0, 0};
        Box b{split, box.end, 0, 0, 0};
        analyse(a, used);
        analyse(b, used);
        boxes[best] = a;
        boxes.push_back(b);
    }

    palette.clear();
    lut.assign(32768, 0);
    for (const Box &box : boxes) {
        quint64 r = 0, g = 0, b = 0, n = 0;
        for (int i = box.begin; i < box.end; ++i) {
            r += used[i].r;
            g += used[i].g;
            b += used[i].b;
            n += used[i].count;
        }
        n = std::max<quint64>(n, 1);
        const int idx = int(palette.size());
        palette.push_back(qRgb(int(r / n), int(g / n), int(b / n)));
        for (int i = box.begin; i < box.end; ++i)
            lut[used[i].bin] = quint8(idx);
    }
    if (palette.empty())
        palette.push_back(qRgb(0, 0, 0));
}

class LzwWriter
{
public:
    explicit LzwWriter(QByteArray &out) : m_out(out) {}

    void encode(const quint8 *data, int n)
    {
        constexpr int minCodeSize = 8;
        constexpr int clearCode = 1 << minCodeSize;
        constexpr int eoiCode = clearCode + 1;

        m_out.append(char(minCodeSize));
        std::vector<qint16> table(4096 * 256, -1);
        std::vector<int> usedKeys;
        usedKeys.reserve(4096);

        int codeSize = minCodeSize + 1;
        int next = eoiCode + 1;
        write(clearCode, codeSize);

        if (n > 0) {
            int prefix = data[0];
            for (int i = 1; i < n; ++i) {
                const int c = data[i];
                const int key = prefix * 256 + c;
                if (table[key] >= 0) {
                    prefix = table[key];
                    continue;
                }
                write(prefix, codeSize);
                if (next == (1 << codeSize) && codeSize < 12)
                    ++codeSize;
                if (next < 4096) {
                    table[key] = qint16(next++);
                    usedKeys.push_back(key);
                } else {
                    write(clearCode, codeSize);
                    for (int k : usedKeys)
                        table[k] = -1;
                    usedKeys.clear();
                    codeSize = minCodeSize + 1;
                    next = eoiCode + 1;
                }
                prefix = c;
            }
            write(prefix, codeSize);
            if (next == (1 << codeSize) && codeSize < 12)
                ++codeSize;
        }
        write(eoiCode, codeSize);
        if (m_bits > 0)
            pushByte(quint8(m_acc & 0xff));
        flushBlock();
        m_out.append(char(0));  // block terminator
    }

private:
    void write(int code, int size)
    {
        m_acc |= quint32(code) << m_bits;
        m_bits += size;
        while (m_bits >= 8) {
            pushByte(quint8(m_acc & 0xff));
            m_acc >>= 8;
            m_bits -= 8;
        }
    }
    void pushByte(quint8 b)
    {
        m_block[m_blockLen++] = b;
        if (m_blockLen == 255)
            flushBlock();
    }
    void flushBlock()
    {
        if (!m_blockLen)
            return;
        m_out.append(char(m_blockLen));
        m_out.append(reinterpret_cast<const char *>(m_block.data()), m_blockLen);
        m_blockLen = 0;
    }

    QByteArray &m_out;
    quint32 m_acc = 0;
    int m_bits = 0;
    std::array<quint8, 255> m_block{};
    int m_blockLen = 0;
};

void put16(QByteArray &out, int v)
{
    out.append(char(v & 0xff));
    out.append(char((v >> 8) & 0xff));
}

} // namespace

QByteArray GifEncoder::encode(const QVector<QImage> &inFrames, const QVector<int> &delaysMs, int loopCount)
{
    if (inFrames.isEmpty())
        return {};

    QVector<QImage> frames;
    frames.reserve(inFrames.size());
    const QSize size = inFrames.first().size();
    for (const QImage &f : inFrames) {
        QImage img = f.convertToFormat(QImage::Format_RGB32);
        if (img.size() != size)
            img = img.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        frames.append(img);
    }
    const int w = size.width();
    const int h = size.height();

    std::vector<QRgb> palette;
    std::vector<quint8> lut;
    buildPalette(frames, palette, lut);

    QByteArray out;
    out.reserve(w * h);
    out.append("GIF89a", 6);
    put16(out, w);
    put16(out, h);
    out.append(char(0xF7));  // global colour table, 8 bits/channel resolution, 256 entries
    out.append(char(0));     // background colour index
    out.append(char(0));     // pixel aspect ratio
    for (int i = 0; i < 256; ++i) {
        const QRgb c = i < int(palette.size()) ? palette[i] : qRgb(0, 0, 0);
        out.append(char(qRed(c)));
        out.append(char(qGreen(c)));
        out.append(char(qBlue(c)));
    }

    if (frames.size() > 1) {  // NETSCAPE2.0 looping extension
        out.append("\x21\xFF\x0B", 3);
        out.append("NETSCAPE2.0", 11);
        out.append("\x03\x01", 2);
        put16(out, loopCount);
        out.append(char(0));
    }

    std::vector<quint8> prev(size_t(w) * h), cur(size_t(w) * h), sub;
    for (int f = 0; f < frames.size(); ++f) {
        const QImage &img = frames[f];
        for (int y = 0; y < h; ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            quint8 *dst = cur.data() + size_t(y) * w;
            for (int x = 0; x < w; ++x)
                dst[x] = lut[bin15(line[x])];
        }

        int x0 = 0, y0 = 0, x1 = w - 1, y1 = h - 1;
        bool delta = f > 0;
        if (delta) {
            x0 = w; y0 = h; x1 = -1; y1 = -1;
            for (int y = 0; y < h; ++y) {
                const quint8 *a = cur.data() + size_t(y) * w;
                const quint8 *b = prev.data() + size_t(y) * w;
                if (std::memcmp(a, b, size_t(w)) == 0)
                    continue;
                y0 = std::min(y0, y);
                y1 = y;
                for (int x = 0; x < w; ++x) {
                    if (a[x] != b[x]) {
                        x0 = std::min(x0, x);
                        x1 = std::max(x1, x);
                    }
                }
            }
            if (x1 < 0) {  // identical frame: emit one transparent pixel
                x0 = x1 = y0 = y1 = 0;
            }
        }
        const int fw = x1 - x0 + 1;
        const int fh = y1 - y0 + 1;
        sub.resize(size_t(fw) * fh);
        for (int y = 0; y < fh; ++y) {
            const quint8 *a = cur.data() + size_t(y + y0) * w + x0;
            const quint8 *b = prev.data() + size_t(y + y0) * w + x0;
            quint8 *d = sub.data() + size_t(y) * fw;
            for (int x = 0; x < fw; ++x)
                d[x] = (delta && a[x] == b[x]) ? quint8(kTransparent) : a[x];
        }

        // Graphic control extension: disposal "do not dispose" + transparency.
        const int delayCs = std::max(2, (delaysMs.value(f, 100) + 5) / 10);
        out.append("\x21\xF9\x04", 3);
        out.append(char((1 << 2) | (delta ? 1 : 0)));
        put16(out, delayCs);
        out.append(char(kTransparent));
        out.append(char(0));

        out.append(char(0x2C));  // image descriptor
        put16(out, x0);
        put16(out, y0);
        put16(out, fw);
        put16(out, fh);
        out.append(char(0));     // no local colour table, not interlaced

        LzwWriter lzw(out);
        lzw.encode(sub.data(), int(sub.size()));

        std::swap(prev, cur);
    }

    out.append(char(0x3B));  // trailer
    return out;
}
