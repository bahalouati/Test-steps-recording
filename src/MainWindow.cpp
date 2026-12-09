#include "MainWindow.h"

#include "Dialogs.h"

#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMovie>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSettings>
#include <QSplitter>
#include <QStandardPaths>
#include <QStatusBar>
#include <QAbstractTextDocumentLayout>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTextDocument>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace {

enum { RoleKind = Qt::UserRole, RoleWindow, RolePid };
enum { RoleHtml = Qt::UserRole + 20, RoleControl };

const QUrl kControlUrl(QStringLiteral("steprec://control"));

// Step list entries are rich text, so the picture of the clicked control can
// appear inline: "Step 3: Click the [picture] button".
class StepDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        opt.text.clear();
        QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);  // background, selection, thumbnail

        const QRect textRect = style->subElementRect(QStyle::SE_ItemViewItemText, &opt, opt.widget);
        QTextDocument doc;
        setup(doc, opt, index, textRect.width());
        painter->save();
        const qreal dy = std::max<qreal>(0, (textRect.height() - doc.size().height()) / 2);
        painter->translate(textRect.left(), textRect.top() + dy);
        QAbstractTextDocumentLayout::PaintContext ctx;
        ctx.palette = opt.palette;
        ctx.palette.setColor(QPalette::Text, opt.palette.color(opt.state & QStyle::State_Selected ? QPalette::HighlightedText
                                                                                                 : QPalette::Text));
        ctx.clip = QRectF(0, 0, textRect.width(), textRect.height());
        painter->setClipRect(ctx.clip);
        doc.documentLayout()->draw(painter, ctx);
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        int width = 220;
        if (auto *view = qobject_cast<const QAbstractItemView *>(opt.widget))
            width = std::max(120, view->viewport()->width() - opt.decorationSize.width() - 24);
        QTextDocument doc;
        setup(doc, opt, index, width);
        return QSize(width + opt.decorationSize.width() + 16,
                     std::max(opt.decorationSize.height(), int(doc.size().height())) + 8);
    }

private:
    // Thin frame so that pictures of white / flat controls stay visible.
    static QImage framed(const QImage &img)
    {
        QImage out(img.size() + QSize(2, 2), QImage::Format_RGB32);
        out.fill(QColor(0x9c, 0xa3, 0xaf));
        QPainter p(&out);
        p.drawImage(1, 1, img);
        return out;
    }

    static void setup(QTextDocument &doc, const QStyleOptionViewItem &opt, const QModelIndex &index, int width)
    {
        doc.setDocumentMargin(2);
        doc.setDefaultFont(opt.font);
        const QImage control = index.data(RoleControl).value<QImage>();
        if (!control.isNull())
            doc.addResource(QTextDocument::ImageResource, kControlUrl, framed(control));
        doc.setHtml(index.data(RoleHtml).toString());
        doc.setTextWidth(width);
    }
};

// "<img>" tag for the control picture, scaled to fit in a line of text.
QString controlImgTag(const QImage &img, int maxHeight)
{
    QSize s = img.size();
    if (s.height() > maxHeight)
        s = QSize(std::max(1, s.width() * maxHeight / s.height()), maxHeight);
    if (s.width() > maxHeight * 5)
        s = QSize(maxHeight * 5, std::max(1, s.height() * maxHeight * 5 / s.width()));
    return QStringLiteral("<img src=\"%1\" width=\"%2\" height=\"%3\" style=\"vertical-align: middle\">")
        .arg(kControlUrl.toString()).arg(s.width()).arg(s.height());
}

QIcon recordIcon()
{
    QPixmap pm(32, 32);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(120, 0, 0), 2));
    p.setBrush(QColor(220, 30, 30));
    p.drawEllipse(QRectF(5, 5, 22, 22));
    return QIcon(pm);
}

// Multi-line text dialog with a comfortable size.
QString askText(QWidget *parent, const QString &title, const QString &label, const QString &initial, bool *ok)
{
    QInputDialog dlg(parent);
    dlg.setWindowTitle(title);
    dlg.setLabelText(label);
    dlg.setOption(QInputDialog::UsePlainTextEditForTextInput);
    dlg.setTextValue(initial);
    dlg.resize(560, 300);
    *ok = dlg.exec() == QDialog::Accepted;
    return *ok ? dlg.textValue() : QString();
}

QIcon thumbnail(const QImage &img)
{
    if (img.isNull())
        return {};
    QPixmap pm(160, 100);
    pm.fill(QColor(235, 235, 235));
    const QImage scaled = img.scaled(pm.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPainter p(&pm);
    p.drawImage((pm.width() - scaled.width()) / 2, (pm.height() - scaled.height()) / 2, scaled);
    return QIcon(pm);
}

} // namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent), m_rec(new Recorder(this))
{
    buildUi();
    loadSettings();
    refreshTargets();

    connect(m_rec, &Recorder::stateChanged, this, &MainWindow::onStateChanged);
    connect(m_rec, &Recorder::stepAdded, this, &MainWindow::onStepAdded);
    connect(m_rec, &Recorder::stepChanged, this, &MainWindow::onStepChanged);
    connect(m_rec, &Recorder::stepRemoved, this, &MainWindow::onStepRemoved);
    connect(m_rec, &Recorder::cleared, this, [this] {
        m_list->clear();
        showStep(-1);
        updateStatus();
    });
    onStateChanged(Recorder::Idle);
}

