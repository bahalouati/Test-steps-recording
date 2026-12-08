#pragma once

#include "Recorder.h"
#include "ReportExporter.h"

#include <QDialog>

class QCheckBox;
class QDoubleSpinBox;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;

class SettingsDialog : public QDialog
{
    Q_OBJECT
public:
    SettingsDialog(const Recorder::Options &opt, bool minimizeOnStart, QWidget *parent = nullptr);
    void apply(Recorder::Options &opt) const;
    bool minimizeOnStart() const;

private:
    QSpinBox *m_fps;
    QDoubleSpinBox *m_before;
    QDoubleSpinBox *m_after;
    QSpinBox *m_maxWidth;
    QDoubleSpinBox *m_typingIdle;
    QCheckBox *m_minimize;
};

class ExportDialog : public QDialog
{
    Q_OBJECT
public:
    explicit ExportDialog(const ReportInfo &info, QWidget *parent = nullptr);
    ReportInfo info() const;

private:
    QLineEdit *m_title;
    QLineEdit *m_tester;
    QLineEdit *m_application;
    QPlainTextEdit *m_description;
};
