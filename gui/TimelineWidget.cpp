#include "TimelineWidget.h"

#include <QJsonArray>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

namespace {
const int kTitleH = 20;
const int kBarH = 26;
const int kLegendH = 22;
const int kMarginH = 10;
const int kMarginV = 6;
}

TimelineWidget::TimelineWidget(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void TimelineWidget::setReport(const QJsonObject &report, const QString &title)
{
    title_ = title;
    segments_.clear();
    foreignSkipped_ = 0;

    const QJsonObject video = report.value("video").toObject();
    const QJsonObject audio = report.value("audio").toObject();
    const QJsonObject stats = report.value("stats").toObject();

    durationMs_ = qint64(video.value("duration_ms").toDouble());
    const qint64 framesReal = qint64(video.value("frames_real").toDouble());
    const qint64 framesFrozen = qint64(video.value("frames_frozen").toDouble());
    foreignSkipped_ = int(stats.value("foreign_blocks_rejected").toDouble());

    summary_ = QString("%1 frames reales · %2 congelados · %3 · %4 chunks de audio")
                   .arg(framesReal)
                   .arg(framesFrozen)
                   .arg(formatMs(durationMs_))
                   .arg(qint64(audio.value("chunks").toDouble()));
    if (foreignSkipped_ > 0)
        summary_ += QString(" · %1 bloques ajenos rechazados").arg(foreignSkipped_);

    const QJsonArray events = report.value("damage_events").toArray();
    for (const auto &ev : events) {
        const QJsonObject o = ev.toObject();
        Segment s;
        s.type = o.value("type").toString();
        s.startMs = qint64(o.value("clip_time_start_ms").toDouble());
        s.endMs = qint64(o.value("clip_time_end_ms").toDouble());
        s.frames = qint64(o.value("frames").toDouble());
        s.audioKept = o.value("audio_kept").toBool();
        if (s.startMs >= 0 && s.endMs > s.startMs)
            segments_.append(s);
    }

    updateGeometry();
    update();
}

QSize TimelineWidget::sizeHint() const
{
    return QSize(400, kTitleH + kBarH + kLegendH + 2 * kMarginV + 16);
}

QSize TimelineWidget::minimumSizeHint() const
{
    return sizeHint();
}

QRectF TimelineWidget::barRect() const
{
    return QRectF(kMarginH, kMarginV + kTitleH + 8,
                  width() - 2 * kMarginH, kBarH);
}

QColor TimelineWidget::colorForType(const QString &type)
{
    if (type == "gap_destroyed_gops") return QColor(0x60, 0x7d, 0x8b);        // azul gris
    if (type == "video_lost_gop") return QColor(0xff, 0x98, 0x00);            // naranja
    if (type == "video_undecodable_gop") return QColor(0xf4, 0x51, 0x1e);     // naranja rojizo
    if (type == "partial_gop") return QColor(0xff, 0xc1, 0x07);               // ambar
    if (type == "trailing_gop_dropped") return QColor(0x9e, 0x9e, 0x9e);      // gris
    return QColor(0xb0, 0xbe, 0xc5);
}

QString TimelineWidget::labelForType(const QString &type)
{
    if (type == "gap_destroyed_gops") return "hueco destruido (congelado)";
    if (type == "video_lost_gop") return "video perdido (congelado)";
    if (type == "video_undecodable_gop") return "video indecodificable (congelado)";
    if (type == "partial_gop") return "GOP parcial (cola congelada)";
    if (type == "trailing_gop_dropped") return "cola descartada";
    return type;
}

QString TimelineWidget::formatMs(qint64 ms) const
{
    const qint64 totalSec = ms / 1000;
    return QString("%1:%2.%3")
        .arg(totalSec / 60, 2, 10, QChar('0'))
        .arg(totalSec % 60, 2, 10, QChar('0'))
        .arg((ms % 1000) / 100);
}

void TimelineWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    // titulo + resumen
    QFont f = p.font();
    f.setBold(true);
    p.setFont(f);
    p.setPen(palette().color(QPalette::WindowText));
    p.drawText(QRectF(kMarginH, kMarginV, width() - 2 * kMarginH, kTitleH),
               Qt::AlignLeft | Qt::AlignVCenter, title_);
    f.setBold(false);
    f.setPointSizeF(f.pointSizeF() * 0.9);
    p.setFont(f);
    p.setPen(palette().color(QPalette::PlaceholderText));
    p.drawText(QRectF(kMarginH, kMarginV, width() - 2 * kMarginH, kTitleH),
               Qt::AlignRight | Qt::AlignVCenter, summary_);

    const QRectF bar = barRect();

    if (durationMs_ <= 0) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xb7, 0x1c, 0x1c));  // rojo oscuro
        p.drawRoundedRect(bar, 4, 4);
        p.setPen(Qt::white);
        QFont bold = p.font();
        bold.setBold(true);
        p.setFont(bold);
        p.drawText(bar, Qt::AlignCenter, "NADA RECUPERABLE — la entrada no contiene datos de video");
        return;
    }

    // base: material recuperado
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x4c, 0xaf, 0x50));  // verde
    p.drawRoundedRect(bar, 4, 4);

    // eventos de dano
    for (const auto &s : segments_) {
        const double x0 = bar.left() + bar.width() * double(s.startMs) / double(durationMs_);
        const double x1 = bar.left() + bar.width() * double(s.endMs) / double(durationMs_);
        QRectF r(x0, bar.top(), qMax(1.5, x1 - x0), bar.height());
        p.setBrush(colorForType(s.type));
        p.drawRect(r);
    }

    // marcas de tiempo
    p.setPen(palette().color(QPalette::PlaceholderText));
    QFont small = p.font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    p.setFont(small);
    for (int i = 0; i <= 4; ++i) {
        const double x = bar.left() + bar.width() * i / 4.0;
        const qint64 ms = durationMs_ * i / 4;
        const Qt::Alignment align = (i == 0) ? (Qt::AlignLeft | Qt::AlignTop)
                                  : (i == 4) ? (Qt::AlignRight | Qt::AlignTop)
                                             : (Qt::AlignHCenter | Qt::AlignTop);
        QRectF tr(x - 40, bar.bottom() + 2, 80, 14);
        if (i == 0) tr = QRectF(bar.left(), bar.bottom() + 2, 80, 14);
        if (i == 4) tr = QRectF(bar.right() - 80, bar.bottom() + 2, 80, 14);
        p.drawText(tr, align, formatMs(ms));
    }
}

void TimelineWidget::mouseMoveEvent(QMouseEvent *event)
{
    const QRectF bar = barRect();
    if (durationMs_ > 0 && bar.contains(event->position())) {
        const qint64 ms = qint64((event->position().x() - bar.left()) / bar.width() * durationMs_);
        QString text;
        for (const auto &s : segments_) {
            if (ms >= s.startMs && ms < s.endMs) {
                text = QString("%1\n%2 → %3  (%4 frames)%5")
                           .arg(labelForType(s.type))
                           .arg(formatMs(s.startMs))
                           .arg(formatMs(s.endMs))
                           .arg(s.frames)
                           .arg(s.audioKept ? "\naudio conservado" : "\naudio en silencio/perdido");
                break;
            }
        }
        if (text.isEmpty())
            text = QString("material recuperado\nposicion %1").arg(formatMs(ms));
        QToolTip::showText(event->globalPosition().toPoint(), text, this);
    } else {
        QToolTip::hideText();
    }
    QWidget::mouseMoveEvent(event);
}

void TimelineWidget::leaveEvent(QEvent *event)
{
    QToolTip::hideText();
    QWidget::leaveEvent(event);
}