MainWindow::~MainWindow() = default;

void MainWindow::buildUi()
{
    setWindowTitle(QApplication::applicationName());
    resize(1200, 780);

    // --- toolbar -------------------------------------------------------------
    auto *tb = addToolBar(tr("Recording"));
    tb->setObjectName(QStringLiteral("mainToolbar"));
    tb->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    tb->setMovable(false);
    QStyle *st = style();

    m_actStart = tb->addAction(recordIcon(), tr("Start Record"), this, &MainWindow::startRecording);
    m_actPause = tb->addAction(st->standardIcon(QStyle::SP_MediaPause), tr("Pause"), this, &MainWindow::togglePause);
    m_actStop = tb->addAction(st->standardIcon(QStyle::SP_MediaStop), tr("Stop"), this, &MainWindow::stopRecording);
    tb->addSeparator();
    m_actComment = tb->addAction(st->standardIcon(QStyle::SP_MessageBoxInformation), tr("Comment Step"), this,
                                 &MainWindow::addComment);
    m_actDelete = tb->addAction(st->standardIcon(QStyle::SP_TrashIcon), tr("Delete Step"), this, &MainWindow::deleteStep);
    m_actClear = tb->addAction(st->standardIcon(QStyle::SP_DialogResetButton), tr("Clear"), this, &MainWindow::clearSteps);
    tb->addSeparator();
    m_actExport = tb->addAction(st->standardIcon(QStyle::SP_DialogSaveButton), tr("Export HTML"), this,
                                [this] { exportReport(false); });
    m_actExportFolder = tb->addAction(st->standardIcon(QStyle::SP_DirIcon), tr("Export Folder"), this,
                                      [this] { exportReport(true); });
    tb->addSeparator();
    m_actSettings = tb->addAction(st->standardIcon(QStyle::SP_FileDialogDetailedView), tr("Settings"), this,
                                  &MainWindow::openSettings);

    m_actStart->setToolTip(tr("Start recording the steps"));
    m_actComment->setToolTip(tr("Insert a new step made of a screenshot and a comment (e.g. to describe something "
                                "that is not a click). To comment an existing step, use the Comments box instead."));
    m_actDelete->setShortcut(QKeySequence::Delete);
    m_actExport->setToolTip(tr("Save a single self-contained HTML report"));
    m_actExportFolder->setToolTip(tr("Save an HTML report with separate image files"));

    // --- options bar ---------------------------------------------------------
    m_optionsBar = new QWidget(this);
    auto *ob = new QHBoxLayout(m_optionsBar);
    ob->setContentsMargins(8, 6, 8, 6);
    ob->addWidget(new QLabel(tr("Record:"), m_optionsBar));
    m_target = new QComboBox(m_optionsBar);
    m_target->setMinimumWidth(360);
    m_target->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_target->setToolTip(tr("Record the whole screen or only the actions done in one program"));
    ob->addWidget(m_target, 1);
    auto *refresh = new QToolButton(m_optionsBar);
    refresh->setIcon(st->standardIcon(QStyle::SP_BrowserReload));
    refresh->setToolTip(tr("Refresh the list of programs"));
    connect(refresh, &QToolButton::clicked, this, &MainWindow::refreshTargets);
    ob->addWidget(refresh);
    ob->addSpacing(16);
    ob->addWidget(new QLabel(tr("Capture:"), m_optionsBar));
    m_mode = new QComboBox(m_optionsBar);
    m_mode->addItem(tr("Screenshot per step"), Recorder::Screenshot);
    m_mode->addItem(tr("Animated GIF per step"), Recorder::AnimatedGif);
    ob->addWidget(m_mode);
    ob->addSpacing(16);
    m_keyboard = new QCheckBox(tr("Record keyboard"), m_optionsBar);
    m_mask = new QCheckBox(tr("Hide typed text"), m_optionsBar);
    m_mask->setToolTip(tr("Typed characters are replaced by • (use it when entering passwords)"));
    connect(m_keyboard, &QCheckBox::toggled, m_mask, &QWidget::setEnabled);
    ob->addWidget(m_keyboard);
    ob->addWidget(m_mask);

    // --- central area --------------------------------------------------------
    m_list = new QListWidget(this);
    m_list->setIconSize(QSize(160, 100));
    m_list->setWordWrap(true);
    m_list->setSpacing(2);
    m_list->setTextElideMode(Qt::ElideNone);
    m_list->setMinimumWidth(320);
    m_list->setResizeMode(QListView::Adjust);
    m_list->setItemDelegate(new StepDelegate(m_list));
    connect(m_list, &QListWidget::currentRowChanged, this, &MainWindow::onCurrentRowChanged);

    auto *right = new QWidget(this);
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(6, 0, 0, 0);
    m_stepTitle = new QLabel(right);
    QFont f = m_stepTitle->font();
    f.setPointSizeF(f.pointSizeF() * 1.25);
    f.setBold(true);
    m_stepTitle->setFont(f);
    m_brief = new QLineEdit(right);
    m_brief->setPlaceholderText(tr("Brief description of this step"));
    m_brief->setToolTip(tr("Short one-line summary shown in the step list and as the step heading in the report. "
                           "Generated automatically; edit it as you like.\n"
                           "[icon] is replaced by the picture of the clicked control (shown on the right)."));
    m_controlPicture = new QLabel(right);
    m_controlPicture->setToolTip(tr("Picture of the clicked control. It appears where the brief says [icon]."));
    m_controlPicture->setStyleSheet(QStringLiteral("border: 1px solid palette(mid); background: white; padding: 1px"));
    m_controlPicture->hide();
    QFont bf = m_brief->font();
    bf.setPointSizeF(bf.pointSizeF() * 1.1);
    m_brief->setFont(bf);
    connect(m_brief, &QLineEdit::textEdited, this, [this](const QString &text) {
        const int row = m_list->currentRow();
        if (row < 0)
            return;
        m_rec->setBrief(row, text);
        if (QListWidgetItem *item = m_list->item(row))
            updateItemText(row);
        m_unsaved = true;
    });
    m_stepDesc = new QLabel(right);
    m_stepDesc->setWordWrap(true);
    m_stepDesc->setStyleSheet(QStringLiteral("color: palette(mid)"));
    m_stepDesc->setTextFormat(Qt::PlainText);
    m_stepDesc->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_scroll = new QScrollArea(right);
    m_scroll->setAlignment(Qt::AlignCenter);
    m_scroll->setBackgroundRole(QPalette::Dark);
    m_image = new QLabel;
    m_image->setAlignment(Qt::AlignCenter);
    m_scroll->setWidget(m_image);
    m_scroll->setWidgetResizable(true);
    m_scroll->viewport()->installEventFilter(this);
    // --- comments of the selected step ---
    auto *commentsPanel = new QWidget(right);
    auto *cpl = new QVBoxLayout(commentsPanel);
    cpl->setContentsMargins(0, 4, 0, 0);
    auto *commentsHead = new QHBoxLayout;
    m_commentsTitle = new QLabel(commentsPanel);
    QFont cf = m_commentsTitle->font();
    cf.setBold(true);
    m_commentsTitle->setFont(cf);
    m_editCommentBtn = new QPushButton(tr("Edit"), commentsPanel);
    m_deleteCommentBtn = new QPushButton(tr("Delete"), commentsPanel);
    commentsHead->addWidget(m_commentsTitle, 1);
    commentsHead->addWidget(m_editCommentBtn);
    commentsHead->addWidget(m_deleteCommentBtn);
    cpl->addLayout(commentsHead);

    m_comments = new QListWidget(commentsPanel);
    m_comments->setWordWrap(true);
    m_comments->setAlternatingRowColors(true);
    m_comments->setTextElideMode(Qt::ElideNone);
    m_comments->setToolTip(tr("Double-click a comment to edit it"));
    cpl->addWidget(m_comments, 1);

    auto *inputRow = new QHBoxLayout;
    m_commentInput = new QPlainTextEdit(commentsPanel);
    m_commentInput->setPlaceholderText(tr("Write a comment for this step (expected result, observed defect, "
                                          "remark...).  Ctrl+Enter to add."));
    m_commentInput->setFixedHeight(m_commentInput->fontMetrics().lineSpacing() * 3 + 12);
    m_commentInput->setTabChangesFocus(true);
    m_commentInput->installEventFilter(this);
    m_addCommentBtn = new QPushButton(tr("Add comment"), commentsPanel);
    m_addCommentBtn->setDefault(false);
    inputRow->addWidget(m_commentInput, 1);
    inputRow->addWidget(m_addCommentBtn, 0, Qt::AlignTop);
    cpl->addLayout(inputRow);

    connect(m_addCommentBtn, &QPushButton::clicked, this, &MainWindow::addStepComment);
    connect(m_editCommentBtn, &QPushButton::clicked, this, &MainWindow::editStepComment);
    connect(m_deleteCommentBtn, &QPushButton::clicked, this, &MainWindow::deleteStepComment);
    connect(m_comments, &QListWidget::itemDoubleClicked, this, &MainWindow::editStepComment);
    connect(m_comments, &QListWidget::currentRowChanged, this, [this](int r) {
        m_editCommentBtn->setEnabled(r >= 0);
        m_deleteCommentBtn->setEnabled(r >= 0);
    });
    connect(m_commentInput, &QPlainTextEdit::textChanged, this, [this] {
        m_addCommentBtn->setEnabled(m_list->currentRow() >= 0 && !m_commentInput->toPlainText().trimmed().isEmpty());
    });

    auto *vsplit = new QSplitter(Qt::Vertical, right);
    vsplit->addWidget(m_scroll);
    vsplit->addWidget(commentsPanel);
    vsplit->setStretchFactor(0, 1);
    vsplit->setCollapsible(1, false);
    vsplit->setSizes({480, 230});
    auto *briefRow = new QHBoxLayout;
    briefRow->addWidget(new QLabel(tr("Brief:"), right));
    briefRow->addWidget(m_brief, 1);
    briefRow->addWidget(m_controlPicture, 0, Qt::AlignVCenter);
    rl->addWidget(m_stepTitle);
    rl->addLayout(briefRow);
    rl->addWidget(m_stepDesc);
    rl->addWidget(vsplit, 1);

    auto *split = new QSplitter(this);
    split->addWidget(m_list);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    split->setSizes({380, 820});

    auto *central = new QWidget(this);
    auto *cl = new QVBoxLayout(central);
    cl->setContentsMargins(0, 0, 0, 0);
    cl->addWidget(m_optionsBar);
    cl->addWidget(split, 1);
    setCentralWidget(central);

    m_status = new QLabel(this);
    statusBar()->addWidget(m_status, 1);
    showStep(-1);
}

