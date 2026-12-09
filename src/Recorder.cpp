#include "Recorder.h"

#include "GifEncoder.h"
#include "InputHook.h"

#include <QApplication>
#include <QBuffer>
#include <QCursor>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QKeySequence>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QtConcurrent>

#include <algorithm>
#include <cmath>

namespace {

// Rolling GIF buffer is downscaled beyond this width (smaller in 32-bit builds: 2 GB address space).
constexpr int kMaxBufferWidth = sizeof(void *) == 4 ? 1600 : 2560;
constexpr int kMarkerFlashMs = 700;     // how long the click marker stays visible in GIFs
constexpr int kDragThreshold = 20;      // pixels (manhattan) between press and release

void drawClickMarker(QPainter &p, const QPointF &c, double s)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 40, 40, 80));
    p.drawEllipse(c, 16 * s, 16 * s);
    p.setPen(QPen(QColor(230, 0, 0), std::max(1.5, 3 * s)));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(c, 22 * s, 22 * s);
    p.restore();
}

void drawCursor(QPainter &p, const QPointF &at, double s)
{
    static const QPointF shape[] = {{0, 0}, {0, 17}, {4.5, 13}, {7.5, 19.5}, {10, 18.5}, {7, 12}, {12.5, 12}};
    QPolygonF poly;
    for (const QPointF &pt : shape)
        poly << at + pt * s;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(Qt::black, std::max(1.0, 1.2 * s)));
    p.setBrush(Qt::white);
    p.drawPolygon(poly);
    p.restore();
}

void drawArrow(QPainter &p, const QPointF &from, const QPointF &to)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const QColor color(230, 0, 0);
    p.setPen(QPen(color, 3, Qt::DashLine, Qt::RoundCap));
    p.drawLine(from, to);
    const double angle = std::atan2(to.y() - from.y(), to.x() - from.x());
    QPolygonF head;
    head << to << to - QPointF(std::cos(angle - 0.45) * 16, std::sin(angle - 0.45) * 16)
         << to - QPointF(std::cos(angle + 0.45) * 16, std::sin(angle + 0.45) * 16);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawPolygon(head);
    p.restore();
}

QString buttonWord(int button)
{
    switch (button) {
    case InputHook::RightButton: return QStringLiteral("Right");
    case InputHook::MiddleButton: return QStringLiteral("Middle");
    default: return QStringLiteral("Left");
    }
}

bool isSpecialKey(int key)
{
    if (key >= Qt::Key_F1 && key <= Qt::Key_F35)
        return true;
    switch (key) {
    case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Tab: case Qt::Key_Escape:
    case Qt::Key_Backspace: case Qt::Key_Delete: case Qt::Key_Insert:
    case Qt::Key_Home: case Qt::Key_End: case Qt::Key_PageUp: case Qt::Key_PageDown:
    case Qt::Key_Left: case Qt::Key_Right: case Qt::Key_Up: case Qt::Key_Down:
    case Qt::Key_Print: case Qt::Key_Menu: case Qt::Key_Pause:
        return true;
    default:
        return false;
    }
}

// Keys that usually "commit" something: the typed text becomes a step right away.
bool isCommitKey(int key)
{
    return key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Escape
        || (key >= Qt::Key_F1 && key <= Qt::Key_F35);
}

QString clip(QString s, int max)
{
    s = s.simplified();
    return s.size() > max ? s.left(max - 1) + QChar(0x2026) : s;
}

