#include "Dialogs.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QVBoxLayout>

SettingsDialog::SettingsDialog(const Recorder::Options &opt, bool minimizeOnStart, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Settings"));
    auto *layout = new QVBoxLayout(this);

    auto *gifBox = new QGroupBox(tr("Animated GIF capture"), this);
    auto *gifForm = new QFormLayout(gifBox);
    m_fps = new QSpinBox(gifBox);
    m_fps->setRange(2, 20);
    m_fps->setSuffix(tr(" fps"));
    m_fps->setValue(opt.gifFps);
    m_before = new QDoubleSpinBox(gifBox);
    m_before->setRange(0.0, 5.0);
    m_before->setSingleStep(0.5);
    m_before->setSuffix(tr(" s"));
    m_before->setValue(opt.gifSecondsBefore);
    m_after = new QDoubleSpinBox(gifBox);
    m_after->setRange(0.5, 10.0);
    m_after->setSingleStep(0.5);
    m_after->setSuffix(tr(" s"));
    m_after->setValue(opt.gifSecondsAfter);
    m_maxWidth = new QSpinBox(gifBox);
    m_maxWidth->setRange(320, 3840);
    m_maxWidth->setSingleStep(64);
    m_maxWidth->setSuffix(tr(" px"));
    m_maxWidth->setValue(opt.gifMaxWidth);
    gifForm->addRow(tr("Frame rate:"), m_fps);
    gifForm->addRow(tr("Record before each action:"), m_before);
    gifForm->addRow(tr("Record after each action:"), m_after);
    gifForm->addRow(tr("Maximum GIF width:"), m_maxWidth);
    auto *hint = new QLabel(tr("Higher frame rates and widths give smoother but larger reports."), gifBox);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: gray"));
    gifForm->addRow(hint);
    layout->addWidget(gifBox);

    auto *genBox = new QGroupBox(tr("General"), this);
    auto *genForm = new QFormLayout(genBox);
    m_typingIdle = new QDoubleSpinBox(genBox);
    m_typingIdle->setRange(0.5, 10.0);
    m_typingIdle->setSingleStep(0.5);
    m_typingIdle->setSuffix(tr(" s"));
    m_typingIdle->setValue(opt.typingIdleMs / 1000.0);
    genForm->addRow(tr("Close keyboard step after idle:"), m_typingIdle);
    m_minimize = new QCheckBox(tr("Minimize the recorder when recording starts"), genBox);
    m_minimize->setChecked(minimizeOnStart);
    genForm->addRow(m_minimize);
    layout->addWidget(genBox);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

void SettingsDialog::apply(Recorder::Options &opt) const
{
    opt.gifFps = m_fps->value();
    opt.gifSecondsBefore = m_before->value();
    opt.gifSecondsAfter = m_after->value();
    opt.gifMaxWidth = m_maxWidth->value();
    opt.typingIdleMs = int(m_typingIdle->value() * 1000);
}

bool SettingsDialog::minimizeOnStart() const
{
    return m_minimize->isChecked();
}

ExportDialog::ExportDialog(const ReportInfo &info, QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Report information"));
    resize(520, 360);
    auto *layout = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    m_title = new QLineEdit(info.title, this);
    m_tester = new QLineEdit(info.tester, this);
    m_application = new QLineEdit(info.application, this);
    m_application->setPlaceholderText(tr("e.g. MyApp 2.4.1 (build 1234)"));
    m_description = new QPlainTextEdit(info.description, this);
    m_description->setPlaceholderText(tr("Test case, preconditions, expected / actual result..."));
    form->addRow(tr("Title:"), m_title);
    form->addRow(tr("Tester:"), m_tester);
    form->addRow(tr("Application:"), m_application);
    form->addRow(tr("Description:"), m_description);
    layout->addLayout(form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

ReportInfo ExportDialog::info() const
{
    return {m_title->text().trimmed(), m_tester->text().trimmed(), m_application->text().trimmed(),
            m_description->toPlainText().trimmed()};
}