void MainWindow::loadSettings()
{
    QSettings s;
    m_options.mode = Recorder::CaptureMode(s.value(QStringLiteral("mode"), Recorder::Screenshot).toInt());
    m_options.recordKeyboard = s.value(QStringLiteral("recordKeyboard"), true).toBool();
    m_options.maskKeyboard = s.value(QStringLiteral("maskKeyboard"), false).toBool();
    m_options.gifFps = s.value(QStringLiteral("gif/fps"), m_options.gifFps).toInt();
    m_options.gifSecondsBefore = s.value(QStringLiteral("gif/before"), m_options.gifSecondsBefore).toDouble();
    m_options.gifSecondsAfter = s.value(QStringLiteral("gif/after"), m_options.gifSecondsAfter).toDouble();
    m_options.gifMaxWidth = s.value(QStringLiteral("gif/maxWidth"), m_options.gifMaxWidth).toInt();
    m_options.typingIdleMs = s.value(QStringLiteral("typingIdleMs"), m_options.typingIdleMs).toInt();
    m_minimizeOnStart = s.value(QStringLiteral("minimizeOnStart"), false).toBool();
    m_reportInfo.tester = s.value(QStringLiteral("report/tester")).toString();
    m_reportInfo.application = s.value(QStringLiteral("report/application")).toString();

    m_mode->setCurrentIndex(m_mode->findData(m_options.mode));
    m_keyboard->setChecked(m_options.recordKeyboard);
    m_mask->setChecked(m_options.maskKeyboard);
    m_mask->setEnabled(m_options.recordKeyboard);
    restoreGeometry(s.value(QStringLiteral("geometry")).toByteArray());
}