// Short, human friendly window name for brief descriptions.
QString shortWindowName(const Platform::WindowInfo &w)
{
    if (!w.isValid())
        return QStringLiteral("the desktop");
    if (!w.title.trimmed().isEmpty())
        return QStringLiteral("\"%1\"").arg(clip(w.title, 40));
    QString p = w.processName;
    if (p.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
        p.chop(4);
    return p.isEmpty() ? QStringLiteral("a window") : p;
}

enum class ClickKind { Single, Double, Drag };

QString quoted(const QString &s)
{
    return QStringLiteral("\"%1\"").arg(clip(s, 50));
}

// Word naming the control, e.g. "button" in: Click the "Save" button.
QString kindWord(const Platform::ElementInfo &e)
{
    using E = Platform::ElementInfo;
    switch (e.kind) {
    case E::Button: return QStringLiteral("button");
    case E::ComboBox: return QStringLiteral("combo box");
    case E::Edit: return QStringLiteral("field");
    case E::CheckBox: return QStringLiteral("check box");
    case E::RadioButton: return QStringLiteral("option");
    case E::MenuItem: return QStringLiteral("menu item");
    case E::Tab: return QStringLiteral("tab");
    case E::ListItem: return QStringLiteral("item");
    case E::TreeItem: return QStringLiteral("tree item");
    case E::Link: return QStringLiteral("link");
    case E::Cell: return QStringLiteral("cell");
    case E::Other: return e.type;
    case E::Unknown: break;
    }
    return {};
}

// Controls without a readable name are shown with their picture ([icon]).
bool needsPicture(const Platform::ElementInfo &e)
{
    return e.name.isEmpty() && !(e.kind == Platform::ElementInfo::ComboBox && !e.value.isEmpty());
}

// Short, PSR-like summary of a click, e.g. Click the "Save" button,
// Open the "Country" combo box (current value: "France"), Click the [icon] button.
QString clickBrief(int button, ClickKind kind, const Platform::ElementInfo &e)
{
    using E = Platform::ElementInfo;
    const QString what = e.name.isEmpty() ? iconToken() : quoted(e.name);
    const QString word = kindWord(e);
    const QString target = word.isEmpty() ? what : what + QLatin1Char(' ') + word;
    const bool article = e.kind == E::Button || e.kind == E::ComboBox || e.kind == E::Edit || e.kind == E::Tab
                      || e.kind == E::Link || e.kind == E::Cell || e.kind == E::RadioButton;
    const QString theTarget = article ? QStringLiteral("the ") + target : target;

    if (kind == ClickKind::Single && button == InputHook::LeftButton) {
        switch (e.kind) {
        case E::ComboBox: {
            QString r;
            if (!e.name.isEmpty())
                r = QStringLiteral("Open the %1 combo box").arg(quoted(e.name));
            else if (!e.value.isEmpty())
                return QStringLiteral("Open the combo box showing %1").arg(quoted(e.value));
            else
                r = QStringLiteral("Open the %1 combo box").arg(iconToken());
            if (!e.value.isEmpty() && e.value != e.name)
                r += QStringLiteral(" (current value: %1)").arg(quoted(e.value));
            return r;
        }
        case E::CheckBox: return (e.checked ? QStringLiteral("Uncheck ") : QStringLiteral("Check ")) + what;
        case E::RadioButton: return QStringLiteral("Select ") + theTarget;
        case E::Tab: return QStringLiteral("Open ") + theTarget;
        case E::ListItem: return QStringLiteral("Select ") + what;
        case E::TreeItem: return QStringLiteral("Select ") + what + QStringLiteral(" in the tree");
        case E::Edit: return QStringLiteral("Click in ") + theTarget;
        default: return QStringLiteral("Click ") + theTarget;
        }
    }
    QString verb;
    switch (kind) {
    case ClickKind::Double:
        verb = button == InputHook::LeftButton ? QStringLiteral("Double-click") : buttonWord(button) + QStringLiteral(" double-click");
        break;
    case ClickKind::Drag:
        verb = button == InputHook::LeftButton ? QStringLiteral("Drag") : buttonWord(button) + QStringLiteral("-drag");
        break;
    case ClickKind::Single:
        verb = buttonWord(button) + QStringLiteral("-click");
        break;
    }
    return verb + QLatin1Char(' ') + theTarget;
}

// Detailed wording of the element, e.g. "Save" (push button).
QString elementDetail(const Platform::ElementInfo &e)
{
    QString r;
    if (!e.name.isEmpty())
        r = e.type.isEmpty() ? QStringLiteral("\"%1\"").arg(e.name) : QStringLiteral("\"%1\" (%2)").arg(e.name, e.type);
    else if (!e.type.isEmpty())
        r = QStringLiteral("a %1").arg(e.type);
    if (!e.value.isEmpty() && e.value != e.name)
        r += (r.isEmpty() ? QString() : QStringLiteral(" ")) + QStringLiteral("showing \"%1\"").arg(e.value);
    return r;
}

// Picture of the clicked control, cut from the screenshot (taken before the
// click marker is drawn). Falls back to a small area around the click.
QImage cropElement(const QImage &shot, const QRect &region, const Platform::ElementInfo &e, const QPoint &click)
{
    QRect r = e.bounds;
    const bool usable = r.isValid() && r.adjusted(-4, -4, 4, 4).contains(click) && r.width() <= 480
                     && r.height() <= 160 && r.width() >= 6 && r.height() >= 6;
    if (usable)
        r.adjust(-2, -2, 2, 2);
    else
        r = QRect(click - QPoint(28, 24), QSize(56, 48));
    r = r.intersected(region);
    if (r.isEmpty() || shot.isNull())
        return {};
    return shot.copy(r.translated(-region.topLeft()));
}

QSize fitWidth(const QSize &s, int maxWidth)
{
    if (s.width() <= maxWidth || s.width() <= 0)
        return s;
    return QSize(maxWidth, std::max(1, int(std::lround(double(s.height()) * maxWidth / s.width()))));
}

} // namespace

