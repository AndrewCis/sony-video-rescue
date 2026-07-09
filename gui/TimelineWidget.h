#pragma once

#include <QWidget>
#include <QJsonObject>
#include <QVector>

// Barra de línea de tiempo de una reparación: pinta los tramos recuperados y
// los eventos de daño del report.json con colores por tipo y tooltips.
class TimelineWidget : public QWidget
{
    Q_OBJECT

public:
    explicit TimelineWidget(QWidget *parent = nullptr);

    void setReport(const QJsonObject &report, const QString &title);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    struct Segment {
        qint64 startMs = 0;
        qint64 endMs = 0;
        QString type;
        qint64 frames = 0;
        bool audioKept = false;
    };

    QRectF barRect() const;
    static QColor colorForType(const QString &type);
    static QString labelForType(const QString &type);
    QString formatMs(qint64 ms) const;

    QString title_;
    QString summary_;
    qint64 durationMs_ = 0;
    QVector<Segment> segments_;
    int foreignSkipped_ = 0;
};