void MainWindow::saveSettings() const
{
    QSettings s;
    const Recorder::Options o = optionsFromUi();
    s.setValue(QStringLiteral("mode"), int(o.mode));
    s.setValue(QStringLiteral("recordKeyboard"), o.recordKeyboard);
    s.setValue(QStringLiteral("maskKeyboard"), o.maskKeyboard);
    s.setValue(QStringLiteral("gif/fps"), o.gifFps);
    s.setValue(QStringLiteral("gif/before"), o.gifSecondsBefore);
    s.setValue(QStringLiteral("gif/after"), o.gifSecondsAfter);
    s.setValue(QStringLiteral("gif/maxWidth"), o.gifMaxWidth);
    s.setValue(QStringLiteral("typingIdleMs"), o.typingIdleMs);
    s.setValue(QStringLiteral("minimizeOnStart"), m_minimizeOnStart);
    s.setValue(QStringLiteral("report/tester"), m_reportInfo.tester);
    s.setValue(QStringLiteral("report/application"), m_reportInfo.application);
    s.setValue(QStringLiteral("geometry"), saveGeometry());
}

Recorder::Options MainWindow::optionsFromUi() const
{
    Recorder::Options o = m_options;
    o.target = Recorder::Target(m_target->currentData(RoleKind).toInt());
    o.targetWindow = quintptr(m_target->currentData(RoleWindow).toULongLong());
    o.targetPid = m_target->currentData(RolePid).toLongLong();
    o.mode = Recorder::CaptureMode(m_mode->currentData().toInt());
    o.recordKeyboard = m_keyboard->isChecked();
    o.maskKeyboard = m_mask->isChecked();
    return o;
}