Recorder::Recorder(QObject *parent) : QObject(parent)
{
    m_clock.start();
    m_typingTimer.setSingleShot(true);
    connect(&m_typingTimer, &QTimer::timeout, this, &Recorder::flushTyping);
    connect(&m_frameTimer, &QTimer::timeout, this, &Recorder::captureFrame);
}

Recorder::~Recorder()
{
    if (m_hook)
        m_hook->stop();
}

bool Recorder::start(QString *error)
{
    if (m_state != Idle)
        return true;
    if (!m_hook) {
        m_hook = InputHook::create(this);
        connect(m_hook, &InputHook::mouseButton, this, &Recorder::onMouseButton);
        connect(m_hook, &InputHook::keyPressed, this, &Recorder::onKeyPressed);
    }
    if (!m_hook->start(error))
        return false;

    m_frames.clear();
    m_press = Press();
    m_lastClick = Press();
    m_typed.clear();
    m_state = Recording;
    if (m_opt.mode == AnimatedGif)
        startFrameTimer();
    emit stateChanged(m_state);
    return true;
}

void Recorder::pause()
{
    if (m_state != Recording)
        return;
    flushTyping();
    m_frameTimer.stop();
    finalizeAllGifs();
    m_frames.clear();
    m_state = Paused;
    emit stateChanged(m_state);
}

void Recorder::resume()
{
    if (m_state != Paused)
        return;
    m_press = Press();
    m_lastClick = Press();
    m_state = Recording;
    if (m_opt.mode == AnimatedGif)
        startFrameTimer();
    emit stateChanged(m_state);
}

void Recorder::stop()
{
    if (m_state == Idle)
        return;
    if (m_state == Recording)
        flushTyping();
    m_frameTimer.stop();
    finalizeAllGifs();
    m_frames.clear();
    m_typingTimer.stop();
    m_typed.clear();
    if (m_hook)
        m_hook->stop();
    m_state = Idle;
    emit stateChanged(m_state);
}

void Recorder::startFrameTimer()
{
    m_frames.clear();
    m_frameTimer.start(std::max(1, 1000 / std::clamp(m_opt.gifFps, 1, 30)));
    captureFrame();
}

int Recorder::indexOfStep(int id) const
{
    for (int i = 0; i < m_steps.size(); ++i)
        if (m_steps[i].id == id)
            return i;
    return -1;
}

bool Recorder::accepts(const Platform::WindowInfo &w) const
{
    if (w.isValid() && w.pid == QCoreApplication::applicationPid())
        return false;  // never record clicks on the recorder itself
    if (m_opt.target == Program)
        return w.isValid() && w.pid == m_opt.targetPid;
    return true;
}

QRect Recorder::regionFor(const Platform::WindowInfo &w, const QPoint &pos) const
{
    const QRect desktop = Platform::virtualDesktop();
    QRect r = desktop;
    switch (m_opt.target) {
    case AllScreens:
        break;
    case ActiveScreen:
        if (QScreen *s = QGuiApplication::screenAt(pos))
            r = s->geometry();
        break;
    case Program: {
        r = w.rect;
        // Popup menus / dialogs: also include the main window for context.
        const Platform::WindowInfo main = Platform::windowInfo(m_opt.targetWindow);
        if (main.isValid() && main.pid == w.pid && main.rect.isValid() && main.rect.width() > 1)
            r = r.isValid() ? r.united(main.rect) : main.rect;
        break;
    }
    }
    r = r.intersected(desktop);
    return r.isEmpty() ? desktop : r;
}

