#pragma once

#include "Step.h"

#include <QList>
#include <QString>

struct ReportInfo
{
    QString title;
    QString tester;
    QString application;   // software / version under test
    QString description;   // test case, purpose, expected result...
};

namespace ReportExporter {

// One self-contained .html file (images embedded as base64), easy to attach to a ticket.
bool exportSingleFile(const QString &filePath, const QList<Step> &steps, const ReportInfo &info, QString *error);

// A folder with index.html and one image file per step.
bool exportFolder(const QString &dirPath, const QList<Step> &steps, const ReportInfo &info, QString *error);

} // namespace ReportExporter
