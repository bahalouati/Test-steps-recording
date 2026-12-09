#pragma once

#include "Platform.h"
#include "Step.h"

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QTimer>
#include <QVector>

class InputHook;

class Recorder : public QObject
{
    Q_OBJECT
public:
    enum State { Idle, Recording, Paused };
    enum CaptureMode { Screenshot, AnimatedGif };
    enum Target { AllScreens, ActiveScreen, Program };

    struct Options
    {
        Target target = AllScreens;
        quintptr targetWindow = 0;   // Program target: the chosen window
        qint64 targetPid = 0;        // Program target: only actions in this process are recorded
        CaptureMode mode = Screenshot;
        bool recordKeyboard = true;
        bool maskKeyboard = false;   // replace typed characters with bullets (passwords...)
        int gifFps = 8;
        double gifSecondsBefore = 1.0;
        double gifSecondsAfter = 1.5;
        int gifMaxWidth = 1024;
        int typingIdleMs = 2000;     // typed text is turned into a step after this idle time
    };

    explicit Recorder(QObject *parent = nullptr);
    ~Recorder() override;

    void setOptions(const Options &o) { m_opt = o; }
    const Options &options() const { return m_opt; }

    State state() const { return m_state; }
    bool start(QString *error);
    void pause();
    void resume();
    void stop();

    const QList<Step> &steps() const { return m_steps; }
    int indexOfStep(int id) const;
    bool hasPendingGifs() const { return m_encoding > 0 || !m_pending.isEmpty(); }

    // Comments: grab first (before a dialog covers the screen), then add.
    QImage grabForComment() const;
    void addComment(const QString &text, const QImage &image);
    // Comments attached to a step (several per step are allowed).
    void addStepComment(int index, const QString &text);
    void editStepComment(int index, int commentIndex, const QString &text);
    void removeStepComment(int index, int commentIndex);
    void setBrief(int index, const QString &brief);
    void removeStep(int index);
    void clear();

signals:
    void stateChanged(Recorder::State state);
    void stepAdded(int index);
    void stepChanged(int index);
    void stepRemoved(int index);
    void cleared();
    void error(const QString &message);

private slots:
    void onMouseButton(const QPoint &pos, int button, bool pressed);
    void onKeyPressed(int key, const QString &text, Qt::KeyboardModifiers mods);
    void flushTyping();
    void captureFrame();

private:
    struct Frame
    {
        qint64 t;
        QImage image;   // full virtual desktop, possibly downscaled
        double scale;
        QPoint cursor;  // global position
        QPoint origin;  // top-left of the virtual desktop when grabbed
    };
    struct PendingGif
    {
        int stepId;
        qint64 clickTime;
        qint64 endTime;
        QRect region;
        QSize outSize;
        QPoint click;   // global
        bool hasClick;
        QVector<QImage> frames;
        QVector<qint64> times;
    };

    bool accepts(const Platform::WindowInfo &w) const;
    QRect regionFor(const Platform::WindowInfo &w, const QPoint &pos) const;
    int addStep(Step step, const QRect &region, bool hasClick, const QPoint &click, bool allowGif = true);
    void addKeyboardStep(const QString &action, const QString &brief, const QString &description,
                         const Platform::WindowInfo &w);
    void addFrameToPending(PendingGif &p, const Frame &f);
    void finalizeGif(PendingGif p);
    void finalizeAllGifs();
    void imageChanged(Step &s);  // refresh thumbnail and compress the screenshot in the background
    void startFrameTimer();
    QString describeWindow(const Platform::WindowInfo &w) const;

    Options m_opt;
    State m_state = Idle;
    InputHook *m_hook = nullptr;
    QList<Step> m_steps;
    int m_nextId = 1;
    QElapsedTimer m_clock;

    // click bookkeeping (double-click / drag detection)
    struct Press { bool valid = false; int stepId = 0; int button = 0; QPoint pos; QRect region; qint64 t = 0; QString where; Platform::ElementInfo element; };
    Press m_press;
    Press m_lastClick;

    // keyboard
    QString m_typed;
    Platform::WindowInfo m_typingWindow;
    QTimer m_typingTimer;

    // GIF
    QTimer m_frameTimer;
    QVector<Frame> m_frames;
    QList<PendingGif> m_pending;
    int m_encoding = 0;
};
