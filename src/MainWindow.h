#pragma once

#include "Recorder.h"
#include "ReportExporter.h"

#include <QHash>
#include <QMainWindow>

class QAction;
class QBuffer;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QMovie;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void refreshTargets();
    void startRecording();
    void togglePause();
    void stopRecording();
    void addComment();
    void addStepComment();
    void editStepComment();
    void deleteStepComment();
    void deleteStep();
    void clearSteps();
    void exportReport(bool folder);
    void openSettings();

    void onStateChanged(Recorder::State state);
    void onStepAdded(int index);
    void onStepChanged(int index);
    void onStepRemoved(int index);
    void onCurrentRowChanged(int row);

private:
    void buildUi();
    void loadSettings();
    void saveSettings() const;
    Recorder::Options optionsFromUi() const;
    void updateItem(int index);
    QString itemText(int index) const;
    QString itemHtml(int index) const;
    void updateItemText(int index);
    void renumber();
    void showStep(int index);
    void refreshComments(const Step *s);
    void fitPreview();
    void updateStatus();
    bool confirmDiscard(const QString &question);

    Recorder *m_rec;
    Recorder::Options m_options;
    bool m_minimizeOnStart = false;
    bool m_unsaved = false;
    ReportInfo m_reportInfo;

    QComboBox *m_target = nullptr;
    QComboBox *m_mode = nullptr;
    QCheckBox *m_keyboard = nullptr;
    QCheckBox *m_mask = nullptr;
    QWidget *m_optionsBar = nullptr;

    QAction *m_actStart = nullptr;
    QAction *m_actPause = nullptr;
    QAction *m_actStop = nullptr;
    QAction *m_actComment = nullptr;
    QAction *m_actDelete = nullptr;
    QAction *m_actExport = nullptr;
    QAction *m_actExportFolder = nullptr;
    QAction *m_actClear = nullptr;
    QAction *m_actSettings = nullptr;

    QListWidget *m_list = nullptr;
    QLabel *m_stepTitle = nullptr;
    QLineEdit *m_brief = nullptr;
    QLabel *m_controlPicture = nullptr;
    QLabel *m_stepDesc = nullptr;
    QScrollArea *m_scroll = nullptr;
    QLabel *m_image = nullptr;
    QLabel *m_commentsTitle = nullptr;
    QListWidget *m_comments = nullptr;
    QPlainTextEdit *m_commentInput = nullptr;
    QPushButton *m_addCommentBtn = nullptr;
    QPushButton *m_editCommentBtn = nullptr;
    QPushButton *m_deleteCommentBtn = nullptr;
    QHash<int, QString> m_drafts;  // unsent comment text per step id
    QLabel *m_status = nullptr;

    QMovie *m_movie = nullptr;
    QBuffer *m_movieBuffer = nullptr;
    QByteArray m_movieData;
    QSize m_previewSize;
    QImage m_previewImage;          // decoded screenshot of the shown step
    int m_shownImageVersion = 0;
    int m_shownStepId = 0;
};