QString Recorder::describeWindow(const Platform::WindowInfo &w) const
{
    if (!w.isValid())
        return QStringLiteral("the desktop");
    if (w.title.isEmpty())
        return w.processName.isEmpty() ? QStringLiteral("a window") : w.processName;
    return w.processName.isEmpty() ? QStringLiteral("\"%1\"").arg(w.title)
                                   : QStringLiteral("\"%1\" (%2)").arg(w.title, w.processName);
}

int Recorder::addStep(Step step, const QRect &region, bool hasClick, const QPoint &click, bool allowGif)
{
    const qint64 now = m_clock.elapsed();
    step.id = m_nextId++;
    step.time = QDateTime::currentDateTime();

    if (hasClick && !step.image.isNull()) {
        QPainter p(&step.image);
        drawClickMarker(p, click - region.topLeft(), 1.0);
    }

    if (allowGif && m_opt.mode == AnimatedGif && m_state == Recording) {
        PendingGif pg;
        pg.stepId = step.id;
        pg.clickTime = now;
        pg.endTime = now + qint64(m_opt.gifSecondsAfter * 1000);
        pg.region = region;
        pg.outSize = fitWidth(region.size(), m_opt.gifMaxWidth);
        pg.click = click;
        pg.hasClick = hasClick;
        const qint64 from = now - qint64(m_opt.gifSecondsBefore * 1000);
        for (const Frame &f : qAsConst(m_frames))
            if (f.t >= from)
                addFrameToPending(pg, f);
        // The exact moment of the action, at full quality.
        if (!step.image.isNull()) {
            QImage still = step.image.scaled(pg.outSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            const double s = double(pg.outSize.width()) / region.width();
            const QPoint cursor = hasClick ? click : QCursor::pos();
            if (region.contains(cursor)) {
                QPainter p(&still);
                drawCursor(p, QPointF(cursor - region.topLeft()) * s, std::max(0.6, s));
            }
            pg.frames.append(still);
            pg.times.append(now);
        }
        m_pending.append(pg);
        step.gifPending = true;
    }

    m_steps.append(step);
    imageChanged(m_steps.last());
    emit stepAdded(m_steps.size() - 1);
    return step.id;
}

void Recorder::imageChanged(Step &s)
{
    ++s.imageVersion;
    s.imageSize = s.image.size();
    s.thumbnail = s.image.isNull() ? QImage()
                                   : s.image.scaled(QSize(320, 200), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    s.imagePng.clear();
    if (s.image.isNull())
        return;

    const int id = s.id;
    const int version = s.imageVersion;
    const QImage image = s.image;  // shared copy, safe to read in another thread
    auto *watcher = new QFutureWatcher<QByteArray>(this);
    connect(watcher, &QFutureWatcher<QByteArray>::finished, this, [this, watcher, id, version] {
        const int idx = indexOfStep(id);
        if (idx >= 0 && m_steps[idx].imageVersion == version && !watcher->result().isEmpty()) {
            m_steps[idx].imagePng = watcher->result();
            m_steps[idx].image = QImage();  // free the uncompressed pixels
        }
        watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run([image] {
        QByteArray bytes;
        QBuffer buf(&bytes);
        buf.open(QIODevice::WriteOnly);
        image.save(&buf, "PNG");
        return bytes;
    }));
}

void Recorder::addFrameToPending(PendingGif &p, const Frame &f)
{
    const QRect src(QPoint(int(std::floor((p.region.x() - f.origin.x()) * f.scale)),
                           int(std::floor((p.region.y() - f.origin.y()) * f.scale))),
                    QSize(std::max(1, int(std::lround(p.region.width() * f.scale))),
                          std::max(1, int(std::lround(p.region.height() * f.scale)))));
    QImage img = f.image.copy(src).scaled(p.outSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const double s = double(p.outSize.width()) / p.region.width();
    QPainter painter(&img);
    if (p.hasClick && f.t >= p.clickTime && f.t <= p.clickTime + kMarkerFlashMs)
        drawClickMarker(painter, QPointF(p.click - p.region.topLeft()) * s, std::max(0.5, s));
    if (p.region.contains(f.cursor))
        drawCursor(painter, QPointF(f.cursor - p.region.topLeft()) * s, std::max(0.6, s));
    painter.end();
    p.frames.append(img);
    p.times.append(f.t);
}

void Recorder::captureFrame()
{
    const qint64 now = m_clock.elapsed();
    const QRect desktop = Platform::virtualDesktop();
    QImage img = Platform::grab(desktop);
    if (img.isNull())
        return;
    double scale = 1.0;
    if (img.width() > kMaxBufferWidth) {
        scale = double(kMaxBufferWidth) / img.width();
        img = img.scaledToWidth(kMaxBufferWidth, Qt::SmoothTransformation);
    }
    const Frame frame{now, img, scale, QCursor::pos(), desktop.topLeft()};

    for (PendingGif &p : m_pending)
        addFrameToPending(p, frame);
    for (int i = m_pending.size() - 1; i >= 0; --i)
        if (now >= m_pending[i].endTime)
            finalizeGif(m_pending.takeAt(i));

    m_frames.append(frame);
    const qint64 keepFrom = now - qint64(m_opt.gifSecondsBefore * 1000) - 50;
    while (m_frames.size() > 1 && m_frames.first().t < keepFrom)
        m_frames.removeFirst();
}

void Recorder::finalizeGif(PendingGif p)
{
    const int id = p.stepId;
    if (p.frames.isEmpty()) {
        const int idx = indexOfStep(id);
        if (idx >= 0) {
            m_steps[idx].gifPending = false;
            emit stepChanged(idx);
        }
        return;
    }
    QVector<int> delays;
    for (int i = 0; i < p.times.size(); ++i)
        delays.append(i + 1 < p.times.size() ? int(std::max<qint64>(20, p.times[i + 1] - p.times[i])) : 1500);

    ++m_encoding;
    auto *watcher = new QFutureWatcher<QByteArray>(this);
    connect(watcher, &QFutureWatcher<QByteArray>::finished, this, [this, watcher, id] {
        --m_encoding;
        const int idx = indexOfStep(id);
        if (idx >= 0) {
            m_steps[idx].gif = watcher->result();
            m_steps[idx].gifPending = false;
            emit stepChanged(idx);
        }
        watcher->deleteLater();
    });
    const QVector<QImage> frames = p.frames;
    watcher->setFuture(QtConcurrent::run([frames, delays] { return GifEncoder::encode(frames, delays); }));
}

void Recorder::finalizeAllGifs()
{
    while (!m_pending.isEmpty())
        finalizeGif(m_pending.takeFirst());
}

void Recorder::onMouseButton(const QPoint &pos, int button, bool pressed)
{
    if (m_state != Recording)
        return;

    if (!pressed) {
        if (!m_press.valid || button != m_press.button)
            return;
        m_press.valid = false;
        if ((pos - m_press.pos).manhattanLength() <= kDragThreshold)
            return;
        const int idx = indexOfStep(m_press.stepId);
        if (idx < 0)
            return;
        Step &s = m_steps[idx];
        s.action = QStringLiteral("Drag");
        if (!s.briefEdited)
            s.brief = clickBrief(button, ClickKind::Drag, m_press.element);
        s.description = QStringLiteral("%1-button drag%2, dropped %3 px right / %4 px down")
                            .arg(buttonWord(button), m_press.where)
                            .arg(pos.x() - m_press.pos.x())
                            .arg(pos.y() - m_press.pos.y());
        if (!m_press.region.isEmpty()) {
            QImage img = s.picture();
            if (!img.isNull()) {
                QPainter p(&img);
                drawArrow(p, m_press.pos - m_press.region.topLeft(), pos - m_press.region.topLeft());
                p.end();
                s.image = img;
                imageChanged(s);
            }
        }
        m_lastClick.valid = false;
        emit stepChanged(idx);
        return;
    }

    const Platform::WindowInfo w = Platform::topLevelWindowAt(pos);
    if (!accepts(w))
        return;
    flushTyping();
    const qint64 now = m_clock.elapsed();

    // Second click of a double-click: upgrade the previous step instead of adding one.
    if (m_lastClick.valid && m_lastClick.button == button
        && now - m_lastClick.t <= QApplication::doubleClickInterval()
        && (pos - m_lastClick.pos).manhattanLength() <= 8) {
        const int idx = indexOfStep(m_lastClick.stepId);
        if (idx >= 0) {
            Step &s = m_steps[idx];
            s.action = button == InputHook::LeftButton ? QStringLiteral("Double-click")
                                                       : buttonWord(button) + QStringLiteral(" double-click");
            s.description = s.action + m_lastClick.where;
            if (!s.briefEdited)
                s.brief = clickBrief(button, ClickKind::Double, m_lastClick.element);
            emit stepChanged(idx);
        }
        m_press = m_lastClick;
        m_press.pos = pos;
        m_lastClick.valid = false;
        return;
    }

    const QRect region = regionFor(w, pos);
    Step s;
    s.image = Platform::grab(region);  // grab first: the UI may change any moment
    const Platform::ElementInfo el = Platform::elementAt(pos);
    if (needsPicture(el))
        s.elementImage = cropElement(s.image, region, el, pos);
    const QString elementText = elementDetail(el);
    const QString where = (elementText.isEmpty() ? QString() : QStringLiteral(" on ") + elementText)
                        + QStringLiteral(" in ") + describeWindow(w);
    s.action = buttonWord(button) + QStringLiteral(" click");
    s.brief = clickBrief(button, ClickKind::Single, el);
    s.description = s.action + where;
    s.program = w.processName;
    s.windowTitle = w.title;
    const int id = addStep(s, region, true, pos);

    m_press.valid = true;
    m_press.stepId = id;
    m_press.button = button;
    m_press.pos = pos;
    m_press.region = region;
    m_press.t = now;
    m_press.where = where;
    m_press.element = el;
    m_lastClick = m_press;
}

void Recorder::onKeyPressed(int key, const QString &text, Qt::KeyboardModifiers mods)
{
    if (m_state != Recording || !m_opt.recordKeyboard)
        return;
    const Platform::WindowInfo fg = Platform::foregroundWindow();
    if (!accepts(fg))
        return;

    const bool ctrl = mods & Qt::ControlModifier;
    const bool alt = mods & Qt::AltModifier;
    const bool meta = mods & Qt::MetaModifier;
    const bool printable = !text.isEmpty() && text.at(0).isPrint();
    const bool altGrText = ctrl && alt && !meta && printable && !isSpecialKey(key);

    if ((ctrl || alt || meta) && !altGrText) {
        flushTyping();
        int k = key;
        if (!k && !text.isEmpty())
            k = text.at(0).toUpper().unicode();
        const QString combo = QKeySequence(int(mods) | k).toString(QKeySequence::NativeText);
        addKeyboardStep(QStringLiteral("Keyboard shortcut"), QStringLiteral("Press %1").arg(combo),
                        QStringLiteral("Pressed %1 in %2").arg(combo, describeWindow(fg)), fg);
        return;
    }

    if (m_typed.isEmpty() || m_typingWindow.id != fg.id) {
        flushTyping();
        m_typingWindow = fg;
    }

    if (!isSpecialKey(key) && printable) {
        m_typed += m_opt.maskKeyboard ? QString(text.size(), QChar(0x2022)) : text;
    } else if (key == Qt::Key_Backspace && !m_typed.isEmpty() && !m_typed.endsWith(QLatin1Char(']'))) {
        m_typed.chop(1);
    } else if (isSpecialKey(key)) {
        const QString name = QKeySequence(int(mods & Qt::ShiftModifier) | key).toString(QKeySequence::NativeText);
        m_typed += QLatin1Char('[') + name + QLatin1Char(']');
        if (isCommitKey(key)) {
            flushTyping();
            return;
        }
    } else {
        return;
    }
    m_typingTimer.start(m_opt.typingIdleMs);
}

void Recorder::flushTyping()
{
    m_typingTimer.stop();
    if (m_typed.isEmpty())
        return;
    const QString typed = m_typed;
    m_typed.clear();

    Platform::WindowInfo w = m_typingWindow;
    if (w.isValid()) {
        const Platform::WindowInfo fresh = Platform::windowInfo(w.id);
        if (fresh.isValid())
            w = fresh;
    }
    const bool singleKey = typed.startsWith(QLatin1Char('[')) && typed.endsWith(QLatin1Char(']'))
                        && typed.count(QLatin1Char('[')) == 1;
    if (singleKey) {
        const QString key = typed.mid(1, typed.size() - 2);
        addKeyboardStep(QStringLiteral("Key press"), QStringLiteral("Press %1").arg(key),
                        QStringLiteral("Pressed %1 in %2").arg(key, describeWindow(w)), w);
    } else {
        addKeyboardStep(QStringLiteral("Keyboard input"),
                        QStringLiteral("Type \"%1\" in %2").arg(clip(typed, 40), shortWindowName(w)),
                        QStringLiteral("Typed \"%1\" in %2").arg(typed, describeWindow(w)), w);
    }
}

void Recorder::addKeyboardStep(const QString &action, const QString &brief, const QString &description,
                               const Platform::WindowInfo &w)
{
    const QPoint anchor = w.rect.isValid() ? w.rect.center() : QCursor::pos();
    const QRect region = regionFor(w, anchor);
    Step s;
    s.image = Platform::grab(region);
    s.action = action;
    s.brief = brief;
    s.description = description;
    s.program = w.processName;
    s.windowTitle = w.title;
    addStep(s, region, false, QPoint());
}

QImage Recorder::grabForComment() const
{
    if (m_opt.target == Program) {
        const Platform::WindowInfo w = Platform::windowInfo(m_opt.targetWindow);
        if (w.isValid())
            return Platform::grab(regionFor(w, w.rect.center()));
    }
    return Platform::grab(regionFor(Platform::WindowInfo(), QCursor::pos()));
}

void Recorder::addComment(const QString &text, const QImage &image)
{
    Step s;
    s.action = QStringLiteral("Comment");
    s.brief = clip(text.section(QLatin1Char('\n'), 0, 0), 60);
    s.description = text;
    s.image = image;
    addStep(s, QRect(QPoint(0, 0), image.size()), false, QPoint(), false);
}

void Recorder::addStepComment(int index, const QString &text)
{
    if (index < 0 || index >= m_steps.size() || text.trimmed().isEmpty())
        return;
    m_steps[index].comments.append({QDateTime::currentDateTime(), text.trimmed()});
    emit stepChanged(index);
}

void Recorder::editStepComment(int index, int commentIndex, const QString &text)
{
    if (index < 0 || index >= m_steps.size())
        return;
    QVector<StepComment> &c = m_steps[index].comments;
    if (commentIndex < 0 || commentIndex >= c.size())
        return;
    if (text.trimmed().isEmpty())
        c.removeAt(commentIndex);
    else
        c[commentIndex].text = text.trimmed();
    emit stepChanged(index);
}

void Recorder::removeStepComment(int index, int commentIndex)
{
    if (index < 0 || index >= m_steps.size())
        return;
    QVector<StepComment> &c = m_steps[index].comments;
    if (commentIndex < 0 || commentIndex >= c.size())
        return;
    c.removeAt(commentIndex);
    emit stepChanged(index);
}

void Recorder::setBrief(int index, const QString &brief)
{
    if (index >= 0 && index < m_steps.size()) {
        m_steps[index].brief = brief;
        m_steps[index].briefEdited = true;
    }
}

void Recorder::removeStep(int index)
{
    if (index < 0 || index >= m_steps.size())
        return;
    const int id = m_steps[index].id;
    for (int i = m_pending.size() - 1; i >= 0; --i)
        if (m_pending[i].stepId == id)
            m_pending.removeAt(i);
    if (m_press.stepId == id)
        m_press.valid = false;
    if (m_lastClick.stepId == id)
        m_lastClick.valid = false;
    m_steps.removeAt(index);
    emit stepRemoved(index);
}

void Recorder::clear()
{
    m_pending.clear();
    m_press = Press();
    m_lastClick = Press();
    m_steps.clear();
    emit cleared();
}