void MainWindow::refreshTargets()
{
    const quintptr previous = quintptr(m_target->currentData(RoleWindow).toULongLong());
    const int previousKind = m_target->currentIndex() >= 0 ? m_target->currentData(RoleKind).toInt()
                                                           : int(Recorder::AllScreens);
    m_target->clear();
    m_target->addItem(style()->standardIcon(QStyle::SP_ComputerIcon), tr("Entire screen (all monitors)"));
    m_target->setItemData(0, Recorder::AllScreens, RoleKind);
    m_target->addItem(style()->standardIcon(QStyle::SP_DesktopIcon), tr("Monitor where each action happens"));
    m_target->setItemData(1, Recorder::ActiveScreen, RoleKind);
    m_target->insertSeparator(2);

    int select = previousKind == Recorder::ActiveScreen ? 1 : 0;
    for (const Platform::WindowInfo &w : Platform::topLevelWindows()) {
        QString label = w.title;
        if (label.size() > 70)
            label = label.left(67) + QStringLiteral("...");
        if (!w.processName.isEmpty())
            label += QStringLiteral("  —  ") + w.processName;
        m_target->addItem(style()->standardIcon(QStyle::SP_TitleBarNormalButton), label);
        const int i = m_target->count() - 1;
        m_target->setItemData(i, Recorder::Program, RoleKind);
        m_target->setItemData(i, QVariant::fromValue<qulonglong>(w.id), RoleWindow);
        m_target->setItemData(i, w.pid, RolePid);
        m_target->setItemData(i, w.title, Qt::ToolTipRole);
        if (previousKind == Recorder::Program && w.id == previous)
            select = i;
    }
    m_target->setCurrentIndex(select);
}

void MainWindow::startRecording()
{
    if (m_rec->state() == Recorder::Paused) {
        m_rec->resume();
        return;
    }
    Recorder::Options o = optionsFromUi();
    if (o.target == Recorder::Program) {
        const Platform::WindowInfo w = Platform::windowInfo(o.targetWindow);
        if (!w.isValid() || w.pid != o.targetPid) {
            QMessageBox::warning(this, windowTitle(),
                                 tr("The selected program window no longer exists. Please refresh the list."));
            refreshTargets();
            return;
        }
    }
    m_rec->setOptions(o);
    saveSettings();
    QString error;
    if (!m_rec->start(&error)) {
        QMessageBox::critical(this, windowTitle(), tr("Cannot start recording:\n%1").arg(error));
        return;
    }
    if (m_minimizeOnStart)
        showMinimized();
}

void MainWindow::togglePause()
{
    if (m_rec->state() == Recorder::Recording)
        m_rec->pause();
    else if (m_rec->state() == Recorder::Paused)
        m_rec->resume();
}

void MainWindow::stopRecording()
{
    m_rec->stop();
    if (isMinimized())
        showNormal();
    raise();
    activateWindow();
}

void MainWindow::addComment()
{
    // Get out of the way, grab the screen, then ask for the text.
    const bool wasMinimized = isMinimized();
    if (!wasMinimized)
        showMinimized();
    QTimer::singleShot(wasMinimized ? 0 : 450, this, [this] {
        const QImage shot = m_rec->grabForComment();
        showNormal();
        raise();
        activateWindow();
        bool ok = false;
        const QString text = askText(this, tr("Comment step"),
                                     tr("Comment (inserted as its own step, with the screenshot):"), QString(), &ok);
        if (ok && !text.trimmed().isEmpty())
            m_rec->addComment(text.trimmed(), shot);
    });
}

void MainWindow::deleteStep()
{
    const int row = m_list->currentRow();
    if (row >= 0)
        m_rec->removeStep(row);
}

void MainWindow::clearSteps()
{
    if (m_rec->steps().isEmpty())
        return;
    if (QMessageBox::question(this, windowTitle(), tr("Delete all %1 recorded steps?").arg(m_rec->steps().size()))
        != QMessageBox::Yes)
        return;
    m_rec->clear();
    m_drafts.clear();
    m_unsaved = false;
}

