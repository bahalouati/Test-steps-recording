#include "ReportExporter.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QScreen>
#include <QSysInfo>

#include <functional>

namespace ReportExporter {
namespace {

QByteArray png(const QImage &img)
{
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    return bytes;
}

QByteArray stepPng(const Step &s)
{
    return s.imagePng.isEmpty() ? png(s.image) : s.imagePng;
}

QString esc(const QString &s)
{
    return s.toHtmlEscaped();
}

QString multiline(const QString &s)
{
    return esc(s).replace(QLatin1Char('\n'), QLatin1String("<br>"));
}

const char *kCss = R"(
body{font-family:Segoe UI,Roboto,Helvetica,Arial,sans-serif;margin:0;background:#f3f4f6;color:#1f2937}
header{background:#1f2937;color:#fff;padding:24px 32px}
header h1{margin:0 0 6px;font-size:24px}
header .sub{color:#cbd5e1;font-size:13px}
main{max-width:1200px;margin:0 auto;padding:24px 32px}
table.meta{border-collapse:collapse;background:#fff;width:100%;margin-bottom:20px;border:1px solid #e5e7eb}
table.meta th{text-align:left;width:180px;background:#f9fafb;color:#4b5563;font-weight:600}
table.meta th,table.meta td{padding:8px 12px;border-bottom:1px solid #e5e7eb;font-size:14px;vertical-align:top}
.summary{background:#fff;border:1px solid #e5e7eb;padding:12px 20px;margin-bottom:24px}
.summary h2{font-size:16px;margin:8px 0}
.summary ol{margin:0;padding-left:22px;font-size:14px;line-height:1.7}
.summary a{color:#1d4ed8;text-decoration:none}
.step{background:#fff;border:1px solid #e5e7eb;margin-bottom:24px;page-break-inside:avoid}
.step .head{display:flex;gap:12px;align-items:baseline;padding:12px 16px;border-bottom:1px solid #e5e7eb}
.step .num{background:#1d4ed8;color:#fff;font-weight:700;border-radius:4px;padding:2px 10px;font-size:14px}
.step .num.comment{background:#b45309}
.step .desc{font-size:15px;font-weight:600;flex:1}
img.ui{max-height:40px;max-width:240px;vertical-align:middle;border:1px solid #9ca3af;border-radius:3px;margin:0 3px;background:#fff}
.summary img.ui{max-height:24px;max-width:160px}
.step .detail{margin:10px 16px 0;color:#4b5563;font-size:13px}
.step .time{color:#6b7280;font-size:12px;white-space:nowrap}
.step .comments{margin:12px 16px 0}
.step .comments h3{margin:0 0 6px;font-size:13px;color:#92400e;text-transform:uppercase;letter-spacing:.04em}
.step .comment{padding:8px 12px;background:#fffbeb;border-left:4px solid #f59e0b;font-size:14px;margin-bottom:6px}
.step .comment .ct{color:#92400e;font-size:12px;font-weight:600;margin-right:8px}
.summary .count{color:#b45309;font-size:12px;margin-left:6px}
.step .shot{padding:16px;text-align:center}
.step .shot img{max-width:100%;border:1px solid #d1d5db;box-shadow:0 1px 4px rgba(0,0,0,.12)}
footer{color:#6b7280;font-size:12px;text-align:center;padding:24px}
@media print{body{background:#fff}header{color:#000;background:#fff;border-bottom:2px solid #000}}
)";

QString briefOf(const Step &s)
{
    return s.brief.trimmed().isEmpty() ? s.description.section(QLatin1Char('\n'), 0, 0) : s.brief.trimmed();
}

QString buildHtml(const QList<Step> &steps, const ReportInfo &info,
                  const std::function<QString(int, const Step &)> &imageSrc,
                  const std::function<QString(int, const Step &)> &iconSrc)
{
    // Brief with [icon] replaced by the picture of the clicked control.
    QVector<QString> icons;
    for (int i = 0; i < steps.size(); ++i)
        icons.append(steps[i].elementImage.isNull() ? QString() : iconSrc(i, steps[i]));
    auto briefHtml = [&](int i) {
        QString b = esc(briefOf(steps[i]));
        if (!icons[i].isEmpty())
            b.replace(iconToken(), QStringLiteral("<img class=\"ui\" src=\"%1\" alt=\"control\">").arg(icons[i]));
        return b;
    };

    const QString title = info.title.isEmpty() ? QStringLiteral("Steps recording") : info.title;
    QString screens;
    for (QScreen *s : QGuiApplication::screens())
        screens += QStringLiteral("%1x%2 ").arg(s->geometry().width()).arg(s->geometry().height());

    QString h;
    h += QStringLiteral("<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"utf-8\">"
                        "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">");
    h += QStringLiteral("<title>%1</title><style>%2</style></head><body>").arg(esc(title), QString::fromLatin1(kCss));
    h += QStringLiteral("<header><h1>%1</h1><div class=\"sub\">%2 step(s) recorded</div></header><main>")
             .arg(esc(title)).arg(steps.size());

    h += QStringLiteral("<table class=\"meta\">");
    auto row = [&h](const QString &k, const QString &v) {
        if (!v.trimmed().isEmpty())
            h += QStringLiteral("<tr><th>%1</th><td>%2</td></tr>").arg(esc(k), multiline(v));
    };
    row(QStringLiteral("Tester"), info.tester);
    row(QStringLiteral("Application under test"), info.application);
    row(QStringLiteral("Description"), info.description);
    if (!steps.isEmpty()) {
        const QDateTime a = steps.first().time, b = steps.last().time;
        const qint64 secs = a.secsTo(b);
        row(QStringLiteral("Recorded"), QStringLiteral("%1 → %2 (%3 min %4 s)")
                                            .arg(a.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                                                 b.toString(QStringLiteral("HH:mm:ss")))
                                            .arg(secs / 60).arg(secs % 60));
    }
    row(QStringLiteral("Operating system"), QSysInfo::prettyProductName() + QStringLiteral(" (")
                                                + QSysInfo::currentCpuArchitecture() + QLatin1Char(')'));
    row(QStringLiteral("Computer"), QSysInfo::machineHostName());
    row(QStringLiteral("Screens"), screens.trimmed());
    h += QStringLiteral("</table>");

    h += QStringLiteral("<div class=\"summary\"><h2>Steps</h2><ol>");
    for (int i = 0; i < steps.size(); ++i)
    {
        const int n = steps[i].comments.size();
        const QString count = n ? QStringLiteral("<span class=\"count\">(%1 comment%2)</span>")
                                      .arg(n).arg(n > 1 ? QStringLiteral("s") : QString())
                                : QString();
        h += QStringLiteral("<li><a href=\"#step%1\">%2</a>%3</li>").arg(i + 1).arg(briefHtml(i), count);
    }
    h += QStringLiteral("</ol></div>");

    for (int i = 0; i < steps.size(); ++i) {
        const Step &s = steps[i];
        const bool comment = s.action == QLatin1String("Comment");
        h += QStringLiteral("<section class=\"step\" id=\"step%1\"><div class=\"head\">").arg(i + 1);
        h += QStringLiteral("<span class=\"num%1\">%2 %3</span>")
                 .arg(comment ? QStringLiteral(" comment") : QString(),
                      comment ? QStringLiteral("Comment") : QStringLiteral("Step"))
                 .arg(i + 1);
        h += QStringLiteral("<span class=\"desc\">%1</span>").arg(briefHtml(i));
        h += QStringLiteral("<span class=\"time\">%1</span></div>").arg(s.time.toString(QStringLiteral("HH:mm:ss")));
        if (s.description.trimmed() != briefOf(s).trimmed())
            h += QStringLiteral("<div class=\"detail\">%1</div>").arg(multiline(s.description));
        if (!s.comments.isEmpty()) {
            h += QStringLiteral("<div class=\"comments\"><h3>Comments</h3>");
            for (const StepComment &c : s.comments)
                h += QStringLiteral("<div class=\"comment\"><span class=\"ct\">%1</span>%2</div>")
                         .arg(c.time.toString(QStringLiteral("HH:mm:ss")), multiline(c.text));
            h += QStringLiteral("</div>");
        }
        const QString src = imageSrc(i, s);
        if (!src.isEmpty())
            h += QStringLiteral("<div class=\"shot\"><img src=\"%1\" alt=\"Step %2\"></div>").arg(src).arg(i + 1);
        h += QStringLiteral("</section>");
    }
    h += QStringLiteral("</main><footer>Generated by %1 on %2</footer></body></html>")
             .arg(esc(QGuiApplication::applicationName()),
                  QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm")));
    return h;
}

bool writeFile(const QString &path, const QByteArray &data, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(data) != data.size()) {
        if (error)
            *error = QStringLiteral("Cannot write %1: %2").arg(path, f.errorString());
        return false;
    }
    return true;
}

} // namespace

bool exportSingleFile(const QString &filePath, const QList<Step> &steps, const ReportInfo &info, QString *error)
{
    const QString html = buildHtml(steps, info, [](int, const Step &s) -> QString {
        if (!s.gif.isEmpty())
            return QStringLiteral("data:image/gif;base64,") + QString::fromLatin1(s.gif.toBase64());
        if (!s.image.isNull() || !s.imagePng.isEmpty())
            return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(stepPng(s).toBase64());
        return {};
    }, [](int, const Step &s) -> QString {
        return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png(s.elementImage).toBase64());
    });
    return writeFile(filePath, html.toUtf8(), error);
}

bool exportFolder(const QString &dirPath, const QList<Step> &steps, const ReportInfo &info, QString *error)
{
    QDir dir(dirPath);
    if (!dir.mkpath(QStringLiteral("images"))) {
        if (error)
            *error = QStringLiteral("Cannot create %1").arg(dir.filePath(QStringLiteral("images")));
        return false;
    }
    bool ok = true;
    const QString html = buildHtml(steps, info, [&](int i, const Step &s) -> QString {
        QString name;
        QByteArray data;
        if (!s.gif.isEmpty()) {
            name = QStringLiteral("images/step_%1.gif").arg(i + 1, 3, 10, QLatin1Char('0'));
            data = s.gif;
        } else if (!s.image.isNull() || !s.imagePng.isEmpty()) {
            name = QStringLiteral("images/step_%1.png").arg(i + 1, 3, 10, QLatin1Char('0'));
            data = stepPng(s);
        } else {
            return {};
        }
        ok = ok && writeFile(dir.filePath(name), data, error);
        return name;
    }, [&](int i, const Step &s) -> QString {
        const QString name = QStringLiteral("images/step_%1_control.png").arg(i + 1, 3, 10, QLatin1Char('0'));
        ok = ok && writeFile(dir.filePath(name), png(s.elementImage), error);
        return name;
    });
    return ok && writeFile(dir.filePath(QStringLiteral("index.html")), html.toUtf8(), error);
}

} // namespace ReportExporter