void MainWindow::exportReport(bool folder)
{
    if (m_rec->steps().isEmpty()) {
        QMessageBox::information(this, windowTitle(), tr("There are no steps to export yet."));
        return;
    }
    if (m_rec->state() != Recorder::Idle)
        m_rec->pause();  // stop capturing while the user fills the dialogs

    // Comments typed but never added would silently be missing from the report.
    if (m_shownStepId) {
        const QString current = m_commentInput->toPlainText();
        if (current.trimmed().isEmpty())
            m_drafts.remove(m_shownStepId);
        else
            m_drafts.insert(m_shownStepId, current);
    }
    QList<int> draftIds;
    for (auto it = m_drafts.cbegin(); it != m_drafts.cend(); ++it)
        if (!it.value().trimmed().isEmpty() && m_rec->indexOfStep(it.key()) >= 0)
            draftIds.append(it.key());
    if (!draftIds.isEmpty()) {
        const auto answer = QMessageBox::question(
            this, windowTitle(),
            tr("%1 step(s) have a comment that was typed but not added yet.\n\nAdd these comments before exporting?")
                .arg(draftIds.size()),
            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::Yes);
        if (answer == QMessageBox::Cancel)
            return;
        if (answer == QMessageBox::Yes) {
            for (int id : draftIds) {
                m_rec->addStepComment(m_rec->indexOfStep(id), m_drafts.take(id));
                if (id == m_shownStepId)
                    m_commentInput->clear();
            }
        }
    }

    if (m_rec->hasPendingGifs()) {
        QMessageBox::information(this, windowTitle(),
                                 tr("Some GIF animations are still being encoded. Please try again in a moment."));
        return;
    }

    ReportInfo info = m_reportInfo;
    if (info.title.isEmpty())
        info.title = tr("Steps recording %1").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm")));
    ExportDialog dlg(info, this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    m_reportInfo = dlg.info();
    saveSettings();

    QString safeTitle = m_reportInfo.title;
    safeTitle.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9 _.-]")), QStringLiteral("_"));
    const QString baseDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    QString error;
    QString openPath;
    if (folder) {
        const QString parent = QFileDialog::getExistingDirectory(this, tr("Choose where to create the report folder"), baseDir);
        if (parent.isEmpty())
            return;
        const QString dir = QDir(parent).filePath(safeTitle);
        if (QDir(dir).exists() && !QDir(dir).isEmpty()
            && QMessageBox::question(this, windowTitle(), tr("%1 already exists. Overwrite its report?").arg(dir))
                   != QMessageBox::Yes)
            return;
        if (!ReportExporter::exportFolder(dir, m_rec->steps(), m_reportInfo, &error)) {
            QMessageBox::critical(this, windowTitle(), error);
            return;
        }
        openPath = QDir(dir).filePath(QStringLiteral("index.html"));
    } else {
        const QString file = QFileDialog::getSaveFileName(this, tr("Save report"),
                                                          QDir(baseDir).filePath(safeTitle + QStringLiteral(".html")),
                                                          tr("HTML report (*.html)"));
        if (file.isEmpty())
            return;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const bool ok = ReportExporter::exportSingleFile(file, m_rec->steps(), m_reportInfo, &error);
        QApplication::restoreOverrideCursor();
        if (!ok) {
            QMessageBox::critical(this, windowTitle(), error);
            return;
        }
        openPath = file;
    }
    m_unsaved = false;
    if (QMessageBox::question(this, windowTitle(), tr("Report saved to\n%1\n\nOpen it now?").arg(openPath))
        == QMessageBox::Yes)
        QDesktopServices::openUrl(QUrl::fromLocalFile(openPath));
}

void MainWindow::openSettings()
{
    SettingsDialog dlg(m_options, m_minimizeOnStart, this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    dlg.apply(m_options);
    m_minimizeOnStart = dlg.minimizeOnStart();
    saveSettings();
}

void MainWindow::onStateChanged(Recorder::State state)
{
    const bool idle = state == Recorder::Idle;
    m_actStart->setEnabled(state != Recorder::Recording);
    m_actStart->setText(state == Recorder::Paused ? tr("Resume") : tr("Start Record"));
    m_actPause->setEnabled(!idle);
    m_actPause->setText(state == Recorder::Paused ? tr("Resume") : tr("Pause"));
    m_actPause->setIcon(style()->standardIcon(state == Recorder::Paused ? QStyle::SP_MediaPlay : QStyle::SP_MediaPause));
    m_actStop->setEnabled(!idle);
    m_actClear->setEnabled(idle);
    m_actSettings->setEnabled(idle);
    m_optionsBar->setEnabled(idle);
    updateStatus();
}

QString MainWindow::itemText(int index) const
{
    const Step &s = m_rec->steps().at(index);
    const QString brief = s.brief.trimmed().isEmpty() ? s.description.section(QLatin1Char('\n'), 0, 0) : s.brief;
    QString text = (s.action == QLatin1String("Comment") ? tr("Comment %1").arg(index + 1) : tr("Step %1").arg(index + 1))
                 + QStringLiteral(": ") + brief;
    if (!s.comments.isEmpty())
        text += QStringLiteral("\n\U0001F4AC ") + (s.comments.size() == 1 ? tr("1 comment")
                                                                         : tr("%1 comments").arg(s.comments.size()));
    if (s.gifPending)
        text += tr("  [capturing GIF…]");
    return text;
}

QString MainWindow::itemHtml(int index) const
{
    const Step &s = m_rec->steps().at(index);
    const QString brief = s.brief.trimmed().isEmpty() ? s.description.section(QLatin1Char('\n'), 0, 0) : s.brief;
    QString html = QStringLiteral("<b>%1:</b> ")
                       .arg(s.action == QLatin1String("Comment") ? tr("Comment %1").arg(index + 1) : tr("Step %1").arg(index + 1));
    QString b = brief.toHtmlEscaped();
    if (!s.elementImage.isNull())
        b.replace(iconToken(), controlImgTag(s.elementImage, 28));
    html += b;
    if (!s.comments.isEmpty())
        html += QStringLiteral("<br><span style=\"color:#b45309\">\U0001F4AC %1</span>")
                    .arg(s.comments.size() == 1 ? tr("1 comment") : tr("%1 comments").arg(s.comments.size()));
    if (s.gifPending)
        html += QStringLiteral(" <i>%1</i>").arg(tr("[capturing GIF\u2026]"));
    return html;
}

void MainWindow::updateItemText(int index)
{
    if (QListWidgetItem *item = m_list->item(index)) {
        item->setText(itemText(index));  // plain text: accessibility, keyboard search
        item->setData(RoleHtml, itemHtml(index));
    }
}

void MainWindow::updateItem(int index)
{
    QListWidgetItem *item = m_list->item(index);
    if (!item || index >= m_rec->steps().size())
        return;
    const Step &s = m_rec->steps().at(index);
    updateItemText(index);
    item->setIcon(thumbnail(s.thumbnail));
    item->setData(RoleControl, s.elementImage);
    QString tip = s.description;
    for (const StepComment &c : s.comments)
        tip += QStringLiteral("\n\u2022 ") + c.text;
    item->setToolTip(tip);
}

void MainWindow::renumber()
{
    for (int i = 0; i < m_list->count(); ++i)
        updateItem(i);
}

void MainWindow::onStepAdded(int index)
{
    m_list->insertItem(index, new QListWidgetItem);
    updateItem(index);
    m_list->setCurrentRow(index);
    m_list->scrollToItem(m_list->item(index));
    m_unsaved = true;
    updateStatus();
}

void MainWindow::onStepChanged(int index)
{
    updateItem(index);
    if (index == m_list->currentRow())
        showStep(index);
}

void MainWindow::onStepRemoved(int index)
{
    delete m_list->takeItem(index);
    renumber();
    showStep(m_list->currentRow());
    updateStatus();
}

void MainWindow::onCurrentRowChanged(int row)
{
    showStep(row);
}

void MainWindow::showStep(int index)
{
    const bool valid = index >= 0 && index < m_rec->steps().size();
    m_actDelete->setEnabled(valid);
    m_brief->setEnabled(valid);
    m_commentInput->setEnabled(valid);

    const Step *s = valid ? &m_rec->steps().at(index) : nullptr;
    const int id = s ? s->id : 0;
    const bool sameMedia = s && id == m_shownStepId && s->imageVersion == m_shownImageVersion
                        && (m_movie ? s->gif == m_movieData : s->gif.isEmpty());

    if (!sameMedia) {
        if (m_movie) {
            m_movie->stop();
            m_image->setMovie(nullptr);
            delete m_movie;
            delete m_movieBuffer;
            m_movie = nullptr;
            m_movieBuffer = nullptr;
            m_movieData.clear();
        }
        m_image->clear();
        m_previewSize = QSize();
        m_previewImage = QImage();
        m_shownImageVersion = s ? s->imageVersion : 0;
    }
    if (id != m_shownStepId) {
        // Keep an unsent comment with its step when the selection changes.
        if (m_shownStepId) {
            const QString draft = m_commentInput->toPlainText();
            if (draft.trimmed().isEmpty())
                m_drafts.remove(m_shownStepId);
            else
                m_drafts.insert(m_shownStepId, draft);
        }
        m_commentInput->setPlainText(m_drafts.value(id));
    }
    m_shownStepId = id;
    refreshComments(s);

    if (!s) {
        m_stepTitle->setText(tr("No step selected"));
        m_stepDesc->setText(tr("Choose what to record (entire screen or one program), pick screenshots or animated "
                               "GIFs, then press Start Record. Every click, shortcut and typed text becomes a "
                               "step. Select a step to add comments to it, then export the report."));
        m_brief->clear();
        m_controlPicture->hide();
        return;
    }

    m_stepTitle->setText(tr("%1 %2 · %3 · %4")
                             .arg(s->action == QLatin1String("Comment") ? tr("Comment") : tr("Step"))
                             .arg(index + 1)
                             .arg(s->action, s->time.toString(QStringLiteral("HH:mm:ss"))));
    if (m_brief->text() != s->brief)
        m_brief->setText(s->brief);
    if (s->elementImage.isNull()) {
        m_controlPicture->hide();
    } else {
        QImage pic = s->elementImage;
        if (pic.height() > 32)
            pic = pic.scaledToHeight(32, Qt::SmoothTransformation);
        m_controlPicture->setPixmap(QPixmap::fromImage(pic));
        m_controlPicture->show();
    }
    m_stepDesc->setText(s->description);

    if (!sameMedia) {
        if (!s->gif.isEmpty()) {
            m_movieData = s->gif;
            m_movieBuffer = new QBuffer(&m_movieData);
            m_movieBuffer->open(QIODevice::ReadOnly);
            m_movie = new QMovie(m_movieBuffer, "gif");
            m_movie->setCacheMode(QMovie::CacheAll);
            m_movie->jumpToFrame(0);
            m_previewSize = m_movie->currentImage().size();
            m_image->setMovie(m_movie);
            m_movie->start();
        } else {
            m_previewImage = s->picture();
            m_previewSize = m_previewImage.size();
        }
    }
    fitPreview();
}

void MainWindow::refreshComments(const Step *s)
{
    const int n = s ? s->comments.size() : 0;
    m_commentsTitle->setText(n ? tr("Comments (%1)").arg(n) : tr("Comments"));
    const int keep = m_comments->currentRow();
    m_comments->clear();
    if (s) {
        for (const StepComment &c : s->comments)
            m_comments->addItem(QStringLiteral("%1   %2").arg(c.time.toString(QStringLiteral("HH:mm:ss")), c.text));
    }
    if (n == 0 && s)
    {
        auto *empty = new QListWidgetItem(tr("No comment yet."), m_comments);
        empty->setFlags(Qt::NoItemFlags);
    }
    m_comments->setCurrentRow(keep < n ? keep : -1);
    const bool sel = n > 0 && m_comments->currentRow() >= 0;
    m_editCommentBtn->setEnabled(sel);
    m_deleteCommentBtn->setEnabled(sel);
    m_addCommentBtn->setEnabled(s && !m_commentInput->toPlainText().trimmed().isEmpty());
}

void MainWindow::addStepComment()
{
    const int row = m_list->currentRow();
    const QString text = m_commentInput->toPlainText().trimmed();
    if (row < 0 || text.isEmpty())
        return;
    m_commentInput->clear();
    m_drafts.remove(m_shownStepId);
    m_rec->addStepComment(row, text);
    m_unsaved = true;
}

void MainWindow::editStepComment()
{
    const int row = m_list->currentRow();
    const int c = m_comments->currentRow();
    if (row < 0 || c < 0 || c >= m_rec->steps().at(row).comments.size())
        return;
    bool ok = false;
    const QString text = askText(this, tr("Edit comment"), tr("Comment (leave empty to delete it):"),
                                 m_rec->steps().at(row).comments.at(c).text, &ok);
    if (!ok)
        return;
    m_rec->editStepComment(row, c, text);
    m_unsaved = true;
}

void MainWindow::deleteStepComment()
{
    const int row = m_list->currentRow();
    const int c = m_comments->currentRow();
    if (row < 0 || c < 0 || c >= m_rec->steps().at(row).comments.size())
        return;
    if (QMessageBox::question(this, windowTitle(), tr("Delete this comment?")) != QMessageBox::Yes)
        return;
    m_rec->removeStepComment(row, c);
    m_unsaved = true;
}

void MainWindow::fitPreview()
{
    if (m_previewSize.isEmpty())
        return;
    const QSize avail = m_scroll->viewport()->size() - QSize(8, 8);
    QSize target = m_previewSize;
    if (target.width() > avail.width() || target.height() > avail.height())
        target.scale(avail, Qt::KeepAspectRatio);
    if (m_movie) {
        m_movie->setScaledSize(target);
    } else if (!m_previewImage.isNull()) {
        m_image->setPixmap(QPixmap::fromImage(
            m_previewImage.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_commentInput && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if ((ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) && (ke->modifiers() & Qt::ControlModifier)) {
            addStepComment();
            return true;
        }
    }
    if (watched == m_scroll->viewport() && event->type() == QEvent::Resize)
        QTimer::singleShot(0, this, &MainWindow::fitPreview);
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::updateStatus()
{
    const int n = m_rec->steps().size();
    QString state;
    switch (m_rec->state()) {
    case Recorder::Recording: state = tr("● Recording"); break;
    case Recorder::Paused: state = tr("❚❚ Paused"); break;
    case Recorder::Idle: state = tr("Ready"); break;
    }
    m_status->setText(tr("%1   —   %n step(s)", nullptr, n).arg(state));
    m_status->setStyleSheet(m_rec->state() == Recorder::Recording ? QStringLiteral("color:#c00;font-weight:bold")
                                                                   : QString());
    setWindowTitle(m_rec->state() == Recorder::Recording
                       ? tr("%1 — Recording (%2)").arg(QApplication::applicationName()).arg(n)
                       : QApplication::applicationName());
}

bool MainWindow::confirmDiscard(const QString &question)
{
    if (!m_unsaved || m_rec->steps().isEmpty())
        return true;
    return QMessageBox::question(this, windowTitle(), question, QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
           == QMessageBox::Yes;
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (!confirmDiscard(tr("The recorded steps have not been exported. Quit anyway?"))) {
        event->ignore();
        return;
    }
    m_rec->stop();
    saveSettings();
    event->accept();
}
